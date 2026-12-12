module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.program;
import std;
import mo_yanxi.pred_optional;
export import mo_yanxi.graphic.render_graph.shader;
export import mo_yanxi.graphic.shader_definition;
import mo_yanxi.vk;

//TODO requires redesign
export namespace mo_yanxi::graphic::render_graph {

struct descriptor_capacity {
    std::uint32_t set;
    std::uint32_t binding;
    std::uint32_t count;
    friend bool operator==(const descriptor_capacity&, const descriptor_capacity&) = default;
};

enum class blend_mode { overwrite, premultiplied_alpha, additive };
struct color_target {
    VkFormat format;
    blend_mode blend{blend_mode::overwrite};
    VkColorComponentFlags write_mask{VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
    friend bool operator==(const color_target&, const color_target&) = default;
};
struct vertex_binding {
    std::uint32_t binding;
    std::uint32_t stride;
    VkVertexInputRate rate{VK_VERTEX_INPUT_RATE_VERTEX};
    friend bool operator==(const vertex_binding&, const vertex_binding&) = default;
};
struct vertex_attribute {
    std::uint32_t location;
    std::uint32_t binding;
    VkFormat format;
    std::uint32_t offset;
    friend bool operator==(const vertex_attribute&, const vertex_attribute&) = default;
};
struct raster_state {
    std::vector<color_target> colors;
    std::vector<vertex_binding> vertex_bindings;
    std::vector<vertex_attribute> vertex_attributes;
    VkPrimitiveTopology topology{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPolygonMode polygon_mode{VK_POLYGON_MODE_FILL};
    VkCullModeFlags cull_mode{VK_CULL_MODE_NONE};
    VkFrontFace front_face{VK_FRONT_FACE_COUNTER_CLOCKWISE};
    VkSampleCountFlagBits samples{VK_SAMPLE_COUNT_1_BIT};
    VkFormat depth_format{VK_FORMAT_UNDEFINED};
    bool depth_test{};
    bool depth_write{};
    VkCompareOp depth_compare{VK_COMPARE_OP_LESS_OR_EQUAL};
    bool alpha_to_coverage{};
    friend bool operator==(const raster_state&, const raster_state&) = default;
};

struct raster_state_present {
    [[nodiscard]] constexpr bool operator()(const raster_state& value) const noexcept {
        return value.topology != VK_PRIMITIVE_TOPOLOGY_MAX_ENUM;
    }
};
struct empty_raster_state {
    [[nodiscard]] constexpr raster_state operator()() const noexcept {
        return {.topology = VK_PRIMITIVE_TOPOLOGY_MAX_ENUM};
    }
};
using optional_raster_state = mo_yanxi::pred_optional<raster_state, raster_state_present, empty_raster_state>;

class pipeline_library;

struct shader_program_storage {
    VkDevice device;
    std::vector<VkDescriptorSetLayout> sets;
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    VkPipelineBindPoint point;
    std::vector<shader_binding> bindings;
    std::array<std::uint32_t, 3> workgroup{};
    optional_raster_state raster;

    shader_program_storage(VkDevice device, std::span<const shader_definition* const> shaders, optional_raster_state raster,
        std::span<const descriptor_capacity> capacities);
    ~shader_program_storage();
    void create_layout();
    void create_pipeline(VkPipelineCache cache, std::span<const VkPipelineShaderStageCreateInfo> stages);
};

class shader_program : public mo_yanxi::referenced_object_persistable {
    friend pipeline_library;
    shader_program_storage storage_;
    shader_program(VkDevice device, std::span<const shader_definition* const> shaders, optional_raster_state raster,
        std::span<const descriptor_capacity> capacities);
public:
    ~shader_program();
    shader_program(const shader_program&) = delete;
    shader_program& operator=(const shader_program&) = delete;
    [[nodiscard]] VkDevice device() const noexcept;
    [[nodiscard]] VkPipeline pipeline() const noexcept;
    [[nodiscard]] VkPipelineLayout layout() const noexcept;
    [[nodiscard]] VkPipelineBindPoint bind_point() const noexcept;
    [[nodiscard]] std::span<const VkDescriptorSetLayout> set_layouts() const noexcept;
    [[nodiscard]] std::span<const shader_binding> bindings() const noexcept;
    [[nodiscard]] std::array<std::uint32_t, 3> workgroup_size() const noexcept;
    [[nodiscard]] bool is_graphics() const noexcept;
    [[nodiscard]] const raster_state& raster() const;
};

struct shader_key {
    shader_digest digest;
    std::string entry;
    VkShaderStageFlagBits stage;
    std::array<std::size_t, 3> workgroup;
    std::vector<shader_binding> bindings;
    vk::specialization_constants constants;
    explicit shader_key(const shader_definition& shader);
    friend bool operator==(const shader_key&, const shader_key&) = default;
};

struct cached_pipeline {
    std::vector<shader_key> shaders;
    std::vector<descriptor_capacity> capacities;
    mo_yanxi::referenced_ptr<const shader_program> program;
};

struct pipeline_library_storage {
    VkDevice device;
    VkPipelineCache cache{};
    std::vector<cached_pipeline> pipelines;
};

class pipeline_library {
    pipeline_library_storage storage_;
    mo_yanxi::referenced_ptr<const shader_program> get(std::span<const shader_definition* const> sources,
        optional_raster_state raster, std::span<const descriptor_capacity> capacities);
public:
    explicit pipeline_library(VkDevice device);
    ~pipeline_library();
    pipeline_library(const pipeline_library&) = delete;
    pipeline_library& operator=(const pipeline_library&) = delete;
    [[nodiscard]] mo_yanxi::referenced_ptr<const shader_program> compute(const shader_definition& shader,
        std::span<const descriptor_capacity> capacities = {});
    [[nodiscard]] mo_yanxi::referenced_ptr<const shader_program> graphics(const shader_definition& vertex, const shader_definition& fragment,
        const raster_state& state, std::span<const descriptor_capacity> capacities = {});
    [[nodiscard]] std::size_t pipeline_count() const noexcept;
};

}
