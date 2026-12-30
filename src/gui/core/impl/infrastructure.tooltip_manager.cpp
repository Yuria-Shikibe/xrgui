module;

#include <cassert>

module mo_yanxi.gui.infrastructure;
import mo_yanxi.gui.action.elem;

namespace mo_yanxi::gui::tooltip{
void tooltip_instance::update_position(const align_config& policy, const math::vec2 cursor_pos){
	const auto elemOffset = align::get_offset_of(policy.align, element->extent());
	math::vec2 followOffset{elemOffset};

	switch(policy.follow){
	case anchor_type::cursor :{
		followOffset += cursor_pos;
		break;
	}
	case anchor_type::initial_pos :{
		if(!is_pos_set()){
			followOffset += cursor_pos;
		} else{
			followOffset = last_pos;
		}

		break;
	}
	case anchor_type::owner :{
		followOffset += policy.pos.value_or({});

		break;
	}
	default : break;
	}

	rect region{tags::unchecked, tags::from_extent, followOffset, element->extent()};
	region = math::rect::fit_rect_within_bound(element->get_scene().get_region(), region);
	last_pos = region.src;
	element->set_rel_pos(region.src);
	element->update_abs_src({});
}

void tooltip_instance::update_position(const math::vec2 cursor_pos){
	assert(owner != nullptr);
	update_position(owner->tooltip_get_align_config(), cursor_pos);
}

void tooltip_instance::update_layout(const math::vec2 cursor_pos){
	assert(owner != nullptr);

	const auto policy = owner->tooltip_get_align_config();

	if(element->layout_state.is_dirty()){
		auto sz = element->pre_acquire_size(policy.extent).value_or(
			policy.extent.potential_extent().inf_to0().clamp_xy({60, 60}, element->get_scene().get_region().extent()));
		element->resize_for_layout(sz);

		element->layout_elem();
	}

	update_position(policy, cursor_pos);
}

tooltip_instance& tooltip_manager::append_tooltip(
	spawner& owner,
	bool belowScene,
	bool fade_in){
	auto rst = owner.tooltip_setup();
	assert(rst != nullptr);
	return append_tooltip(owner, std::move(rst), belowScene, fade_in);
}

tooltip_instance& tooltip_manager::append_tooltip(spawner& owner, elem_ptr&& elem,
	bool belowScene, bool fade_in){

	auto& scene = owner.tooltip_get_scene();
	elem->element_channel_ = elem_tree_channel::tooltip;
	auto& val = actives_.emplace_back(std::move(elem), &owner);
	val.element->layout_state.mark_self_dirty();
	val.update_layout(scene.get_cursor_pos());
	scene.request_cursor_update();


	if(fade_in){
		val.element->set_propagate_opacity(0.f);
		val.element->push_action<action::alpha_action>(10.f, nullptr, 1.f);
	}

	drawSequence.push_back({val.element.get(), belowScene});
	return val;
}

tooltip_instance* tooltip_manager::try_append_tooltip(spawner& owner, bool belowScene, bool fade_in){
	if(!owner.has_tooltip() && owner.tooltip_should_build(owner.tooltip_get_scene().get_cursor_pos())){
		return &append_tooltip(owner, belowScene, fade_in);
	}
	return nullptr;
}

void tooltip_manager::update(
	float delta_in_time,
	math::vec2 cursor_pos,
	bool is_mouse_pressed){
	updateDropped(delta_in_time);

	for (auto&& active : actives_){
		active.element->update(delta_in_time);
		active.update_position(cursor_pos);
	}

	if(!is_mouse_pressed){
		const auto r_last_hovered = std::ranges::find_if(actives_ | std::views::reverse, [&, this](const tooltip_instance& toolTip){
			if(toolTip.owner->tooltip_should_drop(cursor_pos)) return false;

			const auto follow = toolTip.owner->tooltip_get_align_config().follow;
			const bool selfContains = follow != anchor_type::cursor && toolTip.element->contains_self(cursor_pos, MarginSize);
			const bool ownerContains = follow != anchor_type::initial_pos && toolTip.owner->tooltip_spawner_contains(cursor_pos);

			return selfContains || ownerContains || toolTip.owner->tooltip_should_maintain(cursor_pos);
		});

		auto keep_end = r_last_hovered.base();

		for(auto it = actives_.begin(); it != keep_end; ++it) {
			it->drop_timer = 0.f;
		}

		auto drop_it = actives_.end();
		for(auto it = keep_end; it != actives_.end(); ++it) {
			it->drop_timer += delta_in_time;

			if (it->drop_timer >= DropDelayTime && drop_it == actives_.end()) {
				drop_it = it;
			}
		}

		if (drop_it != actives_.end()) {
			drop_since(drop_it);
		}
	}
}

events::dispatch_result tooltip_manager::on_esc(){
	for (auto&& elem : actives_ | std::views::reverse){
		if(util::thoroughly_esc(elem.element.get()) != events::dispatch_result::unhandled){
			return events::dispatch_result::handled;
		}
	}

	if(!actives_.empty()){
		drop_back();
		return events::dispatch_result::handled;
	}

	return events::dispatch_result::unhandled;
}

bool tooltip_manager::drop(ActivesItr be, ActivesItr se){
	if(be == se)return false;

	auto range = std::ranges::subrange{be, se};
	for (auto && validToolTip : range){
		validToolTip.owner->on_tooltip_drop();
		validToolTip.element->detach_from_scene_recursively();
	}

	dropped.append_range(range | std::ranges::views::as_rvalue | std::views::transform([](tooltip_instance&& validToolTip){
		return tooltip_expired{std::move(validToolTip.element), RemoveFadeTime};
	}));

	actives_.erase(be, se);
	return true;
}

void tooltip_manager::updateDropped(float delta_in_time){
	for (auto&& tooltip : dropped){
		tooltip.remainTime -= delta_in_time;
		tooltip.element->update(delta_in_time);
		tooltip.element->set_propagate_opacity(tooltip.remainTime / RemoveFadeTime);
		if(tooltip.remainTime <= 0){
			std::erase(drawSequence, tooltip.element.get());
		}
	}

	std::erase_if(dropped, [&](decltype(dropped)::reference dropped){
		return dropped.remainTime <= 0;
	});
}



bool tooltip_manager::has_dirty_layout() const noexcept{
	for(const auto& active : actives_){
		if(active.element->layout_state.is_dirty()){
			return true;
		}
	}
	return false;
}

void tooltip_manager::layout_dirty(const math::vec2 cursor_pos){
	for(auto& active : actives_){
		if(active.element->layout_state.is_dirty()){
			active.update_layout(cursor_pos);
		}
	}
}

void spawner::tooltip_drop(){
	//TODO
}

}
