module;
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <cassert>
#include <cstring>

module mo_yanxi.graphic.image_atlas;
import mo_yanxi.vk.diagnostics;

namespace mo_yanxi::graphic {
void async_image_loader::allocate(texture_allocation_request &request) {
    try {
        if (stop_requested())
            throw image_loader_stopped{};
        vk::texture texture{allocator_, request.extent, request.format};
        vk::command_buffer command{pool_.obtain()};
        vk::fence fence{submission_.device, false};
        {
            vk::scoped_recorder recorder{command};
            vk::diagnostics::recording_scope gpu_recording{[&] { return submission_.device; }, command, [] { return "Clear new atlas page"; }};
            vk::cmd::clear_color(command, texture.get_image(), request.clear,
                                 {VK_IMAGE_ASPECT_COLOR_BIT, 0, texture.get_mip_level(), 0, 1},
                                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 VK_ACCESS_NONE, VK_ACCESS_SHADER_READ_BIT,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        const VkCommandBufferSubmitInfo buffer{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, command,
                                               0};
        const VkSubmitInfo2 info{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                                 .commandBufferInfoCount = 1,
                                 .pCommandBufferInfos = &buffer};
        if (auto result = submission_.submit(info, fence); result != VK_SUCCESS)
            throw vk::vk_error{result, "initialize atlas page"};
        try {
            fence.wait();
        } catch (...) {
            if (auto result = submission_.owner->wait_idle();
                result != VK_SUCCESS && result != VK_ERROR_DEVICE_LOST)
                std::terminate();
            throw;
        }
        request.result = std::move(texture);
    } catch (...) {
        request.error = std::current_exception();
    }
    finish(request.ticket, request.error);
    // No access to the stack request after this store.
    request.completed.store(true, std::memory_order_release);
    completion_event_.notify();
    submission_.owner->notify();
}
void async_image_loader::upload(std::span<prepared_image_upload *> items) {
    std::size_t bytes{};
    bool has_gpu_msdf = false;
    unsigned max_msdf_mips = 0;
    for (auto *item : items) {
        bytes += item->bytes;
        if (item->is_gpu_msdf) {
            has_gpu_msdf = true;
            max_msdf_mips = std::max(max_msdf_mips, item->provided_mips);
        }
    }
    try {
        while (submitted_batches_ - collected_batches_ >= max_inflight_)
            collect(true);
        auto &batch = batches_[submitted_batches_ % max_inflight_];
        if (bytes > 0 && (!batch.staging || batch.staging->get_size() < bytes)) {
            const auto capacity = (bytes + 255) & ~std::size_t{255};
            while (staging_bytes_ + capacity > staging_budget_ && submitted_batches_ != collected_batches_)
                collect(true);
            for (auto &other : batches_)
                if (!other.count && other.staging &&
                    (&other == &batch || staging_bytes_ + capacity > staging_budget_)) {
                    staging_bytes_ -= other.staging->get_size();
                    other.staging.reset();
                }
            batch.staging.emplace(allocator_, capacity, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            staging_bytes_ += batch.staging->get_size();
            peak(staging_peak_, staging_bytes_);
        }
        if (has_gpu_msdf && !msdf_pipeline_) {
            msdf_pipeline_.emplace(submission_.device, allocator_, mo_yanxi::msdf::load_msdf_spirv_set());
        }
        batch.command.reset();
        batch.fence.reset();
        const auto &first = items.front()->source;
        const auto image = first.texture.image;
        const auto levels = first.mip_level;
        std::array<VkBufferImageCopy, batch_count_ * max_mip_levels_ * 2> copies{};
        std::size_t copy_count{};
        VkDeviceSize offset{};
        for (auto *item : items) {
            if (item->bytes > 0) {
                std::memcpy(batch.staging->get_mapped_ptr() + offset, item->pixels.data(), item->bytes);
            }
            for (unsigned level = 0; level < item->source.mip_level; ++level) {
                if (item->is_gpu_msdf && level < item->provided_mips)
                    continue;
                const auto slice = item->mip(level);
                const auto x = static_cast<int>(item->source.region.src.x >> level),
                           y = static_cast<int>(item->source.region.src.y >> level);
                const auto width = std::max(1u, item->source.region.width() >> level),
                           height = std::max(1u, item->source.region.height() >> level);
                if (level < item->provided_mips) {
                    copies[copy_count++] = {offset + slice.offset,
                                            0,
                                            0,
                                            {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
                                            {x, y, 0},
                                            {slice.extent.x, slice.extent.y, 1}};
                } else {
                    if (slice.extent.x > width)
                        copies[copy_count++] = {offset + slice.offset,
                                                0,
                                                0,
                                                {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
                                                {x + static_cast<int>(width), y, 0},
                                                {slice.extent.x - width, height, 1}};
                    if (slice.extent.y > height)
                        copies[copy_count++] = {offset + slice.offset +
                                                    std::size_t(slice.extent.x - width) * height * 4,
                                                0,
                                                0,
                                                {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
                                                {x, y + static_cast<int>(height), 0},
                                                {slice.extent.x, slice.extent.y - height, 1}};
                }
            }
            offset += item->bytes;
        }
        if (bytes > 0) {
            batch.staging->flush();
        }
        {
            vk::scoped_recorder recorder{batch.command};
            vk::diagnostics::recording_scope gpu_recording{[&] { return submission_.device; }, batch.command, [] { return "Image atlas upload"; }};

            if (has_gpu_msdf) {
                vk::cmd::memory_barrier(
                    batch.command, image,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                    {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1});

                vk::diagnostics::label_scope msdf_label{batch.command, [] { return "GPU MSDF compute batch"; }};
                mo_yanxi::msdf::gpu_batch_builder merged;
                for (unsigned level = 0; level < max_msdf_mips; ++level) {
                    merged.clear();
                    for (auto *item : items) {
                        if (item->is_gpu_msdf && level < item->msdf_mips.size()) {
                            merged.append_batch(item->msdf_mips[level]);
                        }
                    }
                    if (!merged.empty()) {
                        const VkImageView view = first.allocation->page->textures[first.plane_index].get_storage_mip_view(level);
                        msdf_pipeline_->record_to_storage_image(batch.command, view, merged);
                    }
                }

                vk::cmd::memory_barrier(
                    batch.command, image,
                    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_TRANSFER_READ_BIT,
                    VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1});
            } else {
                vk::cmd::memory_barrier(
                    batch.command, image,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1});
            }

            if (copy_count > 0) {
                vk::diagnostics::label_scope upload_label{batch.command, [] { return "Upload atlas pixels"; }};
                vkCmdCopyBufferToImage(batch.command, *batch.staging, image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   static_cast<std::uint32_t>(copy_count), copies.data());
            }
            for (unsigned level = 0; level + 1 < levels; ++level) {
                vk::cmd::memory_barrier(batch.command, image, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                        VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                        VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                        {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1});
                for (auto *item : items) {
                    if (level + 1 < item->provided_mips)
                        continue;
                    const auto rect = item->source.region;
                    VkImageBlit blit{};
                    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
                    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level + 1, 0, 1};
                    const auto sx = static_cast<int>(rect.src.x >> level),
                               sy = static_cast<int>(rect.src.y >> level);
                    const auto dx = static_cast<int>(rect.src.x >> (level + 1)),
                               dy = static_cast<int>(rect.src.y >> (level + 1));
                    blit.srcOffsets[0] = {sx, sy, 0};
                    blit.srcOffsets[1] = {sx + static_cast<int>(std::max(1u, rect.width() >> level)),
                                          sy + static_cast<int>(std::max(1u, rect.height() >> level)), 1};
                    blit.dstOffsets[0] = {dx, dy, 0};
                    blit.dstOffsets[1] = {dx + static_cast<int>(std::max(1u, rect.width() >> (level + 1))),
                                          dy + static_cast<int>(std::max(1u, rect.height() >> (level + 1))),
                                          1};
                    vk::diagnostics::label_scope mip_label{batch.command, [&] { return std::format("Generate atlas mip {} -> {} / region ({}, {})", level, level + 1, sx, sy); }};
                    vkCmdBlitImage(batch.command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
                }
                vk::cmd::memory_barrier(
                    batch.command, image, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1});
            }
            vk::cmd::memory_barrier(batch.command, image, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                    {VK_IMAGE_ASPECT_COLOR_BIT, levels - 1, 1, 0, 1});
        }

        batch.command_info = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, batch.command, 0};
        const VkSubmitInfo2 info{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                                 .commandBufferInfoCount = 1,
                                 .pCommandBufferInfos = &batch.command_info};
        submission_.enqueue(batch.request, info, batch.fence);
        batch.count = items.size();
        std::copy(items.begin(), items.end(), batch.items.begin());
        ++submitted_batches_;
        upload_batches_.fetch_add(1, std::memory_order_relaxed);
        uploaded_bytes_.fetch_add(bytes, std::memory_order_relaxed);
        peak(largest_batch_, items.size());
    } catch (...) {
        const auto error = std::current_exception();
        for (auto *item : items) {
            settle(*item, image_load_status::failed, error);
        }
        throw;
    }
}
void async_image_loader::collect(bool wait) {
    while (collected_batches_ != submitted_batches_) {
        auto &batch = batches_[collected_batches_ % max_inflight_];
        if (wait)
            submission_.owner->wait(batch.request);
        else if (!batch.request.completed.load(std::memory_order_acquire))
            return;
        if (wait)
            batch.fence.wait();
        else {
            const auto result = batch.fence.get_status();
            if (result == VK_NOT_READY)
                return;
            if (result != VK_SUCCESS)
                throw vk::vk_error{result, "query atlas fence"};
        }
        std::array<atlas_allocation *, batch_count_> to_publish{};
        std::array<image_load_status, batch_count_> final_statuses{};
        std::array<std::exception_ptr, batch_count_> final_errors{};
        std::array<bool, batch_count_> finalized{};
        std::size_t publish_count = 0;
        for (std::size_t i = 0; i < batch.count; ++i) {
            auto *item = batch.items[i];
            if (item->source.allocation->settle_plane_upload(image_load_status::ready, {}, final_statuses[i],
                                                             final_errors[i])) {
                finalized[i] = true;
                if (final_statuses[i] == image_load_status::ready && !final_errors[i])
                    to_publish[publish_count++] = item->source.allocation.get();
            }
        }
        std::exception_ptr publish_error;
        if (publish_count > 0) {
            try {
                registry_.publish_regions({to_publish.data(), publish_count});
            } catch (...) {
                publish_error = std::current_exception();
            }
        }
        for (std::size_t i = 0; i < batch.count; ++i) {
            auto *item = batch.items[i];
            const auto ticket = item->source.ticket;
            const auto reserved = item->bytes;
            std::exception_ptr item_err = publish_error ? publish_error : final_errors[i];
            if (finalized[i]) {
                auto st = publish_error ? image_load_status::failed : final_statuses[i];
                item->source.allocation->complete(st, item_err);
            }
            tasks_[ticket % completion_capacity_].reset();
            if (reserved)
                release_budget(reserved);
            finish(ticket, std::move(item_err));
        }
        batch.count = 0;
        ++collected_batches_;
        wait = false;
    }
}
void async_image_loader::gpu_work() noexcept {
    scoped_thread_domain atlas_domain{thread_domains::atlas_worker};
    prepared_image_upload *deferred{};
    for (;;) {
        const auto epoch = gpu_event_.observe();
        try {
            collect(false);
            texture_allocation_request *allocation{};
            if (allocations_.try_dequeue(allocation)) {
                allocate(*allocation);
                continue;
            }
            std::array<prepared_image_upload *, batch_count_> items{};
            std::size_t count{}, bytes{};
            if (deferred) {
                items[count++] = std::exchange(deferred, nullptr);
                bytes = items[0]->bytes;
            }
            prepared_image_upload *item{};
            while (count < batch_count_ && prepared_.try_dequeue(item)) {
                if (count && (item->source.texture.image != items[0]->source.texture.image ||
                              bytes + item->bytes > batch_bytes_)) {
                    deferred = item;
                    break;
                }
                items[count++] = item;
                bytes += item->bytes;
                if (bytes >= batch_bytes_)
                    break;
            }
            if (count) {
                if (stop_requested()) {
                    for (std::size_t i = 0; i < count; ++i) {
                        settle(*items[i], image_load_status::cancelled, cancellation_);
                    }
                } else
                    upload({items.data(), count});
                continue;
            }
            if (joining_.load(std::memory_order_acquire) && live_cpu_.load(std::memory_order_acquire) == 0) {
                // The last CPU worker may have published after our first dequeue.
                if (prepared_.try_dequeue(deferred))
                    continue;
                if (allocations_.try_dequeue(allocation)) {
                    allocate(*allocation);
                    continue;
                }
                while (collected_batches_ != submitted_batches_)
                    collect(true);
                break;
            }
            if (collected_batches_ != submitted_batches_)
                collect(true);
            else
                gpu_event_.wait(epoch);
        } catch (...) {
            const auto error = std::current_exception();
            close();
            if (auto result = submission_.owner->wait_idle();
                result != VK_SUCCESS && result != VK_ERROR_DEVICE_LOST)
                std::terminate();
            while (collected_batches_ != submitted_batches_) {
                auto &batch = batches_[collected_batches_++ % max_inflight_];
                for (std::size_t i = 0; i < batch.count; ++i) {
                    settle(*batch.items[i], image_load_status::failed, error);
                }
                batch.count = 0;
            }
        }
    }
}
} // namespace mo_yanxi::graphic
