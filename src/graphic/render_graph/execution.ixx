module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.execution;
import mo_yanxi.vk.diagnostics;
import std;
export import mo_yanxi.graphic.render_graph.descriptors;
import mo_yanxi.vk;
import mo_yanxi.vk.util;

export namespace mo_yanxi::graphic::render_graph {

class graph_execution;

class pass_commands {
    friend graph_execution;
    graph_resources& resources_;
    const recording_frame& frame_;
    const pass_record& pass_;
    VkCommandBuffer command_;
    pass_commands(graph_resources& resources, const recording_frame& frame, const pass_record& pass, VkCommandBuffer command)
        : resources_(resources), frame_(frame), pass_(pass), command_(command) {}
public:
    [[nodiscard]] VkCommandBuffer command() const noexcept { return command_; }
    [[nodiscard]] VkImage image(image_view view, resource_access access, VkImageLayout layout) const;
    [[nodiscard]] vk::buffer_range buffer(resource_key key, buffer_range range, resource_access access, VkAccessFlags2 mask) const;
    [[nodiscard]] const image_desc& description(image_ref image) const;
};

class compute_encoder {
    friend graph_execution;
    pass_commands commands_;
    std::array<std::uint32_t, 3> workgroup_;
    compute_encoder(pass_commands commands, std::array<std::uint32_t, 3> workgroup) : commands_(commands), workgroup_(workgroup) {}
public:
    void dispatch(std::uint32_t x, std::uint32_t y = 1, std::uint32_t z = 1) const noexcept {
        vk::diagnostics::label_scope operation_label{commands_.command(), [] { return "Dispatch"; }};
        vkCmdDispatch(commands_.command(), x, y, z);
    }
    void dispatch_threads(std::uint32_t x, std::uint32_t y = 1, std::uint32_t z = 1) const noexcept {
        this->dispatch(x / workgroup_[0] + (x % workgroup_[0] != 0),
            y / workgroup_[1] + (y % workgroup_[1] != 0), z / workgroup_[2] + (z % workgroup_[2] != 0));
    }
    void dispatch_indirect(buffer_view<VkDispatchIndirectCommand> arguments) const {
        if (arguments.range.size != sizeof(VkDispatchIndirectCommand)) throw graph_error{"dispatch indirect requires one command"};
        const auto buffer = commands_.buffer(arguments.buffer.key(), arguments.range, resource_access::read, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT);
        vk::diagnostics::label_scope operation_label{commands_.command(), [] { return "DispatchIndirect"; }};
        vkCmdDispatchIndirect(commands_.command(), buffer.buffer, buffer.offset);
    }
};

class graphics_encoder {
    friend graph_execution;
    pass_commands commands_;
    explicit graphics_encoder(pass_commands commands) : commands_(commands) {}
public:
    void draw(std::uint32_t vertices, std::uint32_t instances = 1, std::uint32_t first_vertex = 0, std::uint32_t first_instance = 0) const noexcept {
        vk::diagnostics::label_scope operation_label{commands_.command(), [] { return "Draw"; }};
        vkCmdDraw(commands_.command(), vertices, instances, first_vertex, first_instance);
    }
    void draw_indirect(buffer_view<VkDrawIndirectCommand> arguments) const {
        const auto buffer = commands_.buffer(arguments.buffer.key(), arguments.range, resource_access::read, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT);
        const auto count = buffer.size / sizeof(VkDrawIndirectCommand);
        if (count > std::numeric_limits<std::uint32_t>::max()) throw graph_error{"indirect draw count exceeds uint32 capacity"};
        vk::diagnostics::label_scope operation_label{commands_.command(), [] { return "DrawIndirect"; }};
        vkCmdDrawIndirect(commands_.command(), buffer.buffer, buffer.offset, static_cast<std::uint32_t>(count), sizeof(VkDrawIndirectCommand));
    }
    template<class T>
    void vertex_buffer(std::uint32_t binding, buffer_view<T> view) const {
        const auto buffer = commands_.buffer(view.buffer.key(), view.range, resource_access::read, VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT);
        ::vkCmdBindVertexBuffers(commands_.command(), binding, 1, &buffer.buffer, &buffer.offset);
    }
    template<class T> requires (std::same_as<T, std::uint16_t> || std::same_as<T, std::uint32_t>)
    void index_buffer(buffer_view<T> view) const {
        const auto buffer = commands_.buffer(view.buffer.key(), view.range, resource_access::read, VK_ACCESS_2_INDEX_READ_BIT);
        ::vkCmdBindIndexBuffer(commands_.command(), buffer.buffer, buffer.offset, sizeof(T) == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
    }
    void draw_indexed(std::uint32_t indices, std::uint32_t instances = 1, std::uint32_t first_index = 0,
        std::int32_t vertex_offset = 0, std::uint32_t first_instance = 0) const noexcept {
        vk::diagnostics::label_scope operation_label{commands_.command(), [] { return "DrawIndexed"; }};
        vkCmdDrawIndexed(commands_.command(), indices, instances, first_index, vertex_offset, first_instance);
    }
    void scissor(VkRect2D area) const noexcept { vkCmdSetScissor(commands_.command(), 0, 1, &area); }
};

class transfer_encoder {
    friend graph_execution;
    pass_commands commands_;
    explicit transfer_encoder(pass_commands commands) : commands_(commands) {}
public:
    template<class T>
    void fill(buffer_view<T> view, std::uint32_t value) const {
        if (view.range.offset % 4 != 0 || view.range.size % 4 != 0) throw graph_error{"buffer fill requires four-byte-aligned ranges"};
        const auto buffer = commands_.buffer(view.buffer.key(), view.range, resource_access::write, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vk::diagnostics::label_scope operation_label{commands_.command(), [] { return "FillBuffer"; }};
        ::vkCmdFillBuffer(commands_.command(), buffer.buffer, buffer.offset, buffer.size, value);
    }
    template<class T>
    void copy(buffer_view<T> source, buffer_view<T> destination) const {
        if (source.range.size != destination.range.size) throw graph_error{"buffer copy ranges must have equal sizes"};
        const auto src = commands_.buffer(source.buffer.key(), source.range, resource_access::read, VK_ACCESS_2_TRANSFER_READ_BIT);
        const auto dst = commands_.buffer(destination.buffer.key(), destination.range, resource_access::write, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkBufferCopy region{src.offset, dst.offset, src.size};
        vk::diagnostics::label_scope operation_label{commands_.command(), [] { return "CopyBuffer"; }};
        ::vkCmdCopyBuffer(commands_.command(), src.buffer, dst.buffer, 1, &region);
    }
    void clear(image_view image, VkClearColorValue value) const {
        const auto handle = commands_.image(image, resource_access::write, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const auto range = image.range.vulkan();
        vk::diagnostics::label_scope operation_label{commands_.command(), [] { return "ClearColorImage"; }};
        vkCmdClearColorImage(commands_.command(), handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &range);
    }
    template<class T>
    void copy_to_buffer(image_view source, buffer_view<T> destination) const {
        const auto image = commands_.image(source, resource_access::read, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        const auto buffer = commands_.buffer(destination.buffer.key(), destination.range, resource_access::write, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const auto& desc = commands_.description(source.image);
        if (source.range.mip_count != 1) throw graph_error{"image readback requires one mip level"};
        const VkExtent3D extent{std::max(1u, desc.extent.width >> source.range.first_mip),
            std::max(1u, desc.extent.height >> source.range.first_mip), std::max(1u, desc.extent.depth >> source.range.first_mip)};
        const auto pixel_size = vk::get_format_size(desc.format);
        if (pixel_size == 0) throw graph_error{"image readback requires a format with a known texel size"};
        if (VkDeviceSize(extent.width) * extent.height * extent.depth * source.range.layer_count * pixel_size != buffer.size)
            throw graph_error{"image readback buffer size does not match the selected subresource"};
        const VkBufferImageCopy region{.bufferOffset = buffer.offset,
            .imageSubresource = {source.range.aspects, source.range.first_mip, source.range.first_layer, source.range.layer_count}, .imageExtent = extent};
        vk::diagnostics::label_scope operation_label{commands_.command(), [] { return "CopyImageToBuffer"; }};
        ::vkCmdCopyImageToBuffer(commands_.command(), image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer.buffer, 1, &region);
    }
};

class native_encoder {
    friend graph_execution;
    pass_commands commands_;
    explicit native_encoder(pass_commands commands) : commands_(commands) {}
public:
    [[nodiscard]] VkCommandBuffer command_buffer() const noexcept { return commands_.command(); }
    [[nodiscard]] VkImage image(image_view view, resource_access access, VkImageLayout layout) const { return commands_.image(view, access, layout); }
    template<class T>
    [[nodiscard]] vk::buffer_range buffer(buffer_view<T> view, resource_access access, VkAccessFlags2 mask) const {
        return commands_.buffer(view.buffer.key(), view.range, access, mask);
    }
};

struct color_attachment {
    image_view view;
    VkAttachmentLoadOp load{VK_ATTACHMENT_LOAD_OP_DONT_CARE};
    VkClearColorValue clear{};
};
struct depth_attachment {
    image_view view{};
    VkAttachmentLoadOp load{VK_ATTACHMENT_LOAD_OP_CLEAR};
    VkClearDepthStencilValue clear{1.f, 0};
    [[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(view); }
};
struct rendering_scope {
    VkExtent2D extent;
    std::vector<color_attachment> colors;
    depth_attachment depth{};
    std::uint32_t layers{1};
};

class graph_execution {
    struct uninstalled_record {};
    struct compute_record {
        descriptor_table descriptors;
        std::move_only_function<void(compute_encoder&) const> record;
    };
    struct graphics_record {
        descriptor_table descriptors;
        rendering_scope scope;
        std::move_only_function<void(graphics_encoder&) const> record;
    };
    struct transfer_record { std::move_only_function<void(transfer_encoder&) const> record; };
    struct native_record { std::move_only_function<void(native_encoder&) const> record; };
    using pass_implementation = std::variant<uninstalled_record, compute_record, graphics_record, transfer_record, native_record>;

    vk::allocator_usage allocator_;
    [[no_unique_address]] vk::diagnostics::label_dispatch gpu_labels_;
    mo_yanxi::referenced_ptr<compiled_graph> graph_;
    std::uint32_t frames_;
    graph_resources resources_;
    std::vector<pass_implementation> passes_;
    bool sealed_{};
    void check(pass_ref pass, pass_kind kind) const;
    descriptor_table& parameters_for(pass_ref pass);
public:
    graph_execution(vk::allocator_usage allocator, referenced_ptr<compiled_graph> graph, std::uint32_t frames);
    ~graph_execution() = default;
    graph_execution(const graph_execution&) = delete;
    graph_execution& operator=(const graph_execution&) = delete;
    [[nodiscard]] graph_resources& resources() noexcept;
    descriptor_table& compute(pass_ref pass, mo_yanxi::referenced_ptr<const shader_program> program, std::span<const shader_argument_set> arguments,
        std::move_only_function<void(compute_encoder&) const> record);
    descriptor_table& graphics(pass_ref pass, mo_yanxi::referenced_ptr<const shader_program> program, std::span<const shader_argument_set> arguments,
        rendering_scope rendering, std::move_only_function<void(graphics_encoder&) const> record);
    void transfer(pass_ref pass, std::move_only_function<void(transfer_encoder&) const> record);
    void native(pass_ref pass, std::move_only_function<void(native_encoder&) const> record);
    template<class Binding>
        requires (Binding::info.kind == resource_kind::uniform_buffer || Binding::info.kind == resource_kind::push_constant)
    void parameters(pass_ref pass, const shader_builder::parameter_block<typename Binding::element_layout>& value,
        std::uint32_t element = 0) {
        this->parameters_for(pass).parameters<Binding>(value, element);
    }
    void seal();
    void record(const recording_frame& frame, VkCommandBuffer command);
};

}
