export module mo_yanxi.gui.elem.slider;

export import mo_yanxi.gui.infrastructure;

import mo_yanxi.gui.elem.slider_logic;
import mo_yanxi.snap_shot;
import mo_yanxi.math;
import std;

namespace mo_yanxi::gui {

export template <std::size_t Dim, typename Derived> struct slider_base;
export struct slider1d;
export struct slider2d;

namespace style {
    export struct draw_slider1d_default {
        using target_type = slider1d;

        void operator()(const typed_draw_param<slider1d>& p) const;
    };

    export struct draw_slider2d_default {
        using target_type = slider2d;

        void operator()(const typed_draw_param<slider2d>& p) const;
    };

    export inline auto make_default_slider1d_style() {
        return make_tree_node_ptr(tree_leaf{draw_slider1d_default{}});
    }

    export inline auto make_default_slider2d_style() {
        return make_tree_node_ptr(tree_leaf{draw_slider2d_default{}});
    }
}




export template <std::size_t Dim, typename Derived>
struct slider_base : elem {
    static_assert(Dim == 1 || Dim == 2, "Only 1D and 2D sliders are supported");

    using value_type = float;
    using logic_type = slider_nd<value_type, Dim>;
    using array_type = std::array<value_type, Dim>;

    logic_type bar;

    float approach_speed_scl = 0.05f;


    array_type scroll_sensitivity;
    array_type sensitivity;
    array_type bar_handle_extent;

protected:
    bool smooth_scroll_{};
    bool smooth_drag_{};
    bool smooth_jump_{};

    std::optional<array_type> drag_src_{std::nullopt};


    [[nodiscard]] Derived& derived() noexcept { return static_cast<Derived&>(*this); }
    [[nodiscard]] const Derived& derived() const noexcept { return static_cast<const Derived&>(*this); }


    [[nodiscard]] array_type extract_vec2(math::vec2 v) const noexcept {
        if constexpr (Dim == 1) {
            return {derived().is_vertical() ? v.y : v.x};
        } else {
            return {v.x, v.y};
        }
    }

    [[nodiscard]] math::vec2 expand_to_vec2(const array_type& a) const noexcept {
        if constexpr (Dim == 1) {
            return derived().is_vertical() ? math::vec2{0.0f, a[0]} : math::vec2{a[0], 0.0f};
        } else {
            return {a[0], a[1]};
        }
    }

    void update_approach_state() noexcept {
        if(bar.is_sliding()) this->post_task([](elem& e){util::update_insert(e, update_channel::value_approach);});
        else this->post_task([](elem& e){util::update_erase(e, update_channel::value_approach);});
    }

    void check_apply() {
        if(bar.apply()) on_changed();
        update_approach_state();
    }


    virtual void on_changed() {}

private:
	const auto& get_content_style_() const noexcept{
		return static_cast<const Derived&>(*this).get_drawer();
	}

public:

	void record_draw_layer(draw_recorder& call_stack_builder) const override{
		elem::record_draw_layer(call_stack_builder);
		if(style::present(get_content_style_())){
			static_cast<const Derived&>(*this).record_content_drawer_draw_context(
				call_stack_builder,
				[](const Derived& self, draw_recorder& r){
					style::draw_record(self.get_drawer(), r);
				});
		}
	}

    void on_inbound_changed(bool is_inbounded, bool changed) override {
        elem::on_inbound_changed(is_inbounded, changed);
        set_focused_scroll(is_inbounded);
    }

    bool update(float delta_in_ticks) override {
        if(elem::update(delta_in_ticks)) {
            if(!drag_src_ && (smooth_scroll_ || smooth_jump_ || smooth_drag_)) {
                if(bar.update(delta_in_ticks * approach_speed_scl)) on_changed();
                if(!bar.is_sliding()) this->post_task([](elem& e){util::update_erase(e, update_channel::value_approach);});
            }
            return true;
        }
        return false;
    }

    [[nodiscard]] slider_base(scene& scene, elem* parent) : elem(scene, parent) {
        interactivity = interactivity_flag::enabled;
        extend_focus_until_mouse_drop = true;
        scroll_sensitivity.fill(1.0f / 25.0f);
        sensitivity.fill(1.0f);
        bar_handle_extent.fill(10.0f);
    }


    [[nodiscard]] math::vec2 get_bar_handle_extent(math::vec2 content_ext) const noexcept {
        if constexpr (Dim == 1) {
            return derived().is_vertical() ? 
                math::vec2{content_ext.x, bar_handle_extent[0]} : 
                math::vec2{bar_handle_extent[0], content_ext.y};
        } else {
            return {bar_handle_extent[0], bar_handle_extent[1]};
        }
    }

    [[nodiscard]] math::vec2 get_bar_handle_extent() const noexcept {
        return get_bar_handle_extent(content_extent());
    }

    [[nodiscard]] math::vec2 get_bar_handle_movable_extent() const noexcept {
        return content_extent().fdim(get_bar_handle_extent());
    }

    [[nodiscard]] bool is_sliding() const noexcept { return bar.is_sliding(); }

    void on_wheel(events::event_context& ctx, const events::wheel_event& event) override {
        if(!ctx.is_target_or_bubble_phase()) return;
        math::vec2 move = event.delta;
        if(input_handle::matched(event.mode, input_handle::mode::shift)) move.swap_xy();

        array_type mov;
        if constexpr (Dim == 1) {

            mov[0] = -scroll_sensitivity[0] * sensitivity[0] * (move.x + move.y);
        } else {
            mov[0] = -scroll_sensitivity[0] * sensitivity[0] * move.x;
            mov[1] = -scroll_sensitivity[1] * sensitivity[1] * move.y;
        }

        bar.move_minimum_delta(mov, smooth_scroll_);
        if(!smooth_scroll_) check_apply();
        else update_approach_state();

        ctx.consume(*this);
    }

    void on_pointer_drag(events::event_context& ctx, const events::pointer_drag_event& event) override {
        if(!ctx.is_target_or_bubble_phase()) return;
        if(event.key.mode_bits == input_handle::mode::ctrl) return;
        if(!drag_src_) {
            ctx.consume(*this);
            return;
        }

        if(event.key.as_mouse() == input_handle::mouse::LMB) {
            auto move_arr = extract_vec2(event.local_delta() / content_extent());
            for (std::size_t i = 0; i < Dim; ++i) {
                move_arr[i] *= sensitivity[i];
            }
            bar.move_progress(move_arr, *drag_src_);
        } else if(event.key.as_mouse() == input_handle::mouse::RMB) {
            bar.resume();
        }

        update_approach_state();
        ctx.consume(*this);
    }

    void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override {
        elem::on_pointer_button(ctx, event);
        if(!ctx.is_target_or_bubble_phase()) return;
        const auto [key, action, mode] = event.key;

        if(static_cast<input_handle::mouse>(key) == input_handle::mouse::_1) {
            if(action == input_handle::act::press) {
                drag_src_ = bar.get_temp_progress();
                if(mode == input_handle::mode::ctrl) {
                    auto diff = event.get_content_pos(ctx, *this) - expand_to_vec2(bar.get_progress()) * content_extent();
                    auto move_arr = extract_vec2(diff / content_extent());
                    for (std::size_t i = 0; i < Dim; ++i) {
                        float sign = sensitivity[i] > 0.0f ? 1.0f : (sensitivity[i] < 0.0f ? -1.0f : 0.0f);
                        move_arr[i] *= sign;
                    }
                    bar.move_progress_target(move_arr, smooth_jump_);
                    if(!smooth_jump_) check_apply();
                    else update_approach_state();
                }
            } else if(action == input_handle::act::release) {
                drag_src_.reset();
                if(!smooth_drag_) check_apply();
                else update_approach_state();
            }
        } else if(static_cast<input_handle::mouse>(key) == input_handle::mouse::_2) {
            drag_src_.reset();
            bar.resume();
        }
        ctx.consume(*this);
    }

    void set_smooth_scroll(const bool smooth = true) {
        if(util::try_modify(smooth_scroll_, smooth) && !smooth) check_apply();
    }
    void set_smooth_drag(const bool smooth = true) {
        if(util::try_modify(smooth_drag_, smooth) && !smooth) check_apply();
    }
    void set_smooth_jump(const bool smooth = true) {
        if(util::try_modify(smooth_jump_, smooth) && !smooth) check_apply();
    }
};




export struct slider1d : slider_base<1, slider1d> {
private:
    bool is_vertical_{false};

    style::target_known_node_ptr<slider1d> content_style_{init_content_style_()};

    style::target_known_node_ptr<slider1d> init_content_style_();

public:
    using slider_base<1, slider1d>::slider_base;

	inline const style::target_known_node_ptr<slider1d>& get_drawer() const noexcept{
		return content_style_;
	}

    inline void set_drawer(style::target_known_node_ptr<slider1d> next) {
		set_content_<&slider1d::content_style_>(*this, std::move(next));
	}

	void bind_content_style(std::string_view family, std::size_t index = 0) {
		bind_content_<&slider1d::content_style_>(*this, family, index);
	}
	void bind_content_style(std::string_view family, style::family_variant v) {
		bind_content_style(family, std::to_underlying(v));
	}
	void unbind_content_style() { unbind_content_(); }

    [[nodiscard]] inline bool is_vertical() const noexcept{
        return is_vertical_;
    }

    inline void set_vertical(bool vertical) noexcept{
        if(util::try_modify(is_vertical_, vertical)){
            invalidate_layout_content();
        }
    }

protected:
    std::optional<math::vec2> pre_acquire_size_impl(layout::constraints extent) override{
        const math::vec2 base = is_vertical_ ? math::vec2{24.f, 120.f} : math::vec2{120.f, 24.f};
        return extent.clamp(base * get_scaling());
    }

public:

    inline void set_vertical(layout::direction policy) noexcept{
        switch(policy){
        case layout::direction::none: break;
        case layout::direction::vertical: is_vertical_ = true; break;
        case layout::direction::horizontal: is_vertical_ = false; break;
        }
    }

    [[nodiscard]] inline float get_progress() const noexcept { return bar.get_progress()[0]; }
    [[nodiscard]] inline float get_temp_progress() const noexcept { return bar.get_temp_progress()[0]; }

    inline void set_progress(float progress) {
        if(bar.set_progress(0, progress)) on_changed();
    }

    inline void set_progress_from_segments(std::uint32_t current, std::uint32_t total) {
        if(bar.set_progress_from_segments(0, current, total)) on_changed();
    }

    inline void clamp_progress(float from, float to) noexcept {
        bar.clamp({from}, {to});
        check_apply();
    }

	inline style::cursor_style get_cursor_type(math::vec2 cursor_pos_at_content_local) const noexcept override {
    	if(is_disabled()) return elem::get_cursor_type(cursor_pos_at_content_local);
    	if(cursor_state().pressed || (cursor_pos_at_content_local.axis_greater(vec2{}) && cursor_pos_at_content_local.axis_less(content_extent()))) {
    		if(is_vertical()){
    			return {style::cursor_type::drag, {style::cursor_decoration_type::to_up, style::cursor_decoration_type::to_down}};
    		}else{
    			return {style::cursor_type::drag, {style::cursor_decoration_type::to_left, style::cursor_decoration_type::to_right}};
    		}
    	}
    	return elem::get_cursor_type(cursor_pos_at_content_local);
    }
};




export struct slider2d : slider_base<2, slider2d> {
private:
	style::target_known_node_ptr<slider2d> content_style_{init_content_style_()};

	style::target_known_node_ptr<slider2d> init_content_style_();

public:
	using slider_base<2, slider2d>::slider_base;

protected:
	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints extent) override{
		return extent.clamp(math::vec2{120.f, 120.f} * get_scaling());
	}

public:

	inline const style::target_known_node_ptr<slider2d>& get_drawer() const noexcept{
		return content_style_;
	}

	inline void set_drawer(style::target_known_node_ptr<slider2d> next) {
		set_content_<&slider2d::content_style_>(*this, std::move(next));
	}

	void bind_content_style(std::string_view family, std::size_t index = 0) {
		bind_content_<&slider2d::content_style_>(*this, family, index);
	}
	void bind_content_style(std::string_view family, style::family_variant v) {
		bind_content_style(family, std::to_underlying(v));
	}
	void unbind_content_style() { unbind_content_(); }

    [[nodiscard]] inline math::vec2 get_progress() const noexcept { return expand_to_vec2(bar.get_progress()); }
    [[nodiscard]] inline math::vec2 get_temp_progress() const noexcept { return expand_to_vec2(bar.get_temp_progress()); }

    inline void set_progress(math::vec2 progress) {
        if(bar.set_progress({progress.x, progress.y})) on_changed();
    }

	inline style::cursor_style get_cursor_type(math::vec2 cursor_pos_at_content_local) const noexcept override {
    	if(is_disabled()) return elem::get_cursor_type(cursor_pos_at_content_local);
    	if(cursor_state().pressed || (cursor_pos_at_content_local.axis_greater(vec2{}) && cursor_pos_at_content_local.axis_less(content_extent()))) {
    		return {style::cursor_type::drag, {style::cursor_decoration_type::to_left, style::cursor_decoration_type::to_right, style::cursor_decoration_type::to_up, style::cursor_decoration_type::to_down}};
    	}
    	return elem::get_cursor_type(cursor_pos_at_content_local);
    }

    inline void set_progress_from_segments(math::usize2 current, math::usize2 total) {
        bool c1 = bar.set_progress_from_segments(0, current.x, total.x);
        bool c2 = bar.set_progress_from_segments(1, current.y, total.y);
        if(c1 || c2) on_changed();
    }

    inline void clamp_progress(math::vec2 from, math::vec2 to) noexcept {
        bar.clamp({from.x, from.y}, {to.x, to.y});
        check_apply();
    }
};

export struct slider1d_with_output : slider1d {
private:
    react_flow::node_holder_pinned<react_flow::provider_cached<float>> output_node;
public:
    slider1d_with_output(scene& scene, elem* parent) : slider1d(scene, parent) {}

    react_flow::provider_cached<float>& get_provider() noexcept { return output_node.node; }

protected:
    void on_changed() override { output_node->update_value(get_progress()); }
};

export struct slider2d_with_output : slider2d {
private:
    react_flow::node_holder_pinned<react_flow::provider_cached<math::vec2>> output_node;
public:
    slider2d_with_output(scene& scene, elem* parent) : slider2d(scene, parent) {}

    react_flow::provider_cached<math::vec2>& get_provider() noexcept { return output_node.node; }

protected:
    void on_changed() override { output_node->update_value(get_progress()); }
};

}
