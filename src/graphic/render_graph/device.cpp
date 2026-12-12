module;
#include <cassert>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

module mo_yanxi.graphic.render_graph.device;
import std;
import mo_yanxi.vk;
import mo_yanxi.vk.util;

namespace mo_yanxi::graphic::render_graph {
using allocation_requirements = graph_detail::compiled_access::allocation_requirements;

VkImageCreateInfo image_create_info(const resource_description& resource, allocation_requirements allocation) {
    const auto& desc = std::get<image_desc>(resource.description);
    return {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .flags = desc.flags | (resource.lifetime == resource_lifetime::transient ? VK_IMAGE_CREATE_ALIAS_BIT : 0u),
        .imageType = desc.type,
        .format = desc.format,
        .extent = desc.extent,
        .mipLevels = desc.mip_levels,
        .arrayLayers = desc.array_layers,
        .samples = desc.samples,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = allocation.image_usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED
    };
}

VkBufferCreateInfo buffer_create_info(const resource_description& resource, allocation_requirements allocation) {
    return {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = std::get<buffer_desc>(resource.description).size,
        .usage = allocation.buffer_usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
}

resource_vault allocate_bank(vk::allocator_usage allocator, const compiled_graph& graph, resource_lifetime lifetime) {
    resource_vault bank{graph};
    bank.owned.resize(graph.resources().size());
    std::vector<memory_request> requests;
    for (std::uint32_t r = 0; r < graph.resources().size(); ++r) {
        const auto& resource = graph.resources()[r];
        const auto allocation = graph_detail::compiled_access::allocation(graph, r);
        const auto& interval = graph.lifetimes()[r];
        if (resource.lifetime != lifetime || !interval) continue;
        VkMemoryDedicatedRequirements dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
        VkMemoryRequirements2 requirements{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, &dedicated};
        std::uint32_t memory_type;
        constexpr VmaAllocationCreateInfo allocation_info{.usage = VMA_MEMORY_USAGE_GPU_ONLY};
        if (std::holds_alternative<image_desc>(resource.description)) {
            const auto info = render_graph::image_create_info(resource, allocation);
            const VkDeviceImageMemoryRequirements query{VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS, nullptr, &info};
            vkGetDeviceImageMemoryRequirements(allocator.get_device(), &query, &requirements);
            if (const auto result = vmaFindMemoryTypeIndexForImageInfo(allocator, &info, &allocation_info, &memory_type); result != VK_SUCCESS)
                throw vk::vk_error{result, "select render graph image memory type"};
        } else {
            const auto info = render_graph::buffer_create_info(resource, allocation);
            const VkDeviceBufferMemoryRequirements query{VK_STRUCTURE_TYPE_DEVICE_BUFFER_MEMORY_REQUIREMENTS, nullptr, &info};
            vkGetDeviceBufferMemoryRequirements(allocator.get_device(), &query, &requirements);
            if (const auto result = vmaFindMemoryTypeIndexForBufferInfo(allocator, &info, &allocation_info, &memory_type); result != VK_SUCCESS)
                throw vk::vk_error{result, "select render graph buffer memory type"};
        }
        requests.push_back({r, std::holds_alternative<image_desc>(resource.description) ? resource_type::image : resource_type::buffer,
            requirements.memoryRequirements.size, requirements.memoryRequirements.alignment, memory_type,
            interval.first_pass(), interval.last_pass(), lifetime == resource_lifetime::transient && !allocation.exported,
            dedicated.requiresDedicatedAllocation == VK_TRUE});
    }
    bank.plan = render_graph::plan_memory(requests);
    bank.allocations.reserve(bank.plan.blocks.size());
    for (const auto& block : bank.plan.blocks) {
        if (block.dedicated) {
            bank.allocations.emplace_back(nullptr, allocation_deleter{allocator});
        } else {
            const VkMemoryRequirements requirements{block.size, block.alignment, 1u << block.memory_type};
            const VmaAllocationCreateInfo info{
                .flags = VMA_ALLOCATION_CREATE_CAN_ALIAS_BIT,
                .usage = VMA_MEMORY_USAGE_GPU_ONLY,
                .memoryTypeBits = 1u << block.memory_type
            };
            bank.allocations.emplace_back(allocator.allocate_memory(requirements, info), allocation_deleter{allocator});
        }
    }
    for (const auto& placement : bank.plan.placements) {
        const auto& resource = graph.resources()[placement.resource];
        const auto allocation = graph_detail::compiled_access::allocation(graph, placement.resource);
        const auto& block = bank.plan.blocks[placement.block];
        auto& owned = bank.owned[placement.resource];
        const VmaAllocationCreateInfo dedicated_info{
            .flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT,
            .usage = VMA_MEMORY_USAGE_GPU_ONLY,
            .memoryTypeBits = 1u << block.memory_type
        };
        if (std::holds_alternative<image_desc>(resource.description)) {
            const auto info = render_graph::image_create_info(resource, allocation);
            if (block.dedicated) bank.handles.set_image(placement.resource, owned.emplace<vk::image>(allocator, info, dedicated_info));
            else bank.handles.set_image(placement.resource, owned.emplace<vk::aliased_image>(allocator, bank.allocations[placement.block].get(), placement.offset, info));
        } else {
            const auto info = render_graph::buffer_create_info(resource, allocation);
            if (block.dedicated) {
                auto& buffer = owned.emplace<vk::buffer>(allocator, info, dedicated_info);
                bank.handles.set_buffer(placement.resource, buffer, buffer.get_address());
            } else {
                auto& buffer = owned.emplace<vk::aliased_buffer>(allocator, bank.allocations[placement.block].get(), placement.offset, info);
                bank.handles.set_buffer(placement.resource, buffer, buffer.get_address());
            }
        }
    }
    return bank;
}

graph_resources::graph_resources(vk::allocator_usage allocator, mo_yanxi::referenced_ptr<const compiled_graph> graph, std::uint32_t count)
    : allocator_(allocator), graph_(std::move(graph)), persistent_(render_graph::allocate_bank(allocator, *graph_, resource_lifetime::persistent)),
      desired_(*graph_), desired_samplers_(graph_->sampler_count()) {
        if (count == 0) throw graph_error{"graph resources require a positive frame count"};
        const auto binding_count = graph_->resources().size() + desired_samplers_.size();
        frames_.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            frames_.push_back(render_graph::allocate_bank(allocator, *graph_, resource_lifetime::transient));
            frames_.back().samplers.resize(graph_->sampler_count());
            auto& bank = frames_.back();
            bank.pending.reserve(binding_count); bank.changed.reserve(binding_count);
            bank.queued.resize(binding_count); bank.force.resize(binding_count);
            bank.changed_flags.resize(binding_count);
            for (std::size_t r = 0; r < graph_->resources().size(); ++r)
                if (graph_->resources()[r].lifetime == resource_lifetime::persistent)
                    bank.handles.copy_from(r, persistent_.handles);
        }
}

void graph_resources::require_mutable() const {
    if (recording_) throw graph_error{"physical bindings cannot change during graph recording"};
}
void graph_resources::dirty(std::size_t index, bool force) {
    for (auto& bank : frames_) {
        if (!bank.queued[index]) { bank.pending.push_back(index); bank.queued[index] = true; }
        bank.force[index] = bank.force[index] || force;
    }
}

const compiled_graph& graph_resources::graph() const noexcept { return *graph_; }
VkDevice graph_resources::device() const noexcept { return allocator_.get_device(); }
VkDeviceSize graph_resources::committed_bytes() const noexcept {
    VkDeviceSize size = persistent_.plan.committed_bytes;
    for (const auto& frame : frames_) size += frame.plan.committed_bytes;
    return size;
}
VkDeviceSize graph_resources::unaliased_bytes() const noexcept {
    VkDeviceSize size = persistent_.plan.unaliased_bytes;
    for (const auto& frame : frames_) size += frame.plan.unaliased_bytes;
    return size;
}

void graph_resources::bind_sampler(sampler_ref resource, VkSampler sampler) {
    require_mutable();
    graph_->validate(resource);
    if (!sampler) throw graph_error{"sampler binding requires a live Vulkan sampler"};
    const auto index = graph_->resources().size() + resource.index();
    auto& desired = desired_samplers_[resource.index()];
    if (desired == sampler) return;
    desired = sampler;
    dirty(index);
}

VkSampler graph_resources::sampler(const recording_frame& frame, sampler_ref resource) const {
    graph_->validate(resource);
    const auto& binding = frames_.at(frame.slot().value).samplers.at(resource.index());
    if (!binding) throw graph_error{"sampler resource has no physical binding"};
    return binding;
}

void graph_resources::bind_image(image_ref resource, VkImage image) {
    require_mutable();
    const auto index = graph_->resolve(resource.key());
    const auto& entry = graph_->resources()[index];
    if (entry.lifetime != resource_lifetime::external || !std::holds_alternative<image_desc>(entry.description) || image == VK_NULL_HANDLE)
        throw graph_error{"image binding requires an imported image and a live Vulkan image"};
    if (desired_.set_image(index, image)) dirty(index);
}

void graph_resources::bind_buffer(resource_key resource, VkBuffer buffer, VkDeviceAddress address) {
    require_mutable();
    const auto index = graph_->resolve(resource);
    const auto& entry = graph_->resources()[index];
    if (entry.lifetime != resource_lifetime::external || !std::holds_alternative<buffer_desc>(entry.description) || buffer == VK_NULL_HANDLE)
        throw graph_error{"buffer binding requires an imported buffer and a live Vulkan buffer"};
    if (desired_.set_buffer(index, buffer, address)) dirty(index);
}

void graph_resources::invalidate_binding(resource_key resource) {
    require_mutable();
    const auto index = graph_->resolve(resource);
    if (graph_->resources()[index].lifetime != resource_lifetime::external)
        throw graph_error{"only external bindings can be invalidated"};
    dirty(index, true);
}
void graph_resources::invalidate_binding(sampler_ref resource) {
    require_mutable();
    graph_->validate(resource);
    dirty(graph_->resources().size() + resource.index(), true);
}
std::span<const std::size_t> graph_resources::changed_bindings(frame_slot frame) const {
    return frames_.at(frame.value).changed;
}

void graph_resources::begin_recording(const recording_frame& frame) {
    require_mutable();
    auto& bank = frames_.at(frame.slot().value);
    const auto count = graph_->resources().size();
    for (const auto index : bank.pending) {
        const bool changed = bank.force[index] || (index < count ? !bank.handles.same(index, desired_) :
            bank.samplers[index - count] != desired_samplers_[index - count]);
        if (changed) {
            if (index < count) {
                const bool image = bank.handles.is_image(index);
                if (image)
                    std::erase_if(bank.views, [&](const cached_image_view& view) { return view.resource == index; });
                bank.handles.copy_from(index, desired_);
                if (bank.execution) for (const auto& location : bank.barrier_locations[index]) {
                    auto& batch = location.pass == bank.execution->before.size() ? bank.execution->after : bank.execution->before[location.pass];
                    if (image) batch.image_memory_barriers[location.element].image = bank.handles.image(index);
                    else batch.buffer_memory_barriers[location.element].buffer = bank.handles.buffer(index).first;
                }
            } else bank.samplers[index - count] = desired_samplers_[index - count];
            if (!bank.changed_flags[index]) { bank.changed.push_back(index); bank.changed_flags[index] = true; }
        }
        bank.queued[index] = false; bank.force[index] = false;
    }
    bank.pending.clear();
    recording_ = true;
}
void graph_resources::end_recording(const recording_frame& frame, bool success) noexcept {
    if (success) {
        auto& bank = frames_[frame.slot().value];
        for (auto index : bank.changed) bank.changed_flags[index] = false;
        bank.changed.clear();
    }
    recording_ = false;
}

VkImage graph_resources::image(frame_slot frame, resource_key resource) const {
    const auto index = graph_->resolve(resource);
    const auto result = frames_.at(frame.value).handles.image(index);
    if (result == VK_NULL_HANDLE) throw graph_error{std::format("image resource {} has no physical binding", resource.index)};
    return result;
}

vk::buffer_range graph_resources::buffer(frame_slot frame, resource_key resource, buffer_range range) const {
    const auto index = graph_->resolve(resource);
    const auto [buffer, address] = frames_.at(frame.value).handles.buffer(index);
    const auto& entry = graph_->resources()[index];
    const auto& desc = std::get<buffer_desc>(entry.description);
    if (range.size == 0 || range.offset > desc.size || range.size > desc.size - range.offset)
        throw graph_error{"buffer binding range exceeds the resource"};
    if (buffer == VK_NULL_HANDLE) throw graph_error{std::format("buffer resource {} has no physical binding", resource.index)};
    return {buffer, address, range.offset, range.size};
}

VkImageView graph_resources::prepare_view(const recording_frame& frame, image_view view, VkImageViewType type) {
    const auto index = graph_->resolve(view.image.key());
    auto& bank = frames_.at(frame.slot().value);
    const auto image = bank.handles.image(index);
    if (image == VK_NULL_HANDLE) throw graph_error{std::format("image resource {} has no physical binding", view.image.key().index)};
    auto& views = bank.views;
    for (const auto& existing : views)
        if (existing.resource == index && existing.range == view.range && existing.type == type) return existing.view;
    const auto& desc = std::get<image_desc>(graph_->resources()[index].description);
    const auto& r = view.range;
    if (r.aspects == 0 || (r.aspects & desc.aspects) != r.aspects || r.mip_count == 0 ||
        r.first_mip >= desc.mip_levels || r.mip_count > desc.mip_levels - r.first_mip || r.layer_count == 0 ||
        r.first_layer >= desc.array_layers || r.layer_count > desc.array_layers - r.first_layer)
        throw graph_error{"physical image view exceeds the resource"};
    const VkImageViewCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image,
        .viewType = type, .format = desc.format, .subresourceRange = r.vulkan()};
    views.push_back({index, r, type, vk::image_view{this->device(), info}});
    return views.back().view;
}

const device_execution_plan& graph_resources::bake(const recording_frame& frame) const {
    const auto& graph = *graph_;
    auto& bank = frames_.at(frame.slot().value);
    if (bank.execution) return *bank.execution;
    std::vector<std::vector<resource_vault::barrier_location>> locations(graph.resources().size());
    device_execution_plan result;
    result.before.resize(graph.passes().size());
    for (const auto& pass : graph.passes()) for (const auto& use : pass.uses) {
        if (std::holds_alternative<image_range>(use.range)) (void)this->image(frame.slot(), use.resource);
        else (void)this->buffer(frame.slot(), use.resource, std::get<buffer_range>(use.range));
    }
    auto translate = [&](const barrier_batch& input, vk::cmd::barrier_batch& output, std::size_t pass) {
        for (std::size_t i = 0; i < input.images.size(); ++i) locations[input.images[i].resource].push_back({pass, i});
        for (std::size_t i = 0; i < input.buffers.size(); ++i) locations[input.buffers[i].resource].push_back({pass, i});
        output.image_memory_barriers.reserve(input.images.size());
        output.buffer_memory_barriers.reserve(input.buffers.size());
        for (const auto& b : input.images) output.image_memory_barriers.push_back({
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = b.before.scope.stages, .srcAccessMask = b.before.scope.access,
            .dstStageMask = b.after.scope.stages, .dstAccessMask = b.after.scope.access,
            .oldLayout = b.before.layout, .newLayout = b.after.layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = bank.handles.image(b.resource), .subresourceRange = b.range.vulkan()
        });
        for (const auto& b : input.buffers) output.buffer_memory_barriers.push_back({
            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
            .srcStageMask = b.before.stages, .srcAccessMask = b.before.access,
            .dstStageMask = b.after.stages, .dstAccessMask = b.after.access,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = bank.handles.buffer(b.resource).first, .offset = b.range.offset, .size = b.range.size
        });
    };
    for (std::size_t p = 0; p < graph.passes().size(); ++p) translate(graph.barriers()[p], result.before[p], p);
    translate(graph.epilogue(), result.after, result.before.size());
    auto scope_for = [&](std::uint32_t resource) {
        access_state state;
        for (const auto& pass : graph.passes()) for (const auto& use : pass.uses) if (graph.resolve(use.resource) == resource) {
            state.stages |= use.state.scope.stages;
            state.access |= use.state.scope.access;
        }
        return state;
    };
    auto add_handoff = [&](std::uint32_t previous, std::uint32_t next, std::uint32_t before_position) {
        const auto source = scope_for(previous);
        const auto destination = scope_for(next);
        auto& barriers = result.before[graph.order()[before_position]];
        barriers.memory_barriers.push_back({VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr,
            source.stages, source.access, destination.stages, destination.access});
        if (!bank.handles.is_image(next)) return;
        const auto next_image = bank.handles.image(next);
        for (auto& image : barriers.image_memory_barriers) if (image.image == next_image) {
            image.srcStageMask |= source.stages;
            image.srcAccessMask |= source.access;
        }
    };
    for (const auto& handoff : bank.plan.handoffs)
        add_handoff(handoff.previous_resource, handoff.next_resource, handoff.before_pass);
    // Persistent allocations are shared between frame slots. Include prior executions in their first dependency.
    for (std::uint32_t r = 0; r < graph.resources().size(); ++r)
        if (graph.resources()[r].lifetime == resource_lifetime::persistent && graph.lifetimes()[r])
            add_handoff(r, r, graph.lifetimes()[r].first_pass());
    bank.barrier_locations = std::move(locations);
    bank.execution = std::move(result);
    return *bank.execution;
}

}
