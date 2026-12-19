export module mo_yanxi.gui.misc.stalled_progress;

import mo_yanxi.math;
import std;

namespace mo_yanxi::gui {

// Splits [0, 1] by ascending thresholds and invokes `left_consumer(chunk_idx, from, to)`
// for filled portions (<= cur) and `right_consumer(chunk_idx, from, to)` for unfilled portions (> cur).
export
template <
	std::input_iterator It,
	std::sentinel_for<It> Se,
	std::invocable<std::iter_difference_t<It>, float, float> LConsumer,
	std::invocable<std::iter_difference_t<It>, float, float> RConsumer>
	requires std::convertible_to<std::iter_const_reference_t<It>, float>
constexpr void for_each_chunked_progress_region(It it, Se se, const float cur, LConsumer lc, RConsumer rc) {
	float last{};
	std::iter_difference_t<It> idx{};

	auto consume = [&](const std::iter_difference_t<It> index, const float next) {
		if (cur > next) {
			lc(index, last, next);
		} else if (cur >= last) {
			lc(index, last, cur);
			rc(index, cur, next);
		} else {
			rc(index, last, next);
		}
	};

	while (it != se) {
		const float next = static_cast<float>(*it);
		consume(idx, next);
		last = next;
		++it;
		++idx;
	}
	consume(idx, 1.f);
}

export
template <
	std::ranges::input_range Rng = std::initializer_list<float>,
	std::invocable<std::ranges::range_difference_t<Rng>, float, float> LConsumer,
	std::invocable<std::ranges::range_difference_t<Rng>, float, float> RConsumer>
	requires std::convertible_to<std::ranges::range_const_reference_t<Rng>, float>
constexpr void for_each_chunked_progress_region(Rng&& rng, const float cur, LConsumer lc, RConsumer rc) {
	for_each_chunked_progress_region(
		std::ranges::begin(std::as_const(rng)),
		std::ranges::end(std::as_const(rng)),
		cur,
		std::move(lc),
		std::move(rc));
}

// Tracks a normalized value in [0, 1] with a delayed damage/drop stall trail.
export
class stalled_value_tracker {
	struct stall_state {
		float value{};
		float remaining_seconds{};
	};

	std::optional<stall_state> stall_{};
	float current_{1.f};
	float target_{1.f};
	bool initialized_{false};

public:
	float stall_delay_seconds{0.65f};
	float approach_rate{7.5f};

	void reset(const float value) noexcept {
		const float v = std::clamp(value, 0.f, 1.f);
		current_ = v;
		target_ = v;
		stall_.reset();
		initialized_ = true;
	}

	void set_target(const float value) noexcept {
		const float v = std::clamp(value, 0.f, 1.f);
		if (!initialized_) {
			reset(v);
			return;
		}
		if (std::abs(v - target_) > 0.004f) {
			if (v < target_) {
				if (!stall_) {
					stall_.emplace(current_, stall_delay_seconds);
				} else {
					stall_->value = std::max(stall_->value, current_);
					stall_->remaining_seconds = stall_delay_seconds;
				}
			}
			target_ = v;
		}
	}

	void update(const float delta_seconds) noexcept {
		if (!initialized_ || delta_seconds <= 0.f) return;
		const float alpha = std::clamp(1.f - std::exp(-approach_rate * delta_seconds), 0.f, 1.f);
		current_ = std::lerp(current_, target_, alpha);
		if (std::abs(current_ - target_) < 0.001f) {
			current_ = target_;
		}
		if (stall_) {
			if (stall_->value <= current_ + 0.002f && std::abs(current_ - target_) < 0.003f) {
				stall_.reset();
			} else {
				stall_->remaining_seconds -= delta_seconds;
				if (stall_->remaining_seconds <= 0.f) {
					stall_->value = std::max(stall_->value, current_);
					stall_->value = std::lerp(stall_->value, target_, alpha);
					if (std::abs(stall_->value - target_) < 0.003f) {
						stall_.reset();
					}
				}
			}
		}
	}

	[[nodiscard]] float current() const noexcept { return current_; }
	[[nodiscard]] float target() const noexcept { return target_; }
	[[nodiscard]] bool has_stall() const noexcept { return stall_.has_value() && stall_->value > current_ + 0.001f; }
	[[nodiscard]] float stall_value() const noexcept { return stall_ ? stall_->value : current_; }
};

} // namespace mo_yanxi::gui
