export module mo_yanxi.gui.elem.range_slider_logic;

import mo_yanxi.math;
import mo_yanxi.input_handle;
import std;

namespace mo_yanxi::gui {

export
enum class dual_range_target : std::uint8_t {
	none,
	min,
	max,
	both
};

export
[[nodiscard]] constexpr dual_range_target classify_dual_range_mode(const input_handle::mode m) noexcept {
	if (input_handle::matched(m, input_handle::mode::shift)) {
		return dual_range_target::both;
	}
	if (input_handle::matched(m, input_handle::mode::alt)) {
		return dual_range_target::min;
	}
	return dual_range_target::max;
}

export
template <typename ValueType>
	requires (std::integral<ValueType> || std::floating_point<ValueType>)
struct dual_range_slider_slot {
	using value_type = ValueType;
	using delta_type = std::conditional_t<std::floating_point<ValueType>, ValueType, std::int64_t>;

private:
	value_type min_val_{};
	value_type max_val_{};
	value_type limit_{};
	float min_smooth_{};
	float max_smooth_{};

public:
	constexpr dual_range_slider_slot() noexcept = default;

	constexpr dual_range_slider_slot(const value_type min_v, const value_type max_v, const value_type limit) noexcept
		: limit_(limit < static_cast<value_type>(0) ? static_cast<value_type>(0) : limit) {
		set_range(min_v, max_v);
		snap_smooth();
	}

	[[nodiscard]] constexpr value_type min_value() const noexcept { return min_val_; }
	[[nodiscard]] constexpr value_type max_value() const noexcept { return max_val_; }
	[[nodiscard]] constexpr value_type limit() const noexcept { return limit_; }
	[[nodiscard]] constexpr float min_smooth() const noexcept { return min_smooth_; }
	[[nodiscard]] constexpr float max_smooth() const noexcept { return max_smooth_; }

	constexpr void set_limit(const value_type limit) noexcept {
		limit_ = limit < static_cast<value_type>(0) ? static_cast<value_type>(0) : limit;
		max_val_ = std::clamp(max_val_, static_cast<value_type>(0), limit_);
		min_val_ = std::clamp(min_val_, static_cast<value_type>(0), max_val_);
	}

	constexpr bool set_range(const value_type min_v, const value_type max_v) noexcept {
		const value_type clamped_max = std::clamp(max_v, static_cast<value_type>(0), limit_);
		const value_type clamped_min = std::clamp(min_v, static_cast<value_type>(0), clamped_max);
		const bool changed = clamped_min != min_val_ || clamped_max != max_val_;
		min_val_ = clamped_min;
		max_val_ = clamped_max;
		return changed;
	}

	constexpr void snap_smooth() noexcept {
		min_smooth_ = static_cast<float>(min_val_);
		max_smooth_ = static_cast<float>(max_val_);
	}

	constexpr void update_smooth(const float delta_seconds, const float speed = 14.f) noexcept {
		const float alpha = std::clamp(1.f - std::exp(-speed * std::max(0.f, delta_seconds)), 0.f, 1.f);
		min_smooth_ = std::lerp(min_smooth_, static_cast<float>(min_val_), alpha);
		max_smooth_ = std::lerp(max_smooth_, static_cast<float>(max_val_), alpha);
	}

	// Strictly clamped to [0, max_val_].
	constexpr bool step_min(const delta_type delta) noexcept {
		if (delta == static_cast<delta_type>(0)) return false;
		const delta_type next = std::clamp<delta_type>(
			static_cast<delta_type>(min_val_) + delta,
			static_cast<delta_type>(0),
			static_cast<delta_type>(max_val_));
		const auto v = static_cast<value_type>(next);
		if (v == min_val_) return false;
		min_val_ = v;
		return true;
	}

	// Strictly clamped to [min_val_, limit_].
	constexpr bool step_max(const delta_type delta) noexcept {
		if (delta == static_cast<delta_type>(0)) return false;
		const delta_type next = std::clamp<delta_type>(
			static_cast<delta_type>(max_val_) + delta,
			static_cast<delta_type>(min_val_),
			static_cast<delta_type>(limit_));
		const auto v = static_cast<value_type>(next);
		if (v == max_val_) return false;
		max_val_ = v;
		return true;
	}

	// Moves both endpoints simultaneously by delta, independently clamped to [0, limit_].
	// Preserves min <= max automatically whether or not min == max.
	constexpr bool step_both(const delta_type delta) noexcept {
		if (delta == static_cast<delta_type>(0)) return false;
		const auto next_min = static_cast<value_type>(std::clamp<delta_type>(
			static_cast<delta_type>(min_val_) + delta,
			static_cast<delta_type>(0),
			static_cast<delta_type>(limit_)));
		const auto next_max = static_cast<value_type>(std::clamp<delta_type>(
			static_cast<delta_type>(max_val_) + delta,
			static_cast<delta_type>(0),
			static_cast<delta_type>(limit_)));
		if (next_min == min_val_ && next_max == max_val_) return false;
		min_val_ = next_min;
		max_val_ = next_max;
		return true;
	}

	constexpr bool step_by_mode(const delta_type delta, const input_handle::mode m) noexcept {
		switch (classify_dual_range_mode(m)) {
		case dual_range_target::both: return step_both(delta);
		case dual_range_target::min:  return step_min(delta);
		case dual_range_target::max:  return step_max(delta);
		case dual_range_target::none: return false;
		}
		return false;
	}
};

} // namespace mo_yanxi::gui
