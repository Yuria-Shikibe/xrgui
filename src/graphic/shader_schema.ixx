module;
#include <vulkan/vulkan.h>
#include <cassert>
export module mo_yanxi.graphic.shader_schema;
import std;
export import mo_yanxi.shader_builder.types;
export namespace mo_yanxi::graphic {
template<class T, class Tuple>
inline constexpr bool contains_type = []<class... Elements>(std::type_identity<std::tuple<Elements...>>) {
    return (std::same_as<T, Elements> || ...);
}(std::type_identity<Tuple>{});

//TODO support more stage.
[[nodiscard]] constexpr VkShaderStageFlagBits vulkan_stage(shader_stage stage) noexcept {
    switch (stage) {
    case shader_stage::vertex: return VK_SHADER_STAGE_VERTEX_BIT;
    case shader_stage::fragment: return VK_SHADER_STAGE_FRAGMENT_BIT;
    case shader_stage::compute: return VK_SHADER_STAGE_COMPUTE_BIT;
    }

	assert(false);
    std::unreachable();
}

[[nodiscard]] constexpr VkPipelineStageFlags2 pipeline_stage(shader_stage stage) noexcept {
    switch (stage) {
    case shader_stage::vertex: return VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
    case shader_stage::fragment: return VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    case shader_stage::compute: return VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    }

	assert(false);
    std::unreachable();
}

[[nodiscard]] constexpr VkDescriptorType descriptor_type(resource_kind kind) {
	//TODO is exception here good?
    switch (kind) {
    case resource_kind::sampled_image: return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    case resource_kind::storage_image: return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    case resource_kind::combined_image_sampler: return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    case resource_kind::sampler: return VK_DESCRIPTOR_TYPE_SAMPLER;
    case resource_kind::uniform_buffer: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case resource_kind::storage_buffer: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    case resource_kind::push_constant: throw std::invalid_argument{"push constants are not descriptors"};
    }

	assert(false);
    std::unreachable();
}

struct shader_binding {
    shader_binding_info info;
    std::size_t element_size;
    std::size_t element_stride;
    VkShaderStageFlags stages;
    VkFormat image_format/*{VK_FORMAT_UNDEFINED}*/;

    friend bool operator==(const shader_binding&, const shader_binding&) = default;
};

template<class Binding>
[[nodiscard]] constexpr shader_binding describe_binding(VkShaderStageFlags stages) noexcept {
    constexpr auto size = [] {
        if constexpr (std::is_void_v<typename Binding::element_layout>) return std::size_t{};
        else return Binding::element_layout::size;
    }();
    return {Binding::info, size, Binding::element_stride, stages};
}


struct shader_schema_view {
    std::span<const shader_binding> bindings{};
    std::array<std::size_t, 3> workgroup_size{};
};

struct shader_schema {
    std::vector<shader_binding> bindings{};
    std::array<std::size_t, 3> workgroup_size{};
    [[nodiscard]] shader_schema_view view() const & noexcept { return {bindings, workgroup_size}; }
    shader_schema_view view() const && = delete;
};

struct shader_entry_schema {
    std::string name{};
    VkShaderStageFlagBits stage{};
    shader_schema schema{};
};

template<class Interface, class Entry>
    requires contains_type<Entry, typename Interface::entry_point_types>
[[nodiscard]] shader_schema_view generated_shader_schema() noexcept {
    static constexpr auto bindings = []<class... B>(std::type_identity<std::tuple<B...>>) {
        return std::array<shader_binding, sizeof...(B)>{graphic::describe_binding<B>(graphic::vulkan_stage(Entry::stage))...};
    }(std::type_identity<typename Interface::binding_types>{});
    return {bindings, Entry::workgroup_size};
}
}
