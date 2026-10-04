module;

#include <vulkan/vulkan.h>
#ifndef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
#include <xenium/reclamation/hazard_pointer.hpp>
#endif

export module mo_yanxi.graphic.image_view_registry;

import std;
export import :resources;
#ifdef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
import <xenium/reclamation/hazard_pointer.hpp>;
#endif

namespace mo_yanxi::graphic {

export struct texture_binding {
    image_descriptor_index image_index;
    sampler_descriptor_index sampler_index;

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return image_index != invalid_image_descriptor_index;
    }
};

static_assert(std::is_trivial_v<texture_binding>);
static_assert(std::is_trivially_copyable_v<texture_binding>);
static_assert(std::is_standard_layout_v<texture_binding>);
static_assert(sizeof(texture_binding) == sizeof(image_descriptor_index) + sizeof(sampler_descriptor_index));

export struct image_view_registration {
    VkImageView view{};
    VkImageLayout layout{};
    sampler_descriptor_index default_sampler_index{auto_sampler_index};
    referenced_ptr<const sub_page> lifetime;
    const void *owner{};
};

export struct registered_image_view {
    image_descriptor_index image_index{invalid_image_descriptor_index};
    sampler_descriptor_index preferred_sampler_index{auto_sampler_index};
    VkImageView view{};
};

export struct image_view_sampler_record {
    VkSampler sampler{};
};

export struct image_view_record {
    VkImageView view{};
    VkImageLayout layout{};
    sampler_descriptor_index default_sampler_index{auto_sampler_index};
    referenced_ptr<const sub_page> lifetime;
    const void *owner{};
};

export struct image_view_texture_record {
    VkImageView view{};
    VkImageLayout layout{};
};

export struct image_view_texture_dirty_slot {
    std::uint64_t generation{};
    texture_descriptor_index slot{};
};

export struct image_view_sampler_dirty_slot {
    std::uint64_t generation{};
    sampler_descriptor_index slot{};
};

struct image_view_key {
    VkImageView view{};
    VkImageLayout layout{};

    [[nodiscard]] constexpr bool operator==(const image_view_key &other) const noexcept {
        return view == other.view && layout == other.layout;
    }
};

template <typename Handle> struct vulkan_handle_less {
    [[nodiscard]] constexpr bool operator()(Handle lhs, Handle rhs) const noexcept {
        return std::less<Handle>{}(lhs, rhs);
    }
};

struct image_view_key_less {
    [[nodiscard]] constexpr bool operator()(const image_view_key &lhs,
                                            const image_view_key &rhs) const noexcept {
        const vulkan_handle_less<VkImageView> less{};
        if (less(lhs.view, rhs.view)) {
            return true;
        }
        if (less(rhs.view, lhs.view)) {
            return false;
        }
        return static_cast<std::uint32_t>(lhs.layout) < static_cast<std::uint32_t>(rhs.layout);
    }
};

export template <class T> class image_record_blocks {
    static constexpr std::size_t block_size = 128;
    struct block : image_heap_object<block> {
        std::array<T, block_size> records{};
        std::uint64_t generation{};
        explicit block(std::pmr::memory_resource *memory) : image_heap_object<block>(memory) {}
        block(std::pmr::memory_resource *memory, const block &source)
            : image_heap_object<block>(memory), records(source.records), generation(source.generation) {}
    };
    std::pmr::vector<referenced_ptr<block>> blocks_;
    std::size_t size_{};
    block &writable(std::size_t i) {
        auto &b = blocks_[i];
        if (b.use_count() != 1)
            b = make_image_object<block>(blocks_.get_allocator().resource(), *b);
        return *b;
    }

  public:
    explicit image_record_blocks(std::pmr::memory_resource *memory = std::pmr::get_default_resource())
        : blocks_(memory) {}
    image_record_blocks(const image_record_blocks &source)
        : blocks_(source.blocks_, source.blocks_.get_allocator()), size_(source.size_) {}
    image_record_blocks &operator=(const image_record_blocks &) = default;
    image_record_blocks(image_record_blocks &&) noexcept = default;
    image_record_blocks &operator=(image_record_blocks &&) = default;
    void release() noexcept {
        // Retired snapshot headers may outlive the registry's memory domain.
        // Even an empty MSVC Debug vector owns an allocator-backed iterator
        // proxy, so swapping away its buffer does not detach it from the domain.
        std::destroy_at(&blocks_);
        std::construct_at(&blocks_, std::pmr::get_default_resource());
        size_ = 0;
    }
    std::size_t size() const noexcept { return size_; }
    const T &at(std::size_t i) const {
        if (i >= size_)
            throw std::out_of_range("image registry index");
        return blocks_[i / block_size]->records[i % block_size];
    }
    void append(const T &record, std::uint64_t generation) {
        if (size_ % block_size == 0)
            blocks_.push_back(make_image_object<block>(blocks_.get_allocator().resource()));
        auto &b = writable(size_ / block_size);
        b.records[size_ % block_size] = record;
        b.generation = generation;
        ++size_;
    }
    void set(std::size_t index, const T &record, std::uint64_t generation) {
        (void)at(index);
        auto &b = writable(index / block_size);
        b.records[index % block_size] = record;
        b.generation = generation;
    }
    template <class F> void changed_since(std::uint64_t generation, F &&f) const {
        for (std::size_t i = 0; i < blocks_.size(); ++i) {
            const auto &b = *blocks_[i];
            if (b.generation <= generation)
                continue;
            for (std::size_t j = 0, count = std::min(block_size, size_ - i * block_size); j < count; ++j)
                f(static_cast<std::uint32_t>(i * block_size + j), b.records[j]);
        }
    }
};

// Sparse persistent radix tree: 7 + 8 + 8 + 8 token bits. Publication
// copies only modified paths; traversal does not touch reference counts.
template <class T> struct region_node : image_heap_object<region_node<T>> {
    std::array<referenced_ptr<T>, 256> entries{};
    explicit region_node(std::pmr::memory_resource *memory) : image_heap_object<region_node<T>>(memory) {}
    region_node(std::pmr::memory_resource *memory, const region_node &source)
        : image_heap_object<region_node<T>>(memory), entries(source.entries) {}
};
using region_leaf = region_node<atlas_allocation>;
using region_branch = region_node<region_leaf>;
using region_directory = region_node<region_branch>;
struct region_index {
    std::pmr::memory_resource *memory{std::pmr::get_default_resource()};
    std::array<referenced_ptr<region_directory>, 128> roots{};
    template <class T> T &writable(referenced_ptr<T> &p) {
        if (!p)
            p = make_image_object<T>(memory);
        else if (p.use_count() != 1)
            p = make_image_object<T>(memory, *p);
        return *p;
    }
    void set(image_descriptor_index token, referenced_ptr<atlas_allocation> value) {
        const auto i = token & ~atlas_token_bit;
        auto &d = writable(roots[i >> 24]);
        auto &b = writable(d.entries[(i >> 16) & 255]);
        auto &l = writable(b.entries[(i >> 8) & 255]);
        l.entries[i & 255] = std::move(value);
        if (!l.entries[i & 255]) {
            const auto empty = [](const auto &entries) {
                return std::ranges::none_of(entries, [](const auto &p) { return bool(p); });
            };
            if (empty(l.entries)) {
                b.entries[(i >> 8) & 255].reset();
                if (empty(b.entries)) {
                    d.entries[(i >> 16) & 255].reset();
                    if (empty(d.entries))
                        roots[i >> 24].reset();
                }
            }
        }
    }
    atlas_allocation *find(image_descriptor_index token) const noexcept {
        const auto i = token & ~atlas_token_bit;
        const auto &d = roots[i >> 24];
        if (!d)
            return nullptr;
        const auto &b = d->entries[(i >> 16) & 255];
        if (!b)
            return nullptr;
        const auto &l = b->entries[(i >> 8) & 255];
        return l ? l->entries[i & 255].get() : nullptr;
    }
};
using snapshot_reclaimer = xenium::reclamation::hazard_pointer<>;
export struct image_registry_snapshot final : referenced_value_atomic,
                                        snapshot_reclaimer::enable_concurrent_ptr<image_registry_snapshot> {
    image_record_blocks<image_view_sampler_record> samplers;
    image_record_blocks<image_view_record> images;
    region_index regions;
    std::uint64_t generation{};
    explicit image_registry_snapshot(std::pmr::memory_resource *memory = std::pmr::get_default_resource())
        : samplers(memory), images(memory), regions{memory} {}
    image_registry_snapshot(const image_registry_snapshot &other)
        : samplers(other.samplers), images(other.images), regions(other.regions),
          generation(other.generation) {}
    texture_binding resolve_binding(texture_binding binding) const {
        if (!binding)
            return binding;
        const auto &record = images.at(binding.image_index - 1U);
        if (binding.sampler_index == auto_sampler_index)
            binding.sampler_index = record.default_sampler_index;
        if (binding.sampler_index != auto_sampler_index)
            (void)samplers.at(binding.sampler_index);
        return binding;
    }

  public:
    void ref_retire() const noexcept {
        // A protected reader can only try_acquire() at this point; zero cannot be
        // resurrected. Free device-owning contents now, defer only this header.
        auto *self = const_cast<image_registry_snapshot *>(this);
        self->regions.roots = {};
        self->images.release();
        self->samplers.release();
        self->regions.memory = std::pmr::get_default_resource();
        try {
            snapshot_reclaimer::concurrent_ptr<image_registry_snapshot>::guard_ptr guard{self};
            guard.reclaim();
        } catch (...) { /* allocation failure may leak an empty header, never GPU resources */
        }
    }
};

/** Thread-safe registration. Readers own snapshots; no borrowed container spans.
 * Registry outlives atlas writers; device and samplers outlive all handles/frames.
 * A registry itself must not be destroyed concurrently with its member calls.
 */
export class image_view_registry {
    image_memory memory_;
    mutable std::mutex mutex_;
    image_registry_snapshot records_{&memory_};
    std::flat_map<VkSampler, sampler_descriptor_index, vulkan_handle_less<VkSampler>,
                  std::pmr::vector<VkSampler>, std::pmr::vector<sampler_descriptor_index>>
        sampler_indices_{std::pmr::polymorphic_allocator<std::byte>{&memory_}};
    std::flat_map<image_view_key, image_descriptor_index, image_view_key_less,
                  std::pmr::vector<image_view_key>, std::pmr::vector<image_descriptor_index>>
        image_indices_{std::pmr::polymorphic_allocator<std::byte>{&memory_}};
    snapshot_reclaimer::concurrent_ptr<image_registry_snapshot> published_;
    referenced_ptr<image_registry_snapshot> published_owner_; // writer mutex only
    std::atomic_uint64_t next_token_{atlas_token_bit};
    void publish_locked() {
        auto next = make_referenced<image_registry_snapshot>(records_);
        published_.store(next.get(), std::memory_order_release);
        published_owner_ = std::move(next);
    }

  public:
    image_view_registry() { publish_locked(); }
    ~image_view_registry() {
        published_.store(nullptr, std::memory_order_release);
        published_owner_.reset();
    }
    referenced_ptr<const image_registry_snapshot> snapshot() const {
        snapshot_reclaimer::concurrent_ptr<image_registry_snapshot>::guard_ptr guard;
        for (;;) {
            guard.acquire(published_);
            if (auto root = referenced_ptr<const image_registry_snapshot>::try_acquire(guard.get()))
                return root;
        }
    }
    sampler_descriptor_index register_sampler(VkSampler sampler) {
        if (!sampler)
            throw std::invalid_argument("null sampler");
        std::lock_guard lock(mutex_);
        if (auto it = sampler_indices_.find(sampler); it != sampler_indices_.end())
            return it->second;
        if (records_.samplers.size() >= auto_sampler_index)
            throw std::length_error("sampler registry exhausted");
        const auto index = static_cast<sampler_descriptor_index>(records_.samplers.size());
        auto previous = records_.samplers;
        const auto generation = records_.generation;
        sampler_indices_.emplace(sampler, index);
        try {
            records_.samplers.append({sampler}, ++records_.generation);
            publish_locked();
        } catch (...) {
            records_.samplers = std::move(previous);
            records_.generation = generation;
            sampler_indices_.erase(sampler);
            throw;
        }
        return index;
    }
    registered_image_view register_image_view(image_view_registration registration) {
        if (!registration.view || registration.layout == VK_IMAGE_LAYOUT_UNDEFINED)
            throw std::invalid_argument("invalid image view registration");
        std::lock_guard lock(mutex_);
        if (registration.default_sampler_index != auto_sampler_index)
            (void)records_.samplers.at(registration.default_sampler_index);
        const image_view_key key{registration.view, registration.layout};
        if (auto it = image_indices_.find(key); it != image_indices_.end()) {
            auto record = records_.images.at(it->second - 1);
            if (record.default_sampler_index != registration.default_sampler_index) {
                record.default_sampler_index = registration.default_sampler_index;
                auto previous = records_.images;
                const auto generation = records_.generation;
                try {
                    records_.images.set(it->second - 1, record, ++records_.generation);
                    publish_locked();
                } catch (...) {
                    records_.images = std::move(previous);
                    records_.generation = generation;
                    throw;
                }
            }
            return {it->second, registration.default_sampler_index, registration.view};
        }
        if (records_.images.size() >= atlas_token_bit - 1)
            throw std::length_error("image registry exhausted");
        auto index = static_cast<image_descriptor_index>(records_.images.size() + 1);
        auto previous = records_.images;
        const auto generation = records_.generation;
        image_indices_.emplace(key, index);
        try {
            records_.images.append({registration.view, registration.layout,
                                    registration.default_sampler_index, std::move(registration.lifetime),
                                    registration.owner},
                                   ++records_.generation);
            publish_locked();
        } catch (...) {
            records_.images = std::move(previous);
            records_.generation = generation;
            image_indices_.erase(key);
            throw;
        }
        return {index, registration.default_sampler_index, registration.view};
    }
    void set_default_sampler(image_descriptor_index image, sampler_descriptor_index sampler) {
        std::lock_guard lock(mutex_);
        if (sampler != auto_sampler_index)
            (void)records_.samplers.at(sampler);
        auto record = records_.images.at(image - 1);
        record.default_sampler_index = sampler;
        auto previous = records_.images;
        const auto generation = records_.generation;
        try {
            records_.images.set(image - 1, record, ++records_.generation);
            publish_locked();
        } catch (...) {
            records_.images = std::move(previous);
            records_.generation = generation;
            throw;
        }
    }
    // Existing snapshots retain the actual texture while encoding descriptors.
    // Destruction cannot leave descriptors pointing into a destroyed atlas.
    void retire_image(image_descriptor_index image) noexcept {
        try {
            std::lock_guard lock(mutex_);
            const auto record = records_.images.at(image - 1);
            records_.images.set(image - 1, {}, records_.generation + 1);
            image_indices_.erase(image_view_key{record.view, record.layout});
            ++records_.generation;
            publish_locked();
        } catch (...) {
            std::terminate();
        }
    }
    // Called only after this atlas's producers, handles and frame readers stop.
    void retire_atlas(const void *owner) noexcept {
        try {
            std::lock_guard lock(mutex_);
            auto regions = records_.regions;
            for (const auto &directory : records_.regions.roots) {
                if (!directory)
                    continue;
                for (const auto &branch : directory->entries) {
                    if (!branch)
                        continue;
                    for (const auto &leaf : branch->entries) {
                        if (!leaf)
                            continue;
                        for (const auto &state : leaf->entries)
                            if (state && state->atlas_owner == owner)
                                regions.set(state->token, {});
                    }
                }
            }
            records_.regions = std::move(regions);
            for (std::size_t i = 0; i < records_.images.size(); ++i) {
                const auto record = records_.images.at(i);
                if (record.owner != owner)
                    continue;
                records_.images.set(i, {}, ++records_.generation);
                image_indices_.erase(image_view_key{record.view, record.layout});
            }
            publish_locked();
        } catch (...) {
            std::terminate();
        }
    }
    bool contains_sampler(sampler_descriptor_index index) const {
        std::lock_guard lock(mutex_);
        return index < records_.samplers.size();
    }
    bool contains_image(image_descriptor_index index) const {
        std::lock_guard lock(mutex_);
        return index != 0 && index <= records_.images.size() &&
               records_.images.at(index - 1).view != VK_NULL_HANDLE;
    }
    image_descriptor_index register_region(atlas_allocation &state) {
        auto token = next_token_.fetch_add(1, std::memory_order_relaxed);
        if (token > std::numeric_limits<image_descriptor_index>::max())
            throw std::length_error("atlas token space exhausted");
        state.token = static_cast<image_descriptor_index>(token);
        return state.token;
    }
    void publish_regions(std::span<atlas_allocation *const> states) {
        std::lock_guard lock(mutex_);
        // Transactional: failure leaves the old published tree unchanged.
        auto regions = records_.regions;
        for (auto *state : states)
            regions.set(state->token, referenced_ptr<atlas_allocation>{state});
        auto previous = std::move(records_.regions);
        records_.regions = std::move(regions);
        try {
            publish_locked();
        } catch (...) {
            records_.regions = std::move(previous);
            throw;
        }
    }
    void unregister_region(image_descriptor_index token) noexcept {
        try {
            std::lock_guard lock(mutex_);
            if (!records_.regions.find(token))
                return;
            records_.regions.set(token, {});
            publish_locked();
        } catch (...) {
            std::terminate();
        }
    }
};
} // namespace mo_yanxi::graphic
