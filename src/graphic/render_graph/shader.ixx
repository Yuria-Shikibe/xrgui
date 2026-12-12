module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.shader;
import std;
export import mo_yanxi.graphic.render_graph;
export import mo_yanxi.graphic.shader_schema;

//TODO dont export the whole namespace
export namespace mo_yanxi::graphic::render_graph {
using graphic::shader_binding;
using graphic::contains_type;
using graphic::vulkan_stage;
using graphic::pipeline_stage;
using graphic::descriptor_type;
using graphic::describe_binding;

struct shader_image_binding {
    image_view view;
    sampler_ref sampler{};
};

struct shader_buffer_binding {
    resource_key resource;
    buffer_range range;
};

struct shader_parameter_data {
    // TODO introduce small vector
    std::vector<std::byte> bytes;
    bool operator==(const shader_parameter_data&) const = default;
};

using shader_binding_value = std::variant<
	shader_image_binding,
	shader_buffer_binding,
	sampler_ref,
	shader_parameter_data
>;


struct shader_argument {
    shader_binding binding{};
    std::vector<shader_binding_value> array_elements{};
};

class shader_argument_set {
    std::vector<shader_argument> arguments_;

public:
    void append(shader_binding binding, shader_binding_value value) {
        const auto found = std::ranges::find_if(arguments_, [&](const shader_argument& existing) {
            return existing.binding.info.set == binding.info.set && existing.binding.info.binding == binding.info.binding &&
                existing.binding.info.kind == binding.info.kind;
        });
        if (found == arguments_.end()) arguments_.push_back({binding, {std::move(value)}});
        else {
            if (found->array_elements.size() == binding.info.count) throw graph_error{"shader binding assigned too many elements"};
            found->array_elements.push_back(std::move(value));
        }
    }
	
    void validate(std::span<const shader_binding> schema) const {
        for (const auto& expected : schema) {
            const auto found = std::ranges::find(arguments_, expected, &shader_argument::binding);
            if (found == arguments_.end() || (expected.info.count != std::dynamic_extent && found->array_elements.size() != expected.info.count))
                throw graph_error{std::format("shader binding set {} binding {} is incomplete", expected.info.set, expected.info.binding)};
        }
    }

    [[nodiscard]] std::span<const shader_argument> arguments() const noexcept{
	    return arguments_;
    }
};

template<class Interface, class Entry>
    requires contains_type<Entry, typename Interface::entry_point_types>
class shader_pass {
    pass_builder pass_;
    shader_argument_set arguments_;
    static constexpr auto stage = render_graph::pipeline_stage(Entry::stage);

    template<class Binding>
    void append(shader_binding_value value) {
        arguments_.append(render_graph::describe_binding<Binding>(render_graph::vulkan_stage(Entry::stage)), std::move(value));
    }
public:
    explicit shader_pass(pass_builder pass) : pass_(pass) {}

    [[nodiscard]] pass_ref id() const noexcept { return pass_.id(); }

    template<class Binding>
        requires (contains_type<Binding, typename Interface::binding_types> && Binding::info.access == resource_access::read &&
            (Binding::info.kind == resource_kind::sampled_image || Binding::info.kind == resource_kind::storage_image))
    void read(image_view view) {
        if constexpr (Binding::info.kind == resource_kind::sampled_image) pass_.read(view, render_graph::sampled(stage));
        else pass_.read(view, render_graph::storage_image_read(stage));
        this->append<Binding>(shader_image_binding{view});
    }
    template<class Binding>
        requires (contains_type<Binding, typename Interface::binding_types> && Binding::info.kind == resource_kind::combined_image_sampler)
    void read(image_view view, sampler_ref sampler) {
        pass_.read(view, render_graph::sampled(stage));
        this->append<Binding>(shader_image_binding{view, sampler});
    }
    template<class Binding>
        requires (contains_type<Binding, typename Interface::binding_types> && Binding::info.kind == resource_kind::storage_image &&
            Binding::info.access == resource_access::write)
    [[nodiscard]] image_ref write(image_view view) {
        const auto result = pass_.write(view, render_graph::storage_image_write(stage));
        this->append<Binding>(shader_image_binding{{result, view.range}});
        return result;
    }
    template<class Binding>
        requires (contains_type<Binding, typename Interface::binding_types> && Binding::info.kind == resource_kind::storage_image &&
            Binding::info.access == resource_access::read_write)
    [[nodiscard]] image_ref read_write(image_view view) {
        const auto result = pass_.read_write(view, render_graph::storage_image_read_write(stage));
        this->append<Binding>(shader_image_binding{{result, view.range}});
        return result;
    }
    template<class Binding, class T>
        requires (contains_type<Binding, typename Interface::binding_types> && Binding::info.access == resource_access::read &&
            (Binding::info.kind == resource_kind::storage_buffer || Binding::info.kind == resource_kind::uniform_buffer))
    void read(buffer_view<T> view) {
        static_assert(Binding::element_stride == 0 || Binding::element_stride == sizeof(T));
        if constexpr (Binding::info.kind == resource_kind::uniform_buffer) pass_.read(view, render_graph::uniform_read(stage));
        else pass_.read(view, render_graph::storage_buffer_read(stage));
        this->append<Binding>(shader_buffer_binding{view.buffer.key(), view.range});
    }
    template<class Binding, class T>
        requires (contains_type<Binding, typename Interface::binding_types> && Binding::info.kind == resource_kind::storage_buffer &&
            Binding::info.access == resource_access::write)
    [[nodiscard]] buffer_ref<T> write(buffer_view<T> view) {
        static_assert(Binding::element_stride == 0 || Binding::element_stride == sizeof(T));
        const auto result = pass_.write(view, render_graph::storage_buffer_write(stage));
        this->append<Binding>(shader_buffer_binding{result.key(), view.range});
        return result;
    }
    template<class Binding, class T>
        requires (contains_type<Binding, typename Interface::binding_types> && Binding::info.kind == resource_kind::storage_buffer &&
            Binding::info.access == resource_access::read_write)
    [[nodiscard]] buffer_ref<T> read_write(buffer_view<T> view) {
        static_assert(Binding::element_stride == 0 || Binding::element_stride == sizeof(T));
        const auto result = pass_.read_write(view, render_graph::storage_buffer_read_write(stage));
        this->append<Binding>(shader_buffer_binding{result.key(), view.range});
        return result;
    }
    template<class Binding>
        requires (contains_type<Binding, typename Interface::binding_types> &&
            (Binding::info.kind == resource_kind::uniform_buffer || Binding::info.kind == resource_kind::push_constant))
    void parameters(const shader_builder::parameter_block<typename Binding::element_layout>& value) {
        const auto bytes = value.bytes();
        this->append<Binding>(shader_parameter_data{std::vector<std::byte>{bytes.begin(), bytes.end()}});
    }
    template<class Binding>
        requires (contains_type<Binding, typename Interface::binding_types> && Binding::info.kind == resource_kind::sampler)
    void sampler(sampler_ref sampler) { this->append<Binding>(sampler); }

    [[nodiscard]] shader_argument_set finish() && {
        const auto schema = graphic::generated_shader_schema<Interface, Entry>();
        arguments_.validate(schema.bindings);
        return std::move(arguments_);
    }
};

// A generated arguments<Model> is independent of the renderer. This model gives
// its fields graph resources and logical parameter values, with optional allocation
// only for write-only image outputs.
class image_argument {
    std::variant<std::monostate, image_view, image_desc> source_;
    sampler_ref sampler_{};
public:
    image_argument() = default;
    image_argument(image_view view, sampler_ref sampler = {}) : source_(view), sampler_(std::move(sampler)) {}
    image_argument(image_desc description) : source_(std::move(description)) {}
    [[nodiscard]] bool has_source() const noexcept { return !std::holds_alternative<std::monostate>(source_); }
    [[nodiscard]] image_view view() const {
        if (const auto* view = std::get_if<image_view>(&source_)) return *view;
        throw graph_error{"shader image argument has not been bound"};
    }
    [[nodiscard]] sampler_ref sampler() const noexcept { return sampler_; }
    [[nodiscard]] image_view materialize(graph& graph, bool allow_allocation) {
        if (const auto* description = std::get_if<image_desc>(&source_)) {
            if (!allow_allocation) throw graph_error{"only write-only shader images can allocate new contents"};
            auto view = graph.view(graph.create_image(*description));
            source_ = view;
            return view;
        }
        return this->view();
    }
    void allocate(image_desc description) { source_ = std::move(description); }
    void update(image_view view) noexcept { source_ = std::move(view); }
};

class buffer_argument {
    std::function<shader_buffer_binding(pass_builder&, VkPipelineStageFlags2, resource_access)> declare_;
public:
    buffer_argument() = default;
    template<class T>
    buffer_argument(buffer_view<T> view) : declare_([view](pass_builder& pass, VkPipelineStageFlags2 stage,
        resource_access access) mutable {
        if (access == resource_access::read) pass.read(view, storage_buffer_read(stage));
        else if (access == resource_access::write) view.buffer = pass.write(view, storage_buffer_write(stage));
        else view.buffer = pass.read_write(view, storage_buffer_read_write(stage));
        return shader_buffer_binding{view.buffer.key(), view.range};
    }), stride(sizeof(T)) {}
    std::size_t stride{};
    [[nodiscard]] shader_buffer_binding bind(pass_builder& pass, VkPipelineStageFlags2 stage, resource_access access) {
        if (!declare_) throw graph_error{"shader buffer argument is missing"};
        return declare_(pass, stage, access);
    }
};

namespace argument_detail {
template<class Binding>
consteval auto element_type() {
    constexpr auto kind = Binding::info.kind;
    if constexpr (kind == resource_kind::uniform_buffer || kind == resource_kind::push_constant)
        return std::type_identity<typename Binding::element_layout::value_type>{};
    else if constexpr (kind == resource_kind::sampler) return std::type_identity<sampler_ref>{};
    else if constexpr (kind == resource_kind::storage_buffer) return std::type_identity<buffer_argument>{};
    else return std::type_identity<image_argument>{};
}
template<class Binding, class T>
consteval auto array_type() {
    if constexpr (Binding::info.count == 1) return std::type_identity<T>{};
    else if constexpr (Binding::info.count == std::dynamic_extent) return std::type_identity<std::vector<T>>{};
    else return std::type_identity<std::array<T, Binding::info.count>>{};
}
template<class Binding>
consteval auto field_type() {
    using T = typename decltype(element_type<Binding>())::type;
    return array_type<Binding, T>();
}
template<class Binding>
consteval auto view_type() {
    constexpr auto kind = Binding::info.kind;
    static_assert(kind == resource_kind::sampled_image || kind == resource_kind::storage_image ||
        kind == resource_kind::combined_image_sampler || kind == resource_kind::storage_buffer,
        "graph resource ports require an image or storage buffer binding");
    using T = std::conditional_t<kind == resource_kind::storage_buffer, buffer_argument, image_view>;
    return array_type<Binding, T>();
}
template<class Binding, class Target, class Source, class Assign>
void assign_field(Target& target, const Source& source, Assign assign) {
    if constexpr (Binding::info.count == 1) assign(target, source);
    else {
        if constexpr (Binding::info.count == std::dynamic_extent) target.resize(source.size());
        for (std::size_t i = 0; i < source.size(); ++i) assign(target[i], source[i]);
    }
}
template<class Binding>
consteval auto input_type() {
    if constexpr (Binding::info.kind == resource_kind::combined_image_sampler)
        return array_type<Binding, shader_image_binding>();
    else if constexpr (Binding::info.kind == resource_kind::sampler)
        return array_type<Binding, sampler_ref>();
    else return view_type<Binding>();
}
template<class Binding, class Source, class Transform>
[[nodiscard]] auto project_field(const Source& source, Transform transform) {
    using Result = typename decltype(view_type<Binding>())::type;
    if constexpr (Binding::info.count == 1) return transform(source);
    else if constexpr (Binding::info.count == std::dynamic_extent) {
        Result result;
        result.reserve(source.size());
        for (const auto& value : source) result.push_back(transform(value));
        return result;
    } else {
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return Result{transform(source[I])...};
        }(std::make_index_sequence<Binding::info.count>{});
    }
}
}

struct binding_model {
    template<class Binding> using argument = typename decltype(argument_detail::field_type<Binding>())::type;
};

// Outputs expose resource versions; input bindings additionally carry samplers.
struct graph_view_model {
    template<class Binding> using argument = typename decltype(argument_detail::view_type<Binding>())::type;
};

struct graph_input_model {
    template<class Binding> using argument = typename decltype(argument_detail::input_type<Binding>())::type;
};

// Generated visit enumerates bindings; this adapter also expands descriptor arrays.
template<class Fields, class Visitor>
void visit_shader_elements(Fields&& fields, Visitor&& visitor) {
    fields.visit([&]<class Binding>(auto& field) {
        if constexpr (Binding::info.count == 1) visitor.template operator()<Binding>(field);
        else for (auto& element : field) visitor.template operator()<Binding>(element);
    });
}

template<class Arguments>
void apply_inputs(Arguments& arguments, const typename Arguments::template input_type<graph_input_model>& inputs) {
    inputs.visit([&]<class Binding>(const auto& source) {
        arguments.visit([&]<class Candidate>(auto& target) {
            if constexpr (std::same_as<Binding, Candidate>) {
                argument_detail::assign_field<Binding>(target, source, [](auto& destination, const auto& value) {
                    if constexpr (Binding::info.kind == resource_kind::storage_buffer ||
                        Binding::info.kind == resource_kind::sampler) destination = value;
                    else if constexpr (Binding::info.kind == resource_kind::combined_image_sampler)
                        destination = image_argument{value.view, value.sampler};
                    else destination = image_argument{value};
                });
            }
        });
    });
}

template<class Arguments>
struct bound_shader_arguments {
    pass_ref pass;
    Arguments bindings;
    shader_argument_set descriptors;

    // Binding has already declared writes and advanced resource versions. Project
    // those views without adding accesses or allocating another resource.
    [[nodiscard]] auto outputs() const {
        return bindings.template project_outputs<graph_view_model>([]<class Binding>(const auto& source) {
            return argument_detail::project_field<Binding>(source, [](const auto& value) {
                if constexpr (Binding::info.kind == resource_kind::storage_buffer) return value;
                else return value.view();
            });
        });
    }
};

// Resource versions are updated in the returned named bindings, including arrays.
template<class Entry, class Arguments>
    requires contains_type<Entry, typename Arguments::interface_type::entry_point_types>
[[nodiscard]] bound_shader_arguments<Arguments> bind_shader_arguments(graph& graph, pass_builder pass, Arguments arguments) {
    constexpr auto stage = pipeline_stage(Entry::stage);
    shader_argument_set descriptors;
    arguments.visit([&]<class Binding>(auto& field) {
        constexpr auto kind = Binding::info.kind;
        constexpr auto access = Binding::info.access;
        const auto binding = describe_binding<Binding>(vulkan_stage(Entry::stage));
        const auto bind = [&](auto& value) {
            if constexpr (kind == resource_kind::uniform_buffer || kind == resource_kind::push_constant) {
                const auto block = shader_builder::pack<typename Binding::element_layout>(value);
                descriptors.append(binding, shader_parameter_data{{block.bytes().begin(), block.bytes().end()}});
            } else if constexpr (kind == resource_kind::sampler) {
                if (!value) throw graph_error{"shader sampler argument is missing"};
                graph.validate(value);
                descriptors.append(binding, value);
            } else if constexpr (kind == resource_kind::storage_buffer) {
                if (Binding::element_stride != 0 && Binding::element_stride != value.stride)
                    throw graph_error{"shader buffer argument element stride does not match its binding"};
                descriptors.append(binding, value.bind(pass, stage, access));
            } else {
                auto view = value.materialize(graph, access == resource_access::write);
                if constexpr (kind != resource_kind::combined_image_sampler)
                    if (value.sampler()) throw graph_error{"separate image bindings must not carry a sampler reference"};
                if (value.sampler()) graph.validate(value.sampler());
                if constexpr (kind == resource_kind::combined_image_sampler || kind == resource_kind::sampled_image) {
                    if constexpr (kind == resource_kind::combined_image_sampler)
                        if (!value.sampler()) throw graph_error{"combined image argument requires a sampler"};
                    pass.read(view, sampled(stage));
                } else if constexpr (access == resource_access::read) pass.read(view, storage_image_read(stage));
                else if constexpr (access == resource_access::write) view.image = pass.write(view, storage_image_write(stage));
                else view.image = pass.read_write(view, storage_image_read_write(stage));
                value.update(view);
                descriptors.append(binding, shader_image_binding{view, value.sampler()});
            }
        };
        if constexpr (Binding::info.count == 1) bind(field);
        else for (auto& value : field) bind(value);
    });
    descriptors.validate(graphic::generated_shader_schema<typename Arguments::interface_type, Entry>().bindings);
    return {pass.id(), std::move(arguments), std::move(descriptors)};
}

template<class Binding> struct dispatch_over {};

}
