module;
#include <vulkan/vulkan.h>
#include <cassert>

module mo_yanxi.graphic.image_atlas;

namespace mo_yanxi::graphic {

std::optional<allocated_image_region> image_page::acquire(math::usize2 extent) {
    std::shared_lock lock(pages_mutex_);
    for (auto &page : subpages_)
        if (auto allocation = page->acquire(extent, config_.margin)) {
            region_type view{};
            view.index = allocation->token;
            view.preferred_sampler_index = page->preferred_sampler_index;
            view.view = page->texture.get_image_view();
            view.uv.fetch_into(std::bit_cast<math::usize2>(page->texture.get_image().get_extent2()),
                               allocation->rectangle);
            return allocated_image_region{image_lease{std::move(allocation)}, view};
        }
    return std::nullopt;
}

allocated_image_region image_page::enqueue(image_load_description desc, allocated_image_region region) {
    auto allocation = region.allocation();
    allocation->submissions = &loader_->submissions();
    if (auto *sdf = std::get_if<sdf_load>(&desc.raw))
        if (auto *glyph = std::get_if<msdf::msdf_glyph_generator_crop>(&sdf->generator)) {
            if (!glyph->meta)
                throw bad_image_asset{};
            sdf->font_meta = glyph->meta;
        }
    try {
        const auto &texture = allocation->page->texture;
        loader_->push({texture, texture.get_mip_level(), std::move(desc), region.get_region(), allocation});
    } catch (...) {
        allocation->complete(image_load_status::failed, std::current_exception());
        throw;
    }
    return region;
}

allocated_image_region image_page::async_allocate(image_load_description desc) {
    if (loader_->stop_requested())
        throw image_loader_stopped{};
    const auto extent = desc.get_extent();
    if (!extent.x || !extent.y || std::uint64_t(extent.x) + config_.margin > config_.extent.x ||
        std::uint64_t(extent.y) + config_.margin > config_.extent.y)
        throw bad_image_allocation{};
    if (auto result = acquire(extent))
        return enqueue(std::move(desc), std::move(*result));
    clear_unused(false);
    // Only cold expansion is serialized. Readers continue using existing pages.
    std::unique_lock expand_lock(expansion_mutex_, std::defer_lock);
    if (loader_->submissions().is_owner())
        loader_->submissions().poll_until([&] { return expand_lock.try_lock(); });
    else
        expand_lock.lock();
    if (loader_->stop_requested())
        throw image_loader_stopped{};
    if (auto result = acquire(extent))
        return enqueue(std::move(desc), std::move(*result));
    expand();
    auto result = acquire(extent);
    // A competing reader can fill the new page before us; retry without losing desc.
    while (!result) {
        expand();
        result = acquire(extent);
    }
    return enqueue(std::move(desc), std::move(*result));
}

gpu_atlas_target image_page::allocate_for_gpu(math::usize2 extent) {
    if (loader_->stop_requested())
        throw image_loader_stopped{};
    if (!extent.x || !extent.y || std::uint64_t(extent.x) + config_.margin > config_.extent.x ||
        std::uint64_t(extent.y) + config_.margin > config_.extent.y)
        throw bad_image_allocation{};
    auto finish_target = [&](allocated_image_region region) {
        auto allocation = region.allocation();
        allocation->submissions = &loader_->submissions();
        const auto &texture = allocation->page->texture;
        gpu_atlas_target target{
            .region = std::move(region),
            .image = static_cast<VkImage>(texture.get_image()),
            .mip_levels = texture.get_mip_level(),
            .rect = allocation->rectangle,
            .footprint = allocation->footprint,
            .padding = allocation->page->padding,
            .format = texture.get_format(),
        };
        const auto levels = std::min(target.mip_levels, vk::texture::max_storage_mip_views);
        for (std::uint32_t level = 0; level < levels; ++level)
            target.storage_mip_views[level] = texture.get_storage_mip_view(level);
        return target;
    };
    if (auto result = acquire(extent))
        return finish_target(std::move(*result));
    clear_unused(false);
    std::unique_lock expand_lock(expansion_mutex_, std::defer_lock);
    if (loader_->submissions().is_owner())
        loader_->submissions().poll_until([&] { return expand_lock.try_lock(); });
    else
        expand_lock.lock();
    if (loader_->stop_requested())
        throw image_loader_stopped{};
    if (auto result = acquire(extent))
        return finish_target(std::move(*result));
    expand();
    auto result = acquire(extent);
    while (!result) {
        expand();
        result = acquire(extent);
    }
    return finish_target(std::move(*result));
}

void image_page::publish_gpu_target(const image_lease &allocation, image_load_status status,
                                    std::exception_ptr error) {
    if (!allocation)
        return;
    if (status == image_load_status::ready && !error) {
        try {
            atlas_allocation *ptr = allocation.get();
            loader_->registry().publish_regions({&ptr, 1});
        } catch (...) {
            status = image_load_status::failed;
            error = std::current_exception();
        }
    }
    allocation->complete(status, std::move(error));
    loader_->submissions().notify();
}

image_page::image_page(async_image_loader &loader, sampler_descriptor_index sampler, image_page_config config)
    : loader_(&loader), config_(config), sampler_(sampler), subpages_(loader.memory()),
      regions_(decltype(regions_)::allocator_type{loader.memory()}), collected_(loader.memory()) {
    if (!config.extent.x || !config.extent.y || config.margin >= std::min(config.extent.x, config.extent.y))
        throw bad_image_allocation{};
    if (config.format != VK_FORMAT_UNDEFINED && config.format != VK_FORMAT_R8G8B8A8_UNORM &&
        config.format != VK_FORMAT_R8G8B8A8_SRGB)
        throw std::invalid_argument("atlas loaders require RGBA8 UNORM or SRGB pages");
    expand();
}

image_page::~image_page() {
    assert_released();
}

bool image_page::matches(const image_page_config &other) const noexcept {
    return config_.extent == other.extent && config_.margin == other.margin && config_.usage == other.usage &&
           config_.format == other.format &&
           std::ranges::equal(config_.clear_color.float32, other.clear_color.float32);
}

void image_page::expand() {
    auto page = make_image_object<sub_page>(loader_->memory(), config_.extent);
    page->texture = loader_->create_texture({config_.extent.x, config_.extent.y}, config_.clear_color,
                                            config_.format == VK_FORMAT_UNDEFINED ? VK_FORMAT_R8G8B8A8_UNORM
                                                                                  : config_.format);
    for (unsigned channel = 0; channel < 4; ++channel) {
        auto value = std::clamp(config_.clear_color.float32[channel], 0.f, 1.f);
        if (config_.format == VK_FORMAT_R8G8B8A8_SRGB && channel != 3)
            value = value <= .0031308f ? 12.92f * value : 1.055f * std::pow(value, 1.f / 2.4f) - .055f;
        page->padding[channel] = static_cast<std::byte>(static_cast<unsigned>(std::round(value * 255.f)));
    }
    page->registry = &loader_->registry();

    // Reserve before descriptor publication: insertion afterwards cannot allocate.
    std::unique_lock lock(pages_mutex_);
    subpages_.reserve(subpages_.size() + 1);
    const auto registered = page->registry->register_image_view({page->texture.get_image_view(),
                                                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                                                 sampler_, page, loader_->memory()});
    page->heap_target_index = registered.image_index;
    page->preferred_sampler_index = registered.preferred_sampler_index;
    subpages_.push_back(std::move(page));
}

void image_page::clear_unused(bool full) {
    std::unique_lock collection(collection_mutex_, std::defer_lock);
    if (full)
        collection.lock();
    else if (!collection.try_lock())
        return;
    const auto count = full ? regions_.subcnt() : 1;
    for (std::size_t i = 0; i < count; ++i) {
        regions_.with_submap_m(collection_cursor_++ % regions_.subcnt(), [&](auto &map) {
            // Allocate scratch before erasing anything; destruction and registry
            // publication happen after releasing the shard lock.
            collected_.reserve(map.size());
            for (auto it = map.begin(); it != map.end();) {
                auto &slot = it->second;
                if (slot.use_count() == 1 && slot->completed.load(std::memory_order_acquire) && slot->value &&
                    slot->value->droppable()) {
                    collected_.push_back(std::move(slot));
                    it = map.erase(it);
                } else
                    ++it;
            }
        });
        collected_.clear();
    }
}

} // namespace mo_yanxi::graphic
