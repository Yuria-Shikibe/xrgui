module;
#include <vulkan/vulkan.h>
#include <cassert>

export module mo_yanxi.graphic.image_atlas.util;

import std;
export import mo_yanxi.graphic.image_region;
export import mo_yanxi.graphic.image_region.borrow;
export import mo_yanxi.graphic.image_memory;
import mo_yanxi.vk;
import mo_yanxi.vk.util;

namespace mo_yanxi::graphic {
export struct bad_image_allocation : std::exception {};

export struct bad_image_asset : std::exception {};

using region_type = combined_image_region<size_awared_uv<uniformed_rect_uv>>;
export struct borrowed_image_region;
export struct cached_image_region;

export struct allocated_image_region : region_type {
  private:
    image_lease allocation_;

  public:
    allocated_image_region() = default;

    allocated_image_region(image_lease allocation, const region_type &view)
        : region_type(view), allocation_(std::move(allocation)) {}

    const image_lease &allocation() const noexcept { return allocation_; }
    math::urect get_region() const noexcept { return allocation_ ? allocation_->rectangle : math::urect{}; }
    sub_page *get_page() const noexcept;

    image_load_status status() const noexcept {
        return allocation_ ? allocation_->status() : image_load_status::cancelled;
    }

    bool set_protected(bool value) const noexcept {
        return allocation_ &&
               allocation_->protected_from_collection.exchange(value, std::memory_order_relaxed) != value;
    }

    bool droppable() const noexcept {
        return allocation_ && !allocation_->protected_from_collection.load(std::memory_order_relaxed) &&
               allocation_->leases.load(std::memory_order_acquire) == 1;
    }

    // Mutates this handle's view only, never the shared allocation.
    allocated_image_region &rotate(int times = 1) noexcept {
        uv.rotate(times);
        return *this;
    }

    template <class T>
        requires std::convertible_to<region_type, T>
    operator universal_borrowed_constant_image_region<T, referenced_object_atomic_lazy>() const noexcept {
        return {allocation_, static_cast<T>(static_cast<const region_type &>(*this))};
    }

    template <class T>
        requires std::convertible_to<region_type, T>
    std::optional<universal_borrowed_constant_image_region<T, referenced_object_atomic_lazy>>
    make_universal_borrow() const noexcept {
        if (!allocation_)
            return std::nullopt;
        return universal_borrowed_constant_image_region<T, referenced_object_atomic_lazy>{
            allocation_, static_cast<T>(static_cast<const region_type &>(*this))};
    }

    std::optional<borrowed_image_region> make_borrow() const noexcept;
    std::optional<cached_image_region> make_cached_borrow() const noexcept;
};

export struct tracked_allocated_image_region : allocated_image_region {
    tracked_allocated_image_region() = default;

    explicit tracked_allocated_image_region(allocated_image_region value)
        : allocated_image_region(std::move(value)) {}

    image_completion_token completion_token() const noexcept { return image_completion_token{allocation()}; }
};

export struct borrowed_image_region {
  protected:
    allocated_image_region region_;

  public:
    borrowed_image_region() = default;

    explicit borrowed_image_region(const allocated_image_region &region) : region_(region) {}

    explicit operator bool() const noexcept { return bool(region_.allocation()); }
    const allocated_image_region *get() const noexcept { return *this ? &region_ : nullptr; }
    const allocated_image_region *operator->() const noexcept { return get(); }
    const allocated_image_region &operator*() const noexcept { return region_; }
    void reset() noexcept { region_ = {}; }
    operator combined_image_region<uniformed_rect_uv>() const { return region_; }

    template <class T>
        requires std::convertible_to<region_type, T>
    operator universal_borrowed_constant_image_region<T, referenced_object_atomic_lazy>() const noexcept {
        return region_;
    }
};

export struct cached_image_region : borrowed_image_region {
    cached_image_region() = default;

    cached_image_region(const borrowed_image_region &region) : borrowed_image_region(region) {}

    cached_image_region(borrowed_image_region &&region) : borrowed_image_region(std::move(region)) {}

    combined_image_region<uniformed_rect_uv> get_cache() const noexcept { return region_; }
};

sub_page *allocated_image_region::get_page() const noexcept {
    return allocation_ ? allocation_->page : nullptr;
}

std::optional<borrowed_image_region> allocated_image_region::make_borrow() const noexcept {
    if (!allocation_)
        return std::nullopt;
    return borrowed_image_region{*this};
}

std::optional<cached_image_region> allocated_image_region::make_cached_borrow() const noexcept {
    if (!allocation_)
        return std::nullopt;
    return cached_image_region{borrowed_image_region{*this}};
}
} // namespace mo_yanxi::graphic
