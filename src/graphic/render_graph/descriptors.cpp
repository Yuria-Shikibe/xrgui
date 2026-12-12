module;
#include <cassert>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

module mo_yanxi.graphic.render_graph.descriptors;
import std;
import mo_yanxi.utility;
import mo_yanxi.vk;
import mo_yanxi.vk.util;

namespace mo_yanxi::graphic::render_graph {

bool same_argument(const shader_binding_value& a, const shader_binding_value& b) {
    if (a.index() != b.index()) return false;
    return std::visit(mo_yanxi::overload{
        [&](const shader_image_binding& value) {
            const auto& other = std::get<shader_image_binding>(b);
            return value.view.image == other.view.image && value.view.range == other.view.range && value.sampler == other.sampler;
        },
        [&](const shader_buffer_binding& value) {
            const auto& other = std::get<shader_buffer_binding>(b);
            return value.resource == other.resource && value.range == other.range;
        },
        [&]<class T>(const T& value) { return value == std::get<T>(b); }
    }, a);
}

VkImageViewType shader_view_type(const shader_binding_info& binding) {
    switch (binding.dimension) {
    case image_dimension::d1: return binding.arrayed ? VK_IMAGE_VIEW_TYPE_1D_ARRAY : VK_IMAGE_VIEW_TYPE_1D;
    case image_dimension::d2: return binding.arrayed ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    case image_dimension::d3: return VK_IMAGE_VIEW_TYPE_3D;
    case image_dimension::cube: return binding.arrayed ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_CUBE;
    case image_dimension::none: throw graph_error{"image binding has no image dimension"};
    }
    std::unreachable();
}

bool contains_range(image_range outer, image_range inner) noexcept {
    return (outer.aspects & inner.aspects) == inner.aspects && inner.first_mip >= outer.first_mip &&
        inner.first_mip - outer.first_mip <= outer.mip_count && inner.mip_count <= outer.mip_count - (inner.first_mip - outer.first_mip) &&
        inner.first_layer >= outer.first_layer && inner.first_layer - outer.first_layer <= outer.layer_count &&
        inner.layer_count <= outer.layer_count - (inner.first_layer - outer.first_layer);
}
bool contains_range(buffer_range outer, buffer_range inner) noexcept {
    return inner.offset >= outer.offset && inner.offset - outer.offset <= outer.size && inner.size <= outer.size - (inner.offset - outer.offset);
}

void validate_argument_use(const compiled_graph& graph, const pass_record& pass, const shader_binding& binding,
    resource_key key, const std::variant<image_range, buffer_range>& range) {
    (void)graph.resolve(key);
    VkPipelineStageFlags2 stages{};
    if (binding.stages & VK_SHADER_STAGE_VERTEX_BIT) stages |= VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
    if (binding.stages & VK_SHADER_STAGE_FRAGMENT_BIT) stages |= VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    if (binding.stages & VK_SHADER_STAGE_COMPUTE_BIT) stages |= VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    VkPipelineStageFlags2 covered_stages{};
    for (const auto& use : pass.uses) {
        if (use.resource != key || use.range.index() != range.index() || (use.access & binding.info.access) != binding.info.access) continue;
        const bool contains = std::holds_alternative<image_range>(range) ?
            contains_range(std::get<image_range>(use.range), std::get<image_range>(range)) :
            contains_range(std::get<buffer_range>(use.range), std::get<buffer_range>(range));
        if (contains) covered_stages |= use.state.scope.stages;
    }
    if ((covered_stages & stages) != stages) throw graph_error{"shader argument is not covered by this pass's declared accesses"};
}

descriptor_table::descriptor_table(vk::allocator_usage allocator, mo_yanxi::referenced_ptr<const shader_program> program,
    mo_yanxi::referenced_ptr<const compiled_graph> graph, pass_ref pass, std::span<const shader_argument_set> inputs, std::uint32_t count)
    : allocator_(allocator), program_(std::move(program)), graph_(std::move(graph)), frames_(count) {
        auto& descriptor_properties = descriptor_properties_;
        auto& limits = limits_;
        auto& arguments = arguments_;
        const auto& stored_graph = graph_;
        const auto& stored_program = program_;
        if (count == 0)
            throw graph_error{"descriptor table requires a live graph pass and frame slots"};
        VkPhysicalDeviceProperties2 properties{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
            .pNext = &descriptor_properties};
        vkGetPhysicalDeviceProperties2(allocator_.get_physical_device(), &properties);
        limits = properties.properties.limits;
        const auto& node = stored_graph->passes()[stored_graph->resolve(pass)];
        const auto point = stored_program->bind_point();
        if ((point == VK_PIPELINE_BIND_POINT_COMPUTE && node.kind != pass_kind::compute) ||
            (point == VK_PIPELINE_BIND_POINT_GRAPHICS && node.kind != pass_kind::graphics))
            throw graph_error{"shader pipeline does not match its graph pass kind"};
        for (const auto& input : inputs) for (const auto& argument : input.arguments()) {
            auto found = std::ranges::find_if(arguments, [&](const shader_argument& current) {
                return current.binding.info.set == argument.binding.info.set && current.binding.info.binding == argument.binding.info.binding &&
                    (current.binding.info.kind == resource_kind::push_constant) == (argument.binding.info.kind == resource_kind::push_constant);
            });
            if (found == arguments.end()) arguments.push_back(argument);
            else {
                if (!std::ranges::equal(found->array_elements, argument.array_elements, render_graph::same_argument))
                    throw graph_error{"shader stages assign different resources to a shared descriptor binding"};
                found->binding.stages |= argument.binding.stages;
                found->binding.info.access = found->binding.info.access | argument.binding.info.access;
            }
        }
        if (arguments.size() != stored_program->bindings().size()) throw graph_error{"shader arguments do not cover the program interface"};
        for (const auto& binding : stored_program->bindings()) {
            const auto found = std::ranges::find_if(arguments, [&](const shader_argument& current) {
                auto schema = current.binding;
                if (schema.info.count == std::dynamic_extent) schema.info.count = binding.info.count;
                return schema == binding;
            });
            if (found == arguments.end() || found->array_elements.size() != binding.info.count)
                throw graph_error{"shader arguments do not match the pipeline binding schema"};
            found->binding = binding;
            for (const auto& value : found->array_elements) {
                if (const auto* image = std::get_if<shader_image_binding>(&value)) {
                    if (binding.info.kind == resource_kind::combined_image_sampler && !image->sampler)
                        throw graph_error{"combined image argument requires a sampler reference"};
                    if (binding.info.kind != resource_kind::combined_image_sampler && image->sampler)
                        throw graph_error{"separate image bindings must not carry a sampler reference"};
                    if (image->sampler) stored_graph->validate(image->sampler);
                    render_graph::validate_argument_use(*stored_graph, node, binding, image->view.image.key(), image->view.range);
                    const auto& desc = std::get<image_desc>(stored_graph->resources()[stored_graph->resolve(image->view.image.key())].description);
                    if (binding.info.multisampled != (desc.samples != VK_SAMPLE_COUNT_1_BIT) ||
                        (binding.info.dimension == image_dimension::d1 && desc.type != VK_IMAGE_TYPE_1D) ||
                        (binding.info.dimension == image_dimension::d2 && desc.type != VK_IMAGE_TYPE_2D) ||
                        (binding.info.dimension == image_dimension::d3 && desc.type != VK_IMAGE_TYPE_3D) ||
                        (binding.info.dimension == image_dimension::cube && !(desc.flags & VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT)))
                        throw graph_error{"shader image dimension or sample count does not match its resource"};
                } else if (const auto* buffer = std::get_if<shader_buffer_binding>(&value)) {
                    render_graph::validate_argument_use(*stored_graph, node, binding, buffer->resource, buffer->range);
                    const bool uniform = binding.info.kind == resource_kind::uniform_buffer;
                    const auto alignment = uniform ? limits.minUniformBufferOffsetAlignment : limits.minStorageBufferOffsetAlignment;
                    const auto max_range = uniform ? limits.maxUniformBufferRange : limits.maxStorageBufferRange;
                    if (buffer->range.offset % alignment != 0)
                        throw graph_error{std::format("buffer resource {} at set {} binding {} has offset {}; device requires {}-byte alignment",
                            buffer->resource.index, binding.info.set, binding.info.binding,
                            buffer->range.offset, alignment)};
                    if (buffer->range.size > max_range)
                        throw graph_error{std::format("buffer descriptor range {} exceeds device limit {}", buffer->range.size, max_range)};
                    if (binding.info.kind == resource_kind::uniform_buffer && buffer->range.size < binding.element_size)
                        throw graph_error{"uniform buffer is smaller than its generated layout"};
                } else if (const auto* sampler = std::get_if<sampler_ref>(&value)) {
                    stored_graph->validate(*sampler);
                } else if (const auto* parameters = std::get_if<shader_parameter_data>(&value)) {
                    if (parameters->bytes.size() != binding.element_size) throw graph_error{"shader parameter byte count does not match its generated layout"};
                }
            }
        }
        allocate();
}

std::size_t descriptor_table::descriptor_size(resource_kind kind) const {
        switch (kind) {
        case resource_kind::sampled_image: return descriptor_properties_.sampledImageDescriptorSize;
        case resource_kind::storage_image: return descriptor_properties_.storageImageDescriptorSize;
        case resource_kind::combined_image_sampler: return descriptor_properties_.combinedImageSamplerDescriptorSize;
        case resource_kind::sampler: return descriptor_properties_.samplerDescriptorSize;
        case resource_kind::uniform_buffer: return descriptor_properties_.uniformBufferDescriptorSize;
        case resource_kind::storage_buffer: return descriptor_properties_.storageBufferDescriptorSize;
        case resource_kind::push_constant: std::unreachable();
        }
        std::unreachable();
}

void descriptor_table::allocate() {
        const auto& program = program_;
        const auto& graph = graph_;
        const auto& allocator = allocator_;
        auto& arguments = arguments_;
        auto& elements = elements_;
        auto& dependencies = dependencies_;
        auto& set_offsets = set_offsets_;
        auto& buffer_indices = buffer_indices_;
        const auto& descriptor_properties = descriptor_properties_;
        const auto& limits = limits_;
        auto& frames = frames_;
        VkDeviceSize descriptor_bytes{};
        const auto layouts = program->set_layouts();
        set_offsets.reserve(layouts.size());
        buffer_indices.resize(layouts.size(), 0);
        for (const auto layout : layouts) {
            descriptor_bytes = render_graph::align_memory(descriptor_bytes, descriptor_properties.descriptorBufferOffsetAlignment);
            set_offsets.push_back(descriptor_bytes);
            VkDeviceSize size;
            vk::getDescriptorSetLayoutSizeEXT(allocator.get_device(), layout, &size);
            descriptor_bytes += size;
        }

        VkDeviceSize uniform_size{};
        for (std::size_t argument = 0; argument < arguments.size(); ++argument) {
            const auto& entry = arguments[argument];
            const auto& info = entry.binding.info;
            if (info.kind == resource_kind::push_constant) continue;
            if (info.kind == resource_kind::combined_image_sampler && info.count > 1 &&
                !descriptor_properties.combinedImageSamplerDescriptorSingleArray)
                throw graph_error{"RDG requires combined image sampler descriptors in a single array"};
            VkDeviceSize binding_offset;
            vk::getDescriptorSetLayoutBindingOffsetEXT(allocator.get_device(), layouts[info.set], info.binding, &binding_offset);
            const auto stride = this->descriptor_size(info.kind);
            for (std::uint32_t index = 0; index < entry.array_elements.size(); ++index) {
                descriptor_element element{.argument = argument, .index = index,
                    .descriptor_offset = set_offsets[info.set] + binding_offset + index * stride, .descriptor_size = stride};
                if (const auto* parameters = std::get_if<shader_parameter_data>(&entry.array_elements[index])) {
                    uniform_size = render_graph::align_memory(uniform_size, limits.minUniformBufferOffsetAlignment);
                    element.uniform_offset = uniform_size;
                    uniform_size += parameters->bytes.size();
                }
                elements.push_back(element);
                const auto descriptor = elements.size() - 1;
                std::visit(mo_yanxi::overload{
                    [&](const shader_image_binding& image) {
                        dependencies[graph->resolve(image.view.image.key())].push_back(descriptor);
                        if (image.sampler) dependencies[graph->resources().size() + image.sampler.index()].push_back(descriptor);
                    },
                    [&](const shader_buffer_binding& buffer) { dependencies[graph->resolve(buffer.resource)].push_back(descriptor); },
                    [&](sampler_ref sampler) { dependencies[graph->resources().size() + sampler.index()].push_back(descriptor); },
                    [](const shader_parameter_data&) {}
                }, entry.array_elements[index]);
            }
        }
        for (auto& frame : frames) {
            if (descriptor_bytes) {
                frame.descriptor_buffer = vk::buffer{allocator, VkBufferCreateInfo{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                    .size = descriptor_bytes, .usage = VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT |
                        VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT},
                    VmaAllocationCreateInfo{.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT,
                        .requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT}};
                VmaAllocationInfo allocation;
                vmaGetAllocationInfo(allocator, frame.descriptor_buffer.get_allocation(), &allocation);
                frame.descriptor_data = static_cast<std::byte*>(allocation.pMappedData);
            }
            if (uniform_size) {
                frame.uniforms = vk::buffer{allocator, VkBufferCreateInfo{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                    .size = uniform_size, .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT},
                    VmaAllocationCreateInfo{.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT, .usage = VMA_MEMORY_USAGE_CPU_TO_GPU}};
                VmaAllocationInfo allocation;
                vmaGetAllocationInfo(allocator, frame.uniforms.get_allocation(), &allocation);
                frame.mapped = static_cast<std::byte*>(allocation.pMappedData);
            }
            frame.descriptors.resize(elements.size());
            frame.dirty.reserve(elements.size());
            frame.dirty_flags.resize(elements.size());
            for (std::size_t i = 0; i < elements.size(); ++i) frame.mark(i, 3);
        }
}

const shader_program& descriptor_table::program() const noexcept { return *program_; }

void descriptor_table::set_parameters(shader_binding binding, std::span<const std::byte> bytes, std::uint32_t element) {
    const auto found = std::ranges::find_if(arguments_, [&](const shader_argument& argument) {
        auto schema = argument.binding;
        schema.stages = 0;
        return schema == binding;
    });
    if (found == arguments_.end() || element >= found->array_elements.size() || bytes.size() != binding.element_size)
        throw graph_error{"parameter update does not match a binding in this table"};
    auto& destination = std::get<shader_parameter_data>(found->array_elements[element]).bytes;
    if (std::ranges::equal(bytes, destination)) return;
    std::ranges::copy(bytes, destination.begin());
    const auto argument = static_cast<std::size_t>(found - arguments_.begin());
    for (std::size_t i = 0; i < elements_.size(); ++i)
        if (elements_[i].argument == argument && elements_[i].index == element)
            for (auto& frame : frames_) frame.mark(i, 1);
}

void descriptor_table::prepare(const recording_frame& frame, graph_resources& resources) {
    auto& slot = frames_.at(frame.slot().value);
    if (std::addressof(resources.graph()) != graph_.get()) throw graph_error{"descriptor table and resources belong to different graphs"};
    if (slot.resources != &resources)
        for (std::size_t i = 0; i < elements_.size(); ++i) slot.mark(i, 3);
    for (const auto changed : resources.changed_bindings(frame.slot())) {
        const auto found = dependencies_.find(changed);
        if (found != dependencies_.end()) for (const auto element : found->second) slot.mark(element, 3);
    }
    bool uniforms_changed{};
    bool descriptors_changed{};
    for (const auto i : slot.dirty) {
        const auto& element = elements_[i];
        const auto& argument = arguments_[element.argument];
        resolved_descriptor descriptor;
        std::visit(mo_yanxi::overload{
            [&](const shader_image_binding& image) {
                descriptor.image = {image.sampler ? resources.sampler(frame, image.sampler) : VK_NULL_HANDLE,
                    resources.prepare_view(frame, image.view, render_graph::shader_view_type(argument.binding.info)),
                    argument.binding.info.kind == resource_kind::storage_image ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            },
            [&](const shader_buffer_binding& buffer) {
                const auto physical = resources.buffer(frame.slot(), buffer.resource, buffer.range);
                descriptor.buffer.address = physical.address + physical.offset;
                descriptor.buffer.range = physical.size;
            },
            [&](sampler_ref sampler) { descriptor.image.sampler = resources.sampler(frame, sampler); },
            [&](const shader_parameter_data& parameters) {
                const auto& bytes = parameters.bytes;
                descriptor.buffer.address = slot.uniforms.get_address() + element.uniform_offset;
                descriptor.buffer.range = bytes.size();
                std::memcpy(slot.mapped + element.uniform_offset, bytes.data(), bytes.size());
                uniforms_changed = true;
            }
        }, argument.array_elements[element.index]);
        if ((slot.dirty_flags[i] & 2) || slot.descriptors[i] != descriptor) {
            VkDescriptorGetInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
                .type = render_graph::descriptor_type(argument.binding.info.kind)};
            switch (argument.binding.info.kind) {
            case resource_kind::sampled_image: info.data.pSampledImage = &descriptor.image; break;
            case resource_kind::storage_image: info.data.pStorageImage = &descriptor.image; break;
            case resource_kind::combined_image_sampler: info.data.pCombinedImageSampler = &descriptor.image; break;
            case resource_kind::sampler: info.data.pSampler = &descriptor.image.sampler; break;
            case resource_kind::uniform_buffer: info.data.pUniformBuffer = &descriptor.buffer; break;
            case resource_kind::storage_buffer: info.data.pStorageBuffer = &descriptor.buffer; break;
            case resource_kind::push_constant: std::unreachable();
            }
            vk::getDescriptorEXT(allocator_.get_device(), &info, element.descriptor_size,
                slot.descriptor_data + element.descriptor_offset);
            slot.descriptors[i] = descriptor;
            descriptors_changed = true;
        }
    }
    if (uniforms_changed) slot.uniforms.flush();
    if (descriptors_changed) slot.descriptor_buffer.flush();
    for (auto i : slot.dirty) slot.dirty_flags[i] = 0;
    slot.dirty.clear();
    slot.resources = &resources;
    slot.prepared_serial = frame.serial();
}

void descriptor_table::bind(VkCommandBuffer command, const recording_frame& frame) const {
    const auto& slot = frames_.at(frame.slot().value);
    assert(slot.prepared_serial == frame.serial());
    const auto& program = *program_;
    vkCmdBindPipeline(command, program.bind_point(), program.pipeline());
    if (!elements_.empty()) {
        const VkDescriptorBufferBindingInfoEXT binding{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_INFO_EXT,
            .address = slot.descriptor_buffer.get_address(),
            .usage = VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT | VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT};
        vk::cmd::bindDescriptorBuffersEXT(command, 1, &binding);
        vk::cmd::setDescriptorBufferOffsetsEXT(command, program.bind_point(), program.layout(), 0,
            static_cast<std::uint32_t>(set_offsets_.size()), buffer_indices_.data(), set_offsets_.data());
    }
    for (const auto& argument : arguments_) {
        if (argument.binding.info.kind != resource_kind::push_constant) continue;
        const auto& bytes = std::get<shader_parameter_data>(argument.array_elements.front()).bytes;
        vkCmdPushConstants(command, program.layout(), argument.binding.stages, 0, static_cast<std::uint32_t>(bytes.size()), bytes.data());
    }
}

}
