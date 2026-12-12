module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.descriptors;
import std;
export import mo_yanxi.graphic.render_graph.device;
export import mo_yanxi.graphic.render_graph.program;
import mo_yanxi.vk;
import mo_yanxi.vk.util;

export namespace mo_yanxi::graphic::render_graph {

struct descriptor_element {
    std::size_t argument;
    std::uint32_t index;
    VkDeviceSize uniform_offset{};
    VkDeviceSize descriptor_offset;
    std::size_t descriptor_size;
};

struct resolved_descriptor {
    VkDescriptorImageInfo image{};
    VkDescriptorAddressInfoEXT buffer{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT};
    friend bool operator==(const resolved_descriptor& a, const resolved_descriptor& b) noexcept {
        return a.image.imageView == b.image.imageView && a.image.sampler == b.image.sampler && a.image.imageLayout == b.image.imageLayout &&
            a.buffer.address == b.buffer.address && a.buffer.range == b.buffer.range;
    }
};

struct descriptor_frame {
    vk::buffer descriptor_buffer;
    std::byte* descriptor_data{};
    vk::buffer uniforms;
    std::byte* mapped{};
    std::vector<resolved_descriptor> descriptors;
    std::uint64_t prepared_serial{};
    std::vector<std::size_t> dirty;
    std::vector<std::uint8_t> dirty_flags;
    const graph_resources* resources{};
    void mark(std::size_t index, std::uint8_t flags) {
        if (!dirty_flags[index]) dirty.push_back(index);
        dirty_flags[index] |= flags;
    }
};

class descriptor_table {
    vk::allocator_usage allocator_;
    mo_yanxi::referenced_ptr<const shader_program> program_;
    mo_yanxi::referenced_ptr<const compiled_graph> graph_;
    std::vector<shader_argument> arguments_;
    std::vector<descriptor_element> elements_;
    std::unordered_map<std::size_t, std::vector<std::size_t>> dependencies_;
    std::vector<VkDeviceSize> set_offsets_;
    std::vector<std::uint32_t> buffer_indices_;
    VkPhysicalDeviceDescriptorBufferPropertiesEXT descriptor_properties_{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_PROPERTIES_EXT};
    std::vector<descriptor_frame> frames_;
    VkPhysicalDeviceLimits limits_;
    [[nodiscard]] std::size_t descriptor_size(resource_kind kind) const;
    void allocate();
    void set_parameters(shader_binding binding, std::span<const std::byte> bytes, std::uint32_t element);
public:
    descriptor_table(vk::allocator_usage allocator, mo_yanxi::referenced_ptr<const shader_program> program,
        mo_yanxi::referenced_ptr<const compiled_graph> graph, pass_ref pass, std::span<const shader_argument_set> arguments,
        std::uint32_t frame_count);
    ~descriptor_table() = default;
    descriptor_table(const descriptor_table&) = delete;
    descriptor_table& operator=(const descriptor_table&) = delete;
    descriptor_table(descriptor_table&&) noexcept = default;
    descriptor_table& operator=(descriptor_table&&) noexcept = default;
    template<class Binding>
        requires (Binding::info.kind == resource_kind::uniform_buffer || Binding::info.kind == resource_kind::push_constant)
    void parameters(const shader_builder::parameter_block<typename Binding::element_layout>& value, std::uint32_t element = 0) {
        this->set_parameters(render_graph::describe_binding<Binding>(0), value.bytes(), element);
    }
    void prepare(const recording_frame& frame, graph_resources& resources);
    void bind(VkCommandBuffer command, const recording_frame& frame) const;
    [[nodiscard]] const shader_program& program() const noexcept;
};

}
