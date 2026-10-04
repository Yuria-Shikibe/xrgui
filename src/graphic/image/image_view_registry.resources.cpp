module;
#include <cassert>

module mo_yanxi.graphic.image_view_registry;
import std;

namespace mo_yanxi::graphic {
referenced_ptr<atlas_allocation> sub_page::acquire(math::usize2 extent, std::uint32_t margin) {
    std::optional<math::usize2> point;
    math::usize2 footprint;
    {
        std::lock_guard lock(mutex_);
        const auto alignment = 1u << (texture.get_mip_level() - 1);
        const auto page_extent = allocator_.extent();
        footprint =
            math::usize2{static_cast<unsigned>(std::min<std::uint64_t>(
                             (std::uint64_t(extent.x) + margin + alignment - 1) / alignment * alignment,
                             page_extent.x)),
                         static_cast<unsigned>(std::min<std::uint64_t>(
                             (std::uint64_t(extent.y) + margin + alignment - 1) / alignment * alignment,
                             page_extent.y))};
        point = allocator_.allocate(footprint);
    }
    if (!point)
        return {};
    referenced_ptr<atlas_allocation> allocation;
    try {
        allocation = make_image_object<atlas_allocation>(memory);
    } catch (...) {
        deallocate(*point);
        throw;
    }
    // Non-aligned footprints can only span a complete page axis, so
    // every origin remains aligned even for e.g. a 1920 x 1080 page.
    const auto alignment = 1u << (texture.get_mip_level() - 1);
    assert(point->x % alignment == 0 && point->y % alignment == 0);
    allocation->footprint = footprint;
    allocation->page = this;
    allocation->rectangle = math::urect{tags::unchecked, tags::from_extent, *point, extent};
    allocation->physical_index = heap_target_index;
    allocation->atlas_owner = memory;
    registry->register_region(*allocation);
    return allocation;
}

void atlas_allocation::unused() noexcept {
    if (token)
        page->registry->unregister_region(token);
}

atlas_allocation::~atlas_allocation() {
    if (page)
        page->deallocate(rectangle.src);
}

} // namespace mo_yanxi::graphic
