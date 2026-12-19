export module mo_yanxi.gui.elem.reorderable_sequence;

export import mo_yanxi.gui.elem.sequence;
export import mo_yanxi.gui.elem.reorder_list_logic;

import mo_yanxi.input_handle;
import mo_yanxi.math;
import std;

namespace mo_yanxi::gui {

// General-purpose reorderable sequence container supporting single & multi-item
// selection (Click / Ctrl+Click / Shift+Click) and drag-to-reorder.
export
struct reorderable_sequence : sequence {
private:
	multi_selection_model<std::size_t> selection_{};
	drag_reorder_controller<std::size_t> drag_{};
	bool reorder_enabled_{true};

	[[nodiscard]] std::vector<std::size_t> index_list() const {
		std::vector<std::size_t> out(exposed_children().size());
		std::iota(out.begin(), out.end(), std::size_t{0});
		return out;
	}

	[[nodiscard]] std::optional<std::size_t> hit_child_index(const math::vec2 local_pos) const noexcept {
		const auto kids = exposed_children();
		for (std::size_t i = 0; i < kids.size(); ++i) {
			if (kids[i] && kids[i]->is_visible() && kids[i]->bound_rel().contains_loose(local_pos)) {
				return i;
			}
		}
		return std::nullopt;
	}

	[[nodiscard]] std::size_t compute_insert_slot(const math::vec2 local_pos) const noexcept {
		const auto kids = exposed_children();
		const bool vertical = get_direction() == layout::direction::vertical;
		for (std::size_t i = 0; i < kids.size(); ++i) {
			if (!kids[i] || !kids[i]->is_visible()) continue;
			const auto b = kids[i]->bound_rel();
			const float mid = vertical ? (b.src.y + b.height() * 0.5f) : (b.src.x + b.width() * 0.5f);
			const float pos = vertical ? local_pos.y : local_pos.x;
			if (pos < mid) return i;
		}
		return kids.size();
	}

public:
	std::function<void(std::span<const std::size_t>)> on_reordered{};
	std::function<void(std::span<const std::size_t>)> on_selection_changed{};

	using sequence::sequence;

	void set_reorder_enabled(const bool enabled) noexcept {
		reorder_enabled_ = enabled;
		if (!enabled) drag_.cancel();
	}

	[[nodiscard]] bool is_reorder_enabled() const noexcept { return reorder_enabled_; }
	[[nodiscard]] const multi_selection_model<std::size_t>& selection() const noexcept { return selection_; }
	[[nodiscard]] const drag_reorder_controller<std::size_t>& drag_controller() const noexcept { return drag_; }

	style::cursor_style get_cursor_type(math::vec2 cursor_pos_at_content_local) const noexcept override {
		if (is_disabled() || !reorder_enabled_) return sequence::get_cursor_type(cursor_pos_at_content_local);
		const math::vec2 local_pos = cursor_pos_at_content_local + content_src_offset();
		if (drag_.is_dragging() || hit_child_index(local_pos).has_value()) {
			if (get_direction() == layout::direction::vertical) {
				return {style::cursor_type::drag, {style::cursor_decoration_type::to_up, style::cursor_decoration_type::to_down}};
			}
			return {style::cursor_type::drag, {style::cursor_decoration_type::to_left, style::cursor_decoration_type::to_right}};
		}
		return sequence::get_cursor_type(cursor_pos_at_content_local);
	}

	void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override {
		sequence::on_pointer_button(ctx, event);
		if (!ctx.is_target_or_bubble_phase()) return;
		if (event.key.as_mouse() != input_handle::mouse::LMB) return;

		if (event.key.action == input_handle::act::press) {
			if (const auto idx = hit_child_index(event.local_pos)) {
				const auto order = index_list();
				const bool ctrl = input_handle::matched(event.key.mode_bits, input_handle::mode::ctrl);
				const bool shift = input_handle::matched(event.key.mode_bits, input_handle::mode::shift);
				const bool deferred = selection_.handle_press(order, *idx, ctrl, shift, reorder_enabled_);
				if (reorder_enabled_) {
					drag_.begin_press(event.local_pos, *idx, *idx, deferred);
				}
				if (on_selection_changed) {
					on_selection_changed(selection_.selected());
				}
				ctx.consume(*this);
			}
		} else if (event.key.action == input_handle::act::release && drag_.is_pressed()) {
			const auto res = drag_.end_press();
			if (res.should_commit_deferred_single) {
				selection_.commit_deferred_single(res.pressed_key);
				if (on_selection_changed) on_selection_changed(selection_.selected());
			} else if (res.was_dragging && reorder_enabled_) {
				const auto order = index_list();
				const auto reordered = drag_reorder_controller<std::size_t>::compute_reordered(
					order, selection_, res.insert_before);
				if (reordered != order && on_reordered) {
					on_reordered(reordered);
				}
			}
			ctx.consume(*this);
		}
	}

	void on_pointer_drag(events::event_context& ctx, const events::pointer_drag_event& event) override {
		sequence::on_pointer_drag(ctx, event);
		if (!ctx.is_target_or_bubble_phase()) return;
		if (!reorder_enabled_ || !drag_.is_pressed()) return;
		if (drag_.update_cursor(event.local_dst, compute_insert_slot(event.local_dst))) {
			ctx.consume(*this);
		}
	}
};

} // namespace mo_yanxi::gui
