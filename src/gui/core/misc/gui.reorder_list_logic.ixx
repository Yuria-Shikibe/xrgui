export module mo_yanxi.gui.elem.reorder_list_logic;

import mo_yanxi.math.vector2;
import std;

namespace mo_yanxi::gui {

// Generic multi-selection state model (Click / Ctrl+Click toggle / Shift+Click range).
// Supports deferred single-select collapse when pressing an already-selected item so
// dragging preserves the entire multi-selection.
export
template <typename Key>
	requires std::equality_comparable<Key>
class multi_selection_model {
	std::vector<Key> selected_{};
	std::optional<Key> anchor_{};

public:
	[[nodiscard]] bool empty() const noexcept { return selected_.empty(); }
	[[nodiscard]] std::size_t count() const noexcept { return selected_.size(); }
	[[nodiscard]] std::span<const Key> selected() const noexcept { return selected_; }
	[[nodiscard]] const std::optional<Key>& anchor() const noexcept { return anchor_; }

	[[nodiscard]] bool contains(const Key& key) const noexcept {
		return std::ranges::find(selected_, key) != selected_.end();
	}

	void clear() noexcept {
		selected_.clear();
		anchor_.reset();
	}

	void select_single(const Key& key) {
		selected_.clear();
		selected_.push_back(key);
		anchor_ = key;
	}

	void toggle(const Key& key) {
		if (const auto it = std::ranges::find(selected_, key); it != selected_.end()) {
			selected_.erase(it);
		} else {
			selected_.push_back(key);
		}
		anchor_ = key;
	}

	void select_range(const std::span<const Key> ordered_keys, const std::size_t target_index, const bool additive) {
		if (target_index >= ordered_keys.size()) return;
		std::size_t anchor_index = target_index;
		if (anchor_) {
			if (const auto it = std::ranges::find(ordered_keys, *anchor_); it != ordered_keys.end()) {
				anchor_index = static_cast<std::size_t>(it - ordered_keys.begin());
			}
		} else {
			anchor_ = ordered_keys[target_index];
		}

		if (!additive) {
			selected_.clear();
		}
		const std::size_t lo = std::min(anchor_index, target_index);
		const std::size_t hi = std::max(anchor_index, target_index);
		for (std::size_t i = lo; i <= hi; ++i) {
			if (!contains(ordered_keys[i])) {
				selected_.push_back(ordered_keys[i]);
			}
		}
	}

	// Removes keys that no longer exist in the current list.
	void prune_missing(const std::span<const Key> ordered_keys) {
		std::erase_if(selected_, [&](const Key& k) {
			return std::ranges::find(ordered_keys, k) == ordered_keys.end();
		});
		if (anchor_ && std::ranges::find(ordered_keys, *anchor_) == ordered_keys.end()) {
			anchor_.reset();
		}
	}

	// Handles pointer press on item at `index`.
	// Returns true if collapsing to a single selection was deferred (caller should
	// call `commit_deferred_single(key)` on release if no drag occurred).
	bool handle_press(
		const std::span<const Key> ordered_keys,
		const std::size_t index,
		const bool ctrl,
		const bool shift,
		const bool preserve_multi_for_drag) {
		if (index >= ordered_keys.size()) return false;
		const Key& key = ordered_keys[index];
		if (shift) {
			select_range(ordered_keys, index, ctrl);
			return false;
		}
		if (ctrl) {
			toggle(key);
			return false;
		}
		if (preserve_multi_for_drag && contains(key) && selected_.size() > 1u) {
			return true;
		}
		select_single(key);
		return false;
	}

	void commit_deferred_single(const Key& key) {
		select_single(key);
	}
};

// Generic drag-to-reorder controller supporting single and multi-item group drags.
export
template <typename Key>
	requires std::equality_comparable<Key>
class drag_reorder_controller {
	struct press_state {
		math::vec2 start_cursor{};
		Key key{};
		std::size_t index{};
		bool deferred_single_select{};
	};

	std::optional<press_state> press_{};
	bool dragging_{};
	std::size_t insert_before_{};
	float drag_threshold_{4.f};

public:
	void set_drag_threshold(const float px) noexcept {
		drag_threshold_ = std::max(1.f, px);
	}

	[[nodiscard]] bool is_pressed() const noexcept { return press_.has_value(); }
	[[nodiscard]] bool is_dragging() const noexcept { return dragging_; }
	[[nodiscard]] std::size_t insert_before() const noexcept { return insert_before_; }
	[[nodiscard]] const std::optional<Key> pressed_key() const noexcept {
		return press_ ? std::optional<Key>{press_->key} : std::nullopt;
	}

	void begin_press(const math::vec2 cursor, const Key& key, const std::size_t index, const bool deferred_single) noexcept {
		press_ = press_state{
			.start_cursor = cursor,
			.key = key,
			.index = index,
			.deferred_single_select = deferred_single
		};
		dragging_ = false;
		insert_before_ = index;
	}

	// Updates drag state with current cursor and computed target insertion slot.
	// Returns true if currently actively dragging.
	bool update_cursor(const math::vec2 cursor, const std::size_t target_insert_before) noexcept {
		if (!press_) return false;
		if (!dragging_) {
			const math::vec2 delta = cursor - press_->start_cursor;
			if (delta.length2() >= drag_threshold_ * drag_threshold_) {
				dragging_ = true;
			}
		}
		if (dragging_) {
			insert_before_ = target_insert_before;
		}
		return dragging_;
	}

	struct release_result {
		bool was_dragging{};
		bool should_commit_deferred_single{};
		Key pressed_key{};
		std::size_t insert_before{};
	};

	release_result end_press() noexcept {
		if (!press_) return {};
		release_result out{
			.was_dragging = dragging_,
			.should_commit_deferred_single = !dragging_ && press_->deferred_single_select,
			.pressed_key = press_->key,
			.insert_before = insert_before_
		};
		press_.reset();
		dragging_ = false;
		return out;
	}

	void cancel() noexcept {
		press_.reset();
		dragging_ = false;
	}

	// Computes the reordered sequence when moving all keys in `selection` to `insert_before`,
	// preserving the relative order of both moved and unmoved items.
	[[nodiscard]] static std::vector<Key> compute_reordered(
		const std::span<const Key> current_order,
		const multi_selection_model<Key>& selection,
		std::size_t insert_before) {
		insert_before = std::min(insert_before, current_order.size());

		std::vector<Key> moved{};
		std::vector<Key> remaining{};
		moved.reserve(selection.count());
		remaining.reserve(current_order.size());

		std::size_t adjusted_insert = 0u;
		for (std::size_t i = 0u; i < current_order.size(); ++i) {
			if (selection.contains(current_order[i])) {
				moved.push_back(current_order[i]);
			} else {
				remaining.push_back(current_order[i]);
				if (i < insert_before) {
					++adjusted_insert;
				}
			}
		}

		if (moved.empty()) {
			return {current_order.begin(), current_order.end()};
		}

		std::vector<Key> result{};
		result.reserve(current_order.size());
		result.insert(result.end(), remaining.begin(), remaining.begin() + static_cast<std::ptrdiff_t>(adjusted_insert));
		result.insert(result.end(), moved.begin(), moved.end());
		result.insert(result.end(), remaining.begin() + static_cast<std::ptrdiff_t>(adjusted_insert), remaining.end());
		return result;
	}

	// Computes auto-scroll velocity (units/sec, negative = scroll up, positive = scroll down)
	// when dragging near the top or bottom edge of a scrollable list viewport.
	[[nodiscard]] static float edge_autoscroll_velocity(
		const float cursor_y,
		const float list_top,
		const float list_bottom,
		const float edge_zone = 26.f,
		const float max_speed = 260.f) noexcept {
		if (edge_zone <= 0.f || list_bottom <= list_top) return 0.f;
		if (cursor_y < list_top + edge_zone) {
			const float t = std::clamp((list_top + edge_zone - cursor_y) / edge_zone, 0.f, 1.f);
			return -max_speed * t;
		}
		if (cursor_y > list_bottom - edge_zone) {
			const float t = std::clamp((cursor_y - (list_bottom - edge_zone)) / edge_zone, 0.f, 1.f);
			return max_speed * t;
		}
		return 0.f;
	}
};

} // namespace mo_yanxi::gui
