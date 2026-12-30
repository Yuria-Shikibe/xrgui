module;

#include <cassert>

module mo_yanxi.gui.infrastructure;

import mo_yanxi.graphic.g2d;
import mo_yanxi.gui.fx.compound;
import mo_yanxi.graphic.g2d.fringe;

namespace mo_yanxi::gui{
bool elem_ref_access::retain_live(elem* element) noexcept{
	assert(element != nullptr);
	return element->try_retain_external_ref_live_();
}

void elem_ref_access::retain_existing(elem* element) noexcept{
	assert(element != nullptr);
	element->retain_external_ref_existing_();
}

void elem_ref_access::release(elem* element) noexcept{
	assert(element != nullptr);
	element->release_external_ref_();
}

bool elem_ref_access::is_live(const elem* element) noexcept{
	return element != nullptr && element->is_live();
}

std::stop_token elem_ref_access::stop_token(const elem* element) noexcept{
	assert(element != nullptr);
	return element->lifetime_stop_token();
}

/*void style::debug_elem_drawer::draw_layer_impl(const elem& element, math::frect region, float opacityScl,
                                               fx::layer_param layer_param) const{
	switch(layer_param.layer_index){
	case 0 : draw(element, region, opacityScl);
		break;
	case 1 : draw_background(element, region, opacityScl);
		break;
	default : std::unreachable();
	}
}

void style::debug_elem_drawer::draw(const elem& element, rect region, float opacityScl) const{
	auto cregion = element.clip_to_content_bound(region);

	element.get_scene().renderer().push(graphic::g2d::rect_aabb_outline{
			.v00 = cregion.vert_00(),
			.v11 = cregion.vert_11(),
			.stroke = 1,
			.vert_color = graphic::colors::YELLOW.copy().set_a(.1f)
		});

	using namespace graphic;
	using namespace graphic::g2d;
	color c = colors::gray;
	/*if(element.cursor_state().pressed){
		c = colors::aqua;
	}else #1#
	if(element.cursor_state().focused){
		c = colors::white;
	} else if(element.cursor_state().inbound){
		c = colors::light_gray;
	}
	c.set_a(.75f);
	float f1 = element.cursor_state().get_factor_of(&cursor_states::time_inbound);
	float f2 = element.cursor_state().get_factor_of(&cursor_states::time_pressed);
	float f3 = element.cursor_state().get_factor_of(&cursor_states::time_focus);

	float light = (element.is_toggled() ? 1.6f : 1.f) * (element.is_disabled() ? .5f : 1.f);

	graphic::g2d::quad_group vc{
			c.mul_a(opacityScl).set_light(light),
			c.create_lerp(colors::ACID.to_light(2), f1).mul_a(opacityScl).set_light(light),
			c.create_lerp(colors::ORANGE.to_light(2), f2).mul_a(opacityScl).set_light(light),
			c.create_lerp(colors::CRIMSON.to_light(2), f3).mul_a(opacityScl).set_light(light),
		};

	auto vcb = vc;
	vcb *= color{.1, .1, .1, 1};


	region.shrink(1.f);
	element.get_scene().renderer().push(rect_aabb_outline{
			.v00 = region.vert_00(),
			.v11 = region.vert_11(),
			.stroke = {2},
			.vert_color = {vc}
		});

	if(element.cursor_state().inbound){
		auto pos = util::transform_scene2local(element, element.get_scene().get_cursor_pos());
		auto pos_abs = pos + element.pos_abs();

		auto hit_region = rect{pos_abs, 5 + util::get_nest_depth(&element) * 9.f};

		element.get_scene().renderer().push(rect_aabb_outline{
				.v00 = hit_region.vert_00(),
				.v11 = hit_region.vert_11(),
				.stroke = {2},
				.vert_color = colors::LIME.copy().set_a(.8f)
			});

		auto seg = math::rect::get_closest_vertex_pair(region, hit_region);

		graphic::g2d::fringe::inplace_line_context<12> ctx{};

		fx::compound::dash_line(seg, {8.0, 6.0, 24.0, 6.0}, [&](math::section<math::vec2> s){
			ctx.push(s.from, 1, colors::LIME.copy().set_a(.8f));
			ctx.push(s.to, 1, colors::LIME.copy().set_a(.8f));
			static constexpr float stroke = .5f;
			ctx.add_fringe_cap(stroke, stroke);
			element.renderer() << ctx.fringe_inner(line_segments{}, stroke);
			element.renderer() << ctx.fringe_outer(line_segments{}, stroke);
			element.renderer() << ctx.mid(line_segments{});
			ctx.clear();
		});
	}


	region.scl_size(.25f, .25f);


	//
}

void style::debug_elem_drawer::draw_background(const elem& element, math::frect region, float opacityScl) const{
	using namespace graphic;

	element.get_scene().renderer().push(graphic::g2d::rect_aabb{
			.v00 = region.vert_00(),
			.v11 = region.vert_11(),
			.vert_color = {colors::dark_gray.create_lerp({0, 0, 0, 1}, .85f).copy().mul_a(opacityScl)}
		});
}*/


style::target_known_node_ptr<elem> elem::get_elem_default_style() const{
	return get_style_tree_manager().get_default<elem>();
}

elem::elem(scene& scene, elem* parent) noexcept :
	scene_(std::addressof(scene)),
	parent_(parent),
	is_at_display_stage_(parent ? parent->decide_is_children_displayable_on_add(*this) : true){
	if(is_at_display_stage()){
		scene.notify_display_state_changed(get_channel());
	}

	scene.incr_ref_count_();

	init_altitude_(parent_ ? parent_->layer_altitude_ + 1 : 0);
}

void elem::set_default_appearance(){
	assert(is_on_scene_thread(get_scene()));
	set_default_audio_group_assume_synced();
	set_style_assume_synced(get_elem_default_style());
}

void elem::push_to_action_queue(){
	get_scene().async_push_elem_to_action_pending(this);
}

void elem::set_audio_group(sound::asset_group_handle group) noexcept{
	set_audio_group_assume_synced(std::move(group));
}

void elem::set_audio_group_assume_synced(sound::asset_group_handle group) noexcept{
	assert(is_on_scene_thread(get_scene()));
	sound_group = std::move(group);
}

void elem::set_default_audio_group_assume_synced(){
	set_audio_group_assume_synced(get_sound_manager().lookup(sound::default_asset_group_name));
}

tooltip::align_config elem::tooltip_get_align_config() const{
	tooltip::align_config cfg{
			tooltip_create_config.layout_info.follow,
			tooltip_create_config.layout_info.attach_point_tooltip
		};
	switch(tooltip_create_config.layout_info.follow){
	case tooltip::anchor_type::owner :{
		auto pos = align::get_vert(tooltip_create_config.layout_info.attach_point_spawner, extent());
		pos = util::transform_local2scene(*this, pos);
		cfg.pos = pos;
		break;
	}

	default : break;
	}
	return cfg;
}

void elem::create_tooltip(bool fade_in, bool below_scene){
	get_scene().tooltips().append_tooltip(*this, below_scene, fade_in);
}

bool elem::tooltip_spawner_contains(math::vec2 cursorPos) const noexcept{
	return rect{extent()}.contains_loose(util::transform_scene2local(*this, cursorPos));
}

void elem::drop_tooltip() const{
	if(has_tooltip()) get_scene().tooltips().request_drop(this);
}

void elem::on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event){
	if(!ctx.is_target_or_bubble_phase()){
		return;
	}
	if(!is_interactable()){
		return;
	}
	if(is_focused()){
		cursor_states_.update_press(event.key);
	}
}

void elem::on_pointer_drag(events::event_context& ctx, const events::pointer_drag_event& event){
	(void)ctx;
	(void)event;
}

void elem::on_pointer_move(events::event_context& ctx, const events::pointer_move_event& event){
	if(ctx.is_target_or_bubble_phase()){
		on_cursor_moved(event);
	}
}

void elem::on_wheel(events::event_context& ctx, const events::wheel_event& event){
	(void)ctx;
	(void)event;
}

void elem::on_key(events::event_context& ctx, const events::key_event& event){
	(void)ctx;
	(void)event;
}

void elem::on_text(events::event_context& ctx, const events::text_event& event){
	(void)ctx;
	(void)event;
}

void elem::on_ime(events::event_context& ctx, const events::ime_event& event){
	(void)ctx;
	(void)event;
}

void elem::set_style(style::target_known_node_ptr<elem> next){
	sync_style_([h = std::move(next)](elem& el) mutable {
		el.set_style_assume_synced(std::move(h));
	});
}

void elem::bind_style(std::string_view family, std::size_t variant) {
	sync_style_([key = std::string{family}, variant](elem& el) mutable {
		scene::style_binding b{std::move(key), variant, [](elem& target, const scene::style_binding& binding) static {
			target.apply_style_(target.get_style_tree_manager().resolve<elem>(binding.family, binding.variant));
		}};
		b.signal = el.get_style_tree_manager().watch<elem>(b.family);
		b.observed = b.signal->version;
		auto it = el.get_scene().style_bindings_.insert_or_assign(&el, std::move(b)).first;
		it->second.refresh(el, it->second);
	});
}

void elem::unbind_content_() {
	sync_style_([](elem& el) { el.get_scene().content_bindings_.erase(&el); });
}

void elem::unbind_style() {
	sync_style_([](elem& el) { el.get_scene().style_bindings_.erase(&el); });
}

void elem::refresh_style_metrics_() {
	const auto inset = style_ ? style_.query_metrics({{this}}).total_inset() : border_t{};
	if(util::try_modify(style_border_cache_, inset)) invalidate_layout(layout_invalidation::self_and_ancestors);
}

void elem::apply_style_(style::style_handle<elem> next) {
	if(style_ == next) return;
	auto& s = get_scene();
	if(next.has_dynamic_metrics()) s.dynamic_style_metrics_.insert(this);
	else if(style_.has_dynamic_metrics()) s.dynamic_style_metrics_.erase(this);
	style_ = std::move(next);
	s.notify_display_state_changed(get_channel());
	refresh_style_metrics_();
}

void elem::set_style_assume_synced(style::target_known_node_ptr<elem>&& next){
	assert(is_on_scene_thread(get_scene()));
	if(get_scene().playing_draws_) return set_style(std::move(next));
	get_scene().style_bindings_.erase(this);
	apply_style_(std::move(next));
}

void elem::set_style_assume_synced(style::family_variant v){
	set_style_assume_synced(get_style_tree_manager().get_default<elem>(v));
}

void elem::set_style_assume_synced() noexcept{
	set_style_assume_synced(style::style_handle<elem>{});
}

void elem::set_style(style::family_variant v){
	sync_style_([v](elem& el) { el.set_style_assume_synced(v); });
}

void elem::set_style() noexcept{
	set_style(style::style_handle<elem>{});
}

bool elem::update(float delta_in_ticks){
	return true;
}

void elem::detach_from_scene() noexcept{
	assert(scene_ != nullptr);
	assert(is_on_scene_thread(get_scene()));
	if(!scene_refs_attached_){
		return;
	}

	scene_refs_attached_ = false;
	lifetime_stop_source_.request_stop();
	// atomically clear live_bit and bump generation so weak_handle<> sees the detach
	auto old_state = lifecycle_ref_.load(std::memory_order_relaxed);
	lifecycle_ref_word previous_state;
	do {
		previous_state = old_state;
		const auto new_state = (old_state & ~lifecycle_live_bit_) + lifecycle_generation_inc_;
		if(lifecycle_ref_.compare_exchange_weak(old_state, new_state,
			std::memory_order_acq_rel, std::memory_order_relaxed)){
			break;
		}
	} while(true);
	if(elem::is_lifecycle_destroying_(previous_state)){
		assert(false && "cannot detach a destroying elem");
		std::terminate();
	}
	scene_->layer_altitude_record_.erase(layer_altitude_, 1);
	scene_->drop_(this);
	if(is_at_display_stage()){
		scene_->notify_display_state_changed(get_channel());
	}
	is_at_display_stage_ = false;
	parent_ = nullptr;
}

void elem::schedule_layout_root_() noexcept{
	if(parent_ == nullptr){
		return;
	}
	get_scene().schedule_dirty_layout_root(this);
}

void elem::propagate_layout_dirty_upward_() noexcept{
	elem* cur = parent_;
	while(cur != nullptr){
		cur->layout_state.mark_subtree_dirty();
		if(cur->layout_state.is_relayout_boundary()){
			cur->schedule_layout_root_();
			return;
		}
		cur = cur->parent_;
	}
}

void elem::mark_subtree_self_dirty_() noexcept{
	layout_state.mark_self_dirty();
	for(auto&& elem_wrapper : collect_children()){
		elem_wrapper.for_each([](elem& child){
			child.mark_subtree_self_dirty_();
		});
	}
}

void elem::invalidate_layout(const layout_invalidation mode) noexcept{
	switch(mode){
	case layout_invalidation::self:
		layout_state.mark_self_dirty();
		schedule_layout_root_();
		break;

	case layout_invalidation::ancestors:
		propagate_layout_dirty_upward_();
		break;

	case layout_invalidation::self_and_ancestors:
		layout_state.mark_self_dirty();
		if(parent_ == nullptr){
			schedule_layout_root_();
		} else{
			propagate_layout_dirty_upward_();
		}
		break;

	case layout_invalidation::subtree_and_ancestors:
		mark_subtree_self_dirty_();
		if(parent_ == nullptr){
			schedule_layout_root_();
		} else{
			propagate_layout_dirty_upward_();
		}
		break;
	}
}

bool elem::update_abs_src(math::vec2 parent_content_src) noexcept{
	return util::try_modify(absolute_pos_, parent_content_src + relative_pos_);
}

bool elem::contains(const math::vec2 pos_relative) const noexcept{
	return bound_rel().contains_loose(pos_relative) &&
		(!parent() || parent()->parent_contain_constrain(parent()->transform_from_content_space(pos_relative)));
}

bool elem::contains_self(const math::vec2 pos_relative, const float margin) const noexcept{
	return bound_rel().expand(margin, margin).contains_loose(pos_relative);
}

bool elem::parent_contain_constrain(const math::vec2 pos_relative) const noexcept{
	return (!parent() || parent()->parent_contain_constrain(parent()->transform_from_content_space(pos_relative)));
}

bool elem::is_focused_scroll() const noexcept{
	assert(scene_ != nullptr);
	return scene_->inputs().is_scroll_focus(this);
}

bool elem::is_focused_key() const noexcept{
	assert(scene_ != nullptr);
	return scene_->inputs().is_key_focus(this);
}

bool elem::is_focused() const noexcept{
	assert(scene_ != nullptr);
	return scene_->inputs().is_cursor_focus(this);
}

bool elem::is_inbounded() const noexcept{
	assert(scene_ != nullptr);
	return scene_->inputs().contains_inbound(this);
}

void elem::set_focused_scroll(const bool focus) noexcept{
	this->scene_->inputs().set_scroll_focus(this, focus);
}

void elem::set_focused_key(const bool focus) noexcept{
	get_scene().inputs().set_key_focus(this, focus);
}

void elem::relocate_scene(scene& target_scene) noexcept{
	for(auto&& elem_wrapper : collect_children()){
		elem_wrapper.for_each([&](elem& e){
			e.relocate_self_scene(target_scene);
		});
	}

	relocate_self_scene(target_scene);
}

void elem::relocate_self_scene(scene& target_scene) noexcept{
	assert(&target_scene != scene_);

	scene_->decr_ref_count_();
	scene_ = &target_scene;
	scene_->incr_ref_count_();
}

void elem::mark_destroying_no_external_refs_() noexcept{
	const auto state = lifecycle_ref_.load(std::memory_order_acquire);
	if(elem::lifecycle_ref_count_(state) != 0u){
		assert(false && "cannot destroy an externally referenced elem");
		std::terminate();
	}
	lifecycle_ref_.store(lifecycle_destroying_bit_, std::memory_order_release);
}

bool elem::try_retain_external_ref_live_() noexcept{
	auto state = lifecycle_ref_.load(std::memory_order_acquire);
	while(elem::is_lifecycle_live_(state)){
		const auto count = elem::lifecycle_ref_count_(state);
		if(count == lifecycle_ref_mask_){
			assert(false && "elem external reference count overflow");
			std::terminate();
		}
		if(lifecycle_ref_.compare_exchange_weak(
			state,
			state + lifecycle_ref_word{1u},
			std::memory_order_acq_rel,
			std::memory_order_acquire)){
			if(is_live()){
				return true;
			}
			release_external_ref_();
			return false;
		}
	}
	return false;
}

void elem::retain_external_ref_existing_() noexcept{
	//TODO use unreachable in release?
	auto state = lifecycle_ref_.load(std::memory_order_acquire);
	while(!elem::is_lifecycle_destroying_(state)){
		const auto count = elem::lifecycle_ref_count_(state);
		if(count == 0u || count == lifecycle_ref_mask_){
			assert(false && "invalid elem external reference count");
			std::terminate();
		}
		if(lifecycle_ref_.compare_exchange_weak(
			state,
			state + lifecycle_ref_word{1u},
			std::memory_order_acq_rel,
			std::memory_order_acquire)){
			return;
		}
	}

	assert(false && "cannot retain a destroying elem");
	std::terminate();
}

void elem::release_external_ref_() noexcept{
	auto state = lifecycle_ref_.load(std::memory_order_acquire);
	while(!elem::is_lifecycle_destroying_(state)){
		const auto count = elem::lifecycle_ref_count_(state);
		if(count == 0u){
			assert(false && "elem external reference count underflow");
			std::terminate();
		}
		if(lifecycle_ref_.compare_exchange_weak(
			state,
			state - lifecycle_ref_word{1u},
			std::memory_order_acq_rel,
			std::memory_order_acquire)){
			return;
		}
	}

	assert(false && "cannot release a destroying elem");
	std::terminate();
}

std::uint32_t elem_ref_access::generation(const elem* e) noexcept{
	if(!e) return 0u;
	return e->lifecycle_generation();
}

bool elem_ref_access::is_live_generation(const elem* e, std::uint32_t gen) noexcept{
	if(!e) return false;
	return e->is_live_generation(gen);
}

void elem::update_altitude_(altitude_t height){
	if(layer_altitude_ == height){
		return;
	}
	scene_->layer_altitude_record_.erase(layer_altitude_, 1);
	layer_altitude_ = height;
	scene_->layer_altitude_record_.insert(height, 1);
	for (auto&& wrapper : collect_children()){
		wrapper.for_each([this](elem& child){
			child.update_altitude_(layer_altitude_ + 1);
		});
	}
}

void elem::init_altitude_(altitude_t height){
	layer_altitude_ = height;
	scene_->layer_altitude_record_.insert(height, 1);
}

events::dispatch_result util::thoroughly_esc(elem* where) noexcept{
	while(where){
		if(where->on_esc() == events::dispatch_result::handled){
			return events::dispatch_result::handled;
		}
		where = where->parent();
	}
	return events::dispatch_result::unhandled;
}
}
