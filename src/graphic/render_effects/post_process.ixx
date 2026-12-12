module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.post_process;
import std;
export import mo_yanxi.graphic.render_graph.bloom;
import mo_yanxi.shaders.xrgui;
import mo_yanxi.vk;

export namespace mo_yanxi::graphic::render_graph {

namespace highlight_shader = shaders::xrgui::post_process_highlight_extract;
namespace merge_shader = shaders::xrgui::ui_merge;
namespace present_vertex = shaders::xrgui::post_process_fullscreen_present_vert;
namespace present_fragment = shaders::xrgui::post_process_fullscreen_present_frag;

using highlight_settings = highlight_shader::values::u_params;
using tonemap_settings = present_fragment::values::params;

struct highlight_effect : compute_image_effect<highlight_shader::arguments,
    highlight_shader::entry_points::main, highlight_shader::bindings::output> {
    using compute_image_effect::compute_image_effect;
    using outputs = controlled<highlight_settings>;
    struct options { highlight_settings settings{1.3f, 0.5f, 10.f}; };

    [[nodiscard]] outputs operator()(graph_builder& builder, inputs input, options options) const {
        const auto pass = compute(builder, "highlight", input, input.input, {.u_params = options.settings});
        return with_controls<highlight_shader::bindings::u_params>(builder, pass);
    }
};

struct scene_merge_effect : compute_image_effect<merge_shader::arguments,
    merge_shader::entry_points::main, merge_shader::bindings::output> {
    using compute_image_effect::compute_image_effect;

    [[nodiscard]] outputs operator()(graph_builder& builder, inputs input, options) const {
        return compute(builder, "scene composition", input, input.input_background, {},
            resampled_inputs<merge_shader::bindings::input_background_blurred>{}).outputs();
    }
};

struct tonemap_present_effect : fullscreen_image_effect<
	present_fragment::arguments,
    present_fragment::entry_points::main_frag,
	present_vertex::arguments,
	present_vertex::entry_points::main_vert>
{
    using fullscreen_image_effect::fullscreen_image_effect;
    struct options { tonemap_settings settings{1.f, 1.f, 1.f, 1.f}; };
    using outputs = controlled<tonemap_settings>;

    [[nodiscard]] outputs operator()(graph_builder& builder, inputs input, options options) const {
        const auto pass = draw(builder, "tonemap presentation", input, {.params = options.settings});
        return with_controls<present_fragment::bindings::params>(builder, pass);
    }
};

// Shader modules survive graph rebuilds; generic graph_builder knows no effect names.
struct composition_effects {
    highlight_effect highlight;
    bloom_effect bloom;
    blur_effect blur;
    scene_merge_effect merge;
    tonemap_present_effect tonemap_present;

    composition_effects(VkDevice device, const std::filesystem::path& path)
        : highlight{device, path / "post_process.highlight_extract.spv"},
        bloom{bloom_shaders{device, path}}, blur{bloom},
        merge{device, path / "ui.merge.spv"},
        tonemap_present{device, path / "post_process.fullscreen_present.vert.spv",
            path / "post_process.fullscreen_present.frag.spv"} {}
};

}
