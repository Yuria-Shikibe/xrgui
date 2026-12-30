module;
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <cassert>
#include <cstring>
#include <cstdlib>
module mo_yanxi.graphic.image_atlas;
import mo_yanxi.platform.thread;
import mo_yanxi.log;
namespace mo_yanxi::graphic {

mip_slice prepared_image_upload::mip(unsigned level) const noexcept {
    mip_slice result;
    const auto footprint = source.allocation->footprint;
    for (unsigned current = 0; current <= level; ++current) {
        result.offset += result.size;
        result.extent = {std::max(1u, footprint.x >> current), std::max(1u, footprint.y >> current)};
        if (is_gpu_msdf && current < provided_mips) {
            result.size = 0;
        } else {
            result.size = std::size_t(result.extent.x) * result.extent.y * 4;
            if (current >= provided_mips)
                result.size -= std::size_t(std::max(1u, source.region.width() >> current)) *
                               std::max(1u, source.region.height() >> current) * 4;
        }
    }
    return result;
}

std::uint64_t async_image_loader::accept() {
    for (;;) {
        const auto epoch = completion_event_.observe();
        if (stop_requested())
            throw image_loader_stopped{};
        auto accepted = accepted_.load(std::memory_order_relaxed);
        if (accepted - frontier_.load(std::memory_order_acquire) < completion_capacity_) {
            if (accepted == std::numeric_limits<std::uint64_t>::max())
                throw std::length_error("atlas ticket exhausted");
            if (accepted_.compare_exchange_weak(accepted, accepted + 1, std::memory_order_acq_rel)) {
                outstanding_.fetch_add(1, std::memory_order_relaxed);
                return accepted + 1;
            }
        } else if (submission_.owner->is_owner())
            submission_.owner->wait_until([&] {
                return stop_requested() ||
                       accepted_.load(std::memory_order_relaxed) - frontier_.load(std::memory_order_acquire) <
                           completion_capacity_;
            });
        else
            completion_event_.wait(epoch);
    }
}
void async_image_loader::finish(std::uint64_t ticket, std::exception_ptr error) noexcept {
    if (error) {
        std::lock_guard lock(error_mutex_);
        if (ticket < first_error_ticket_) {
            first_error_ticket_ = ticket;
            first_error_ = error;
        }
        unsuccessful_.fetch_add(1, std::memory_order_relaxed);
        try {
            std::rethrow_exception(error);
        } catch (const image_loader_stopped &) {
            cancelled_.fetch_add(1, std::memory_order_relaxed);
        } catch (...) {
        }
    }
    completed_.fetch_add(1, std::memory_order_relaxed);
    outstanding_.fetch_sub(1, std::memory_order_release);
    completed_tickets_[ticket % completion_capacity_].store(ticket, std::memory_order_release);
    auto front = frontier_.load(std::memory_order_acquire);
    while (front < accepted_.load(std::memory_order_acquire) &&
           completed_tickets_[(front + 1) % completion_capacity_].load(std::memory_order_acquire) ==
               front + 1) {
        if (frontier_.compare_exchange_weak(front, front + 1, std::memory_order_acq_rel))
            ++front;
    }
    completion_event_.notify();
    submission_.owner->notify();
}
void async_image_loader::reserve_budget(std::size_t bytes) {
    for (;;) {
        auto epoch = budget_event_.observe();
        if (stop_requested())
            throw image_loader_stopped{};
        auto current = prepared_bytes_.load(std::memory_order_relaxed);
        if (current == 0 || (bytes <= prepared_budget_ && current <= prepared_budget_ - bytes)) {
            if (prepared_bytes_.compare_exchange_weak(current, current + bytes, std::memory_order_acq_rel)) {
                peak(prepared_peak_, current + bytes);
                return;
            }
        } else
            budget_event_.wait(epoch);
    }
}
void async_image_loader::release_budget(std::size_t bytes) noexcept {
    prepared_bytes_.fetch_sub(bytes, std::memory_order_release);
    budget_event_.notify();
}
void async_image_loader::settle(prepared_image_upload &item, image_load_status status,
                                std::exception_ptr error) noexcept {
    const auto ticket = item.source.ticket;
    const auto reserved = item.bytes;
    image_load_status final_status{};
    std::exception_ptr final_error;
    if (item.source.allocation->settle_plane_upload(status, error, final_status, final_error))
        item.source.allocation->complete(final_status, final_error);
    tasks_[ticket % completion_capacity_].reset();
    if (reserved)
        release_budget(reserved);
    finish(ticket, std::move(error));
}

void async_image_loader::push(allocated_image_load_description source) {
    const auto ticket = accept();
    auto &slot = tasks_[ticket % completion_capacity_];
    assert(!slot);
    try {
        source.ticket = ticket;
        auto &item = slot.emplace(memory_);
        item.source = std::move(source);
        loads_.push(&item);
    } catch (...) {
        slot.reset();
        finish(ticket, std::current_exception());
        throw;
    }
    cpu_event_.notify();
}

vk::texture async_image_loader::create_texture(VkExtent2D extent, VkClearColorValue clear, VkFormat format) {
    texture_allocation_request request;
    request.extent = extent;
    request.clear = clear;
    request.format = format;
    request.ticket = accept();
    allocations_.push(&request);
    gpu_event_.notify();
    for (;;) {
        const auto epoch = completion_event_.observe();
        if (request.completed.load(std::memory_order_acquire))
            break;
        if (submission_.owner->is_owner())
            submission_.owner->wait_until([&] { return request.completed.load(std::memory_order_acquire); });
        else
            completion_event_.wait(epoch);
    }
    if (request.error)
        std::rethrow_exception(request.error);
    return std::move(request.result);
}

void async_image_loader::close() noexcept {
    stopped_.store(true, std::memory_order_release);
    cpu_event_.notify();
    gpu_event_.notify();
    budget_event_.notify();
    completion_event_.notify();
    submission_.owner->notify();
}

void async_image_loader::request_stop() noexcept {
    // External callers have stopped. Internal failures close admission but do
    // not join: workers remain available to drain already accepted producers.
    close();
    joining_.store(true, std::memory_order_release);
    cpu_event_.notify();
    gpu_event_.notify();
    if (submission_.owner->is_owner())
        submission_.owner->wait_until([&] { return live_cpu_.load(std::memory_order_acquire) == 0; });
    for (auto &worker : workers_)
        if (worker && worker->thread.joinable())
            worker->thread.join();
    gpu_event_.notify();
    if (gpu_thread_.joinable()) {
        if (submission_.owner->is_owner())
            submission_.owner->wait_until([&] { return gpu_exited_.load(std::memory_order_acquire); });
        gpu_thread_.join();
    }
    assert(outstanding_.load(std::memory_order_relaxed) == 0);
    assert(accepted_.load(std::memory_order_relaxed) == frontier_.load(std::memory_order_relaxed));
    assert(prepared_bytes_.load(std::memory_order_relaxed) == 0);
}

async_image_loader::~async_image_loader() {
    request_stop();
}

void async_image_loader::wait() const {
    const auto target = accepted_.load(std::memory_order_acquire);
    for (;;) {
        auto epoch = completion_event_.observe();
        if (frontier_.load(std::memory_order_acquire) >= target)
            break;
        if (submission_.owner->is_owner())
            submission_.owner->wait_until(
                [&] { return frontier_.load(std::memory_order_acquire) >= target; });
        else
            completion_event_.wait(epoch);
    }
    std::lock_guard lock(error_mutex_);
    if (first_error_ && first_error_ticket_ <= target)
        std::rethrow_exception(first_error_);
}
image_loader_statistics async_image_loader::statistics() const {
    return {accepted_.load(),       completed_.load(),      unsuccessful_.load(), cancelled_.load(),
            upload_batches_.load(), uploaded_bytes_.load(), outstanding_.load(),  prepared_peak_.load(),
            staging_peak_.load(),   largest_batch_.load()};
}
async_image_loader::async_image_loader(std::pmr::memory_resource *memory, vk::context_info context,
                                       std::uint32_t family, vk::queue_submission &queue,
                                       image_view_registry &registry)
    : memory_(memory), submission_(queue), allocator_(context),
      pool_(context.device, family, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT), registry_(registry) {
    for (auto &batch : batches_) {
        batch.command = pool_.obtain();
        batch.fence = vk::fence{context.device, false};
    }
    const auto hc = std::thread::hardware_concurrency();
    const auto count = std::min(4u, hc > 2 ? hc - 2 : 1u);
    for (unsigned i = 0; i < count; ++i)
        workers_[i].emplace(memory_);
    try {
        gpu_exited_.store(false, std::memory_order_relaxed);
        gpu_thread_ = std::jthread([this] {
            scoped_thread_domain atlas_domain{thread_domains::atlas_worker};
            gpu_work();
            gpu_exited_.store(true, std::memory_order_release);
            submission_.owner->notify();
        });
        platform::set_thread_attributes(gpu_thread_, {.name = "xrgui image gpu thread"});
        for (unsigned i = 0; i < count; ++i) {
            live_cpu_.fetch_add(1, std::memory_order_relaxed);
            try {
                workers_[i]->thread = std::jthread([this, i] {
                    scoped_thread_domain atlas_domain{thread_domains::atlas_worker};
                    cpu_work(i);
                });
            } catch (...) {
                live_cpu_.fetch_sub(1);
                throw;
            }
            platform::set_thread_attributes(workers_[i]->thread,
                                            {.name = std::format("xrgui image cpu {}", i)});
        }
    } catch (...) {
        request_stop();
        throw;
    }
}
void async_image_loader::prepare(prepared_image_upload &result, unsigned index) {
    auto &source = result.source;
    const auto &padding = source.allocation->page->paddings[source.plane_index];
    const auto fill = [&](std::span<std::byte> bytes) {
        if (bytes.empty()) return;
        if (padding == std::array<std::byte, 4>{})
            std::memset(bytes.data(), 0, bytes.size());
        else
            for (std::size_t at = 0; at < bytes.size(); at += 4)
                std::memcpy(bytes.data() + at, padding.data(), 4);
    };

    if (auto *sdf = std::get_if<sdf_load>(&source.desc.raw)) {
        if (auto *glyph = std::get_if<msdf::msdf_glyph_generator_crop>(&sdf->generator)) {
            if (!sdf->font_meta)
                throw bad_image_asset{};
            auto &cache = workers_[index]->font_cache;
            auto *cached = cache.get(sdf->font_meta.get());
            if (!cached) {
                cache.emplace(sdf->font_meta.get(),
                              async_image_loader_cpu_worker::face_entry{sdf->font_meta});
                cached = cache.get(sdf->font_meta.get());
            }
            glyph->ft_face = cached->face.get();
        }

        result.msdf_mips.resize(result.provided_mips);
        result.pixels.resize(result.bytes);
        for (unsigned level = 0; level < result.source.mip_level; ++level) {
            if (stop_requested())
                throw image_loader_stopped{};
            const auto slice = result.mip(level);
            if (level < result.provided_mips) {
                const auto dst_x = source.region.src.x >> level;
                const auto dst_y = source.region.src.y >> level;
                const auto width = std::max(1u, source.region.width() >> level);
                const auto height = std::max(1u, source.region.height() >> level);
                auto &mip_batch = result.msdf_mips[level];
                mip_batch.clear();
                std::visit(
                    [&](auto &gen) {
                        if constexpr (std::same_as<std::remove_cvref_t<decltype(gen)>, msdf::msdf_generator>) {
                            gen.mode = sdf->mode;
                        }
                        gen.append_gpu_job(mip_batch, dst_x, dst_y, width, height,
                                           slice.extent.x, slice.extent.y, level, padding);
                    },
                    sdf->generator);
            } else {
                auto output = std::span{result.pixels}.subspan(slice.offset, slice.size);
                fill(output);
            }
        }
        source.desc = {};
        return;
    }

    result.pixels.resize(result.bytes);
    for (unsigned level = 0; level < result.source.mip_level; ++level) {
        if (stop_requested())
            throw image_loader_stopped{};
        const auto slice = result.mip(level);
        auto output = std::span{result.pixels}.subspan(slice.offset, slice.size);
        const auto width = std::max(1u, source.region.width() >> level);
        const auto height = std::max(1u, source.region.height() >> level);
        if (level < result.provided_mips) {
            auto pixels = output.first(std::size_t(width) * height * 4);
            source.desc.write_into(pixels, width, height, level);
            for (unsigned row = height; row-- > 0;) {
                auto line =
                    output.subspan(std::size_t(row) * slice.extent.x * 4, std::size_t(slice.extent.x) * 4);
                if (slice.extent.x != width)
                    std::memmove(line.data(), output.data() + std::size_t(row) * width * 4,
                                 std::size_t(width) * 4);
                fill(line.subspan(std::size_t(width) * 4));
            }
            fill(output.subspan(std::size_t(height) * slice.extent.x * 4));
        } else {
            fill(output);
        }
    }
    source.desc = {};
}
void async_image_loader::cpu_work(unsigned index) noexcept {
    scoped_thread_domain atlas_domain{thread_domains::atlas_worker};
    for (;;) {
        const auto epoch = cpu_event_.observe();
        prepared_image_upload *item{};
        if (!loads_.try_dequeue(item)) {
            if (joining_.load(std::memory_order_acquire))
                break;
            cpu_event_.wait(epoch);
            continue;
        }
        try {
            const auto &source = item->source;
            item->is_gpu_msdf = std::holds_alternative<sdf_load>(source.desc.raw);
            item->provided_mips = std::min(source.mip_level, source.desc.get_prov_levels());
            if (!item->provided_mips || source.mip_level > max_mip_levels_)
                throw bad_image_asset{};
            const auto footprint = source.allocation->footprint;
            if (std::uint64_t(footprint.x) * footprint.y >
                std::numeric_limits<std::size_t>::max() / (4 * max_mip_levels_))
                throw bad_image_asset{};
            const auto last = item->mip(source.mip_level - 1);
            const auto bytes = last.offset + last.size;
            if (!bytes && !item->is_gpu_msdf)
                throw bad_image_asset{};
            if (bytes) {
                reserve_budget(bytes);
                item->bytes = bytes;
            }
            prepare(*item, index);
            prepared_.push(item);
            gpu_event_.notify();
        } catch (...) {
            auto error = std::current_exception();
            auto status = image_load_status::failed;
            try {
                std::rethrow_exception(error);
            } catch (const image_loader_stopped &) {
                status = image_load_status::cancelled;
            } catch (...) {
            }
            settle(*item, status, error);
        }
    }
    live_cpu_.fetch_sub(1, std::memory_order_release);
    gpu_event_.notify();
    submission_.owner->notify();
}
} // namespace mo_yanxi::graphic
