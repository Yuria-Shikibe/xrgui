module;

#include <vulkan/vulkan.h>
#include <cassert>
#include <cstring>
#include <vk_mem_alloc.h>

export module mo_yanxi.graphic.image_atlas;

import std;
import mo_yanxi.referenced_ptr;

// Registration, lookup and collection may run concurrently.
// Stop, move and destruction require exclusive access. Handles and GPU frames
// must release atlas resources before destruction; registry/device outlive us.
export import mo_yanxi.graphic.image_atlas.util;
import mo_yanxi.graphic.image_atlas.storage;
export import mo_yanxi.graphic.image_region;
export import mo_yanxi.graphic.image_view_registry;
export import mo_yanxi.graphic.color;
export import mo_yanxi.graphic.bitmap;

import mo_yanxi.vk;
import mo_yanxi.vk.util;
import mo_yanxi.vk.cmd;
import mo_yanxi.vk.universal_handle;

import mo_yanxi.heterogeneous;
import mo_yanxi.utility;

export import mo_yanxi.graphic.msdf;
import mo_yanxi.msdf.gpu;
import mo_yanxi.io.image;
import mo_yanxi.font;
import mo_yanxi.cache;

namespace mo_yanxi::graphic {
constexpr math::usize2 DefaultTexturePageSize = math::vectors::constant2<std::uint32_t>::base_vec2 * (4096);

using region_type = combined_image_region<size_awared_uv<uniformed_rect_uv>>;

export struct bitmap_represent {
    using byte_span = std::span<const std::byte>;

    std::variant<byte_span, bitmap> present{};

    [[nodiscard]] constexpr bitmap_represent() = default;

    template <typename T>
        requires std::constructible_from<decltype(present), T>
    [[nodiscard]] constexpr explicit(false) bitmap_represent(T &&present) : present(std::forward<T>(present)) {}

    [[nodiscard]] constexpr byte_span get_bytes() const noexcept {
        return std::visit(overload{[](const bitmap &data) { return std::as_bytes(data.to_span()); },
                                   [](const byte_span &data) { return data; }},
                          present);
    }
};

export struct bitmap_path_load {
    std::string path{};

    [[nodiscard]] math::usize2 get_extent() const {
        const auto ext = io::image::read_image_extent(path.c_str());
        if (!ext) {
            throw bad_image_asset{};
        }
        return std::bit_cast<math::usize2>(ext.value());
    }

    bitmap_represent operator()(unsigned w, unsigned h, unsigned level) const { return load_bitmap(path); }
};

export struct bitmap_load {
    bitmap bitmap{};

    [[nodiscard]] math::usize2 get_extent() const { return bitmap.extent(); }

    bitmap_represent operator()(unsigned w, unsigned h, unsigned level) const {
        if (!bitmap) {
            return bitmap_represent{};
        }
        return bitmap.to_byte_span();
    }
};

export struct sdf_load {
    std::variant<msdf::msdf_generator, msdf::msdf_glyph_generator_crop> generator{};

    std::optional<math::usize2> extent{};
    std::uint32_t prov_levels{3};
    referenced_ptr<const font::font_face_meta> font_meta{};
    msdf::field_mode mode{msdf::field_mode::msdf};

    [[nodiscard]] math::usize2 get_extent() const {
        if (extent)
            return *extent;
        return std::visit<math::usize2>(
            overload{[this](const msdf::msdf_generator &generator) {
                         const auto sz = generator.get_extent();
                         if (!std::isfinite(sz.x) || !std::isfinite(sz.y) || sz.x <= 0 || sz.y <= 0)
                             throw bad_image_asset{};

                         static constexpr math::vec2 minimum{64, 64};
                         static constexpr auto targetRatio = minimum.slope();
                         const auto sourceRatio = sz.slope();
                         const auto scale =
                             std::max(targetRatio < sourceRatio ? minimum.x / sz.x : minimum.y / sz.y, 1.f);
                         return (sz * scale).ceil().as<unsigned>();
                     },
                     [this](const msdf::msdf_glyph_generator_crop &generator) {
                         return math::usize2{generator.font_w, generator.font_h};
                     }},
            generator);
    }
};

// Additional pixel sources execute on the existing bounded atlas workers.
export struct generated_bitmap_load {
    math::usize2 extent;
    unsigned prov_levels;
    std::function<bitmap(unsigned, unsigned, unsigned)> generate;

    math::usize2 get_extent() const noexcept { return extent; }

    bitmap_represent operator()(unsigned w, unsigned h, unsigned level) const { return generate(w, h, level); }
};

export template <bool TrackCompletion> struct basic_image_load_description {
    static constexpr bool track_completion = TrackCompletion;
    std::variant<bitmap_path_load, sdf_load, bitmap_load, generated_bitmap_load> raw{};

    [[nodiscard]] math::usize2 get_extent() const {
        return std::visit([](const auto &v) { return v.get_extent(); }, raw);
    }

    [[nodiscard]] std::uint32_t get_prov_levels() const noexcept {
        return std::visit(
            []<typename T>(const T &t) -> std::uint32_t {
                if constexpr (requires { t.prov_levels; }) {
                    return t.prov_levels;
                } else {
                    return 1;
                }
            },
            raw);
    }

    void write_into(std::span<std::byte> output, unsigned w, unsigned h, unsigned level) const {
        std::visit(
            [&]<class T>(const T &source) {
                if constexpr (std::same_as<T, sdf_load>) {
                    throw bad_image_asset{};
                } else {
                    auto bitmap = source(w, h, level);
                    auto bytes = bitmap.get_bytes();
                    if (bytes.size() != output.size())
                        throw bad_image_asset{};
                    std::memcpy(output.data(), bytes.data(), bytes.size());
                }
            },
            raw);
    }

    [[nodiscard]] bitmap_represent get(unsigned w, unsigned h, unsigned level) const {
        return std::visit<bitmap_represent>(
            [&]<typename T>(const T &gen) -> bitmap_represent {
                if constexpr (std::same_as<T, sdf_load>) {
                    throw bad_image_asset{};
                } else {
                    return gen(w, h, level);
                }
            },
            raw);
    }
};

export using image_load_description = basic_image_load_description<false>;
export using tracked_image_load_description = basic_image_load_description<true>;

struct allocated_image_load_description {
    vk::image_handle texture{};
    std::uint32_t mip_level{};
    image_load_description desc;
    math::urect region{};
    image_lease allocation;
    std::uint64_t ticket{};
    std::uint8_t plane_index{};
};

struct mip_slice {
    std::size_t offset{};
    std::size_t size{};
    math::usize2 extent{};
};

struct prepared_image_upload {
    allocated_image_load_description source;
    std::pmr::vector<std::byte> pixels;
    std::vector<mo_yanxi::msdf::gpu_batch_builder> msdf_mips{};
    bool is_gpu_msdf{};
    unsigned provided_mips{};
    std::size_t bytes{}; // Zero until the preparation budget has been acquired.

    explicit prepared_image_upload(std::pmr::memory_resource *memory) : pixels(memory) {}

    mip_slice mip(unsigned level) const noexcept;
};

struct texture_allocation_request {
    VkExtent2D extent{};
    VkClearColorValue clear{};
    VkFormat format{VK_FORMAT_R8G8B8A8_UNORM};
    vk::texture result;
    std::exception_ptr error;
    std::atomic_bool completed{false};
    std::uint64_t ticket{};
};

export struct image_atlas;
export struct image_page;

export enum class image_page_usage : std::uint32_t { regular, normal, sdf, msdf, sharp_regular, cutout, height, data };

export using image_page_sampler_indices = std::flat_map<image_page_usage, sampler_descriptor_index>;

struct async_image_loader_cpu_worker {
    // Keeping the source meta here makes cached FreeType faces independent of
    // font_manager lifetime. The cache is accessed only by this worker.
    struct face_entry {
        referenced_ptr<const font::font_face_meta> meta;
        font::font_face_handle face;

        face_entry(referenced_ptr<const font::font_face_meta> source)
            : meta(std::move(source)), face(meta->data(), meta.get()) {}
    };

    lru_cache<const font::font_face_meta *, face_entry, 4> font_cache;
    std::jthread thread;

    explicit async_image_loader_cpu_worker(std::pmr::memory_resource *) {}
};

export struct image_loader_statistics {
    std::uint64_t accepted;
    std::uint64_t completed;
    std::uint64_t unsuccessful;
    std::uint64_t cancelled;
    std::uint64_t upload_batches;
    std::uint64_t uploaded_bytes;
    std::size_t pending;
    std::size_t prepared_peak_bytes;
    std::size_t staging_peak_bytes;
    std::size_t largest_batch;
};

class async_image_loader {
    static constexpr std::size_t completion_capacity_ = 4096;
    static constexpr std::size_t prepared_budget_ = 64 * 1024 * 1024;
    static constexpr std::size_t staging_budget_ = 128 * 1024 * 1024;
    static constexpr std::size_t batch_bytes_ = 1024 * 1024;
    static constexpr std::size_t batch_count_ = 32;
    static constexpr std::size_t max_inflight_ = 3;
    static constexpr unsigned max_mip_levels_ = std::numeric_limits<std::uint32_t>::digits;

    std::pmr::memory_resource *memory_;
    vk::queue_submission &submission_;
    vk::allocator allocator_;
    vk::command_pool pool_;
    image_view_registry &registry_;

    // Admission closes on failure; exit is allowed only after external callers stop.
    // A jthread stop token cannot represent both phases.
    std::atomic_bool stopped_{};
    std::atomic_bool joining_{};
    std::atomic_uint64_t accepted_{};
    std::atomic_uint64_t frontier_{};
    atlas_event completion_event_;
    atlas_event cpu_event_;
    atlas_event gpu_event_;
    atlas_event budget_event_;
    std::atomic_uint live_cpu_{};
    std::atomic_size_t outstanding_{};
    std::atomic_size_t prepared_bytes_{};

    std::array<std::atomic_uint64_t, completion_capacity_> completed_tickets_{};
    std::array<std::optional<prepared_image_upload>, completion_capacity_> tasks_;
    atlas_queue<prepared_image_upload *, completion_capacity_> loads_;
    atlas_queue<prepared_image_upload *, completion_capacity_> prepared_;
    atlas_queue<texture_allocation_request *, completion_capacity_> allocations_;

    mutable std::mutex error_mutex_;
    std::uint64_t first_error_ticket_{std::numeric_limits<std::uint64_t>::max()};
    std::exception_ptr first_error_;
    std::exception_ptr cancellation_{std::make_exception_ptr(image_loader_stopped{})};

    std::atomic_uint64_t completed_{};
    std::atomic_uint64_t unsuccessful_{};
    std::atomic_uint64_t cancelled_{};
    std::atomic_uint64_t upload_batches_{};
    std::atomic_uint64_t uploaded_bytes_{};
    std::atomic_size_t prepared_peak_{};
    std::atomic_size_t staging_peak_{};
    std::atomic_size_t largest_batch_{};

    struct upload_batch {
        std::optional<vk::buffer_cpu_to_gpu> staging{};
        vk::command_buffer command{};
        vk::fence fence{};
        vk::queue_request request{};
        VkCommandBufferSubmitInfo command_info{};
        std::array<prepared_image_upload *, batch_count_> items{};
        std::size_t count{};
    };

    std::array<upload_batch, max_inflight_> batches_;
    std::optional<mo_yanxi::msdf::gpu_msdf_pipeline> msdf_pipeline_{};
    std::size_t submitted_batches_{};
    std::size_t collected_batches_{};
    std::size_t staging_bytes_{};
    std::jthread gpu_thread_;
    std::atomic_bool gpu_exited_{true};
    std::array<std::optional<async_image_loader_cpu_worker>, 4> workers_;

    static void peak(std::atomic_size_t &counter, std::size_t value) noexcept {
        auto previous = counter.load(std::memory_order_relaxed);
        while (value > previous && !counter.compare_exchange_weak(previous, value, std::memory_order_relaxed)) {
        }
    }

    std::uint64_t accept();
    void finish(std::uint64_t ticket, std::exception_ptr error = {}) noexcept;
    void settle(prepared_image_upload &item, image_load_status status, std::exception_ptr error = {}) noexcept;
    void cpu_work(unsigned index) noexcept;
    void gpu_work() noexcept;
    void prepare(prepared_image_upload &item, unsigned worker);
    void upload(std::span<prepared_image_upload *> items);
    void allocate(texture_allocation_request &request);
    void collect(bool wait);
    void close() noexcept;
    void reserve_budget(std::size_t bytes);
    void release_budget(std::size_t bytes) noexcept;

  public:
    async_image_loader(std::pmr::memory_resource *memory, vk::context_info context, std::uint32_t family,
                       vk::queue_submission &queue, image_view_registry &registry);
    ~async_image_loader();
    void push(allocated_image_load_description item);
    vk::texture create_texture(VkExtent2D extent, VkClearColorValue clear, VkFormat format);
    void request_stop() noexcept;
    void wait() const;

    bool stop_requested() const noexcept { return stopped_.load(std::memory_order_acquire); }

    bool is_loading() const noexcept { return outstanding_.load(std::memory_order_acquire) != 0; }

    image_loader_statistics statistics() const;

    vk::queue_dispatcher &submissions() const noexcept { return *submission_.owner; }

    image_view_registry &registry() const noexcept { return registry_; }

    std::pmr::memory_resource *memory() const noexcept { return memory_; }
};

// Published exactly once. Map callbacks only obtain a slot, never wait on it.
template <class T> struct atlas_slot : image_heap_object<atlas_slot<T>> {
    using image_heap_object<atlas_slot<T>>::image_heap_object;
    std::optional<T> value;
    std::exception_ptr error;
    std::atomic_bool completed{false};

    void publish() noexcept {
        completed.store(true, std::memory_order_release);
        completed.notify_all();
    }

    T &get(vk::queue_dispatcher &submissions) {
        if (submissions.is_owner())
            submissions.wait_until([&] { return completed.load(std::memory_order_acquire); });
        else
            completed.wait(false, std::memory_order_acquire);
        if (error)
            std::rethrow_exception(error);
        return *value;
    }
};

export template <bool Track> struct basic_image_register_result {
    std::conditional_t<Track, tracked_allocated_image_region, allocated_image_region> region;
    bool inserted;
};

export using image_register_result = basic_image_register_result<false>;

export struct image_plane_config {
    VkClearColorValue clear_color{};
    VkFormat format{VK_FORMAT_UNDEFINED};
};

export struct image_page_config {
    math::usize2 extent{DefaultTexturePageSize};
    VkClearColorValue clear_color{};
    VkFormat format{};
    std::uint32_t margin{4};
    image_page_usage usage{image_page_usage::regular};
    std::uint8_t plane_count{1};
    std::array<image_plane_config, max_atlas_planes> planes{};
};

export struct gpu_plane_view {
    VkImage image{};
    std::array<VkImageView, vk::texture::max_storage_mip_views> storage_mip_views{};
    std::array<std::byte, 4> padding{};
    VkFormat format{VK_FORMAT_UNDEFINED};
};

export struct gpu_multi_plane_target {
    allocated_image_region region{};
    std::array<gpu_plane_view, max_atlas_planes> planes{};
    std::uint8_t plane_count{};
    std::uint32_t mip_levels{};
    math::urect rect{};
    math::usize2 footprint{};
};

export struct gpu_atlas_target {
    allocated_image_region region{};
    VkImage image{};
    std::array<VkImageView, vk::texture::max_storage_mip_views> storage_mip_views{};
    std::uint32_t mip_levels{};
    math::urect rect{};
    math::usize2 footprint{};
    std::array<std::byte, 4> padding{};
    VkFormat format{VK_FORMAT_UNDEFINED};
};

/** Concurrent registration/find/collection. Metadata is immutable after publish.
 * Destroy/move the owning atlas only after callers and external borrows stop.
 */
struct image_page {
  private:
    async_image_loader *loader_;
    image_page_config config_;
    sampler_descriptor_index sampler_;
    mutable std::shared_mutex pages_mutex_;
    std::mutex expansion_mutex_;
    std::mutex collection_mutex_;
    std::pmr::vector<referenced_ptr<sub_page>> subpages_;
    using entry = atlas_slot<allocated_image_region>;
    atlas_names<referenced_ptr<entry>> regions_;
    std::pmr::vector<referenced_ptr<entry>> collected_;
    std::size_t collection_cursor_{};

    std::optional<allocated_image_region> acquire(math::usize2 extent);

    void expand();

    allocated_image_region enqueue(image_load_description desc, allocated_image_region region);

  public:
    image_page(async_image_loader &loader, sampler_descriptor_index sampler, image_page_config config);
    ~image_page();

    image_page_usage usage() const noexcept { return config_.usage; }

    std::uint8_t plane_count() const noexcept { return config_.plane_count; }

    sampler_descriptor_index default_sampler_index() const noexcept { return sampler_; }

    bool matches(const image_page_config &other) const noexcept;

    void release_names() noexcept { regions_.clear(); }

    void assert_released() const noexcept {
        for (const auto &page : subpages_) {
            page->assert_empty();
            assert(page.use_count() == 1 &&
                   "release recorded commands and registry snapshots before atlas destruction");
        }
    }

    allocated_image_region async_allocate(image_load_description desc);

    allocated_image_region allocate_multi_plane(
        math::usize2 extent,
        std::span<std::pair<std::uint8_t, image_load_description>> uploads);

    gpu_atlas_target allocate_for_gpu(math::usize2 extent);

    gpu_multi_plane_target allocate_planes_for_gpu(math::usize2 extent, std::uint8_t expected_uploads = 0);

    void publish_gpu_target(const image_lease &allocation, image_load_status status = image_load_status::ready,
                            std::exception_ptr error = {});

    void publish_gpu_plane(const image_lease &allocation, image_load_status status = image_load_status::ready,
                           std::exception_ptr error = {});

    tracked_allocated_image_region async_allocate(tracked_image_load_description desc) {
        return tracked_allocated_image_region{async_allocate(image_load_description{std::move(desc.raw)})};
    }

    template <class T>
        requires(std::constructible_from<image_load_description, T> ||
                 std::same_as<std::remove_cvref_t<T>, tracked_image_load_description>)
    auto register_named_region(std::string_view name, T &&desc, bool protect = false) {
        constexpr bool tracked = std::same_as<std::remove_cvref_t<T>, tracked_image_load_description>;
        if (loader_->stop_requested())
            throw image_loader_stopped{};
        referenced_ptr<entry> slot;
        bool inserted = false;
        const auto hash = regions_.hash(name);
        regions_.with_submap_m(regions_.subidx(hash), [&](auto &map) {
            if (auto found = map.find(name, hash); found != map.end()) {
                slot = found->second;
                if (slot->completed.load(std::memory_order_acquire) && slot->value &&
                    slot->value->status() == image_load_status::failed) {
                    auto retry = make_image_object<entry>(loader_->memory());
                    found->second = retry;
                    slot = std::move(retry);
                    inserted = true;
                }
            } else {
                // Construct throwing arguments before GTL reserves an entry.
                slot = make_image_object<entry>(loader_->memory());
                map.emplace(std::pmr::string(name, loader_->memory()), slot);
                inserted = true;
            }
        });
        if (inserted) {
            try {
                if constexpr (tracked)
                    slot->value.emplace(async_allocate(image_load_description{std::move(desc.raw)}));
                else
                    slot->value.emplace(async_allocate(image_load_description{std::forward<T>(desc)}));
            } catch (...) {
                slot->error = std::current_exception();
                slot->publish();
                loader_->submissions().notify();
                regions_.erase_if(name, [&](const auto &pair) { return pair.second == slot; });
                std::rethrow_exception(slot->error);
            }
            if (protect)
                (void)slot->value->set_protected(true);
            slot->publish();
            loader_->submissions().notify();
        }
        auto result = slot->get(loader_->submissions());
        if (protect)
            (void)result.set_protected(true);
        if constexpr (tracked)
            return basic_image_register_result<true>{tracked_allocated_image_region{std::move(result)}, inserted};
        else
            return image_register_result{std::move(result), inserted};
    }

    void clear_unused(bool full = true);

    borrowed_image_region find(std::string_view name) const {
        referenced_ptr<entry> slot;
        regions_.if_contains(name, [&](const auto &pair) { slot = pair.second; });
        return slot ? borrowed_image_region{slot->get(loader_->submissions())} : borrowed_image_region{};
    }

    borrowed_image_region at(std::string_view name) const {
        auto result = find(name);
        if (!result)
            throw std::out_of_range("image region not found");
        return result;
    }

    borrowed_image_region operator[](std::string_view name) const { return at(name); }
};

export struct image_atlas_config {
    vk::context_info ctx_info{};
    std::uint32_t graphic_family_index{};
    vk::queue_submission *submission_queue{};
    image_view_registry *image_view_registry{};
    image_page_sampler_indices page_sampler_indices{};
};

/** Runtime calls may run concurrently; stop/move/destruction are exclusive.
 * wait_load() waits the captured submission prefix. All external resource
 * references must be released before destruction.
 */
struct image_atlas {
  private:
    struct state;
    std::unique_ptr<state> state_;

  public:
    image_atlas();
    explicit image_atlas(image_atlas_config config);
    ~image_atlas();

    image_atlas(const image_atlas &) = delete;
    image_atlas &operator=(const image_atlas &) = delete;
    image_atlas(image_atlas &&) noexcept;
    image_atlas &operator=(image_atlas &&other) noexcept;

    image_page &create_image_page(std::string_view name, const image_page_config &config = {});
    image_page *find_page(std::string_view name) const;
    image_page &operator[](std::string_view name) const;
    borrowed_image_region find(std::string_view name) const;
    borrowed_image_region at(std::string_view name) const;
    void request_stop() noexcept;
    void wait_load() const;
    bool is_loading() const noexcept;
    image_loader_statistics statistics() const;
    void clean_unused();
};
} // namespace mo_yanxi::graphic
