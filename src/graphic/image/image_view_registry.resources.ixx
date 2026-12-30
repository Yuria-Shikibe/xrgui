module;
#include <vulkan/vulkan.h>
#include <cassert>

export module mo_yanxi.graphic.image_view_registry:resources;

import std;
export import mo_yanxi.graphic.image_memory;
export import mo_yanxi.vk.queue_access;
import mo_yanxi.vk;
import mo_yanxi.allocator2d;
export import mo_yanxi.math.vector2;
export import mo_yanxi.math.rect_ortho;

namespace mo_yanxi::graphic {
export using image_descriptor_index = std::uint32_t;
export using sampler_descriptor_index = std::uint32_t;
export using texture_descriptor_index = std::uint32_t;

export constexpr image_descriptor_index invalid_image_descriptor_index = 0U;
export constexpr sampler_descriptor_index auto_sampler_index = ~sampler_descriptor_index{};
export constexpr std::uint32_t max_atlas_planes = 6U;
export constexpr std::uint8_t invalid_atlas_plane = 0xFFU;

export struct physical_image_handle {
    image_descriptor_index index;

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return index != invalid_image_descriptor_index;
    }

    constexpr bool operator==(const physical_image_handle &) const noexcept = default;
};

static_assert(std::is_trivial_v<physical_image_handle>);
static_assert(std::is_trivially_copyable_v<physical_image_handle>);
static_assert(sizeof(physical_image_handle) == sizeof(image_descriptor_index));

// The high bit identifies CPU-only atlas tokens. Tokens are resolved every frame,
// including instructions replayed from text caches; they never reach the shader.
export constexpr image_descriptor_index atlas_token_bit = 0x80000000U;
export enum class image_load_status : unsigned { pending, ready, failed, cancelled };
export struct image_loader_stopped : std::exception {};

export class image_view_registry;
export struct sub_page;

// One concrete allocation owns its load state and rectangle lifetime.
export struct atlas_allocation final : image_heap_object<atlas_allocation> {
    using image_heap_object::image_heap_object;
    sub_page *page{};
    math::urect rectangle{};
    math::usize2 footprint{};
    math::vec2 uv_v00{};
    math::vec2 uv_v11{};
    ~atlas_allocation();
    image_descriptor_index physical_index{};
    std::array<image_descriptor_index, max_atlas_planes> physical_indices{};
    std::array<std::uint8_t, 5> channel_to_plane{
        0U, invalid_atlas_plane, invalid_atlas_plane, invalid_atlas_plane, invalid_atlas_plane};
    image_descriptor_index token{};
    const void *atlas_owner{};
    vk::queue_dispatcher *submissions{};
    math::vec2 coverage_lo{1.f, 1.f};
    math::vec2 coverage_hi{0.f, 0.f};
    float distance_range{4.f};
    std::uint8_t plane_count{1};
    std::uint8_t populated_channels{1};
    std::uint8_t user_tag{0};
    bool has_coverage{false};
    std::atomic_bool protected_from_collection{false};
    std::atomic_uint32_t leases{0};
    std::atomic<std::uint8_t> pending_uploads{1};

  private:
    std::atomic<image_load_status> status_{image_load_status::pending};
    std::atomic<image_load_status> plane_failure_status_{image_load_status::ready};
    std::atomic_flag error_lock_{};
    std::exception_ptr error_;

  public:
    void unused() noexcept;

    [[nodiscard]] image_descriptor_index physical_for_channel(const std::uint8_t channel) const noexcept {
        if (channel >= channel_to_plane.size())
            return invalid_image_descriptor_index;
        if ((populated_channels & static_cast<std::uint8_t>(1U << channel)) == 0U)
            return invalid_image_descriptor_index;
        const auto plane = channel_to_plane[channel];
        if (plane >= plane_count)
            return invalid_image_descriptor_index;
        return physical_indices[plane];
    }

    image_load_status status() const noexcept { return status_.load(std::memory_order_acquire); }

    // Records a single plane's outcome. Returns true on the final plane completion,
    // populating out_status and out_error with the aggregate outcome.
    bool settle_plane_upload(image_load_status status, std::exception_ptr error,
                             image_load_status &out_status, std::exception_ptr &out_error) noexcept {
        if (status != image_load_status::ready || error) {
            while (error_lock_.test_and_set(std::memory_order_acquire)) {}
            if (plane_failure_status_.load(std::memory_order_relaxed) == image_load_status::ready) {
                plane_failure_status_.store(status != image_load_status::ready ? status : image_load_status::failed,
                                            std::memory_order_relaxed);
                error_ = std::move(error);
            }
            error_lock_.clear(std::memory_order_release);
        }
        const auto remaining = pending_uploads.fetch_sub(1, std::memory_order_acq_rel);
        assert(remaining > 0);
        if (remaining > 1)
            return false;
        out_status = plane_failure_status_.load(std::memory_order_acquire);
        out_error = error_;
        return true;
    }

    void complete(image_load_status status, std::exception_ptr error = {}) noexcept {
        error_ = std::move(error);
        status_.store(status, std::memory_order_release);
        status_.notify_all();
        if (submissions)
            submissions->notify();
    }
    image_load_status wait() const noexcept {
        if (status() == image_load_status::pending && submissions && submissions->is_owner())
            submissions->wait_until([&] { return status() != image_load_status::pending; });
        else
            status_.wait(image_load_status::pending, std::memory_order_acquire);
        return status();
    }
    void wait_ready() const {
        auto result = wait();
        if (error_)
            std::rethrow_exception(error_);
        if (result == image_load_status::cancelled)
            throw image_loader_stopped{};
    }
};
// Business leases are distinct from snapshot pins: snapshots must not prevent
// cache eviction, but keep physical storage alive until the last GPU frame ends.
export class image_lease {
    referenced_ptr<atlas_allocation> pointer_;
    void acquire() noexcept {
        if (pointer_)
            pointer_->leases.fetch_add(1, std::memory_order_relaxed);
    }

  public:
    image_lease() = default;
    explicit image_lease(referenced_ptr<atlas_allocation> p) noexcept : pointer_(std::move(p)) { acquire(); }
    image_lease(const image_lease &p) noexcept : pointer_(p.pointer_) { acquire(); }
    image_lease(image_lease &&p) noexcept : pointer_(std::move(p.pointer_)) {}
    ~image_lease() {
        if (pointer_ && pointer_->leases.fetch_sub(1, std::memory_order_acq_rel) == 1)
            pointer_->unused();
    }
    image_lease &operator=(image_lease p) noexcept {
        pointer_.swap(p.pointer_);
        return *this;
    }
    void reset() noexcept { *this = {}; }
    atlas_allocation *get() const noexcept { return pointer_.get(); }
    atlas_allocation *operator->() const noexcept { return get(); }
    explicit operator bool() const noexcept { return bool(pointer_); }

    // Safely promotes an existing live allocation pointer into an owning lease
    // without resurrecting a zero-count object.
    [[nodiscard]] static image_lease from_existing(atlas_allocation *ptr) noexcept {
        if (!ptr)
            return {};
        assert(ptr->leases.load(std::memory_order_relaxed) > 0 &&
               "cannot retain lease from an allocation with zero active leases");
        auto acquired = referenced_ptr<atlas_allocation>::try_acquire(ptr);
        if (!acquired)
            return {};
        return image_lease{std::move(acquired)};
    }
};
export class image_completion_token {
    image_lease state_;

  public:
    explicit image_completion_token(image_lease state) noexcept
        : state_(std::move(state)) {}
    bool ready() const noexcept { return status() == image_load_status::ready; }
    image_load_status status() const noexcept {
        return state_ ? state_->status() : image_load_status::cancelled;
    }
    image_load_status wait() const noexcept { return state_ ? state_->wait() : image_load_status::cancelled; }
};

export struct sub_page final : image_heap_object<sub_page> {
  private:
    std::mutex mutex_;
    allocator2d<image_allocator<std::byte>> allocator_;

  public:
    std::array<vk::texture, max_atlas_planes> textures{};
    std::array<std::array<std::byte, 4>, max_atlas_planes> paddings{};
    std::array<image_descriptor_index, max_atlas_planes> heap_target_indices{};
    std::uint8_t plane_count{1};
    sampler_descriptor_index preferred_sampler_index{auto_sampler_index};
    image_view_registry *registry{};

    [[nodiscard]] vk::texture &primary_texture() noexcept { return textures[0]; }
    [[nodiscard]] const vk::texture &primary_texture() const noexcept { return textures[0]; }
    [[nodiscard]] const std::array<std::byte, 4> &primary_padding() const noexcept { return paddings[0]; }
    [[nodiscard]] image_descriptor_index primary_heap_index() const noexcept { return heap_target_indices[0]; }

    sub_page(std::pmr::memory_resource *memory, math::usize2 extent)
        : image_heap_object(memory), allocator_(image_allocator<std::byte>{memory}, extent) {}

    void assert_empty() const noexcept {
        assert(allocator_.remain_area() == std::uint64_t(allocator_.extent().x) * allocator_.extent().y &&
               "atlas regions/frames must be released before destruction");
    }

    ~sub_page() {
        assert_empty();
    }

    void deallocate(math::usize2 point) noexcept {
        std::lock_guard lock(mutex_);
        allocator_.deallocate(point);
    }

    referenced_ptr<atlas_allocation> acquire(math::usize2 extent, std::uint32_t margin);
};

} // namespace mo_yanxi::graphic
