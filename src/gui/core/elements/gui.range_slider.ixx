export module mo_yanxi.gui.elem.range_slider;

export import mo_yanxi.gui.infrastructure;
export import mo_yanxi.gui.elem.range_slider_logic;

import mo_yanxi.math;
import mo_yanxi.input_handle;
import std;

namespace mo_yanxi::gui {

export
struct range_slider1d : elem {
	dual_range_slider_slot<std::uint32_t> range{};
	std::function<void(std::uint32_t, std::uint32_t)> on_range_changed{};

	[[nodiscard]] range_slider1d(scene& s, elem* parent)
		: elem(s, parent) {
		interactivity = interactivity_flag::enabled;
		extend_focus_until_mouse_drop = true;
	}

	void set_segments(const std::uint32_t total, const std::uint32_t min_v, const std::uint32_t max_v) noexcept {
		range.set_limit(total);
		range.set_range(min_v, max_v);
	}

	style::cursor_style get_cursor_type(math::vec2 cursor_pos_at_content_local) const noexcept override {
		if (is_disabled()) return elem::get_cursor_type(cursor_pos_at_content_local);
		return {style::cursor_type::drag, {style::cursor_decoration_type::to_left, style::cursor_decoration_type::to_right}};
	}

	void on_inbound_changed(const bool is_inbounded, const bool changed) override {
		elem::on_inbound_changed(is_inbounded, changed);
		set_focused_scroll(is_inbounded);
	}

	void on_wheel(events::event_context& ctx, const events::wheel_event& event) override {
		if (!ctx.is_target_or_bubble_phase()) return;
		const float scroll = event.delta.y != 0.f ? event.delta.y : event.delta.x;
		if (scroll == 0.f) return;
		const std::int64_t step = scroll > 0.f ? 1 : -1;
		if (range.step_by_mode(step, event.mode) && on_range_changed) {
			on_range_changed(range.min_value(), range.max_value());
		}
		ctx.consume(*this);
	}

	void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override {
		elem::on_pointer_button(ctx, event);
		if (!ctx.is_target_or_bubble_phase()) return;
		if (event.key.as_mouse() == input_handle::mouse::LMB && event.key.action == input_handle::act::press) {
			const float w = content_extent().x;
			if (w > 0.f && range.limit() > 0u) {
				const float frac = std::clamp(event.get_content_pos(ctx, *this).x / w, 0.f, 1.f);
				const auto target = static_cast<std::uint32_t>(std::lround(frac * static_cast<float>(range.limit())));
				bool changed{};
				switch (classify_dual_range_mode(event.key.mode_bits)) {
				case dual_range_target::min:
					changed = range.set_range(std::min(target, range.max_value()), range.max_value());
					break;
				case dual_range_target::max:
					changed = range.set_range(range.min_value(), std::max(target, range.min_value()));
					break;
				case dual_range_target::both: {
					const auto span = range.max_value() - range.min_value();
					const auto next_max = std::min(target, range.limit());
					const auto next_min = next_max > span ? next_max - span : 0u;
					changed = range.set_range(next_min, next_max);
					break;
				}
				case dual_range_target::none:
					break;
				}
				if (changed && on_range_changed) {
					on_range_changed(range.min_value(), range.max_value());
				}
			}
		}
		ctx.consume(*this);
	}
};

} // namespace mo_yanxi::gui
