module;

#include <cassert>

export module mo_yanxi.gui.elem.head_body_elem;

export import mo_yanxi.gui.infrastructure;
import mo_yanxi.gui.elem_containers;
import std;

namespace mo_yanxi::gui{

//TODO head base has the potential to become a static generic type

export
struct head_body_base : elem{
protected:
	elem_array<2> items{};
	std::array<layout::axis_size, 2> item_size{layout::fill(),layout::fill()};
	layout::directional_layout_specifier direction_{layout::directional_layout_specifier::fixed(layout::direction::vertical)};

	float pad_ = 8;
	bool transpose_head_and_body_{};

	virtual void set_item_size(bool isContent, layout::axis_size size){
		if(util::try_modify(item_size[isContent], size)){
			notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		}
	}

public:
	[[nodiscard]] head_body_base(scene& scene, elem* parent)
	: elem(scene, parent){
		interactivity = interactivity_flag::children_only;
	}

	[[nodiscard]] head_body_base(scene& scene, elem* parent, const layout::directional_layout_specifier direction)
	: elem(scene, parent),
	direction_(direction){
		interactivity = interactivity_flag::children_only;
	}


	[[nodiscard]] elem& head() const noexcept{
		return *items[0];
	}

	[[nodiscard]] elem& body() const noexcept{
		return *items[1];
	}

	void set_head_size(layout::axis_size size){
		set_item_size(false, size);
	}

	void set_body_size(layout::axis_size size){
		set_item_size(true, size);
	}

	void set_head_size(float size){
		set_item_size(false, layout::fixed(size));
	}

	void set_body_size(float size){
		set_item_size(true, layout::fixed(size));
	}

	[[nodiscard]] layout::direction get_direction() const noexcept final{
		return direction_.self();
	}

	[[nodiscard]] layout::layout_specifier get_layout_specifier() const noexcept{
		return direction_;
	}

	[[nodiscard]] float get_pad() const noexcept{
		return pad_;
	}

	void set_pad(const float pad){
		if(util::try_modify(pad_, pad)){
			notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		}
	}

	[[nodiscard]] bool is_head_body_transpose() const noexcept{
		return transpose_head_and_body_;
	}

	void set_head_body_transpose(const bool transpose_head_and_content){
		if(util::try_modify(transpose_head_and_body_, transpose_head_and_content)){
			set_children_src();
		}
	}

	[[nodiscard]] elem_span exposed_children() const noexcept final{
		return items.as_span();
	}

public:
	void record_draw_layer(draw_recorder& call_stack_builder) const override{
		elem::record_draw_layer(call_stack_builder);
		call_stack_builder.push_call_enter(
			*this, [](const elem& s, const draw_call_param& p) static -> draw_call_param{
				const auto space = s.content_bound_abs().intersection_with(p.draw_bound);
				return {
						.current_subject = &s,
						.draw_bound = space,
						.opacity_scl = p.opacity_scl * s.get_local_draw_opacity()
					};
			});

		const auto record_child = [&call_stack_builder](const elem_ptr& item){
			call_stack_builder.push_call_enter(
				*item, [](const elem& child, const draw_call_param& p) static -> draw_call_param{
					const auto parent_content = child.parent()
						                            ? child.parent()->content_bound_abs()
						                            : p.draw_bound;
					const auto child_clip =
						child.bound_abs().intersection_with(parent_content).intersection_with(p.draw_bound);
					if(p.opacity_scl < 0.f || child_clip.is_roughly_zero_area(0.01f)){
						return {
								.current_subject = nullptr,
								.draw_bound = child_clip,
								.opacity_scl = p.opacity_scl
							};
					}

					child.renderer().push_scissor({child_clip});
					child.renderer().notify_viewport_changed();

					return {
							.current_subject = &child,
							.draw_bound = child_clip,
							.opacity_scl = p.opacity_scl
						};
				});

			item->record_subtree(call_stack_builder);

			call_stack_builder.push_call_leave(
				*item, [](const elem& child, const draw_call_param&) static{
					child.renderer().pop_scissor();
					child.renderer().notify_viewport_changed();
				});
		};

		record_child(items[0]);
		record_child(items[1]);

		call_stack_builder.push_call_leave();
	}

	rect get_separator_region_element_local() const noexcept{
		const auto [major, minor] = layout::get_vec_ptr(get_direction());

		math::vec2 region_ext;
		math::vec2 offset{};
		region_ext.*major = extent().*major - border().extent().* major;
		region_ext.*minor = pad_ * get_scaling().*minor;

		offset.*minor = items[transpose_head_and_body_]->extent().*minor;

		return rect{tags::from_extent, offset, region_ext};
	}


protected:
	bool set_direction_impl(const layout::direction_setting setting) override{
		return util::update_direction_setting(
			setting,
			direction_,
			[this]{ return util::direction_or_none(search_parent_direction(true)); },
			[](const layout::direction parent_policy, const layout::layout_specifier specifier){
				return layout::directional_layout_specifier{specifier}.cache_from(parent_policy);
			},
			[this](const layout::direction policy){
				return direction_.cache_from(policy);
			},
			[this](const layout::directional_layout_specifier candidate){
				on_direction_changed(candidate.self());
			}
		);
	}

	template <std::derived_from<elem> E, typename... Args>
		requires (std::constructible_from<E, scene&, elem*, Args...>)
	E& emplace(bool as_body, Args&&... args){
		items[as_body] = elem_ptr{get_scene(), this, std::in_place_type<E>, std::forward<Args>(args)...};
		notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		return static_cast<E&>(*items[as_body]);
	}

	template <invocable_elem_init_func Fn, typename... Args>
	auto& create(
		bool as_body,
		Fn&& init,
		Args&&... args
	){
		items[as_body] = elem_ptr{get_scene(), this, std::forward<Fn>(init), std::forward<Args>(args)...};
		notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		return static_cast<elem_init_func_create_t<Fn>&>(*items[as_body]);
	}

	template <std::derived_from<elem> E, typename... Args>
		requires (std::constructible_from<E, scene&, elem*, Args...>)
	E& emplace_head(Args&&... args){
		return this->emplace<E>(false, std::forward<Args>(args)...);
	}

	template <std::derived_from<elem> E, typename... Args>
		requires (std::constructible_from<E, scene&, elem*, Args...>)
	E& emplace_body(Args&&... args){
		return this->emplace<E>(true, std::forward<Args>(args)...);
	}

	template <invocable_elem_init_func Fn, typename... Args>
	auto& create_head(Fn&& init, Args&&... args){
		return this->create(false, std::forward<Fn>(init), std::forward<Args>(args)...);
	}

	template <invocable_elem_init_func Fn, typename... Args>
	auto& create_body(Fn&& init, Args&&... args){
		return this->create(true, std::forward<Fn>(init), std::forward<Args>(args)...);
	}

	template <typename E = elem>
	auto& set_elem(bool as_body, elem_ptr&& item){
		items[as_body] = std::move(item);
		notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		return static_cast<E&>(*items[as_body]);
	}

	template <typename E = elem>
	auto& set_body_elem(elem_ptr&& item){
		return set_elem<E>(true, std::move(item));
	}

	template <typename E = elem>
	auto& set_head_elem(elem_ptr&& item){
		return set_elem<E>(false, std::move(item));
	}

	bool update_abs_src(math::vec2 parent_content_src) noexcept final{
		if(elem::update_abs_src(parent_content_src)){
			set_children_src();
			return true;
		}

		return false;
	}

	virtual void set_children_src() const{
		assert(items[0] != nullptr);
		assert(items[1] != nullptr);
		auto [_, minor] = layout::get_vec_ptr(get_direction());

		auto sz = items[transpose_head_and_body_]->extent();
		math::vec2 relOff{};
		if(!items[transpose_head_and_body_]->is_collapsed()) relOff.*minor += pad_ * get_scaling().*minor + sz.*minor;
		items[transpose_head_and_body_]->set_rel_pos({});
		items[!transpose_head_and_body_]->set_rel_pos(relOff);

		auto src = content_src_pos_abs();
		items[transpose_head_and_body_]->update_abs_src(src);
		items[!transpose_head_and_body_]->update_abs_src(src);
	}

	struct pair_layout {
		std::array<float,2> size{};
		float total{};
	};
	[[nodiscard]] pair_layout measure_pair(float cross_size, float available = layout::pending_size) const {
		auto [cross,main] = layout::get_vec_ptr(get_direction());
		std::array<layout::allocation_item,2> slots{};
		float gap = pad_ * get_scaling().*main;
		for(unsigned i=0;i<2;++i){
			auto& e = *items[i];
			if(e.is_collapsed()){ gap=0; continue; }
			const auto spec = item_size[i];
			layout::constraints limits;
			limits.set_cross(get_direction(),cross_size);
			const bool measure = spec.pending() ||
				(spec.source == layout::size_source::relative && !std::isfinite(available)) ||
				(spec.source == layout::size_source::aspect && !std::isfinite(cross_size));
			const float natural = measure ? e.pre_acquire_size(limits).value_or(e.extent_raw().get_minimum_size()).*main : 0;
			slots[i] = {spec.resolve(get_scaling().*main,natural,available,cross_size),
				{e.extent_raw().get_minimum_size().*main,e.extent_raw().get_maximum_size().*main},
				spec.growth,spec.contraction};
		}
		auto result = layout::allocate(slots,std::fdim(available,gap));
		return {{slots[0].length,slots[1].length},result.used+gap};
	}

	void layout_children(layout::sizing policy){
		auto [cross,main] = layout::get_vec_ptr(get_direction());
		auto extent = content_extent();
		if(policy != layout::sizing::assigned && layout::is_size_pending(restriction_extent.potential_extent().*main)){
			extent.*main = measure_pair(extent.*cross).total;
			if(policy == layout::sizing::prefer) extent.max(get_prefer_content_extent().value_or(math::vec2{}));
			resize(extent + border_extent(),propagate_mask::force_upper);
			extent = content_extent();
		}
		const auto result = measure_pair(extent.*cross,extent.*main);
		for(unsigned i=0;i<2;++i){
			auto& e = *items[i];
			if(e.is_collapsed()) continue;
			extent.*main = result.size[i];
			e.restriction_extent = extent;
			e.resize(extent,propagate_mask::lower);
			e.try_layout();
		}
		set_children_src();
	}

	virtual void on_direction_changed(const layout::direction direction){
		notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
	}
};

export struct head_body : head_body_base{
	using head_body_base::head_body_base;

private:
	layout::sizing sizing_{};

public:
	void set_sizing(layout::sizing policy){
		if(util::try_modify(sizing_, policy)){
			notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);

			if(sizing_ == layout::sizing::assigned){
				layout_state.inherent_accept_mask -= propagate_mask::child;
				layout_state.intercept_lower_to_isolated = true;
			} else{
				layout_state.inherent_accept_mask |= propagate_mask::child;
				layout_state.intercept_lower_to_isolated = false;
			}
		}
	}

	[[nodiscard]] layout::sizing get_sizing() const noexcept{
		return sizing_;
	}


	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints limits) override {
		if(!items[0] || !items[1]) return std::nullopt;
		const auto policy = get_direction();
		const auto [cross,main] = layout::get_vec_ptr(policy);
		const auto [free_cross,free_main] = layout::get_vec_ptr<bool>(policy);
		auto extent = limits.potential_extent();
		if(limits.get_pending().*free_cross){
			auto slots = measure_pair(extent.*cross,extent.*main);
			float needed{};
			for(unsigned i=0;i<2;++i){
				if(items[i]->is_collapsed()) continue;
				layout::constraints child;
				child.set_main(policy,slots.size[i]);
				const auto natural = items[i]->pre_acquire_size(child).value_or(items[i]->extent_raw().get_minimum_size());
				needed = std::max(needed,natural.*cross);
			}
			extent.*cross = std::min(extent.*cross,needed);
		}
		if(limits.get_pending().*free_main) extent.*main = measure_pair(extent.*cross).total;
		if(sizing_ == layout::sizing::prefer) extent.max(get_prefer_content_extent().value_or(math::vec2{}));
		return limits.clamp(extent);
	}

	void layout_elem() override{
		elem::layout_elem();
		layout_children(sizing_);

	}
};

export struct head_body_no_invariant : head_body{
	using head_body::head_body;

	using head_body::create_body;
	using head_body::create_head;

	using head_body::emplace_body;
	using head_body::emplace_head;

	using head_body::set_body_elem;
	using head_body::set_head_elem;

	using head_body::emplace;
	using head_body::create;
	using head_body::set_elem;

};
}
