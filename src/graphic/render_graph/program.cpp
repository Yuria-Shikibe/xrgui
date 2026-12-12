module;
#include <vulkan/vulkan.h>

module mo_yanxi.graphic.render_graph.program;
import std;
import mo_yanxi.vk;
import mo_yanxi.vk.util;

namespace mo_yanxi::graphic::render_graph {

shader_program_storage::shader_program_storage(VkDevice device, std::span<const shader_definition* const> shaders, optional_raster_state raster,
        std::span<const descriptor_capacity> capacities) : device(device),
        point(raster ? VK_PIPELINE_BIND_POINT_GRAPHICS : VK_PIPELINE_BIND_POINT_COMPUTE), raster(std::move(raster)) {
        for (const auto* shader : shaders) {
            for (const auto& binding : shader->schema().bindings) {
                auto found = std::ranges::find_if(bindings, [&](const shader_binding& current) {
                    return current.info.set == binding.info.set && current.info.binding == binding.info.binding &&
                        (current.info.kind == resource_kind::push_constant) == (binding.info.kind == resource_kind::push_constant);
                });
                if (found == bindings.end()) bindings.push_back(binding);
                else {
                    auto expected = *found;
                    expected.info.access = binding.info.access;
                    expected.stages = binding.stages;
                    if (expected != binding) throw graph_error{"shader stages disagree on a shared binding layout"};
                    found->info.access = found->info.access | binding.info.access;
                    found->stages |= binding.stages;
                }
            }
            if (shader->stage().stage() == VK_SHADER_STAGE_COMPUTE_BIT) {
                for (std::size_t i = 0; i < 3; ++i) {
                    if (shader->schema().workgroup_size[i] == 0 || shader->schema().workgroup_size[i] > std::numeric_limits<std::uint32_t>::max())
                        throw graph_error{"compute workgroup dimensions must be positive uint32 values"};
                    workgroup[i] = static_cast<std::uint32_t>(shader->schema().workgroup_size[i]);
                }
            }
        }
        for (auto& binding : bindings) {
            if (binding.info.count != std::dynamic_extent) continue;
            const auto capacity = std::ranges::find_if(capacities, [&](const descriptor_capacity& value) {
                return value.set == binding.info.set && value.binding == binding.info.binding;
            });
            if (capacity == capacities.end() || capacity->count == 0)
                throw graph_error{"runtime descriptor arrays require an explicit positive capacity"};
            binding.info.count = capacity->count;
        }
    }
shader_program_storage::~shader_program_storage() {
        if (pipeline) vkDestroyPipeline(device, pipeline, nullptr);
        if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
        for (const auto set : sets) vkDestroyDescriptorSetLayout(device, set, nullptr);
    }
void shader_program_storage::create_layout() {
        std::vector<VkPushConstantRange> constants;
        std::uint32_t set_count{};
        for (const auto& binding : bindings) {
            if (binding.info.kind == resource_kind::push_constant) {
                if (binding.element_size == 0 || binding.element_size % 4 != 0 || binding.element_size > std::numeric_limits<std::uint32_t>::max())
                    throw graph_error{"push constant layout must have a positive four-byte-aligned size"};
                constants.push_back({binding.stages, 0, static_cast<std::uint32_t>(binding.element_size)});
            } else set_count = std::max(set_count, binding.info.set + 1);
        }
        sets.reserve(set_count);
        for (std::uint32_t set = 0; set < set_count; ++set) {
            std::vector<VkDescriptorSetLayoutBinding> layout_bindings;
            for (const auto& binding : bindings) {
                if (binding.info.kind == resource_kind::push_constant || binding.info.set != set) continue;
                if (binding.info.count == 0 || binding.info.count > std::numeric_limits<std::uint32_t>::max())
                    throw graph_error{"descriptor count must be a positive uint32 value"};
                layout_bindings.push_back({binding.info.binding, render_graph::descriptor_type(binding.info.kind),
                    static_cast<std::uint32_t>(binding.info.count), binding.stages, nullptr});
            }
            const VkDescriptorSetLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT,
                .bindingCount = static_cast<std::uint32_t>(layout_bindings.size()), .pBindings = layout_bindings.data()};
            VkDescriptorSetLayout layout;
            if (const auto result = vkCreateDescriptorSetLayout(device, &info, nullptr, &layout); result != VK_SUCCESS)
                throw vk::vk_error{result, "create render graph descriptor set layout"};
            sets.push_back(layout);
        }
        const VkPipelineLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = static_cast<std::uint32_t>(sets.size()), .pSetLayouts = sets.data(),
            .pushConstantRangeCount = static_cast<std::uint32_t>(constants.size()), .pPushConstantRanges = constants.data()};
        if (const auto result = vkCreatePipelineLayout(device, &info, nullptr, &layout); result != VK_SUCCESS)
            throw vk::vk_error{result, "create render graph pipeline layout"};
    }
void shader_program_storage::create_pipeline(VkPipelineCache cache, std::span<const VkPipelineShaderStageCreateInfo> stages) {
        if (!raster) {
            const VkComputePipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                .flags = VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT,
                .stage = stages.front(), .layout = layout};
            if (const auto result = vkCreateComputePipelines(device, cache, 1, &info, nullptr, &pipeline); result != VK_SUCCESS)
                throw vk::vk_error{result, "create render graph compute pipeline"};
            return;
        }
        const auto& state = *raster;
        std::vector<VkFormat> formats;
        std::vector<VkPipelineColorBlendAttachmentState> blends;
        for (const auto& color : state.colors) {
            formats.push_back(color.format);
            blends.push_back({.blendEnable = color.blend != blend_mode::overwrite,
                .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
                .dstColorBlendFactor = color.blend == blend_mode::additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .colorBlendOp = VK_BLEND_OP_ADD,
                .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                .dstAlphaBlendFactor = color.blend == blend_mode::additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .alphaBlendOp = VK_BLEND_OP_ADD, .colorWriteMask = color.write_mask});
        }
        const VkPipelineRenderingCreateInfo rendering{.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
            .colorAttachmentCount = static_cast<std::uint32_t>(formats.size()), .pColorAttachmentFormats = formats.data(),
            .depthAttachmentFormat = state.depth_format};
        std::vector<VkVertexInputBindingDescription> vertices;
        std::vector<VkVertexInputAttributeDescription> attributes;
        for (const auto& binding : state.vertex_bindings) vertices.push_back({binding.binding, binding.stride, binding.rate});
        for (const auto& attribute : state.vertex_attributes) attributes.push_back({attribute.location, attribute.binding, attribute.format, attribute.offset});
        const VkPipelineVertexInputStateCreateInfo vertex{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = static_cast<std::uint32_t>(vertices.size()), .pVertexBindingDescriptions = vertices.data(),
            .vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size()), .pVertexAttributeDescriptions = attributes.data()};
        const VkPipelineInputAssemblyStateCreateInfo assembly{.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = state.topology};
        const VkPipelineViewportStateCreateInfo viewport{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1, .scissorCount = 1};
        const VkPipelineRasterizationStateCreateInfo rasterization{.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode = state.polygon_mode, .cullMode = state.cull_mode, .frontFace = state.front_face, .lineWidth = 1.f};
        const VkPipelineMultisampleStateCreateInfo multisample{.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = state.samples, .alphaToCoverageEnable = state.alpha_to_coverage};
        const VkPipelineDepthStencilStateCreateInfo depth{.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = state.depth_test, .depthWriteEnable = state.depth_write, .depthCompareOp = state.depth_compare};
        const VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = static_cast<std::uint32_t>(blends.size()), .pAttachments = blends.data()};
        constexpr std::array dynamic_states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        const VkPipelineDynamicStateCreateInfo dynamic{.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount = static_cast<std::uint32_t>(dynamic_states.size()), .pDynamicStates = dynamic_states.data()};
        const VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rendering,
            .flags = VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT,
            .stageCount = static_cast<std::uint32_t>(stages.size()), .pStages = stages.data(),
            .pVertexInputState = &vertex, .pInputAssemblyState = &assembly, .pViewportState = &viewport,
            .pRasterizationState = &rasterization, .pMultisampleState = &multisample, .pDepthStencilState = &depth,
            .pColorBlendState = &blend, .pDynamicState = &dynamic, .layout = layout};
        if (const auto result = vkCreateGraphicsPipelines(device, cache, 1, &info, nullptr, &pipeline); result != VK_SUCCESS)
            throw vk::vk_error{result, "create render graph graphics pipeline"};
}

shader_program::shader_program(VkDevice device, std::span<const shader_definition* const> shaders, optional_raster_state raster,
    std::span<const descriptor_capacity> capacities) : storage_(device, shaders, std::move(raster), capacities) {}
shader_program::~shader_program() = default;
VkDevice shader_program::device() const noexcept { return storage_.device; }
VkPipeline shader_program::pipeline() const noexcept { return storage_.pipeline; }
VkPipelineLayout shader_program::layout() const noexcept { return storage_.layout; }
VkPipelineBindPoint shader_program::bind_point() const noexcept { return storage_.point; }
std::span<const VkDescriptorSetLayout> shader_program::set_layouts() const noexcept { return storage_.sets; }
std::span<const shader_binding> shader_program::bindings() const noexcept { return storage_.bindings; }
std::array<std::uint32_t, 3> shader_program::workgroup_size() const noexcept { return storage_.workgroup; }
bool shader_program::is_graphics() const noexcept { return storage_.raster.has_value(); }
const raster_state& shader_program::raster() const {
    if (!storage_.raster) throw graph_error{"compute programs have no raster state"};
    return *storage_.raster;
}

shader_key::shader_key(const shader_definition& shader)
    : digest(shader.digest()), entry(shader.stage().entry()), stage(shader.stage().stage()),
      workgroup(shader.schema().workgroup_size), bindings(std::from_range, shader.schema().bindings),
      constants(shader.stage().specializations()) {}

mo_yanxi::referenced_ptr<const shader_program> pipeline_library::get(std::span<const shader_definition* const> sources,
    optional_raster_state raster, std::span<const descriptor_capacity> capacities) {
    std::vector<shader_key> keys;
    for (const auto* source : sources) {
        if (source->stage().device() != storage_.device) throw graph_error{"shader belongs to a different device"};
        keys.emplace_back(*source);
    }
    for (const auto& entry : storage_.pipelines) {
        if (entry.program->is_graphics() == raster.has_value() &&
            (!raster || entry.program->raster() == *raster) && std::ranges::equal(entry.capacities, capacities) &&
            entry.shaders == keys) return entry.program;
    }
    auto mutable_program = mo_yanxi::referenced_ptr<shader_program>{new shader_program{storage_.device, sources, std::move(raster), capacities}};
    mutable_program->storage_.create_layout();
    std::vector<vk::shader_stage_view> stages;
    for (const auto* source : sources) stages.push_back(source->stage());
    vk::with_native_stages(storage_.device, stages, [&](std::span<const VkPipelineShaderStageCreateInfo> native) {
        mutable_program->storage_.create_pipeline(storage_.cache, native);
    });
    mo_yanxi::referenced_ptr<const shader_program> program = std::move(mutable_program);
    storage_.pipelines.push_back({std::move(keys), {capacities.begin(), capacities.end()}, program});
    return program;
}

pipeline_library::pipeline_library(VkDevice device) : storage_{.device = device} {
    const VkPipelineCacheCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    if (const auto result = vkCreatePipelineCache(device, &info, nullptr, &storage_.cache); result != VK_SUCCESS)
        throw vk::vk_error{result, "create render graph pipeline cache"};
}
pipeline_library::~pipeline_library() { vkDestroyPipelineCache(storage_.device, storage_.cache, nullptr); }
mo_yanxi::referenced_ptr<const shader_program> pipeline_library::compute(const shader_definition& shader, std::span<const descriptor_capacity> capacities) {
    if (shader.stage().stage() != VK_SHADER_STAGE_COMPUTE_BIT) throw graph_error{"compute pipeline requires a compute entry point"};
    const auto* source = &shader;
    return get({&source, 1}, optional_raster_state{}, capacities);
}
mo_yanxi::referenced_ptr<const shader_program> pipeline_library::graphics(const shader_definition& vertex, const shader_definition& fragment,
    const raster_state& state, std::span<const descriptor_capacity> capacities) {
    if (vertex.stage().stage() != VK_SHADER_STAGE_VERTEX_BIT || fragment.stage().stage() != VK_SHADER_STAGE_FRAGMENT_BIT)
        throw graph_error{"graphics pipeline requires vertex and fragment entry points"};
    if (state.topology == VK_PRIMITIVE_TOPOLOGY_MAX_ENUM)
        throw graph_error{"graphics pipeline uses the reserved raster topology"};
    const std::array sources{&vertex, &fragment};
    return get(sources, state, capacities);
}
std::size_t pipeline_library::pipeline_count() const noexcept { return storage_.pipelines.size(); }

}
