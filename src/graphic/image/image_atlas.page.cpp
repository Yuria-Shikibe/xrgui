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
            view.view = page->textures[0].get_image_view();
            view.uv.fetch_into(std::bit_cast<math::usize2>(page->textures[0].get_image().get_extent2()),
                               allocation->rectangle);
            return allocated_image_region{image_lease{std::move(allocation)}, view};
        }
    return std::nullopt;
}

allocated_image_region image_page::enqueue(image_load_description desc, allocated_image_region region) {
    auto allocation = region.allocation();
    allocation->submissions = &loader_->submissions();
    allocation->pending_uploads.store(1, std::memory_order_relaxed);
    if (auto *sdf = std::get_if<sdf_load>(&desc.raw))
        if (auto *glyph = std::get_if<msdf::msdf_glyph_generator_crop>(&sdf->generator)) {
            if (!glyph->meta)
                throw bad_image_asset{};
            sdf->font_meta = glyph->meta;
        }
    try {
        const auto &texture = allocation->page->textures[0];
        loader_->push({texture, texture.get_mip_level(), std::move(desc), region.get_region(), allocation, 0, 0});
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

allocated_image_region image_page::allocate_multi_plane(
    math::usize2 extent,
    std::span<std::pair<std::uint8_t, image_load_description>> uploads) {
    if (loader_->stop_requested())
        throw image_loader_stopped{};
    if (uploads.empty() || uploads.size() > config_.plane_count)
        throw std::invalid_argument("invalid multi-plane upload count");
    if (!extent.x || !extent.y || std::uint64_t(extent.x) + config_.margin > config_.extent.x ||
        std::uint64_t(extent.y) + config_.margin > config_.extent.y)
        throw bad_image_allocation{};

    auto obtain_region = [&]() -> allocated_image_region {
        if (auto result = acquire(extent))
            return std::move(*result);
        clear_unused(false);
        std::unique_lock expand_lock(expansion_mutex_, std::defer_lock);
        if (loader_->submissions().is_owner())
            loader_->submissions().poll_until([&] { return expand_lock.try_lock(); });
        else
            expand_lock.lock();
        if (loader_->stop_requested())
            throw image_loader_stopped{};
        if (auto result = acquire(extent))
            return std::move(*result);
        expand();
        auto result = acquire(extent);
        while (!result) {
            expand();
            result = acquire(extent);
        }
        return std::move(*result);
    };

    auto region = obtain_region();
    auto allocation = region.allocation();
    allocation->submissions = &loader_->submissions();
    allocation->pending_uploads.store(static_cast<std::uint8_t>(uploads.size()), std::memory_order_relaxed);
    std::size_t pushed = 0;
    try {
        for (auto &[plane_idx, desc] : uploads) {
            if (plane_idx >= config_.plane_count)
                throw std::out_of_range("plane index out of range");
            const auto &texture = allocation->page->textures[plane_idx];
            loader_->push({texture, texture.get_mip_level(), std::move(desc), region.get_region(), allocation, 0,
                           plane_idx});
            ++pushed;
        }
    } catch (...) {
        auto err = std::current_exception();
        for (std::size_t rem = pushed; rem < uploads.size(); ++rem) {
            image_load_status final_status{};
            std::exception_ptr final_err;
            if (allocation->settle_plane_upload(image_load_status::failed, err, final_status, final_err))
                allocation->complete(final_status, std::move(final_err));
        }
        throw;
    }
    return region;
}

gpu_multi_plane_target image_page::allocate_planes_for_gpu(math::usize2 extent, std::uint8_t expected_uploads) {
    if (loader_->stop_requested())
        throw image_loader_stopped{};
    if (!extent.x || !extent.y || std::uint64_t(extent.x) + config_.margin > config_.extent.x ||
        std::uint64_t(extent.y) + config_.margin > config_.extent.y)
        throw bad_image_allocation{};
    const auto uploads = expected_uploads ? expected_uploads : config_.plane_count;
    auto finish_target = [&](allocated_image_region region) {
        auto allocation = region.allocation();
        allocation->submissions = &loader_->submissions();
        allocation->pending_uploads.store(uploads, std::memory_order_relaxed);
        const auto *sp = allocation->page;
        gpu_multi_plane_target target{
            .region = std::move(region),
            .plane_count = sp->plane_count,
            .mip_levels = sp->textures[0].get_mip_level(),
            .rect = allocation->rectangle,
            .footprint = allocation->footprint,
        };
        const auto levels = std::min(target.mip_levels, vk::texture::max_storage_mip_views);
        for (std::uint8_t p = 0; p < sp->plane_count; ++p) {
            const auto &tex = sp->textures[p];
            auto &dst = target.planes[p];
            dst.image = static_cast<VkImage>(tex.get_image());
            dst.padding = sp->paddings[p];
            dst.format = tex.get_format();
            for (std::uint32_t level = 0; level < levels; ++level)
                dst.storage_mip_views[level] = tex.get_storage_mip_view(level);
        }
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

gpu_atlas_target image_page::allocate_for_gpu(math::usize2 extent) {
    auto multi = allocate_planes_for_gpu(extent, 1);
    return gpu_atlas_target{
        .region = std::move(multi.region),
        .image = multi.planes[0].image,
        .storage_mip_views = multi.planes[0].storage_mip_views,
        .mip_levels = multi.mip_levels,
        .rect = multi.rect,
        .footprint = multi.footprint,
        .padding = multi.planes[0].padding,
        .format = multi.planes[0].format,
    };
}

void image_page::publish_gpu_plane(const image_lease &allocation, image_load_status status,
                                   std::exception_ptr error) {
    if (!allocation)
        return;
    image_load_status final_status{};
    std::exception_ptr final_error;
    if (!allocation->settle_plane_upload(status, std::move(error), final_status, final_error))
        return;
    if (final_status == image_load_status::ready && !final_error) {
        try {
            atlas_allocation *ptr = allocation.get();
            loader_->registry().publish_regions({&ptr, 1});
        } catch (...) {
            final_status = image_load_status::failed;
            final_error = std::current_exception();
        }
    }
    allocation->complete(final_status, std::move(final_error));
    loader_->submissions().notify();
}

void image_page::publish_gpu_target(const image_lease &allocation, image_load_status status,
                                    std::exception_ptr error) {
    publish_gpu_plane(allocation, status, std::move(error));
}

image_page::image_page(async_image_loader &loader, sampler_descriptor_index sampler, image_page_config config)
    : loader_(&loader), config_(config), sampler_(sampler), subpages_(loader.memory()),
      regions_(decltype(regions_)::allocator_type{loader.memory()}), collected_(loader.memory()) {
    if (!config.extent.x || !config.extent.y || config.margin >= std::min(config.extent.x, config.extent.y))
        throw bad_image_allocation{};
    if (config_.plane_count == 0 || config_.plane_count > max_atlas_planes)
        throw std::invalid_argument("invalid atlas plane count");
    auto validate_fmt = [](VkFormat fmt) {
        if (fmt != VK_FORMAT_UNDEFINED && fmt != VK_FORMAT_R8G8B8A8_UNORM && fmt != VK_FORMAT_R8G8B8A8_SRGB)
            throw std::invalid_argument("atlas loaders require RGBA8 UNORM or SRGB pages");
    };
    if (config_.plane_count == 1) {
        validate_fmt(config_.format);
    } else {
        for (std::uint8_t p = 0; p < config_.plane_count; ++p)
            validate_fmt(config_.planes[p].format);
    }
    expand();
}

image_page::~image_page() {
    assert_released();
}

bool image_page::matches(const image_page_config &other) const noexcept {
    if (config_.extent != other.extent || config_.margin != other.margin || config_.usage != other.usage ||
        config_.plane_count != other.plane_count)
        return false;
    if (config_.plane_count == 1) {
        return config_.format == other.format &&
               std::ranges::equal(config_.clear_color.float32, other.clear_color.float32);
    }
    for (std::uint8_t p = 0; p < config_.plane_count; ++p) {
        if (config_.planes[p].format != other.planes[p].format ||
            !std::ranges::equal(config_.planes[p].clear_color.float32, other.planes[p].clear_color.float32))
            return false;
    }
    return true;
}

void image_page::expand() {
    auto page = make_image_object<sub_page>(loader_->memory(), config_.extent);
    page->plane_count = config_.plane_count;
    page->registry = &loader_->registry();

    auto init_plane = [&](std::uint8_t p, VkFormat fmt, VkClearColorValue clear) {
        const VkFormat resolved = fmt == VK_FORMAT_UNDEFINED ? VK_FORMAT_R8G8B8A8_UNORM : fmt;
        page->textures[p] = loader_->create_texture({config_.extent.x, config_.extent.y}, clear, resolved);
        for (unsigned channel = 0; channel < 4; ++channel) {
            auto value = std::clamp(clear.float32[channel], 0.f, 1.f);
            if (resolved == VK_FORMAT_R8G8B8A8_SRGB && channel != 3)
                value = value <= .0031308f ? 12.92f * value : 1.055f * std::pow(value, 1.f / 2.4f) - .055f;
            page->paddings[p][channel] = static_cast<std::byte>(static_cast<unsigned>(std::round(value * 255.f)));
        }
    };

    if (config_.plane_count == 1) {
        init_plane(0, config_.format, config_.clear_color);
    } else {
        for (std::uint8_t p = 0; p < config_.plane_count; ++p)
            init_plane(p, config_.planes[p].format, config_.planes[p].clear_color);
    }

    // Reserve before descriptor publication: insertion afterwards cannot allocate.
    std::unique_lock lock(pages_mutex_);
    subpages_.reserve(subpages_.size() + 1);
    for (std::uint8_t p = 0; p < config_.plane_count; ++p) {
        const auto registered = page->registry->register_image_view({page->textures[p].get_image_view(),
                                                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                                                     sampler_, page, loader_->memory()});
        page->heap_target_indices[p] = registered.image_index;
        if (p == 0)
            page->preferred_sampler_index = registered.preferred_sampler_index;
    }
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
