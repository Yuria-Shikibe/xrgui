module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.image_effect;
import std;
export import mo_yanxi.graphic.render_graph.builder;

export namespace mo_yanxi::graphic::render_graph {

// The bundled image effects operate on a single 2D color subresource.
[[nodiscard]] inline VkExtent2D effect_extent(const graph& graph, image_view image) {
    (void)graph.view(image.image, image.range);
    const auto& desc = std::get<image_desc>(graph.describe(image.image).description);
    if (desc.type != VK_IMAGE_TYPE_2D || desc.samples != VK_SAMPLE_COUNT_1_BIT ||
        image.range.aspects != VK_IMAGE_ASPECT_COLOR_BIT || image.range.mip_count != 1 || image.range.layer_count != 1)
        throw graph_error{"image effect requires one mip and layer of a single-sampled 2D color image"};
    return {std::max(1u, desc.extent.width >> image.range.first_mip),
        std::max(1u, desc.extent.height >> image.range.first_mip)};
}

inline void require_effect_extent(const graph& graph, image_view image, VkExtent2D expected) {
    const auto actual = effect_extent(graph, image);
    if (actual.width != expected.width || actual.height != expected.height)
        throw graph_error{"image effect input extents do not match"};
}

struct image_effect_inputs { image_view source; };
struct image_effect_outputs { image_view output; };
template<class Resources, class Settings>
struct controlled_outputs {
    Resources resources;
    parameter_handle<Settings> controls;
};
template<class Settings>
struct controlled_image_outputs {
    image_view output;
    parameter_handle<Settings> controls;
};

// Only explicitly named inputs may use normalized sampling at a different size.
template<class... Bindings> struct resampled_inputs {};

template<class Inputs, class... Resampled>
void require_effect_extents(const graph& graph, const Inputs& inputs, VkExtent2D extent,
    resampled_inputs<Resampled...> = {}) {
    static_assert((contains_type<Resampled, typename Inputs::interface_type::binding_types> && ...));
    static_assert(((Resampled::info.kind == resource_kind::sampled_image ||
        Resampled::info.kind == resource_kind::combined_image_sampler) && ...));
    visit_shader_elements(inputs, [&]<class Binding>(const auto& value) {
        if constexpr (Binding::info.kind != resource_kind::storage_buffer && Binding::info.kind != resource_kind::sampler) {
            const auto view = [&] {
                if constexpr (Binding::info.kind == resource_kind::combined_image_sampler) return value.view;
                else return value;
            }();
            if constexpr ((std::same_as<Binding, Resampled> || ...)) (void)effect_extent(graph, view);
            else require_effect_extent(graph, view, extent);
        }
    });
}

// Shared shader ownership, generated interfaces and image-input policy. Effects
// retain shader defaults and exceptional sizing rules; the graph owns each pass.
template<template<class> class GeneratedArguments, class Entry>
class image_shader_effect {
public:
    using arguments = GeneratedArguments<binding_model>;
    using inputs = typename arguments::template input_type<graph_input_model>;
    using resource_outputs = typename arguments::template output_type<graph_view_model>;
    template<class Settings> using controlled = controlled_outputs<resource_outputs, Settings>;
    struct options {};

    explicit image_shader_effect(shader_definition shader) : shader_(std::move(shader)) {}
    image_shader_effect(VkDevice device, const std::filesystem::path& path)
        : image_shader_effect(graphic::load_shader<typename arguments::interface_type, Entry>(device, path)) {}
protected:
    shader_definition shader_{};

    template<class... Resampled>
    void prepare(graph_builder& builder, const inputs& input, VkExtent2D extent, arguments& args,
        resampled_inputs<Resampled...> resampled = {}) const {
        render_graph::require_effect_extents(builder.declaration(), input, extent, resampled);
        render_graph::apply_inputs(args, input);
    }

    template<class Binding, class Pass>
    [[nodiscard]] static auto with_controls(graph_builder& builder, const Pass& pass) {
        static_assert(contains_type<Binding, typename arguments::interface_type::binding_types>);
        static_assert(Binding::info.count == 1 && (Binding::info.kind == resource_kind::uniform_buffer ||
            Binding::info.kind == resource_kind::push_constant));
        using settings = typename Binding::element_layout::value_type;
        settings initial{};
        pass.bindings.visit([&]<class Candidate>(const auto& field) {
            if constexpr (std::same_as<Binding, Candidate>) initial = field;
        });
        return controlled_outputs<decltype(pass.outputs()), settings>{
            pass.outputs(), builder.shader_parameter<Binding>(pass.pass, initial)};
    }
};

template<template<class> class GeneratedArguments, class Entry, class Output>
class compute_image_effect : public image_shader_effect<GeneratedArguments, Entry> {
    using base = image_shader_effect<GeneratedArguments, Entry>;
    static_assert(Entry::stage == shader_stage::compute);
    static_assert(contains_type<Output, typename base::arguments::interface_type::binding_types>);
    static_assert(Output::info.kind == resource_kind::storage_image &&
        Output::info.access == resource_access::write && Output::info.count == 1);
public:
    using base::base;
    using outputs = typename base::resource_outputs;
protected:
    template<class... Resampled>
    [[nodiscard]] auto compute(graph_builder& builder, std::string name, const typename base::inputs& input,
        image_view extent_source, typename base::arguments args = {}, resampled_inputs<Resampled...> resampled = {}) const {
        const auto extent = effect_extent(builder.declaration(), extent_source);
        this->prepare(builder, input, extent, args, resampled);
        args.visit([&]<class Binding>(auto& field) {
            if constexpr (std::same_as<Binding, Output>) {
                if (!field.has_source())
                    field.allocate({.extent = {extent.width, extent.height, 1}});
            }
        });
        return builder.compute<Entry>(std::move(name), this->shader_, std::move(args), dispatch_over<Output>{});
    }
};

template<
	template<class> class FragmentArguments, class FragmentEntry,
    template<class> class VertexArguments, class VertexEntry>
class fullscreen_image_effect : public image_shader_effect<FragmentArguments, FragmentEntry> {
    using base = image_shader_effect<FragmentArguments, FragmentEntry>;
    shader_definition vertex_;
    static_assert(FragmentEntry::stage == shader_stage::fragment && VertexEntry::stage == shader_stage::vertex);
    static_assert(std::tuple_size_v<typename VertexArguments<binding_model>::interface_type::binding_types> == 0,
        "fullscreen image effects require a vertex shader without resource bindings");
public:
    // The color target is a rendering attachment, outside reflected descriptors.
    struct inputs { typename base::inputs resources; image_view target; };
    template<class Settings> using controlled = controlled_outputs<image_effect_outputs, Settings>;

    fullscreen_image_effect(shader_definition vertex, shader_definition fragment)
        : base(std::move(fragment)), vertex_(std::move(vertex)) {}
    fullscreen_image_effect(VkDevice device, const std::filesystem::path& vertex,
        const std::filesystem::path& fragment)
        : base(device, fragment),
          vertex_(graphic::load_shader<typename VertexArguments<binding_model>::interface_type, VertexEntry>(device, vertex)) {}
protected:
    struct bound_draw {
        pass_ref pass;
        typename base::arguments bindings;
        image_view output;
        [[nodiscard]] image_effect_outputs outputs() const { return {output}; }
    };

    [[nodiscard]] bound_draw draw(graph_builder& builder, std::string name, const inputs& input,
        typename base::arguments args) const {
        auto& graph = builder.declaration();
        const auto extent = effect_extent(graph, input.target);
        this->prepare(builder, input.resources, extent, args);
        const auto format = std::get<image_desc>(graph.describe(input.target.image).description).format;
        auto draw = graph.add_graphics(std::move(name));
        const image_view output{draw.write(input.target, color_write()), input.target.range};
        auto pass = bind_shader_arguments<FragmentEntry>(graph, draw, std::move(args));
        builder.graphics(pass.pass, builder.pipelines().graphics(vertex_, this->shader_, {.colors = {{format}}}),
            {std::move(pass.descriptors)}, {.extent = extent, .colors = {{output}}},
            [](graphics_encoder& encoder) { encoder.draw(3); });
        return {pass.pass, std::move(pass.bindings), output};
    }
};

}
