export module mo_yanxi.graphic.image_region.borrow;
export import mo_yanxi.referenced_ptr;
import mo_yanxi.graphic.image_view_registry;
import std;
namespace mo_yanxi::graphic {
// Base is retained as a source-compatible tag. Ownership lives in the stable
// allocation, not in a movable view or a map node. Copies have immutable metadata.
export template<class T, class Base> struct universal_borrowed_constant_image_region {
    template<class, class> friend struct universal_borrowed_constant_image_region;
    using base_type = Base;
    using region_type = T;
private:
    image_lease owner_;
    T cache_{};
public:
    universal_borrowed_constant_image_region() = default;
    universal_borrowed_constant_image_region(image_lease owner, const T& region)
        : owner_(std::move(owner)), cache_(region) {}
    universal_borrowed_constant_image_region(const T& region) : cache_(region) {}
    template<class U> requires std::constructible_from<T, U>
    universal_borrowed_constant_image_region(const universal_borrowed_constant_image_region<U, Base>& other)
        : owner_(other.owner_), cache_(static_cast<T>(other.cache_)) {}
    template<class U> requires std::constructible_from<T, U>
    universal_borrowed_constant_image_region(universal_borrowed_constant_image_region<U, Base>&& other)
        : owner_(std::move(other.owner_)), cache_(static_cast<T>(other.cache_)) {}
    const T& operator*() const noexcept { return cache_; }
    const T* operator->() const noexcept { return &cache_; }
    atlas_allocation* get() const noexcept { return owner_.get(); }
    explicit operator bool() const noexcept { return bool(owner_); }
    bool operator==(std::nullptr_t) const noexcept { return !owner_; }
    void reset() noexcept { owner_.reset(); cache_ = {}; }
    image_load_status status() const noexcept { return owner_ ? owner_->status() : image_load_status::ready; }
    void wait_ready() const { if (owner_) owner_->wait_ready(); }
};
}
