module;

#include <cassert>

module mo_yanxi.gui.elem.scroll_pane;

import mo_yanxi.graphic.g2d;
import mo_yanxi.math.interpolation;

namespace mo_yanxi::gui{


	style::target_known_node_ptr<scroll_adaptor_base> scroll_adaptor_base::init_drawer_(){
		return post_sync_assign(*this, &scroll_adaptor_base::drawer, [](scroll_adaptor_base& b){
			return b.get_style_tree_manager().get_default<scroll_adaptor_base>();
		});
	}

	void scroll_adaptor_base::on_wheel(events::event_context& ctx, const events::wheel_event& e){
		if(!ctx.is_target_or_bubble_phase()) return;
		if(!(is_hori_scroll_active() || is_vert_scroll_active()))return;
		util::update_insert(
			*this, update_channel::position | (overlay_scroll_bars_ ? update_channel::draw : update_channel{}));
		auto cmp = -e.delta;
		const bool should_swap_for_shift = input_handle::matched(e.mode, input_handle::mode::shift);
		const bool should_swap_for_hori_only = is_hori_scroll_enabled()
			&& !is_vert_scroll_enabled()
			// Preserve native horizontal wheel / touchpad input. Only reinterpret vertical wheel
			// delta as horizontal scrolling when there is no horizontal delta available.
			&& std::abs(cmp.x) <= 0.001f
			&& std::abs(cmp.y) > 0.001f;
		if(should_swap_for_shift || should_swap_for_hori_only){
			cmp.swap_xy();
		}


		math::vec2 velocity_scale{};
		if(sensitivity_mode == scroll_pane_mode::absolute){
			velocity_scale = math::vec2{scroll_scale, scroll_scale};
		} else{
			velocity_scale = get_viewport_extent() * scroll_scale;
		}

		scroll_target_velocity_ = cmp * get_vel_clamp();
		scroll_target_velocity_.x *= velocity_scale.x;
		scroll_target_velocity_.y *= velocity_scale.y;


		scroll_velocity_ = scroll_target_velocity_;

		ctx.consume(*this);
	}

	void scroll_adaptor_base::on_pointer_drag(events::event_context& ctx, const events::pointer_drag_event& e){
		if(!ctx.is_target_or_bubble_phase()) return;
		if(e.key.as_mouse() != input_handle::mouse::LMB){
			return;
		}

		if(!scroll_bar_dragging_ && !is_scroll_bar_drag_hit(e.local_src)){
			return;
		}

		scroll_bar_dragging_ = true;
		util::update_insert(*this, update_channel::position | (overlay_scroll_bars_ ? update_channel::draw : update_channel{}));
		scroll_target_velocity_ = scroll_velocity_ = {};
		const auto trans = e.local_delta() * get_vel_clamp();

		const auto blank = get_viewport_extent() - math::vec2{bar_hori_length(), bar_vert_length()};
		const auto scroll_max = scrollable_extent();
		auto rst = scroll_.base;
		if(is_hori_scroll_enabled() && blank.x > 0.001f){
			rst.x += (trans.x / blank.x) * scroll_max.x;
		} else if(!is_hori_scroll_enabled()){
			rst.x = 0.f;
		}
		if(is_vert_scroll_enabled() && blank.y > 0.001f){
			rst.y += (trans.y / blank.y) * scroll_max.y;
		} else if(!is_vert_scroll_enabled()){
			rst.y = 0.f;
		}

		rst.clamp_xy({}, scroll_max);

		if(util::try_modify(scroll_.temp, rst)){
			require_scene_cursor_update();
		}

		ctx.consume(*this);
	}

	bool scroll_adaptor_base::update(const float delta_in_ticks){
		if(!elem::update(delta_in_ticks)) return false;

		// 先执行位移更新，以确定本帧是否发生了滚动位移
		{
			scroll_velocity_.lerp_inplace(scroll_target_velocity_, math::clamp(delta_in_ticks * scroll_velocity_sensitivity));
			scroll_target_velocity_.lerp_inplace({}, math::clamp(delta_in_ticks * scroll_velocity_sensitivity));

			if(util::try_modify(
				scroll_.base,
				math::fma(scroll_velocity_, delta_in_ticks, scroll_.base).clamp_xy({}, scrollable_extent()) *
				get_vel_clamp())){
				scroll_.resume();
				scroll_changed_in_update_ = true; // 标记本帧产生了滚动位移 [cite: 46]
				saved_scroll_ratio_ = scroll_progress_at(scroll_.base);
				util::update_insert(*this, update_channel::position);
			} else {
				scroll_changed_in_update_ = false;
			}
		}

		// 悬浮/滚动条动画逻辑重构
		if(overlay_scroll_bars_){
			// 判定条件：有滚动速度 OR 本帧产生了位移 [cite: 44]
			bool is_scrolling = scroll_changed_in_update_ || (scroll_velocity_.length2() > 0.1f);
			// 判定条件：鼠标在滚动条区域悬停 [cite: 64, 65]
			bool is_hovering = cursor_state().inbound && is_pos_in_bar_section(last_local_cursor_pos_)
				&& (is_hori_scroll_enabled() || is_vert_scroll_enabled());

			bool is_interacting = is_scrolling || is_hovering || scroll_.is_dirty();

			// 设置动态参数（支持运行时修改 fade 频率）
			bar_animator_.set_speed(1.0f / fade_duration_ticks);
			bar_animator_.set_exit_delay(fade_delay_ticks);

			if (is_interacting) {
				bar_animator_.set_target(true);
			} else {
				// 核心修改：只有当进度达到1（即进入active状态）后，才允许开启退出倒计时 [cite: 36]
				// 这保证了即便短促的滚动也会让 bar 完整显示后再慢慢消失
				if (bar_animator_.get_state() == util::anim_state::active) {
					bar_animator_.set_target(false);
				}
			}

			// 推进动画状态机 [cite: 20-31]
			bar_animator_.update(delta_in_ticks, []{}, []{});

			// 只要动画还在运行（包括等待退出期间），就保持重绘通道开启 [cite: 39]
			if(!bar_animator_.is_updating()) {
				util::update_erase(*this, update_channel::draw);
			} else {
				util::update_insert(*this, update_channel::draw);
			}
		}

		return true;
	}



	float scroll_adaptor_base::bar_draw_opacity(float inherited) const noexcept {
		return inherited * get_local_draw_opacity() * math::interp::smooth(get_bar_opacity());
	}

	void scroll_adaptor_base::draw_scroll_bar(fx::layer_param_pass_t param, float inherited) const{
		if(drawer){
			style::draw_direct(drawer, style::typed_draw_param<scroll_adaptor_base>{
				                   .param = draw_call_param{
					                   .current_subject = this,
					                   .draw_bound = content_bound_abs(),
					                   .opacity_scl = bar_draw_opacity(inherited)
				                   },
				                   .immut_args = {
					                   .layer = param
				                   }
			                   });
		}
	}

	void scroll_adaptor_base::record_draw_scroll_bar(draw_recorder& call_stack_builder) const{
		if(!drawer)return;
		call_stack_builder.push_call_enter(*this, [](const scroll_adaptor_base& s, const draw_call_param& p) static -> draw_call_param {
			const rect bound = s.content_bound_abs();
			const rect clipped = bound.intersection_with(p.draw_bound);
			return {
					.current_subject = !clipped.is_roughly_zero_area(0.01f) ? &s : nullptr,
					.draw_bound = clipped,
					.opacity_scl = s.bar_draw_opacity(p.opacity_scl)
				};
		});

		style::draw_record(drawer, call_stack_builder);

		call_stack_builder.push_call_leave();
	}

	void style::scroll_pane_bar_drawer::operator()(const typed_draw_param<scroll_adaptor_base>& p) const{
		const auto& element = p.subject();
		auto region = p->draw_bound;
		float opacityScl = p->opacity_scl;
		auto layer_param = p.immut_args.layer;

		if(layer_param.is_top() && opacityScl > 0.001f){
			each_scroll_rect(element, region, [&](math::raw_frect bar_rect, bool){
				element.renderer().push(graphic::g2d::rect_aabb{
						.v00 = bar_rect.vert_00(),
						.v11 = bar_rect.vert_11(),
						.vert_color = graphic::colors::light_gray.copy_set_a(opacityScl)
					});
			});
		}
	}
}
