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
    ~atlas_allocation();
    image_descriptor_index physical_index{};
    image_descriptor_index token{};
    const void *atlas_owner{};
    vk::queue_dispatcher *submissions{};
    std::atomic_bool protected_from_collection{false};
    std::atomic_uint32_t leases{0};

  private:
    std::atomic<image_load_status> status_{image_load_status::pending};
    std::exception_ptr error_;

  public:
    void unused() noexcept;
    image_load_status status() const noexcept { return status_.load(std::memory_order_acquire); }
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
    vk::texture texture;

    std::array<std::byte, 4> padding{};
    image_descriptor_index heap_target_index{};
    sampler_descriptor_index preferred_sampler_index{auto_sampler_index};
    image_view_registry *registry{};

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
