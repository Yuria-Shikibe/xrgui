module;
#include <cassert>
#include <vulkan/vulkan.h>

module mo_yanxi.graphic.render_graph.execution;
import mo_yanxi.vk.diagnostics;
import std;
import mo_yanxi.utility;
import mo_yanxi.vk;
import mo_yanxi.vk.util;

namespace mo_yanxi::graphic::render_graph {

VkImage pass_commands::image(image_view view, resource_access access, VkImageLayout layout) const {
    const auto found = std::ranges::find_if(pass_.uses, [&](const resource_use& use) {
        const auto* range = std::get_if<image_range>(&use.range);
        return range && use.resource == view.image.key() && *range == view.range &&
            (use.access & access) == access && use.state.layout == layout;
    });
    if (found == pass_.uses.end()) throw graph_error{"image command is not declared by this pass"};
    return resources_.image(frame_.slot(), view.image);
}
vk::buffer_range pass_commands::buffer(resource_key key, buffer_range range, resource_access access, VkAccessFlags2 mask) const {
    const auto found = std::ranges::find_if(pass_.uses, [&](const resource_use& use) {
        const auto* bytes = std::get_if<buffer_range>(&use.range);
        return bytes && use.resource == key && *bytes == range && (use.access & access) == access &&
            (use.state.scope.access & mask) == mask;
    });
    if (found == pass_.uses.end()) throw graph_error{"buffer command is not declared by this pass"};
    return resources_.buffer(frame_.slot(), key, range);
}
const image_desc& pass_commands::description(image_ref image) const {
    if (image.key().graph != resources_.graph().identity()) throw graph_error{"image belongs to a different execution graph"};
    return std::get<image_desc>(resources_.graph().resources()[resources_.graph().resolve(image.key())].description);
}

graph_execution::graph_execution(vk::allocator_usage allocator, referenced_ptr<compiled_graph> graph, std::uint32_t frames)
    : allocator_(allocator), graph_(std::move(graph)), frames_(frames), resources_(allocator, graph_, frames), passes_(graph_->passes().size()) {}

void graph_execution::check(pass_ref pass, pass_kind kind) const {
    if (sealed_) throw graph_error{"a sealed execution graph cannot change pass implementations"};
    const auto index = graph_->resolve(pass);
    if (graph_->passes()[index].kind != kind)
        throw graph_error{"pass implementation does not match its graph declaration"};
    if (!std::holds_alternative<uninstalled_record>(passes_[index]))
        throw graph_error{"pass implementation assigned twice"};
}

graph_resources& graph_execution::resources() noexcept { return resources_; }
descriptor_table& graph_execution::parameters_for(pass_ref pass) {
    auto& entry = passes_[graph_->resolve(pass)];
    return std::visit(mo_yanxi::overload{
        [](compute_record& record) -> descriptor_table& { return record.descriptors; },
        [](graphics_record& record) -> descriptor_table& { return record.descriptors; },
        []<class T>(T&) -> descriptor_table& { throw graph_error{"parameter update requires an installed shader pass"}; }
    }, entry);
}
descriptor_table& graph_execution::compute(pass_ref pass, mo_yanxi::referenced_ptr<const shader_program> program,
    std::span<const shader_argument_set> arguments, std::move_only_function<void(compute_encoder&) const> record) {
    check(pass, pass_kind::compute);
    if (!record) throw graph_error{"compute pass requires a recording function"};
    auto& entry = passes_[graph_->resolve(pass)];
    entry.emplace<compute_record>(descriptor_table{allocator_, std::move(program), graph_, pass, arguments, frames_}, std::move(record));
    return std::get<compute_record>(entry).descriptors;
}
descriptor_table& graph_execution::graphics(pass_ref pass, mo_yanxi::referenced_ptr<const shader_program> program,
    std::span<const shader_argument_set> arguments, rendering_scope rendering, std::move_only_function<void(graphics_encoder&) const> record) {
    check(pass, pass_kind::graphics);
    if (!record || rendering.extent.width == 0 || rendering.extent.height == 0 || rendering.layers == 0)
        throw graph_error{"graphics pass requires a recording function and a nonempty rendering scope"};
    if (!program->is_graphics()) throw graph_error{"graphics pass requires a graphics pipeline"};
    const auto& raster = program->raster();
    if (raster.colors.size() != rendering.colors.size() || (raster.depth_format != VK_FORMAT_UNDEFINED) != static_cast<bool>(rendering.depth))
        throw graph_error{"rendering attachments do not match the graphics pipeline"};
    auto validate = [&](image_view view, VkFormat format, VkAttachmentLoadOp load, VkImageLayout layout) {
        if (view.image.key().graph != graph_->identity()) throw graph_error{"render attachment belongs to another graph"};
        const auto& desc = std::get<image_desc>(graph_->resources()[graph_->resolve(view.image.key())].description);
        if (desc.format != format || desc.samples != raster.samples || view.range.mip_count != 1 ||
            view.range.layer_count != rendering.layers || rendering.extent.width > std::max(1u, desc.extent.width >> view.range.first_mip) ||
            rendering.extent.height > std::max(1u, desc.extent.height >> view.range.first_mip))
            throw graph_error{"render attachment format, samples or extent does not match its rendering scope"};
        const auto required = load == VK_ATTACHMENT_LOAD_OP_LOAD ? resource_access::read_write : resource_access::write;
        const auto& uses = graph_->passes()[graph_->resolve(pass)].uses;
        if (!std::ranges::any_of(uses, [&](const resource_use& use) {
            const auto* range = std::get_if<image_range>(&use.range);
            return range && use.resource == view.image.key() && *range == view.range && (use.access & required) == required && use.state.layout == layout;
        })) throw graph_error{"render attachment access is not declared by its pass"};
    };
    for (std::size_t i = 0; i < rendering.colors.size(); ++i)
        validate(rendering.colors[i].view, raster.colors[i].format, rendering.colors[i].load, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (rendering.depth) validate(rendering.depth.view, raster.depth_format, rendering.depth.load, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    auto& entry = passes_[graph_->resolve(pass)];
    entry.emplace<graphics_record>(descriptor_table{allocator_, std::move(program), graph_, pass, arguments, frames_},
        std::move(rendering), std::move(record));
    return std::get<graphics_record>(entry).descriptors;
}
void graph_execution::transfer(pass_ref pass, std::move_only_function<void(transfer_encoder&) const> record) {
    check(pass, pass_kind::transfer);
    if (!record) throw graph_error{"transfer pass requires a recording function"};
    passes_[graph_->resolve(pass)].emplace<transfer_record>(transfer_record{std::move(record)});
}
void graph_execution::native(pass_ref pass, std::move_only_function<void(native_encoder&) const> record) {
    check(pass, pass_kind::native);
    if (!record) throw graph_error{"native pass requires a recording function"};
    passes_[graph_->resolve(pass)].emplace<native_record>(native_record{std::move(record)});
}
void graph_execution::seal() {
    if (sealed_) throw graph_error{"execution graph already sealed"};
    for (std::size_t i = 0; i < passes_.size(); ++i)
        if (std::holds_alternative<uninstalled_record>(passes_[i]))
            throw graph_error{std::format("pass '{}' has no implementation", graph_->passes()[i].name)};
    sealed_ = true;
}
void graph_execution::record(const recording_frame& frame, VkCommandBuffer command) {
    if (!sealed_) throw graph_error{"execution graph must be sealed before recording"};
    vk::diagnostics::recording_scope gpu_recording{gpu_labels_, [&] { return allocator_.get_device(); }, command, [] { return "Composition"; }};
    resources_.begin_recording(frame);
    try {
    for (auto& pass : passes_) std::visit(mo_yanxi::overload{
        [&](compute_record& record) { record.descriptors.prepare(frame, resources_); },
        [&](graphics_record& record) { record.descriptors.prepare(frame, resources_); },
        []<class T>(T&) {}
    }, pass);
    const auto& barriers = resources_.bake(frame);
    for (const auto index : graph_->order()) {
        vk::diagnostics::label_scope pass_label{command, [&]() -> const std::string& { return graph_->passes()[index].name; }};
        barriers.before[index].record(command);
        auto& pass = passes_[index];
        pass_commands commands{resources_, frame, graph_->passes()[index], command};
        std::visit(mo_yanxi::overload{
            [&](const compute_record& implementation) {
                implementation.descriptors.bind(command, frame);
                compute_encoder encoder{commands, implementation.descriptors.program().workgroup_size()};
                implementation.record(encoder);
            },
            [&](const graphics_record& implementation) {
                const auto& scope = implementation.scope;
                std::vector<VkRenderingAttachmentInfo> colors;
                for (const auto& color : scope.colors) colors.push_back({.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                    .imageView = resources_.prepare_view(frame, color.view, scope.layers == 1 ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_2D_ARRAY),
                    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = color.load,
                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .clearValue = {.color = color.clear}});
                VkRenderingAttachmentInfo depth{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
                if (scope.depth) depth = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                    .imageView = resources_.prepare_view(frame, scope.depth.view, scope.layers == 1 ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_2D_ARRAY),
                    .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, .loadOp = scope.depth.load,
                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .clearValue = {.depthStencil = scope.depth.clear}};
                const VkRenderingInfo info{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{0, 0}, scope.extent},
                    .layerCount = scope.layers, .colorAttachmentCount = static_cast<std::uint32_t>(colors.size()), .pColorAttachments = colors.data(),
                    .pDepthAttachment = scope.depth ? &depth : nullptr};
                vkCmdBeginRendering(command, &info);
                const VkViewport viewport{0.f, 0.f, float(scope.extent.width), float(scope.extent.height), 0.f, 1.f};
                const VkRect2D scissor{{0, 0}, scope.extent};
                vkCmdSetViewport(command, 0, 1, &viewport);
                vkCmdSetScissor(command, 0, 1, &scissor);
                implementation.descriptors.bind(command, frame);
                graphics_encoder encoder{commands};
                implementation.record(encoder);
                vkCmdEndRendering(command);
            },
            [&](const transfer_record& implementation) {
                transfer_encoder encoder{commands};
                implementation.record(encoder);
            },
            [&](const native_record& implementation) {
                native_encoder encoder{commands};
                implementation.record(encoder);
            },
            [](const uninstalled_record&) {
                std::unreachable();
            }
        }, pass);
    }
    barriers.after.record(command);
    } catch (...) {
        resources_.end_recording(frame, false);
        throw;
    }
    resources_.end_recording(frame, true);
}

}
