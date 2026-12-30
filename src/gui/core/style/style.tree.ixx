module;

#include <cassert>
#include <mo_yanxi/adapted_attributes.hpp>

export module mo_yanxi.gui.style.tree;

import std;
import align;
import mo_yanxi.behavior.tree;
export import mo_yanxi.react_flow.flexible_value;
import mo_yanxi.function_manipulate;

export import :interface;
export import mo_yanxi.gui.style.interface;

namespace mo_yanxi::gui::style {

// GUI nodes keep CTAD and the former direct/query_metrics spelling. All traversal
// (including the expanded recorder) is shared with the behaviour domain.
template<class Base>
struct node_adapter : Base {
	using Base::Base;
	using target_type = typename Base::target_type;

	FORCE_INLINE void direct(const typed_draw_param<target_type>& p) const
		requires behavior::tree_executable<gui_style_domain, Base> { this->execute(p); }

	[[nodiscard]] style_tree_metrics query_metrics(
		const typed_style_tree_metrics_query_param<target_type>& p = {}) const noexcept
		requires behavior::tree_queryable<gui_style_domain, Base> { return this->query(p); }
};

template<class... C>
struct combined_traits {
	static constexpr bool drawable = (node_traits<C>::drawable || ...);
	static constexpr bool queryable = (node_traits<C>::queryable || ...);
	static constexpr bool static_metrics = (node_traits<C>::static_metrics && ...);
	static constexpr bool requires_record = (node_traits<C>::requires_record || ...);
	static constexpr unsigned layer_mask = (node_traits<C>::layer_mask | ...);
};

export template<std::ranges::forward_range R>
struct tree_fork : node_adapter<behavior::tree_fork<gui_style_domain, R>>, combined_traits<std::ranges::range_value_t<R>> {
	using node_adapter<behavior::tree_fork<gui_style_domain, R>>::node_adapter;
};

export template<std::ranges::forward_range R>
struct tree_metrics_fork : node_adapter<behavior::tree_query_fork<gui_style_domain, R>> {
	using node_adapter<behavior::tree_query_fork<gui_style_domain, R>>::node_adapter;
	static constexpr bool static_metrics = node_traits<std::ranges::range_value_t<R>>::static_metrics;
};

export template<class... C>
struct tree_tuple_fork : node_adapter<behavior::tree_tuple_fork<gui_style_domain, C...>>, combined_traits<C...> {
	using node_adapter<behavior::tree_tuple_fork<gui_style_domain, C...>>::node_adapter;
};

export template<class Enter, class Leave, class Child>
struct tree_scope : node_adapter<behavior::tree_scope<gui_style_domain, Enter, Leave, Child>>, combined_traits<Child> {
	using node_adapter<behavior::tree_scope<gui_style_domain, Enter, Leave, Child>>::node_adapter;
	static constexpr bool queryable = node_traits<Child>::queryable || requires(const Enter& fn) { fn.scope_inset(); };
	static constexpr bool static_metrics = node_traits<Child>::static_metrics &&
		(!requires(const Enter& fn) { fn.scope_inset(); } || requires { typename Enter::fixed_inset; });
};

export template<class Fn, class T = void>
struct tree_leaf : node_adapter<behavior::tree_leaf<gui_style_domain, Fn, T>> {
	using node_adapter<behavior::tree_leaf<gui_style_domain, Fn, T>>::node_adapter;
	static constexpr bool requires_record = false;
};

export template<class Fn, class T = void>
struct tree_metrics_leaf : node_adapter<behavior::tree_query_leaf<gui_style_domain, Fn, T>> {
	using node_adapter<behavior::tree_query_leaf<gui_style_domain, Fn, T>>::node_adapter;
	static constexpr bool static_metrics = requires { typename Fn::fixed_metrics; };
};

export template<class Predicate, class Child>
struct tree_router_static : node_adapter<behavior::tree_router_static<gui_style_domain, Predicate, Child>>, combined_traits<Child> {
	using node_adapter<behavior::tree_router_static<gui_style_domain, Predicate, Child>>::node_adapter;
	static constexpr bool requires_record = true;
	static constexpr bool static_metrics = !node_traits<Child>::queryable;
};

export template<class Predicate, class Child>
struct tree_router_dynamic : node_adapter<behavior::tree_router_dynamic<gui_style_domain, Predicate, Child>>, combined_traits<Child> {
	using node_adapter<behavior::tree_router_dynamic<gui_style_domain, Predicate, Child>>::node_adapter;
};

export template<class Child>
struct tree_direct : node_adapter<behavior::tree_direct<gui_style_domain, Child>>, combined_traits<Child> {
	using node_adapter<behavior::tree_direct<gui_style_domain, Child>>::node_adapter;
	static constexpr bool requires_record = false;
};

export using layer_mask_t = std::uint8_t;
static_assert(fx::draw_pass_max_capacity <= std::numeric_limits<layer_mask_t>::digits);
constexpr unsigned all_layers = (1u << fx::draw_pass_max_capacity) - 1u;

export struct style_config {
	layer_mask_t used_layer{};
	[[nodiscard]] constexpr bool has_layer(const fx::layer_param& p) const noexcept {
		return p.layer_index < fx::draw_pass_max_capacity &&
			(used_layer == 0 || (used_layer & (1u << p.layer_index)) != 0);
	}
};

export template<unsigned Layers>
struct style_config_static {
	static_assert(Layers <= all_layers);
	static constexpr bool has_layer(const fx::layer_param& p) noexcept {
		return style_config{Layers}.has_layer(p);
	}
};

export constexpr style_config layer_top_only{1};
export template<unsigned Count> requires (Count > 0 && Count <= fx::draw_pass_max_capacity)
constexpr style_config layer_draw_until{(1u << Count) - 1u};

export struct layer_router_pred {
	style_config config;
	constexpr bool operator()(const draw_immut_args& args) const noexcept { return config.has_layer(args.layer); }
};

export template<std::size_t Layers>
struct layer_router_static_pred {
	static_assert(Layers <= all_layers);
	constexpr bool operator()(const draw_immut_args& args) const noexcept {
		return style_config_static<Layers>::has_layer(args.layer);
	}
};

export
template <typename Child>
struct layer_router : tree_router_dynamic<layer_router_pred, Child> {
	using base_type = tree_router_dynamic<layer_router_pred, Child>;
	using target_type = typename base_type::target_type;

	template <typename ChildArg>
	[[nodiscard]] explicit(false) layer_router(style_config config, ChildArg&& child)
		: base_type(layer_router_pred{config}, std::forward<ChildArg>(child)) {
	}

	template <typename ChildArg>
	[[nodiscard]] explicit(false) layer_router(ChildArg&& child)
		: base_type(layer_router_pred{style_config{0b1}}, std::forward<ChildArg>(child)) {
	}
};

export
template <std::size_t Layers, typename Child>
struct layer_router_static : tree_router_dynamic<layer_router_static_pred<Layers>, Child> {
	using base_type = tree_router_dynamic<layer_router_static_pred<Layers>, Child>;
	static constexpr unsigned layer_mask = (Layers ? unsigned(Layers) : all_layers) & node_traits<Child>::layer_mask;
	using target_type = typename base_type::target_type;

	template <std::size_t L, typename ChildArg>
	[[nodiscard]] explicit(false) layer_router_static(std::in_place_index_t<L>, ChildArg&& child)
		: base_type(layer_router_static_pred<Layers>{}, std::forward<ChildArg>(child)) {
	}

	template <typename ChildArg>
	[[nodiscard]] explicit(false) layer_router_static(ChildArg&& child)
		: base_type(layer_router_static_pred<Layers>{}, std::forward<ChildArg>(child)) {
	}
};

template <typename Rng>
tree_fork(Rng&&) -> tree_fork<std::decay_t<Rng>>;

template <typename Rng>
tree_metrics_fork(Rng&&) -> tree_metrics_fork<std::decay_t<Rng>>;

template <typename... Ts>
tree_tuple_fork(Ts&&...) -> tree_tuple_fork<std::decay_t<Ts>...>;

template <typename... Ts>
tree_tuple_fork(std::tuple<Ts...>&&) -> tree_tuple_fork<std::decay_t<Ts>...>;

template <typename... Ts>
tree_tuple_fork(const std::tuple<Ts...>&) -> tree_tuple_fork<std::decay_t<Ts>...>;

template <typename OnEnter, typename OnLeave, typename Child>
tree_scope(OnEnter&&, OnLeave&&, Child&&)
	-> tree_scope<std::decay_t<OnEnter>, std::decay_t<OnLeave>, std::decay_t<Child>>;

template <typename DrawFn>
tree_leaf(DrawFn&&) -> tree_leaf<std::decay_t<DrawFn>>;

template <typename DrawFn, typename T>
tree_leaf(DrawFn&&, std::in_place_type_t<T>) -> tree_leaf<std::decay_t<DrawFn>, T>;

template <typename MetricsFn>
tree_metrics_leaf(MetricsFn&&) -> tree_metrics_leaf<std::decay_t<MetricsFn>>;

template <typename MetricsFn, typename T>
tree_metrics_leaf(MetricsFn&&, std::in_place_type_t<T>) -> tree_metrics_leaf<std::decay_t<MetricsFn>, T>;

template <typename Child>
tree_router_static(Child&&) -> tree_router_static<std::nullptr_t, std::decay_t<Child>>;

template <typename Predicate, typename Child>
tree_router_static(Predicate&&, Child&&) -> tree_router_static<std::decay_t<Predicate>, std::decay_t<Child>>;

template <typename Child>
tree_router_dynamic(Child&&) -> tree_router_dynamic<std::nullptr_t, std::decay_t<Child>>;

template <typename Predicate, typename Child>
tree_router_dynamic(Predicate&&, Child&&) -> tree_router_dynamic<std::decay_t<Predicate>, std::decay_t<Child>>;

template <typename Child>
tree_direct(Child&&) -> tree_direct<std::decay_t<Child>>;

template <typename Child>
layer_router(style_config, Child&&) -> layer_router<std::decay_t<Child>>;

template <typename Child>
layer_router(Child&&) -> layer_router<std::decay_t<Child>>;

template <std::size_t Layers, typename Child>
layer_router_static(std::in_place_index_t<Layers>, Child&&) -> layer_router_static<Layers, std::decay_t<Child>>;

template <typename Child>
layer_router_static(Child&&) -> layer_router_static<1, std::decay_t<Child>>;


export template<class T> struct constant {
	T value;
	[[nodiscard]] constexpr const T& get_value() const noexcept { return value; }
};

export template<class T> using reactive = react_flow::flexible_value_holder<T>;

template<class T> struct theme_storage : main_thread_referenced_object {
	T value;
	explicit theme_storage(T v) : value(std::move(v)) {}
};

export template<class T> class theme_slot;
export template<class T> class theme_ref {
	friend class theme_slot<T>;
	referenced_ptr<theme_storage<T>> storage;
	explicit theme_ref(referenced_ptr<theme_storage<T>> p) : storage(std::move(p)) {}
public:
	[[nodiscard]] const T& get_value() const noexcept { return storage->value; }
};

export template<class T> class theme_slot {
	referenced_ptr<theme_storage<T>> storage;
public:
	explicit theme_slot(T initial) : storage(new theme_storage<T>(std::move(initial))) {}
	[[nodiscard]] theme_ref<T> ref() const noexcept { return theme_ref<T>{storage}; }
	[[nodiscard]] const T& get_value() const noexcept { return storage->value; }
	// The owning UI thread publishes changes between frames.
	void set(T next) { storage->value = std::move(next); }
};

export template<class V>
[[nodiscard]] constexpr decltype(auto) read_value(const V& v) noexcept {
	if constexpr(requires { v.get_value(); }) return v.get_value();
	else if constexpr(requires { v->get_value(); }) return v->get_value();
	else return (v);
}

export template<class T = void, class Fn>
[[nodiscard]] auto draw(Fn&& fn) {
	return tree_leaf<std::decay_t<Fn>, T>{std::forward<Fn>(fn)};
}

export template<class... C>
[[nodiscard]] auto sequence(C&&... children) {
	return tree_tuple_fork{std::forward<C>(children)...};
}

// Sibling overlays reserve the largest total extent on each side.
// sequence retains the legacy per-side additive inherited spacing.
export template<class... C>
struct overlay_node : tree_tuple_fork<C...> {
	using base_type = tree_tuple_fork<C...>;
	using base_type::base_type;
	using target_type = typename base_type::target_type;
	style_tree_metrics query(const typed_style_tree_metrics_query_param<target_type>& p = {}) const noexcept {
		style_tree_metrics result{};
		std::apply([&](const auto&... child) {
			(result.merge_from({.inset = style::query_metrics(child, p).total_inset()}), ...);
		}, this->children);
		return result;
	}
	style_tree_metrics query_metrics(const typed_style_tree_metrics_query_param<target_type>& p = {}) const noexcept {
		return query(p);
	}
};

export template<class... C>
[[nodiscard]] auto overlay(C&&... children) {
	return overlay_node<std::decay_t<C>...>{std::forward<C>(children)...};
}

export template<class C>
[[nodiscard]] auto direct(C&& child) { return tree_direct{std::forward<C>(child)}; }

export template<class C>
struct recorded_node : C {
	static constexpr bool requires_record = true;
};
export template<class C>
[[nodiscard]] auto recorded(C&& child) { return recorded_node<std::decay_t<C>>{std::forward<C>(child)}; }

export template<class R>
[[nodiscard]] auto repeat(R&& children) { return tree_fork{std::forward<R>(children)}; }

export template<class E, class C, class L = std::nullptr_t>
[[nodiscard]] auto scope(E&& enter, C&& child, L&& leave = nullptr) {
	return tree_scope{std::forward<E>(enter), std::forward<L>(leave), std::forward<C>(child)};
}

export template<class E, class C>
[[nodiscard]] auto transform(E&& enter, C&& child) {
	return scope([fn = std::forward<E>(enter)](const typed_draw_param<node_target_t<C>>& p) {
		return std::invoke(fn, p);
	}, std::forward<C>(child));
}

export template<class Pred, class C>
[[nodiscard]] auto when(Pred&& predicate, C&& child) {
	using param = typed_draw_param<node_target_t<C>>;
	if constexpr(std::invocable<const std::decay_t<Pred>&, const param&>) {
		return tree_router_dynamic{[pred = std::forward<Pred>(predicate)](const param& p) {
			return std::invoke(pred, p);
		}, std::forward<C>(child)};
	} else return tree_router_dynamic{std::forward<Pred>(predicate), std::forward<C>(child)};
}

export template<class T> struct empty_node {
	using target_type = T;
	static constexpr bool drawable = false;
};

export template<bool Enabled, class C>
[[nodiscard]] auto when_static(C&& child) {
	if constexpr(Enabled) return std::forward<C>(child);
	else return empty_node<node_target_t<C>>{};
}

export template<unsigned Mask, class C>
[[nodiscard]] auto layer(C&& child) {
	if constexpr(Mask == 0) return std::forward<C>(child);
	else return layer_router_static<Mask, std::decay_t<C>>{std::forward<C>(child)};
}

export template<unsigned Mask, std::size_t Inner, class Child>
[[nodiscard]] auto layer(layer_router_static<Inner, Child>&& inner) {
	constexpr auto intersection = (Mask ? Mask : all_layers) & (Inner ? Inner : all_layers);
	if constexpr(intersection == 0) {
		// Keep layout contributions even when no render pass matches.
		return when([] { return false; }, std::move(inner.child));
	} else return layer<intersection>(std::move(inner.child));
}

export template<class C>
[[nodiscard]] auto layer(layer_mask_t mask, C&& child) {
	return layer_router{style_config{mask}, std::forward<C>(child)};
}

export template<class T, class Fn>
[[nodiscard]] auto metrics(Fn&& fn) {
	return tree_metrics_leaf<std::decay_t<Fn>, T>{std::forward<Fn>(fn)};
}

export template<class T> using style_handle = target_known_node_ptr<T>;

export template<class C>
[[nodiscard]] auto make_style(C&& expression) {
	return make_tree_node_ptr(std::forward<C>(expression));
}

export template<class Derived, class C>
struct target_adapter : combined_traits<C> {
	using target_type = Derived;
	using base = node_target_t<C>;
	static_assert(std::derived_from<Derived, base>);
	static constexpr bool requires_record = false;
	C child;
	void execute(const typed_draw_param<Derived>& p) const {
		if constexpr(node_traits<C>::drawable)
			style::draw_direct(child, static_cast<typed_draw_param<base>>(p));
	}
	void record(draw_recorder& r) const {
		r.push_call_noop(*this, [](const target_adapter& n, const draw_call_param& p, const draw_immut_args& a) static {
			n.execute({p, a});
		});
	}
	style_tree_metrics query(const typed_style_tree_metrics_query_param<Derived>& p) const noexcept {
		return style::query_metrics(child, {{static_cast<const base*>(p.current_subject())}});
	}
};

export template<class Derived, class C>
[[nodiscard]] auto adapt_target(C&& child) {
	return target_adapter<Derived, std::decay_t<C>>{{}, std::forward<C>(child)};
}


// A paint-only selector reserves space for both alternatives, so interaction
// never changes layout unless the user supplies an explicit metrics function.
export template<class P, class A, class B>
struct selection : combined_traits<A, B> {
	using target_type = node_target_t<A>;
	static_assert(std::same_as<target_type, node_target_t<B>>);
	static_assert(!node_traits<A>::requires_record && !node_traits<B>::requires_record,
		"select needs directly executable branches");
	ADAPTED_NO_UNIQUE_ADDRESS P predicate;
	ADAPTED_NO_UNIQUE_ADDRESS A yes;
	ADAPTED_NO_UNIQUE_ADDRESS B no;
	void execute(const typed_draw_param<target_type>& p) const {
		if(std::invoke(predicate, p)) {
			if constexpr(node_traits<A>::drawable) style::draw_direct(yes, p);
		} else if constexpr(node_traits<B>::drawable) style::draw_direct(no, p);
	}
	void record(draw_recorder& r) const {
		r.push_call_noop(*this, [](const selection& n, const draw_call_param& p, const draw_immut_args& a) static {
			n.execute({p, a});
		});
	}
	style_tree_metrics query(const typed_style_tree_metrics_query_param<target_type>& p) const noexcept {
		style_tree_metrics m{.inset = style::query_metrics(yes, p).total_inset()};
		m.merge_from({.inset = style::query_metrics(no, p).total_inset()});
		return m;
	}
};

export template<class P, class A, class B>
[[nodiscard]] auto select(P&& pred, A&& yes, B&& no) {
	return selection<std::decay_t<P>, std::decay_t<A>, std::decay_t<B>>{
		{}, std::forward<P>(pred), std::forward<A>(yes), std::forward<B>(no)};
}

export namespace state {
	template<class Fn> struct predicate {
		ADAPTED_NO_UNIQUE_ADDRESS Fn test;
		template<class T> constexpr bool operator()(const typed_draw_param<T>& p) const {
			return test(p.subject());
		}
	};
	template<class Fn> predicate(Fn) -> predicate<Fn>;
	template<class P> constexpr auto operator!(predicate<P> v) {
		return predicate{[v](const auto& e) { return !v.test(e); }};
	}
	template<class P, class Q> constexpr auto operator&&(predicate<P> l, predicate<Q> r) {
		return predicate{[l, r](const auto& e) { return l.test(e) && r.test(e); }};
	}
	template<class P, class Q> constexpr auto operator||(predicate<P> l, predicate<Q> r) {
		return predicate{[l, r](const auto& e) { return l.test(e) || r.test(e); }};
	}
	inline constexpr predicate hovered{[](const auto& e) { return e.cursor_state().inbound; }};
	inline constexpr predicate focused{[](const auto& e) { return e.cursor_state().focused; }};
	inline constexpr predicate pressed{[](const auto& e) { return e.cursor_state().pressed; }};
	inline constexpr predicate toggled{[](const auto& e) { return e.is_toggled(); }};
	inline constexpr predicate disabled{[](const auto& e) { return e.is_disabled(); }};
}
}
