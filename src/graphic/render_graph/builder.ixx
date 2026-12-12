module;

#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.builder;
import std;
export import mo_yanxi.graphic.render_graph.execution;
import mo_yanxi.vk;

export namespace mo_yanxi::graphic::render_graph {

class graph_builder;
class graph_runtime;

// Handles name runtime-owned values, never descriptor tables or effect objects.
//TODO remove template?
//TODO use pointer as handle?
template<class T>
class parameter_handle {
    friend graph_builder;
    friend graph_runtime;
    graph_identity graph_;
    std::size_t index_;
    parameter_handle(graph_identity graph, std::size_t index) : graph_(graph), index_(index) {}
};

namespace builder_detail {
struct parameter_entry {
    bool dirty{true};
    pass_ref dependency{};
    virtual ~parameter_entry() = default;
    virtual void apply(graph_execution& execution) = 0;
};

struct installation {
    pass_ref pass;
    std::move_only_function<void(graph_execution&)> apply;
};

template<class T>
struct parameter_value final : parameter_entry {
    T value;
    std::move_only_function<void(graph_execution&, const T&)> update;
    parameter_value(T initial, std::move_only_function<void(graph_execution&, const T&)> update)
        : value(std::move(initial)), update(std::move(update)) {}
    void apply(graph_execution& execution) override { update(execution, value); }
};
}

// All builder/runtime operations follow the graph's render-thread ownership rule.
class graph_runtime {
    friend graph_builder;
    graph_identity identity_;
    graph_execution execution_;
    std::vector<std::unique_ptr<builder_detail::parameter_entry>> parameters_;

    graph_runtime(graph_identity identity, vk::allocator_usage allocator, referenced_ptr<compiled_graph> graph, std::uint32_t frames,
        std::vector<std::unique_ptr<builder_detail::parameter_entry>> parameters, std::vector<builder_detail::installation> installations)
        : identity_(identity), execution_(allocator, std::move(graph), frames), parameters_(std::move(parameters)) {
        for (auto& install : installations) install.apply(execution_);
        execution_.seal();
    }
public:
    graph_runtime(const graph_runtime&) = delete;
    graph_runtime& operator=(const graph_runtime&) = delete;

    template<class T>
    void set(parameter_handle<T> handle, const T& value) {
        if (handle.graph_ != identity_ || handle.index_ >= parameters_.size())
            throw graph_error{"parameter handle belongs to a different graph runtime"};
        // Only graph_builder can construct a handle; its T matches the stored entry.
        auto& entry = static_cast<builder_detail::parameter_value<T>&>(*parameters_[handle.index_]);
        if constexpr (std::equality_comparable<T>) if (entry.value == value) return;
        entry.dirty = true;
        entry.value = value;
    }

    [[nodiscard]] graph_resources& resources() noexcept { return execution_.resources(); }
    void record(const recording_frame& frame, VkCommandBuffer command) {
        for (auto& entry : parameters_) if (entry->dirty) {
            entry->apply(execution_);
            entry->dirty = false;
        }
        execution_.record(frame, command);
    }
};

class graph_builder {
    graph graph_;
    vk::allocator_usage allocator_;
    pipeline_library& pipelines_;
    std::uint32_t frames_;
    std::vector<builder_detail::installation> installations_;
    std::vector<std::unique_ptr<builder_detail::parameter_entry>> parameters_;
public:
    graph_builder(vk::allocator_usage allocator, pipeline_library& pipelines, std::uint32_t frames)
        : allocator_(allocator), pipelines_(pipelines), frames_(frames) {
        if (frames == 0) throw graph_error{"graph builder requires a positive frame count"};
    }
    graph_builder(const graph_builder&) = delete;
    graph_builder& operator=(const graph_builder&) = delete;
    graph_builder(graph_builder&&) = delete;
    graph_builder& operator=(graph_builder&&) = delete;

    [[nodiscard]] graph& declaration() { return graph_; }
    [[nodiscard]] pipeline_library& pipelines() { return pipelines_; }

	//TODO add concept define for Effect
	//
    // Effects expand immediately into the same declaration graph. No node registry,
    // retained effect references, or second dependency model is involved.
    template<class Effect>
    [[nodiscard]] typename Effect::outputs add(const Effect& effect, typename Effect::inputs inputs,
        typename Effect::options options = {}) {
        return effect(*this, std::move(inputs), std::move(options));
    }

    template<class T>
    [[nodiscard]] parameter_handle<T> parameter(T initial,
        std::move_only_function<void(graph_execution&, const T&)> update) {
        if (!update) throw graph_error{"parameter control requires an update function"};
        const auto index = parameters_.size();
        parameters_.push_back(std::make_unique<builder_detail::parameter_value<T>>(std::move(initial), std::move(update)));
        return {graph_.identity(), index};
    }

    template<class Binding, class T>
    [[nodiscard]] parameter_handle<T> shader_parameter(pass_ref pass, T initial) {
        static_assert(Binding::info.count == 1);
        graph_.validate(pass);
        auto handle = this->parameter<T>(std::move(initial), [pass](graph_execution& execution, const T& value) {
            execution.parameters<Binding>(pass, shader_builder::pack<typename Binding::element_layout>(value));
        });
        parameters_[handle.index_]->dependency = pass;
        return handle;
    }

    template<class Entry, class Arguments, class Binding>
    [[nodiscard]] bound_shader_arguments<Arguments> compute(std::string name, const shader_definition& shader,
        Arguments arguments, dispatch_over<Binding>) {
        static_assert(Entry::stage == shader_stage::compute);
        static_assert(contains_type<Binding, typename Arguments::interface_type::binding_types>);
        static_assert(Binding::info.count == 1);
        bound_shader_arguments<Arguments> bound = render_graph::bind_shader_arguments<Entry>(graph_, graph_.add_compute(std::move(name)), std::move(arguments));
        std::array<std::uint32_t, 3> extent{};
        bound.bindings.visit([&]<class B>(const auto& field) {
            if constexpr (std::same_as<B, Binding>) {
                const auto view = field.view();
                const auto& desc = std::get<image_desc>(graph_.describe(view.image).description);
                if (view.range.mip_count != 1 || view.range.layer_count != 1)
                    throw graph_error{"dispatch_over requires a single image mip and layer"};
                extent = {std::max(1u, desc.extent.width >> view.range.first_mip),
                    std::max(1u, desc.extent.height >> view.range.first_mip),
                    std::max(1u, desc.extent.depth >> view.range.first_mip)};
            }
        });
        this->compute(bound.pass, pipelines_.compute(shader), {std::move(bound.descriptors)},
            [extent](compute_encoder& encoder) { encoder.dispatch_threads(extent[0], extent[1], extent[2]); });
        return bound;
    }

    // Arguments, programs and callbacks are owned until installation. Callbacks must
    // capture persistent state by value, not references to the builder or local plans.
    void compute(pass_ref pass, mo_yanxi::referenced_ptr<const shader_program> program,
        std::vector<shader_argument_set> arguments, std::move_only_function<void(compute_encoder&) const> record) {
        graph_.validate(pass);
        installations_.push_back({pass, [pass, program = std::move(program), arguments = std::move(arguments),
            record = std::move(record)](graph_execution& execution) mutable {
            execution.compute(pass, std::move(program), arguments, std::move(record));
        }});
    }

    void graphics(pass_ref pass, mo_yanxi::referenced_ptr<const shader_program> program,
        std::vector<shader_argument_set> arguments, rendering_scope rendering,
        std::move_only_function<void(graphics_encoder&) const> record) {
        graph_.validate(pass);
        installations_.push_back({pass, [pass, program = std::move(program), arguments = std::move(arguments),
            rendering = std::move(rendering), record = std::move(record)](graph_execution& execution) mutable {
            execution.graphics(pass, std::move(program), arguments, std::move(rendering), std::move(record));
        }});
    }

    void transfer(pass_ref pass, std::move_only_function<void(transfer_encoder&) const> record) {
        graph_.validate(pass);
        installations_.push_back({pass, [pass, record = std::move(record)](graph_execution& execution) mutable {
            execution.transfer(pass, std::move(record));
        }});
    }

    void native(pass_ref pass, std::move_only_function<void(native_encoder&) const> record) {
        graph_.validate(pass);
        installations_.push_back({pass, [pass, record = std::move(record)](graph_execution& execution) mutable {
            execution.native(pass, std::move(record));
        }});
    }


    // build() is terminal: callers must discard the builder afterwards.
    [[nodiscard]] graph_runtime build() && {
        for (const auto& parameter : parameters_)
            if (parameter->dependency) graph_.validate(parameter->dependency);
        auto compiled = mo_yanxi::referenced_ptr<compiled_graph>{std::in_place, graph_.compile()};
        std::erase_if(installations_, [&](const builder_detail::installation& install) { return !graph_.contains(install.pass); });
        return graph_runtime{graph_.identity(), allocator_, std::move(compiled), frames_, std::move(parameters_), std::move(installations_)};
    }
};

}
