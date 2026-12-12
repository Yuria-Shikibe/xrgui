module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.bloom;
import std;
export import mo_yanxi.graphic.render_graph.image_effect;
import mo_yanxi.shaders.xrgui;
import mo_yanxi.vk;
import mo_yanxi.vk.util;

export namespace mo_yanxi::graphic::render_graph {

using bloom_settings = shaders::xrgui::post_process_bloom_down::values::params;
inline constexpr bloom_settings default_bloom_settings{1.f, 1.f, 1.f, 0.5f};

struct bloom_config {
    std::uint32_t max_levels{6};
    std::uint32_t output_level{};
    bool pure_blur{};
    VkFormat format{VK_FORMAT_R16G16B16A16_SFLOAT};
};

template<class Binding>
[[nodiscard]] shader_builder::parameter_block<typename Binding::element_layout> bloom_parameters(bloom_settings settings) {
    return shader_builder::pack<typename Binding::element_layout>(settings);
}

class bloom_controls {
    std::vector<std::reference_wrapper<descriptor_table>> down_;
    std::vector<std::reference_wrapper<descriptor_table>> up_;
public:
    bloom_controls(std::vector<std::reference_wrapper<descriptor_table>> down, std::vector<std::reference_wrapper<descriptor_table>> up)
        : down_(std::move(down)), up_(std::move(up)) {}
    void parameters(bloom_settings settings) {
        const auto down = render_graph::bloom_parameters<shaders::xrgui::post_process_bloom_down::bindings::params>(settings);
        const auto up = render_graph::bloom_parameters<shaders::xrgui::post_process_bloom_up::bindings::params>(settings);
        for (auto& table : down_) table.get().parameters<shaders::xrgui::post_process_bloom_down::bindings::params>(down);
        for (auto& table : up_) table.get().parameters<shaders::xrgui::post_process_bloom_up::bindings::params>(up);
    }
};

struct bloom_pass_plan {
    pass_ref pass;
    shader_argument_set arguments;
    VkExtent2D extent;
    bool down;
};

struct bloom_shaders {
    shader_definition down;
    shader_definition up;
    bloom_shaders(VkDevice device, const std::filesystem::path& path)
        : down(graphic::load_shader<shaders::xrgui::post_process_bloom_down::shader_interface,
            shaders::xrgui::post_process_bloom_down::entry_points::main>(device, path / "post_process.bloom_down.spv")),
          up(graphic::load_shader<shaders::xrgui::post_process_bloom_up::shader_interface,
            shaders::xrgui::post_process_bloom_up::entry_points::main>(device, path / "post_process.bloom_up.spv")) {}
};

class bloom_plan {
    image_view output_;
    mo_yanxi::referenced_ptr<const shader_program> down_;
    mo_yanxi::referenced_ptr<const shader_program> up_;
    std::vector<bloom_pass_plan> passes_;
public:
    bloom_plan(graph& graph, pipeline_library& pipelines, const bloom_shaders& shaders,
        image_view input, VkExtent2D extent, sampler_ref sampler, bloom_config config = {}, bloom_settings settings = default_bloom_settings)
        : output_(input) {
        namespace down = mo_yanxi::shaders::xrgui::post_process_bloom_down;
        namespace up = mo_yanxi::shaders::xrgui::post_process_bloom_up;
        if (extent.width == 0 || extent.height == 0 || config.max_levels == 0 || config.output_level > 1)
            throw graph_error{"bloom requires a nonempty extent, positive level count and output level zero or one"};
        require_effect_extent(graph, input, extent);

        vk::specialization_constants down_constants, up_constants;
        down_constants.set<down::specialization_constants::is_pure_blur>(config.pure_blur);
        up_constants.set<up::specialization_constants::is_pure_blur>(config.pure_blur);
        down_ = pipelines.compute(shaders.down.with_specializations(std::move(down_constants)));
        up_ = pipelines.compute(shaders.up.with_specializations(std::move(up_constants)));
        std::vector<image_view> levels{input};
        std::vector<VkExtent2D> extents{extent};
        for (std::uint32_t level = 0; level < config.max_levels; ++level) {
            const VkExtent2D target_extent{std::max(1u, extents.back().width / 2), std::max(1u, extents.back().height / 2)};
            auto pass = bind_shader_arguments<down::entry_points::main>(graph,
                graph.add_compute(std::format("bloom down {}", level)), down::arguments<binding_model>{
                    .source = {levels.back(), sampler},
                    .target = image_desc{.format = config.format, .extent = {target_extent.width, target_extent.height, 1}},
                    .params = settings,
                    .dispatch = {.extent = {target_extent.width, target_extent.height}, .first_layer = level == 0 ? 1u : 0u}
                });
            passes_.push_back({pass.pass, std::move(pass.descriptors), target_extent, true});
            levels.push_back(pass.bindings.target.view());
            extents.push_back(target_extent);
            if (target_extent.width == 1 && target_extent.height == 1) break;
        }
        output_ = levels.back();

        for (std::size_t level = levels.size() - 1; level > config.output_level; --level) {
            const auto target_extent = extents[level - 1];
            auto pass = bind_shader_arguments<up::entry_points::main>(graph,
                graph.add_compute(std::format("bloom up {}", level - 1)), up::arguments<binding_model>{
                    .base = {levels[level - 1], sampler},
                    .coarse = {output_, sampler},
                    .target = image_desc{.format = config.format, .extent = {target_extent.width, target_extent.height, 1}},
                    .params = bloom_parameters<up::bindings::params>(settings).view().get(),
                    .dispatch = {.extent = {target_extent.width, target_extent.height}}
                });
            passes_.push_back({pass.pass, std::move(pass.descriptors), target_extent, false});
            output_ = pass.bindings.target.view();
        }
    }
    [[nodiscard]] image_view output() const noexcept { return output_; }
    [[nodiscard]] bloom_controls install(graph_execution& execution) const {
        std::vector<std::reference_wrapper<descriptor_table>> down;
        std::vector<std::reference_wrapper<descriptor_table>> up;
        for (const auto& pass : passes_) {
            auto& table = execution.compute(pass.pass, pass.down ? down_ : up_, {&pass.arguments, 1},
                [extent = pass.extent](compute_encoder& encoder) { encoder.dispatch_threads(extent.width, extent.height); });
            (pass.down ? down : up).push_back(table);
        }
        return {std::move(down), std::move(up)};
    }
    // Both APIs consume the same plan; the builder owns all deferred arguments.
    [[nodiscard]] parameter_handle<bloom_settings> install(graph_builder& builder, bloom_settings settings = default_bloom_settings) const {
        std::vector<pass_ref> down, up;
        for (const auto& pass : passes_) {
            builder.compute(pass.pass, pass.down ? down_ : up_, {pass.arguments},
                [extent = pass.extent](compute_encoder& encoder) { encoder.dispatch_threads(extent.width, extent.height); });
            (pass.down ? down : up).push_back(pass.pass);
        }
        return builder.parameter<bloom_settings>(settings,
            [down = std::move(down), up = std::move(up)](graph_execution& execution, const bloom_settings& value) {
                using down_binding = shaders::xrgui::post_process_bloom_down::bindings::params;
                using up_binding = shaders::xrgui::post_process_bloom_up::bindings::params;
                const auto down_params = bloom_parameters<down_binding>(value);
                const auto up_params = bloom_parameters<up_binding>(value);
                for (auto pass : down) execution.parameters<down_binding>(pass, down_params);
                for (auto pass : up) execution.parameters<up_binding>(pass, up_params);
            });
    }
};

struct bloom_effect {
    bloom_shaders shaders;
    struct inputs { shader_image_binding source; };
    using outputs = controlled_image_outputs<bloom_settings>;
    struct options {
        bloom_config config{};
        bloom_settings settings{default_bloom_settings};
    };
    [[nodiscard]] outputs operator()(graph_builder& builder, inputs input, options options) const {
        if (!input.source.sampler) throw graph_error{"bloom input requires a sampler reference"};
        auto& graph = builder.declaration();
        bloom_plan plan{graph, builder.pipelines(), shaders, input.source.view, effect_extent(graph, input.source.view),
            input.source.sampler, options.config, options.settings};
        return {plan.output(), plan.install(builder, options.settings)};
    }
};

struct blur_effect {
    bloom_effect bloom;
    using inputs = bloom_effect::inputs;
    using outputs = controlled_image_outputs<bloom_settings>;
    struct options {
        std::uint32_t max_levels{5};
        std::uint32_t output_level{1};
        VkFormat format{VK_FORMAT_R8G8B8A8_UNORM};
        bloom_settings settings{1.25f, 1.f, 1.f, 0.025f};
    };
    [[nodiscard]] outputs operator()(graph_builder& builder, inputs input, options options) const {
        return bloom(builder, input, {
            .config = {.max_levels = options.max_levels, .output_level = options.output_level,
                .pure_blur = true, .format = options.format},
            .settings = options.settings});
    }
};

}
