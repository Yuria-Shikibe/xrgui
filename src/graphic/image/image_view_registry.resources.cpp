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
        const auto alignment = 1u << (textures[0].get_mip_level() - 1);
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
    const auto alignment = 1u << (textures[0].get_mip_level() - 1);
    assert(point->x % alignment == 0 && point->y % alignment == 0);
    const auto page_extent = std::bit_cast<math::usize2>(textures[0].get_image().get_extent2());
    allocation->footprint = footprint;
    allocation->page = this;
    allocation->rectangle = math::urect{tags::unchecked, tags::from_extent, *point, extent};
    allocation->uv_v00 = allocation->rectangle.vert_00().as<float>() / page_extent.as<float>();
    allocation->uv_v11 = allocation->rectangle.vert_11().as<float>() / page_extent.as<float>();
    allocation->plane_count = plane_count;
    allocation->physical_indices = heap_target_indices;
    allocation->physical_index = heap_target_indices[0];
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
