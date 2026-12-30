module;

#include <mo_yanxi/adapted_attributes.hpp>

export module mo_yanxi.gui.elem.split_pane;

import mo_yanxi.gui.elem.head_body_elem;
import mo_yanxi.gui.layout.policies;
import mo_yanxi.snap_shot;
import std;

import mo_yanxi.graphic.g2d;

namespace mo_yanxi::gui{
export
struct split_pane : head_body_no_invariant{
private:
	snap_shot<float> separator_position_{.5f};
	math::range min_margin{0.1f, 0.1f};


	enum class drag_state{
		idle,
		entering,
		dragging,
		exiting
	};

	drag_state current_drag_state_{drag_state::idle};
	float drag_progress_{0.f};

	void update_separator(){
		bool changed = util::try_modify(item_size[0], layout::fill(separator_position_.base));
		changed |= util::try_modify(item_size[1], layout::fill(1.f - separator_position_.base));
		if(changed){
			invalidate_layout_content();
		}
	}

	void move_separator(math::vec2 delta){
		auto [major_p, minor_p] = layout::get_vec_ptr(get_direction());
		auto offset_in_minor = delta.*minor_p;
		auto minor_ext = content_extent().*minor_p - pad_ * get_scaling().*minor_p;
		if(minor_ext <= 0) return;
		auto delta_offset = offset_in_minor / minor_ext;



		util::try_modify(separator_position_.temp,
		                 math::clamp(separator_position_.base + delta_offset, min_margin.from, 1.f - min_margin.to));
	}

	[[nodiscard]] bool is_separator_hit(math::vec2 elem_local_pos) const{
		return get_separator_region_element_local().contains_loose(elem_local_pos - content_src_offset());
	}

	void begin_separator_drag(){
		separator_position_.resume();
		if(current_drag_state_ == drag_state::idle || current_drag_state_ == drag_state::exiting){
			current_drag_state_ = drag_state::entering;
			util::update_insert(*this, update_channel::layout);
		}
	}

	bool end_separator_drag(){
		if(current_drag_state_ == drag_state::dragging || current_drag_state_ == drag_state::entering){
			current_drag_state_ = drag_state::exiting;
			util::update_insert(*this, update_channel::layout);
			return true;
		}

		return false;
	}

public:
	split_pane(scene& scene, elem* parent, const layout::directional_layout_specifier direction)
		: head_body_no_invariant(scene, parent, direction){
		extend_focus_until_mouse_drop = true;
		interactivity = interactivity_flag::enabled;
		set_head_size(layout::fill(.5f));
		set_body_size(layout::fill(.5f));
	}

	split_pane(scene& scene, elem* parent)
		: split_pane(scene, parent, layout::directional_layout_specifier::fixed(layout::direction::horizontal)){
	}

	bool update(float delta_in_ticks) override{
		if(head_body_no_invariant::update(delta_in_ticks)){
			update_state(delta_in_ticks / 45.f);
			return true;
		} else{
			return false;
		}
	}


	void update_state(float dt){
		constexpr float fade_speed = 5.0f;
		bool changed = false;

		if(current_drag_state_ == drag_state::entering){
			drag_progress_ += dt * fade_speed;
			if(drag_progress_ >= 1.0f){
				drag_progress_ = 1.0f;
				current_drag_state_ = drag_state::dragging;
				util::update_erase(*this, update_channel::layout);
			}
			changed = true;
		} else if(current_drag_state_ == drag_state::exiting){
			drag_progress_ -= dt * fade_speed;
			if(drag_progress_ <= 0.0f){
				drag_progress_ = 0.0f;
				current_drag_state_ = drag_state::idle;
				util::update_erase(*this, update_channel::layout);
			}
			changed = true;
		}

		if(changed){

			set_children_opacity_with_scl(math::lerp(1.0f, 0.2f, drag_progress_));
		}
	}

	void set_split_pos(float p){
		if(util::try_modify(separator_position_.base, math::clamp(p, min_margin.from, 1.f - min_margin.to))){
			separator_position_.resume();
			update_separator();
		}
	}

	[[nodiscard]] math::range get_min_margin() const{
		return min_margin;
	}

	void set_min_margin(math::range min_margin){
		if(min_margin.from + min_margin.to > 1.001f){
			throw std::out_of_range("margin sum > 1");
		}

		min_margin.from = math::clamp(min_margin.from);
		min_margin.to = math::clamp(min_margin.to);
		if(util::try_modify(this->min_margin, min_margin)){
		}
	}

	void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override{
		head_body_no_invariant::on_pointer_button(ctx, event);
		if(!ctx.is_target_or_bubble_phase()) return;
		if(event.key.as_mouse() != input_handle::mouse::LMB){
			return;
		}

		if(event.key.action == input_handle::act::press){
			if(!is_separator_hit(event.local_pos)){
				return;
			}

			begin_separator_drag();
			ctx.consume(*this);
			return;
		}

		if(event.key.on_release()){
			bool handled = end_separator_drag();

			if(separator_position_.is_dirty()){
				separator_position_.apply();
				update_separator();
				handled = true;
			}

			if(handled)ctx.consume(*this);
		}
	}

	void on_pointer_drag(events::event_context& ctx, const events::pointer_drag_event& event) override{
		if(!ctx.is_target_or_bubble_phase()) return;
		if(event.key.as_mouse() != input_handle::mouse::LMB){
			return;
		}

		if(current_drag_state_ == drag_state::idle || current_drag_state_ == drag_state::exiting){
			if(!is_separator_hit(event.local_src)){
				return;
			}


			begin_separator_drag();
		}


		move_separator(event.local_delta());
		ctx.consume(*this);
	}

	void record_draw_layer(draw_recorder& call_stack_builder) const override{
		head_body::record_draw_layer(call_stack_builder);

		call_stack_builder.push_call_noop(
			*this, [](const split_pane& s, const draw_call_param& p, const draw_immut_args& args) static{
				const rect bound = s.bound_abs();
				bool enable_split_draw = p.draw_bound.overlap_exclusive(bound) && (s.separator_position_.is_dirty() || s
					.drag_progress_ > 0.0f);
				if(!enable_split_draw) return;
				const float paneOpacity = util::get_final_draw_opacity(s, p);
				const auto [major_p, minor_p] = layout::get_vec_ptr(s.get_direction());
				auto src = s.content_src_pos_abs();

				math::vec2 off{};
				math::vec2 ext{};
				const float gap = s.get_pad() * s.get_scaling().*minor_p;
				off.*minor_p = s.separator_position_.temp * std::fdim(s.content_extent().*minor_p,gap) + gap/2;
				ext.*major_p = s.content_extent().*major_p;

				src += off;
				bool any = s.head().get_style() || s.body().get_style();

				if(!any){
					s.renderer().push(graphic::g2d::line{
							.src = src,
							.dst = src + ext,
							.color = {graphic::colors::white, graphic::colors::white},
							.stroke = 4,
						});
				}

				ext.*minor_p -= gap / 2.f;
				if(s.head().get_style())
					s.head().draw_style({tags::from_vertex, s.content_src_pos_abs(), src + ext}, args.layer,
					                    paneOpacity * s.drag_progress_ * 4.f);
				src.*minor_p += gap / 2.f;
				if(s.body().get_style())
					s.body().draw_style({
					                    tags::from_vertex, s.content_src_pos_abs() + s.content_extent(),
					                    src
					                }, args.layer, paneOpacity * s.drag_progress_ * 4.f);
			});
	}


	style::cursor_style get_cursor_type(math::vec2 cursor_pos_at_content_local) const noexcept override{
		const bool hit = current_drag_state_ == drag_state::dragging || current_drag_state_ == drag_state::entering || is_separator_hit(cursor_pos_at_content_local);

		if(hit){
			style::cursor_style rst{style::cursor_type::none};
			if(get_direction() == layout::direction::horizontal){
				rst.push_dcor(style::cursor_decoration_type::to_left);
				rst.push_dcor(style::cursor_decoration_type::to_right);
			} else{
				rst.push_dcor(style::cursor_decoration_type::to_up);
				rst.push_dcor(style::cursor_decoration_type::to_down);
			}
			return rst;
		} else{
			return style::cursor_style{style::cursor_type::regular};
		}
	}
};
}
