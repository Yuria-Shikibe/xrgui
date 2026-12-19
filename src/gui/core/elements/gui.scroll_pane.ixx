module;

#include <cassert>
#include <mo_yanxi/adapted_attributes.hpp>

export module mo_yanxi.gui.elem.scroll_pane;

export import mo_yanxi.gui.infrastructure;
export import mo_yanxi.gui.layout.policies;
export import mo_yanxi.gui.elem.element_slot;
import mo_yanxi.math.matrix3;
import mo_yanxi.cond_exist;

import mo_yanxi.snap_shot;
import mo_yanxi.math;
import std;
import mo_yanxi.gui.util.animator;

namespace mo_yanxi::gui{
export
enum class scroll_pane_mode : std::uint8_t {
	absolute,
	proportional
};

namespace style{
export
struct scroll_pane_bar_drawer;
}

export
//TODO reduce protected fields
struct scroll_adaptor_base : elem{
public:
	scroll_pane_mode sensitivity_mode{scroll_pane_mode::absolute};
	float scroll_velocity_sensitivity{1.f};
	float scroll_scale{55.0f};

	inline void set_scroll_mode(scroll_pane_mode mode, float sensitivity){
		sensitivity_mode = mode;
		scroll_scale = sensitivity;
	}

	void set_scroll_mode(scroll_pane_mode mode){
		set_scroll_mode(mode, mode == scroll_pane_mode::proportional ? .1f : 55.f);
	}

protected:
	float scroll_bar_stroke_{20.0f};

	math::vec2 scroll_velocity_{};
	math::vec2 scroll_target_velocity_{};
	snap_shot<math::vec2> scroll_{};
	math::vec2 item_extent_cache_{};
	math::vec2 saved_scroll_ratio_{};

	layout::layout_specifier direction_{layout::layout_specifier::fixed(layout::direction::vertical)};
	std::optional<layout::direction> explicit_axes_;
	layout::sizing sizing_{layout::sizing::assigned};
	bool bar_caps_size{true};
	bool force_hori_scroll_enabled_{false};
	bool force_vert_scroll_enabled_{false};

	math::vec2 last_local_cursor_pos_{};
	bool overlay_scroll_bars_{false};
	bool scroll_changed_in_update_{false};
	bool scroll_bar_dragging_{false};

	util::animator<float, util::anime_dynamic_spec_v<float>, 0.f, util::anime_dynamic_spec_v<float>> bar_animator_{};


public:
	bool draw_track_if_locked{true};

private:
	enum class overlay_bar_state : std::uint8_t {
		hidden,
		fading_in,
		active,
		cooling_down,
		fading_out
	};
	overlay_bar_state overlay_state_{overlay_bar_state::hidden};

	style::target_known_node_ptr<scroll_adaptor_base> init_drawer_();

	style::target_known_node_ptr<scroll_adaptor_base> drawer{init_drawer_()};

public:

	float fade_delay_ticks{60.0f * 1.5f};
	float fade_duration_ticks{60.0f * 0.5f};


	[[nodiscard]] scroll_adaptor_base(scene& scene, elem* parent, const layout::layout_specifier policy)
		: elem(scene, parent), direction_{policy}{
		interactivity = interactivity_flag::enabled;

		extend_focus_until_mouse_drop = true;
		layout_state.intercept_lower_to_isolated = true;
		scene_audio_auto_proxy = false;
	}

	void set_scroll_axis(layout::direction axis){
		explicit_axes_ = axis;
		notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
	}

	void set_overlay_bar(bool enable){
		if(util::try_modify(overlay_scroll_bars_, enable)){
			notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		}
	}

	// 新增获取当前进度（透明度）的快捷函数
	[[nodiscard]] float get_bar_opacity() const noexcept {
		return overlay_scroll_bars_ ? bar_animator_.get_progress() : 1.0f;
	}

	[[nodiscard]] layout::direction get_direction() const noexcept override{
		return direction_.self();
	}

	[[nodiscard]] layout::layout_specifier get_layout_specifier() const noexcept{
		return direction_;
	}

	[[nodiscard]] layout::sizing get_sizing() const noexcept{
		return sizing_;
	}

	void set_sizing(layout::sizing policy){
		if(util::try_modify(sizing_, policy)){
			notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		}
	}

	[[nodiscard]] float get_scroll_bar_stroke() const noexcept{
		return scroll_bar_stroke_;
	}

	void set_scroll_bar_stroke(const float scroll_bar_stroke){
		if(util::try_modify(scroll_bar_stroke_, scroll_bar_stroke)){
			notify_layout_changed(propagate_mask::upper | propagate_mask::force_upper);
		}
	}

#pragma region Event
	void on_cursor_moved(const events::pointer_move_event& event) override{
		last_local_cursor_pos_ = event.local_dst - content_src_offset();
		if(overlay_scroll_bars_
			&& (is_hori_scroll_enabled() || is_vert_scroll_enabled())
			&& is_pos_in_bar_section(last_local_cursor_pos_)){
			util::update_insert(*this, update_channel::draw);
		}

		elem::on_cursor_moved(event);
	}

	void on_wheel(events::event_context& ctx, const events::wheel_event& e) override;


	void on_pointer_drag(events::event_context& ctx, const events::pointer_drag_event& e) override;

public:

#pragma endregion



protected:

	[[nodiscard]] bool parent_contain_constrain(math::vec2 relative_pos) const noexcept final{
		return rect{tags::from_extent, content_src_pos_rel(), get_viewport_extent()}.contains_loose(relative_pos) &&
			elem::parent_contain_constrain(relative_pos);
	}

	bool set_direction_impl(const layout::direction_setting setting) override{
		return util::update_direction_setting(
			setting,
			direction_,
			[this]{ return util::direction_or_none(search_parent_direction(true)); },
			[](const layout::direction parent_policy, const layout::layout_specifier specifier){
				return specifier.cache_from(parent_policy);
			},
			[this](const layout::direction policy){
				return direction_.clear_self().cache_from(policy);
			},
			[this](const auto&){
				notify_isolated_layout_changed();
			}
		);
	}
public:

	void on_inbound_changed(bool is_inbounded, bool changed) override{
		elem::on_inbound_changed(is_inbounded, changed);
		set_focused_scroll(is_inbounded);
		if(changed && overlay_scroll_bars_) util::update_insert(*this, update_channel::draw);
	}

	void on_focus_changed(bool is_focused) override{
		elem::on_focus_changed(is_focused);
	}

	bool update(const float delta_in_ticks) override;

	using elem::transform_to_content_space;
	using elem::transform_from_content_space;

	void transform_to_content_space(std::span<math::vec2> where_relative_in_parent) const noexcept final{
		elem::transform_to_content_space(where_relative_in_parent);
		for(auto& pos : where_relative_in_parent){
			pos += scroll_.temp;
		}
	}

	void transform_from_content_space(std::span<math::vec2> where_relative_in_child) const noexcept final{
		for(auto& pos : where_relative_in_child){
			pos -= scroll_.temp;
		}
		elem::transform_from_content_space(where_relative_in_child);
	}

#pragma region ScrollPaneGetters

public:
	[[nodiscard]] math::vec2 get_vel_clamp() const noexcept{
		return math::vector2{is_hori_scroll_enabled(), is_vert_scroll_enabled()}.as<float>();
	}

	[[nodiscard]] bool is_hori_scroll_enabled() const noexcept{
		return is_hori_scroll_active() || force_hori_scroll_enabled_;
	}

	[[nodiscard]] bool is_vert_scroll_enabled() const noexcept{
		return is_vert_scroll_active() || force_vert_scroll_enabled_;
	}

	[[nodiscard]] bool is_hori_scroll_active() const noexcept{
		float effective_w = content_width();
		if(!overlay_scroll_bars_ && (item_extent_cache_.y > content_height())){
			effective_w = math::fdim(effective_w, scroll_bar_stroke_);
		}
		return item_extent_cache_.x > effective_w;
	}

	[[nodiscard]] bool is_vert_scroll_active() const noexcept{
		float effective_h = content_height();
		if(!overlay_scroll_bars_ && (item_extent_cache_.x > content_width())){
			effective_h = math::fdim(effective_h, scroll_bar_stroke_);
		}
		return item_extent_cache_.y > effective_h;
	}

	[[nodiscard]] math::vec2 scrollable_extent() const noexcept{
		return (item_extent() - get_viewport_extent()).max({});
	}

	[[nodiscard]] math::nor_vec2 scroll_progress_at(const math::vec2 scroll_pos) const noexcept{
		const auto ext = scrollable_extent();
		return {
			ext.x > 0.01f ? (scroll_pos.x / ext.x) : 0.0f,
			ext.y > 0.01f ? (scroll_pos.y / ext.y) : 0.0f
		};
	}

	[[nodiscard]] math::vec2 item_extent() const noexcept{
		return item_extent_cache_;
	}

	[[nodiscard]] math::vec2 get_bar_extent() const noexcept{
		math::vec2 rst{};
		if(is_hori_scroll_enabled()) rst.y = scroll_bar_stroke_;
		if(is_vert_scroll_enabled()) rst.x = scroll_bar_stroke_;
		return rst;
	}

	[[nodiscard]] bool is_pos_in_bar_section(math::vec2 content_local_pos) const noexcept{
		auto max_ext = content_extent();
		auto min_ext = max_ext.copy().fdim(get_bar_extent());

		return (content_local_pos.x >= min_ext.x && content_local_pos.x <= max_ext.x) || (content_local_pos.y >= min_ext.y && content_local_pos.y <= max_ext.y);
	}

	style::cursor_style get_cursor_type(math::vec2 cursor_pos_at_content_local) const noexcept override{
		if(is_disabled()) return elem::get_cursor_type(cursor_pos_at_content_local);
		const bool hori = is_hori_scroll_enabled();
		const bool vert = is_vert_scroll_enabled();
		if(!hori && !vert) return elem::get_cursor_type(cursor_pos_at_content_local);

		if(scroll_bar_dragging_ || is_pos_in_bar_section(cursor_pos_at_content_local)){
			style::cursor_style rst{style::cursor_type::drag};
			if(hori){
				rst.push_dcor(style::cursor_decoration_type::to_left);
				rst.push_dcor(style::cursor_decoration_type::to_right);
			}
			if(vert){
				rst.push_dcor(style::cursor_decoration_type::to_up);
				rst.push_dcor(style::cursor_decoration_type::to_down);
			}
			return rst;
		}
		if(hori && vert) return {style::cursor_type::scroll};
		return {hori ? style::cursor_type::scroll_hori : style::cursor_type::scroll_vert};
	}

protected:
	[[nodiscard]] bool is_scroll_bar_drag_hit(math::vec2 elem_local_pos) const noexcept{
		if(!(is_hori_scroll_enabled() || is_vert_scroll_enabled())){
			return false;
		}
		return is_pos_in_bar_section(elem_local_pos - content_src_offset());
	}

	[[nodiscard]] bool is_scroll_bar_drag_active() const noexcept{
		return scroll_bar_dragging_;
	}

	void begin_scroll_bar_drag(){
		scroll_bar_dragging_ = true;
		scroll_.resume();
		scroll_target_velocity_ = scroll_velocity_ = {};
		util::update_insert(*this, update_channel::position | (overlay_scroll_bars_ ? update_channel::draw : update_channel{}));
	}

	bool end_scroll_bar_drag() noexcept{
		return std::exchange(scroll_bar_dragging_, false);
	}

public:
	[[nodiscard]] float bar_hori_length() const{
		const auto w = get_viewport_extent().x;
		const float theoretical_length = math::clamp_positive(math::min(w / item_extent_cache_.x, 1.0f) * w);
		const float min_length = math::min(scroll_bar_stroke_, w);
		return math::max(theoretical_length, min_length);
	}

	[[nodiscard]] float bar_vert_length() const{
		const auto h = get_viewport_extent().y;
		const float theoretical_length = math::clamp_positive(math::min(h / item_extent_cache_.y, 1.0f) * h);
		const float min_length = math::min(scroll_bar_stroke_, h);
		return math::max(theoretical_length, min_length);
	}

	[[nodiscard]] vec2 get_viewport_extent() const noexcept{
		if(overlay_scroll_bars_){
			return content_extent();
		}
		return content_extent().fdim(get_bar_extent());
	}

	[[nodiscard]] rect get_viewport() const noexcept{
		return {tags::from_extent, content_src_pos_abs(), get_viewport_extent()};
	}

	[[nodiscard]] math::vec2 get_scroll_offset() const noexcept{
		return scroll_.temp;
	}

	[[nodiscard]] rect get_hori_bar_rect() const noexcept{
		const auto [x, y] = content_src_pos_abs();
		const auto ratio = scroll_progress_at(scroll_.temp);
		const auto barSize = get_bar_extent();
		const auto width = bar_hori_length();
		return {
				x + ratio.x * (content_width() - barSize.x - width),
				y - barSize.y + content_height(),
				width,
				barSize.y
			};
	}

	[[nodiscard]] rect get_vert_bar_rect() const noexcept{
		const auto [x, y] = content_src_pos_abs();
		const auto ratio = scroll_progress_at(scroll_.temp);
		const auto barSize = get_bar_extent();
		const auto height = bar_vert_length();
		return {
				x - barSize.x + content_width(),
				y + ratio.y * (content_height() - barSize.y - height),
				barSize.x,
				height
			};
	}

	[[nodiscard]] float scroll_ratio_hori(const float pos) const{
		return math::clamp(pos / (item_extent_cache_.x - get_viewport_extent().x));
	}

	[[nodiscard]] float scroll_ratio_vert(const float pos) const{
		return math::clamp(pos / (item_extent_cache_.y - get_viewport_extent().y));
	}

	[[nodiscard]] math::vec2 scroll_ratio(const math::vec2 pos) const{
		auto [ix, iy] = item_extent_cache_;
		auto [vx, vy] = get_viewport_extent();

		return {
				is_hori_scroll_enabled() ? math::clamp(pos.x / (ix - vx)) : 0.f,
				is_vert_scroll_enabled() ? math::clamp(pos.y / (iy - vy)) : 0.f,
			};
	}
#pragma endregion

protected:
	[[nodiscard]] float bar_draw_opacity(float inherited) const noexcept;
	void draw_scroll_bar(fx::layer_param_pass_t param, float inherited = 1.f) const;
	void record_draw_scroll_bar(draw_recorder& call_stack_builder) const;
};

export
template <typename ElementType = elem_ptr, typename Interface = elem_slot_interface_schema_spec<ElementType, scroll_adaptor_base>>
struct scroll_adaptor : scroll_adaptor_base{
	using element_type = ElementType;
	using adaptor_interface_type = Interface;
	using slot_access = elem_slot_access<element_type, adaptor_interface_type, scroll_adaptor_base>;

	static constexpr bool is_elem_ptr = slot_access::is_elem_ptr;
	static constexpr bool is_elem_value = slot_access::is_elem_value;
	static constexpr bool is_elem_child = slot_access::is_elem_child;

public:
	ADAPTED_NO_UNIQUE_ADDRESS adaptor_interface_type item_adaptor{};

private:
	element_type item_;
	cond_exist<elem*, is_elem_value> children_ptr_cache_{&item_};

public:
	[[nodiscard]] scroll_adaptor(scene& scene, elem* parent, const layout::layout_specifier policy) requires (!is_elem_child)
		: scroll_adaptor_base(scene, parent, policy), item_{}{
	}

	template <typename... Args>
		requires std::constructible_from<element_type, scene&, elem*, Args&&...>
	[[nodiscard]] scroll_adaptor(scene& scene, elem* parent, const layout::layout_specifier policy, Args&&... args) requires
		(is_elem_value || (is_elem_ptr && sizeof...(Args) > 0))
		: scroll_adaptor_base(scene, parent, policy), item_(scene, this, std::forward<Args>(args)...){
		if constexpr(is_elem_ptr){
			if(!*item_.raw_addr()) throw std::invalid_argument("scroll_pane requires content");
		}
	}

	// Dynamic panes must own a child before layout or input can observe them.
	template <typename First, typename... Args>
		requires (is_elem_ptr && std::constructible_from<element_type, scene&, elem*, First&&, Args&&...>)
	[[nodiscard]] scroll_adaptor(scene& scene, elem* parent, First&& first, Args&&... args)
		: scroll_adaptor(scene, parent, layout::layout_specifier::fixed(layout::direction::vertical),
		                 std::forward<First>(first), std::forward<Args>(args)...){
	}

	[[nodiscard]] scroll_adaptor(scene& scene, elem* parent) requires (!is_elem_ptr)
		: scroll_adaptor(scene, parent, layout::layout_specifier::fixed(layout::direction::vertical)){
	}

	[[nodiscard]] elem_span exposed_children() const noexcept override {
		return slot_access::exposed_children(item_, children_ptr_cache_);
	}

	void record_draw_layer(draw_recorder& call_stack_builder) const override{
		elem::record_draw_layer(call_stack_builder);

		call_stack_builder.push_call_enter(
			*this, [](const scroll_adaptor& s, const draw_call_param& p) static -> draw_call_param{
				const auto viewport_clip = s.get_viewport().intersection_with(p.draw_bound);
				const float opacity_scl = util::get_final_draw_opacity(s, p);

				if(opacity_scl < 0.f || viewport_clip.is_roughly_zero_area(0.01f)){
					return {
							.current_subject = nullptr,
							.draw_bound = viewport_clip,
							.opacity_scl = opacity_scl
						};
				}

				const bool activeHori = s.is_hori_scroll_active();
				const bool activeVert = s.is_vert_scroll_active();

				s.renderer().push_scissor({viewport_clip});
				if(activeHori || activeVert){
					s.renderer().top_viewport().push_local_transform(math::mat3{}.idt().set_translation(-s.scroll_.temp));
				}
				s.renderer().notify_viewport_changed();

				auto draw_bound = viewport_clip;
				if(activeHori || activeVert){
					draw_bound.move(s.scroll_.temp);
				}

				return {
						.current_subject = &s,
						.draw_bound = draw_bound,
						.opacity_scl = opacity_scl
					};
			});

		slot_access::record_draw_layer(
			item_adaptor,
			item_,
			*this,
			call_stack_builder,
			[](const scroll_adaptor& s, const draw_call_param& p, const draw_immut_args& args){
				s.adaptor_draw_layer(p.draw_bound, p.opacity_scl, args.layer);
			});


		call_stack_builder.push_call_leave(
			*this, [](const scroll_adaptor& s, const draw_call_param& p) static{

				const bool activeHori = s.is_hori_scroll_active();
				const bool activeVert = s.is_vert_scroll_active();

				if(activeHori || activeVert){
					s.renderer().top_viewport().pop_local_transform();
				}
				s.renderer().pop_scissor();
				s.renderer().notify_viewport_changed();
			});

		record_draw_scroll_bar(call_stack_builder);
	}


	template <elem_init_func Fn, typename... Args>
	auto& create(Fn&& init, Args&&... args) requires(is_elem_ptr){
		this->item_ = elem_ptr{
				get_scene(), this, [&, this](elem_init_func_create_t<Fn>& e){
					init(e);
				},
				std::forward<Args>(args)...
			};
		update_children_abs_src();
		notify_isolated_layout_changed();
		return static_cast<elem_init_func_create_t<Fn>&>(*this->item_);
	}

	template <std::derived_from<elem> E, typename... Args>
	E& emplace(Args&&... args) requires(is_elem_ptr){
		this->item_ = elem_ptr{get_scene(), this, std::in_place_type<E>, std::forward<Args>(args)...};
		update_children_abs_src();
		notify_isolated_layout_changed();

		return static_cast<E&>(*this->item_);
	}

	bool update(const float delta_in_ticks) override{
		if(!scroll_adaptor_base::update(delta_in_ticks)) return false;

		if(scroll_changed_in_update_){
			update_children_abs_src();
		}

		adaptor_update(delta_in_ticks);
		return true;
	}

	void layout_elem() override{
		elem::layout_elem();
		update_item_layout();

		if(auto new_scroll_base = saved_scroll_ratio_ * scrollable_extent(); util::try_modify(scroll_.base, new_scroll_base.clamp_xy({}, scrollable_extent()))){
			scroll_.resume();
		}
	}

	bool update_abs_src(math::vec2 parent_content_src) noexcept final{
		if(elem::update_abs_src(parent_content_src)){
			update_children_abs_src();
			return true;
		}
		return false;
	}


	void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override{
		elem::on_pointer_button(ctx, event);
		if(!ctx.is_target_or_bubble_phase()) return;
		if(event.key.as_mouse() != input_handle::mouse::LMB){
			return;
		}

		if(event.key.action == input_handle::act::press){
			if(!is_scroll_bar_drag_hit(event.local_pos)){
				return;
			}

			begin_scroll_bar_drag();
			ctx.consume(*this);
			return;
		}

		if(event.key.action == input_handle::act::release){
			bool handled = end_scroll_bar_drag();
			scroll_.apply();
			saved_scroll_ratio_ = scroll_progress_at(scroll_.base);
			if(handled)ctx.consume(*this);
		}
	}
protected:
	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints limits) override {
		auto measured = measure_viewport(limits,false);
		if(!measured) return std::nullopt;
		auto desired = measured->size + measured->bars;
		if(sizing_ == layout::sizing::prefer) desired.max(get_prefer_content_extent().value_or(math::vec2{}));
		return limits.clamp(desired);
	}

	bool set_direction_impl(const layout::direction_setting setting) override{
		const auto changed = scroll_adaptor_base::set_direction_impl(setting);
		if(changed){
			update_item_layout();
			return true;
		}
		return setting.is_policy();
	}

private:
	[[nodiscard]] layout::direction effective_item_direction() const noexcept{
		if(explicit_axes_) return *explicit_axes_;
		const auto policy = get_direction();
		if(policy != layout::direction::none){
			return policy;
		}

		if(const auto item_policy = slot_access::direction(item_adaptor, item_)){
			switch(*item_policy){
			case layout::direction::vertical:
			case layout::direction::horizontal:
				return *item_policy;
			default:
				break;
			}
		}

		return layout::direction::none;
	}

	struct viewport_measure {
		math::vec2 size{}, bars{};
	};
	// A non-overlay bar consumes cross-axis space. Each axis can acquire
	// a bar once, hence two corrections and one final measurement suffice.
	std::optional<viewport_measure> measure_viewport(layout::constraints limits, bool arrange){
		using namespace layout;
		const auto axis = effective_item_direction();
		const auto viewport = limits.potential_extent();
		viewport_measure result;
		for(unsigned pass=0; pass<3; ++pass){
			const auto room = viewport.copy().fdim(result.bars);
			constraints child;
			if(axis != direction::none){
				const auto [cross,main] = get_vec_ptr(axis);
				child.set_cross(axis,room.*cross);
			}
			if(arrange) adaptor_set_prefer_extent(room);
			auto measured = adaptor_pre_acq_size(child);
			if(!measured) return std::nullopt;
			result.size = *measured;
			if(!bar_caps_size || overlay_scroll_bars_) break;
			auto bars = result.bars;
			if(result.size.x > room.x) bars.y = scroll_bar_stroke_;
			if(result.size.y > room.y) bars.x = scroll_bar_stroke_;
			if(bars == result.bars) break;
			result.bars = bars;
		}
		return result;
	}

	void update_item_layout(){
		force_hori_scroll_enabled_ = force_vert_scroll_enabled_ = false;
		if(auto measured = measure_viewport(content_extent(),true)){
			force_hori_scroll_enabled_ = measured->bars.y > 0;
			force_vert_scroll_enabled_ = measured->bars.x > 0;
			slot_access::for_elem(item_,[&](elem& child){ child.restriction_extent = measured->size; });
			adaptor_resize(measured->size,propagate_mask::lower);
		} else {
			slot_access::for_elem(item_,[&](elem& child){
				const auto axis = effective_item_direction();
				const math::bool2 fill{axis == layout::direction::vertical,axis == layout::direction::horizontal};
				util::apply_child_fill_axes(child,content_extent(),fill,!fill);
			});
		}
		adaptor_layout_elem();
		if(overlay_scroll_bars_) this->post_task([](elem& e){util::update_insert(e, update_channel::draw);});
	}

	void update_children_abs_src() noexcept{
		adaptor_update_abs_src(content_src_pos_abs());
		require_scene_cursor_update();
	}

#pragma region GenericAdaptors

public:
	template <typename S>
	auto& get_item(this S& self) requires(!is_elem_ptr){
		return slot_access::get_item(self.item_);
	}

	template <typename S>
	auto& get_elem(this S& self) noexcept requires(is_elem_child){
		return slot_access::get_elem(self.item_);
	}

protected:
	void adaptor_update(const float delta_in_ticks){
		slot_access::update(item_adaptor, item_, delta_in_ticks);
	}

	void adaptor_draw_layer(rect clipSpace, float opacityScl, fx::layer_param_pass_t param) const{
		slot_access::draw_layer(item_adaptor, item_, *this, clipSpace, opacityScl, param);
	}

	void adaptor_layout_elem(){
		slot_access::layout_elem(item_adaptor, item_);
		item_extent_cache_ = get_real_item_extent();
	}

	void adaptor_set_prefer_extent(math::vec2 ext){
		slot_access::set_prefer_extent(item_adaptor, item_, ext);
	}

	void adaptor_on_context_sync_bind(){
		slot_access::on_context_sync_bind(item_adaptor, item_);
	}

	void adaptor_update_abs_src(math::vec2 pos) noexcept{
		slot_access::update_abs_src(item_adaptor, item_, pos);
	}

	std::optional<math::vec2> adaptor_pre_acq_size(layout::constraints bound){
		return slot_access::pre_acq_size(item_adaptor, item_, bound);
	}

	bool adaptor_resize(const math::vec2 size, propagate_mask temp_mask){
		auto rst = slot_access::resize(item_adaptor, item_, size, temp_mask);
		item_extent_cache_ = get_real_item_extent();
		return rst;
	}

	[[nodiscard]] math::vec2 get_real_item_extent() const noexcept{
		return slot_access::get_extent(item_adaptor, item_);
	}
#pragma endregion
};

namespace style{
struct scroll_pane_bar_drawer {
	using target_type = scroll_adaptor_base;

	float minor_near_margin_ratio{0.25f};
	float minor_far_margin_ratio{0.05f};

protected:
	math::raw_frect get_scroll_region(const scroll_adaptor_base& element, float isHori){
		float math::vec2::* major = isHori ? &math::vec2::x : &math::vec2::y;
		float math::vec2::* minor = isHori ? &math::vec2::y : &math::vec2::x;

		const auto barSize = element.get_bar_extent();

		const float margin_near = element.get_scroll_bar_stroke() * minor_near_margin_ratio;
		const float margin_far = element.get_scroll_bar_stroke() * minor_far_margin_ratio;
		const float shrink = margin_near + margin_far;

		math::vec2 bar_extent;
		bar_extent.*major = element.get_viewport_extent().*major;
		bar_extent.*minor = math::fdim(barSize.*minor, shrink);

		auto pos = element.content_src_pos_abs();
		pos.*minor += -barSize.*minor + element.content_extent().*minor + margin_near;

		return math::raw_frect{pos, bar_extent};
	}

	template <std::invocable<math::raw_frect, bool> BarConsumer, std::invocable<math::raw_frect, bool>
		LockBarConsumer>
	void each_scroll_rect(const scroll_adaptor_base& element, math::frect region, BarConsumer barConsumer,
	                      LockBarConsumer lockBarConsumer) const{
		const bool activeHori = element.is_hori_scroll_active();
		const bool activeVert = element.is_vert_scroll_active();

		const bool logicHori = element.is_hori_scroll_enabled();
		const bool logicVert = element.is_vert_scroll_enabled();

		if(logicHori || logicVert){
			const auto barSize = element.get_bar_extent();

			const float margin_near = element.get_scroll_bar_stroke() * minor_near_margin_ratio;
			const float margin_far = element.get_scroll_bar_stroke() * minor_far_margin_ratio;
			const float shrink = margin_near + margin_far;

			auto draw_rect = [&](bool isHori, bool active){
				float math::vec2::* major = isHori ? &math::vec2::x : &math::vec2::y;
				float math::vec2::* minor = isHori ? &math::vec2::y : &math::vec2::x;

				if(active){
					math::raw_frect bar_rect = isHori
						                           ? element.get_hori_bar_rect()
						                           : element.get_vert_bar_rect();
					bar_rect.extent.*minor = math::fdim(bar_rect.extent.*minor, shrink);
					bar_rect.src.*minor += margin_near;

					std::invoke(barConsumer, bar_rect, isHori);
				} else if(element.draw_track_if_locked){
					math::vec2 bar_extent;
					bar_extent.*major = element.get_viewport_extent().*major;
					bar_extent.*minor = math::fdim(barSize.*minor, shrink);
					auto pos = region.src;
					pos.*minor += -barSize.*minor + element.content_extent().*minor + margin_near;

					std::invoke(lockBarConsumer, math::raw_frect{pos, bar_extent}, isHori);
				}
			};

			if(logicHori){
				draw_rect(true, activeHori);
			}

			if(logicVert){
				draw_rect(false, activeVert);
			}
		}
	}

	template <std::invocable<math::raw_frect, bool> BarConsumer>
	void each_scroll_rect(const scroll_adaptor_base& element, math::frect region,
	                      BarConsumer barConsumer) const{
		this->each_scroll_rect(element, region, barConsumer, barConsumer);
	}

	public:
	void operator()(const typed_draw_param<scroll_adaptor_base>& p) const;
};

export
inline auto make_default_scroll_pane_style(){
	return make_tree_node_ptr(tree_leaf{scroll_pane_bar_drawer{}});
}
}

/**
 * @brief NOT RECOMMENDED TO USE unless it is trully dynmaic
 * @warning in most cases, generic scroll pane is not recommended to use, use scroll adaptor instead.
 */
export
using scroll_pane = scroll_adaptor<elem_ptr>;
}
