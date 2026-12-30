module;

#include <cassert>

export module mo_yanxi.gui.layout.policies;

export import align;
import std;
import mo_yanxi.math.vector2;
import mo_yanxi.math;

namespace mo_yanxi::gui::layout{
export struct illegal_layout : std::exception{
	[[nodiscard]] explicit illegal_layout(char const* msg)
		: exception(msg){
	}

	[[nodiscard]] illegal_layout() : illegal_layout{"Illegal Layout"}{
	}
};

export constexpr float inline pending_size = std::numeric_limits<float>::infinity();

export inline bool is_size_pending(float size) noexcept{
	return std::isinf(size);
}

/// Main axis of a sequence, or the direction of successive cells in a table.
export enum class direction : std::uint8_t { none, vertical, horizontal };

export
/**
 * @brief Packed mapping from a parent layout policy to a local policy.
 *
 * The packed byte stores a local `self` policy plus mappings for parent
 * `none`, `vertical`, and `horizontal`. If `self()` is `none`, callers use
 * `resolve(parent_policy)` to obtain the effective direction. This lets a
 * container inherit, fix, or transpose layout direction without storing a larger
 * strategy object.
 */
struct layout_specifier{
private:
	std::uint8_t value_{};

	[[nodiscard]] static constexpr std::uint8_t pack_policy(const direction policy, const unsigned shift) noexcept{
		return std::to_underlying(policy) << shift;
	}

	[[nodiscard]] static constexpr direction unpack_policy(const std::uint8_t value, const unsigned shift) noexcept{
		return static_cast<direction>((value >> shift) & 0b11u);
	}

public:
	[[nodiscard]] constexpr layout_specifier() noexcept = default;

	[[nodiscard]] explicit constexpr layout_specifier(const std::uint8_t packed) noexcept
		: value_(packed){
	}

	[[nodiscard]] constexpr layout_specifier(
		const direction self,
		const direction none_map,
		const direction vertical_map,
		const direction horizontal_map
	) noexcept
		: value_(
			pack_policy(self, 0)
			| pack_policy(none_map, 2)
			| pack_policy(vertical_map, 4)
			| pack_policy(horizontal_map, 6)
		){
	}

	[[nodiscard]] static constexpr layout_specifier fixed(const direction policy) noexcept{
		return {policy, policy, policy, policy};
	}

	[[nodiscard]] static constexpr layout_specifier identity(const direction self = direction::none) noexcept{
		return {self, direction::none, direction::vertical, direction::horizontal};
	}

	[[nodiscard]] static constexpr layout_specifier transpose(const direction self = direction::none) noexcept{
		return {self, direction::none, direction::horizontal, direction::vertical};
	}

	[[nodiscard]] constexpr std::uint8_t packed_value() const noexcept{
		return value_;
	}

	[[nodiscard]] constexpr direction self() const noexcept{
		return unpack_policy(value_, 0);
	}

	[[nodiscard]] constexpr direction map_none() const noexcept{
		return unpack_policy(value_, 2);
	}

	[[nodiscard]] constexpr direction map_vertical() const noexcept{
		return unpack_policy(value_, 4);
	}

	[[nodiscard]] constexpr direction map_horizontal() const noexcept{
		return unpack_policy(value_, 6);
	}

	[[nodiscard]] constexpr direction map(const direction input) const noexcept{
		switch(input){
		case direction::none : return map_none();
		case direction::vertical : return map_vertical();
		case direction::horizontal : return map_horizontal();
		default : std::unreachable();
		}
	}

	[[nodiscard]] constexpr direction resolve(const direction parent_policy) const noexcept{
		const auto local = self();
		return local == direction::none ? map(parent_policy) : local;
	}

	[[nodiscard]] constexpr layout_specifier with_self(const direction policy) const noexcept{
		return {policy, map_none(), map_vertical(), map_horizontal()};
	}

	[[nodiscard]] constexpr layout_specifier clear_self() const noexcept{
		return with_self(direction::none);
	}

	[[nodiscard]] constexpr layout_specifier cache_from(const direction parent_policy) const noexcept{
		return with_self(map(parent_policy));
	}

	[[nodiscard]] constexpr friend bool operator==(const layout_specifier&, const layout_specifier&) noexcept = default;
	[[nodiscard]] constexpr explicit(false) operator std::uint8_t() const noexcept{
		return value_;
	}
	[[nodiscard]] constexpr explicit(false) operator direction() const noexcept{
		return self();
	}
	};

export
/**
 * @brief `layout_specifier` variant that always resolves to a directional policy.
 *
 * This is used by containers such as `sequence`, `table`, and `head_body` that
 * cannot lay out children with `direction::none`. The local `self` may be
 * `none` to defer to a mapping, but every mapping must resolve to
 * `vertical` or `horizontal`.
 */
struct directional_layout_specifier{
private:
	std::uint8_t value_{static_cast<std::uint8_t>(layout_specifier::fixed(direction::vertical))};

	[[nodiscard]] static constexpr bool is_directional_policy(const direction value) noexcept{
		return value == direction::vertical || value == direction::horizontal;
	}

	[[nodiscard]] static direction require_directional_policy(const direction value, const char* msg){
		if(!is_directional_policy(value)){
			throw illegal_layout{msg};
		}
		return value;
	}

public:
	[[nodiscard]] constexpr directional_layout_specifier() noexcept = default;

	[[nodiscard]] directional_layout_specifier(const direction value)
		: value_(static_cast<std::uint8_t>(layout_specifier::fixed(
			require_directional_policy(value, "directional_layout_specifier only accepts horizontal/vertical fixed values")
		))){
	}

	[[nodiscard]] explicit directional_layout_specifier(const layout_specifier specifier)
		: directional_layout_specifier{
			specifier.self(),
			specifier.map_none(),
			specifier.map_vertical(),
			specifier.map_horizontal()
		}{
	}

	[[nodiscard]] directional_layout_specifier(
		const direction self,
		const direction none_map,
		const direction vertical_map,
		const direction horizontal_map
	)
		: value_(static_cast<std::uint8_t>(layout_specifier{
			self,
			require_directional_policy(none_map, "directional_layout_specifier requires none mapping to be directional"),
			require_directional_policy(vertical_map, "directional_layout_specifier requires vertical mapping to be directional"),
			require_directional_policy(horizontal_map, "directional_layout_specifier requires horizontal mapping to be directional")
		})){
		if(self != direction::none && !is_directional_policy(self)){
			throw illegal_layout{"directional_layout_specifier self value must be none/vertical/horizontal"};
		}
	}

	[[nodiscard]] static directional_layout_specifier fixed(const direction value){
		return directional_layout_specifier{value};
	}

	[[nodiscard]] static directional_layout_specifier identity(const direction self = direction::none){
		return {self, direction::vertical, direction::vertical, direction::horizontal};
	}

	[[nodiscard]] static directional_layout_specifier transpose(const direction self = direction::none){
		return {self, direction::vertical, direction::horizontal, direction::vertical};
	}

	[[nodiscard]] constexpr std::uint8_t packed_value() const noexcept{
		return value_;
	}

	[[nodiscard]] constexpr layout_specifier specifier() const noexcept{
		return layout_specifier{value_};
	}

	[[nodiscard]] constexpr direction self() const noexcept{
		return specifier().self();
	}

	[[nodiscard]] constexpr direction map_none() const noexcept{
		return specifier().map_none();
	}

	[[nodiscard]] constexpr direction map_vertical() const noexcept{
		return specifier().map_vertical();
	}

	[[nodiscard]] constexpr direction map_horizontal() const noexcept{
		return specifier().map_horizontal();
	}

	[[nodiscard]] constexpr direction value() const noexcept{
		return self();
	}

	[[nodiscard]] constexpr direction map(const direction input) const noexcept{
		return specifier().map(input);
	}

	[[nodiscard]] constexpr direction resolve(const direction parent_policy) const noexcept{
		return specifier().resolve(parent_policy);
	}

	[[nodiscard]] directional_layout_specifier with_self(const direction policy) const{
		return {
			require_directional_policy(policy, "directional_layout_specifier cached self must be directional"),
			map_none(),
			map_vertical(),
			map_horizontal()
		};
	}

	[[nodiscard]] directional_layout_specifier cache_from(const direction parent_policy) const{
		return with_self(map(parent_policy));
	}

	[[nodiscard]] constexpr friend bool operator==(const directional_layout_specifier&, const directional_layout_specifier&) noexcept = default;
	[[nodiscard]] constexpr explicit(false) operator direction() const noexcept{
		return self();
	}
	[[nodiscard]] constexpr explicit(false) operator layout_specifier() const noexcept{
		return specifier();
	}
};

export
/**
 * @brief Small tag-union accepted by `elem::set_layout_spec()`.
 *
 * It stores either a raw `direction` or a packed `layout_specifier` /
 * `directional_layout_specifier`. Element implementations inspect the tag in
 * `set_direction_impl()` to decide whether to use a fixed policy or cache a
 * resolved mapping from the current parent policy.
 */
class direction_setting{
private:
	std::uint8_t value_{};

public:
	[[nodiscard]] constexpr direction_setting() noexcept = default;

	[[nodiscard]] constexpr direction_setting(const direction policy) noexcept
		: value_(std::to_underlying(policy)){
	}

	[[nodiscard]] constexpr direction_setting(const layout_specifier specifier) noexcept
		: value_(static_cast<std::uint8_t>((specifier.packed_value() & 0b11111100u) | 0b11u)){
	}

	[[nodiscard]] constexpr direction_setting(const directional_layout_specifier specifier) noexcept
		: direction_setting(static_cast<layout_specifier>(specifier)){
	}

	[[nodiscard]] constexpr bool is_specifier() const noexcept{
		return (value_ & 0b11u) == 0b11u;
	}

	[[nodiscard]] constexpr bool is_policy() const noexcept{
		return !is_specifier();
	}

	[[nodiscard]] constexpr direction as_policy() const noexcept{
		return static_cast<direction>(value_ & 0b11u);
	}

	[[nodiscard]] constexpr layout_specifier as_specifier() const noexcept{
		return layout_specifier{static_cast<std::uint8_t>(value_ & 0b11111100u)};
	}
};

export
constexpr direction transpose_layout(direction policy) noexcept{
	switch(policy){
	case direction::none : return direction::none;
	case direction::vertical : return direction::horizontal;
	case direction::horizontal : return direction::vertical;
	default : std::unreachable();
	}
}

export
constexpr layout_specifier transpose_layout(layout_specifier policy) noexcept{
	return {
		transpose_layout(policy.self()),
		transpose_layout(policy.map_none()),
		transpose_layout(policy.map_vertical()),
		transpose_layout(policy.map_horizontal())
	};
}

export
constexpr directional_layout_specifier transpose_layout(directional_layout_specifier policy) noexcept{
	return {
		transpose_layout(policy.self()),
		transpose_layout(policy.map_none()),
		transpose_layout(policy.map_vertical()),
		transpose_layout(policy.map_horizontal())
	};
}

export {
enum class size_source : std::uint8_t { fixed, content, relative, aspect, fill };
enum class justify : std::uint8_t { start, center, end, space_between, space_around, space_evenly };
enum class item_align : std::uint8_t { stretch, start, center, end };
enum class fit_mode : std::uint8_t { none, contain, cover, scale_down };

constexpr float scale_bound(float v, float s) noexcept {
	return std::isfinite(v) ? v * s : v;
}

constexpr math::vec2 scale_bound(math::vec2 v, math::vec2 s) noexcept {
	return {scale_bound(v.x, s.x), scale_bound(v.y, s.y)};
}

struct axis_constraint {
	float min{};
	float max{pending_size};

	constexpr bool tight() const noexcept { return std::isfinite(min) && min == max; }
	constexpr bool bounded() const noexcept { return std::isfinite(max); }
	constexpr bool unbounded() const noexcept { return !std::isfinite(max); }
	constexpr bool has_min() const noexcept { return min > 0.f; }
	constexpr float clamp(float n) const noexcept { return std::clamp(n, min, max); }

	constexpr axis_constraint enforce(axis_constraint outer) const noexcept {
		const float lo = outer.clamp(min);
		const float hi = outer.clamp(std::max(min, max));
		return {lo, std::max(lo, hi)};
	}

	constexpr axis_constraint loosen() const noexcept {
		return {0.f, max};
	}

	constexpr axis_constraint tighten(float n) const noexcept {
		if(!std::isfinite(n)) return *this;
		const float v = clamp(n);
		return {v, v};
	}

	constexpr axis_constraint deflate(float inset) const noexcept {
		const float lo = min > inset ? min - inset : 0.f;
		const float hi = std::isfinite(max) ? (max > inset ? max - inset : 0.f) : pending_size;
		return {lo, std::max(lo, hi)};
	}

	constexpr axis_constraint scaled(float scale) const noexcept {
		return {scale_bound(min, scale), scale_bound(max, scale)};
	}

	constexpr bool operator==(const axis_constraint&) const noexcept = default;
};

constexpr axis_constraint range(float lo, float hi) noexcept {
	lo = std::max(0.f, lo);
	return {lo, std::max(lo, hi)};
}
constexpr axis_constraint exact(float n) noexcept {
	n = std::max(0.f, n);
	return {n, n};
}
constexpr axis_constraint at_most(float n) noexcept {
	return {0.f, std::max(0.f, n)};
}
constexpr axis_constraint at_least(float n) noexcept {
	return {std::max(0.f, n), pending_size};
}
constexpr axis_constraint unbounded() noexcept { return {}; }

struct axis_size {
	size_source source{size_source::fixed};
	float value{};
	float growth{};
	float contraction{};
	axis_constraint limits{};

	constexpr axis_size grow(float weight = 1) const noexcept {
		auto s = *this;
		s.growth = std::max(0.f, weight);
		return s;
	}
	constexpr axis_size shrink(float weight = 1) const noexcept {
		auto s = *this;
		s.contraction = std::max(0.f, weight);
		return s;
	}
	constexpr axis_size min(float lo) const noexcept {
		auto s = *this;
		s.limits.min = std::max(0.f, lo);
		s.limits.max = std::max(s.limits.min, s.limits.max);
		return s;
	}
	constexpr axis_size max(float hi) const noexcept {
		auto s = *this;
		s.limits.max = std::max(0.f, hi);
		s.limits.min = std::min(s.limits.min, s.limits.max);
		return s;
	}
	constexpr axis_size clamp(float lo, float hi) const noexcept {
		auto s = *this;
		s.limits = range(lo, hi);
		return s;
	}
	constexpr axis_size with_limits(axis_constraint c) const noexcept {
		auto s = *this;
		s.limits = c;
		return s;
	}
	constexpr bool pending() const noexcept { return source == size_source::content; }
	constexpr bool is_fill() const noexcept { return source == size_source::fill; }
	constexpr bool operator==(const axis_size&) const noexcept = default;

	constexpr axis_constraint scaled_limits(float scale) const noexcept {
		return limits.scaled(scale);
	}

	// Basis for multi-item flex/track allocation (fill starts at 0 and grows by weight).
	float resolve_basis(float scale, float natural, float available, float other) const noexcept {
		switch(source){
		case size_source::fixed: return value * scale;
		case size_source::content: return natural;
		case size_source::relative: return std::isfinite(available) ? available * value : natural;
		case size_source::aspect: return std::isfinite(other) ? other * value : natural;
		case size_source::fill: return 0.f;
		}
		std::unreachable();
	}

	// Standalone resolution (stack, overlay, cross-axis) where fill takes available space.
	float resolve(float scale, float natural, float available, float other) const noexcept {
		float base{};
		switch(source){
		case size_source::fixed: base = value * scale; break;
		case size_source::content: base = natural; break;
		case size_source::relative: base = std::isfinite(available) ? available * value : natural; break;
		case size_source::aspect: base = std::isfinite(other) ? other * value : natural; break;
		case size_source::fill: base = std::isfinite(available) ? available : natural; break;
		}
		return scaled_limits(scale).clamp(base);
	}
};

constexpr axis_size fixed(float n) noexcept { return {size_source::fixed, n}; }
constexpr axis_size content() noexcept { return {size_source::content}; }
constexpr axis_size relative(float n) noexcept { return {size_source::relative, n}; }
constexpr axis_size aspect(float n = 1) noexcept { return {size_source::aspect, n}; }
constexpr axis_size fill(float weight = 1) noexcept { return {size_source::fill, 0.f, std::max(0.f, weight)}; }

struct extent_spec {
	axis_size width{fill()};
	axis_size height{fill()};

	math::vec2 resolve(math::vec2 scale, math::vec2 natural, math::vec2 available) const {
		if(width.source == size_source::aspect && height.source == size_source::aspect)
			throw illegal_layout{"Both dimensions depend on each other"};
		auto w = width.resolve(scale.x, natural.x, available.x, pending_size);
		auto h = height.resolve(scale.y, natural.y, available.y, w);
		if(width.source == size_source::aspect) w = width.resolve(scale.x, natural.x, available.x, h);
		return {w, h};
	}
};

struct constraints {
	axis_constraint x{};
	axis_constraint y{};
	constexpr constraints() noexcept = default;
	constexpr constraints(axis_constraint w, axis_constraint h) noexcept : x(w), y(h) {}
	constexpr constraints(float w, float h) noexcept { set_width(w); set_height(h); }
	constexpr constraints(math::vec2 v) noexcept : constraints(v.x, v.y) {}

	constexpr bool operator==(const constraints&) const noexcept = default;
	constexpr bool width_tight() const noexcept { return x.tight(); }
	constexpr bool height_tight() const noexcept { return y.tight(); }
	constexpr bool width_bounded() const noexcept { return x.bounded(); }
	constexpr bool height_bounded() const noexcept { return y.bounded(); }
	constexpr bool width_pending() const noexcept { return !x.tight(); }
	constexpr bool height_pending() const noexcept { return !y.tight(); }
	constexpr bool tight() const noexcept { return x.tight() && y.tight(); }
	constexpr math::bool2 get_pending() const noexcept { return {!x.tight(), !y.tight()}; }
	constexpr math::vec2 min_extent() const noexcept { return {x.min, y.min}; }
	constexpr math::vec2 max_extent() const noexcept { return {x.max, y.max}; }
	constexpr math::vec2 potential_extent() const noexcept { return {x.max, y.max}; }
	constexpr float potential_width() const noexcept { return x.max; }
	constexpr float potential_height() const noexcept { return y.max; }
	constexpr math::vec2 clamp(math::vec2 n) const noexcept { return {x.clamp(n.x), y.clamp(n.y)}; }
	constexpr constraints enforce(constraints outer) const noexcept { return {x.enforce(outer.x), y.enforce(outer.y)}; }
	constexpr constraints loosen() const noexcept { return {x.loosen(), y.loosen()}; }
	constexpr constraints deflate(math::vec2 inset) const noexcept { return {x.deflate(inset.x), y.deflate(inset.y)}; }
	constexpr void set_width(float n) noexcept { x = math::isinf(n) ? unbounded() : exact(n); }
	constexpr void set_height(float n) noexcept { y = math::isinf(n) ? unbounded() : exact(n); }
	constexpr void set_width(axis_constraint c) noexcept { x = c; }
	constexpr void set_height(axis_constraint c) noexcept { y = c; }
	constexpr void set_width_pending() noexcept { x = {}; }
	constexpr void set_height_pending() noexcept { y = {}; }
	constexpr void set_cross(direction p, float n) noexcept {
		if(p == direction::vertical) set_width(n);
		if(p == direction::horizontal) set_height(n);
	}
	constexpr void set_cross(direction p, axis_constraint c) noexcept {
		if(p == direction::vertical) x = c;
		if(p == direction::horizontal) y = c;
	}
	constexpr void set_main(direction p, float n) noexcept { set_cross(transpose_layout(p), n); }
	constexpr void set_main(direction p, axis_constraint c) noexcept { set_cross(transpose_layout(p), c); }
	constexpr void apply(math::vec2 n) noexcept {
		if(width_pending()) set_width(x.clamp(n.x));
		if(height_pending()) set_height(y.clamp(n.y));
	}
};

// A slot is deliberately independent of elem. Bounds apply before distributing
// remaining space, so an item at a limit cannot consume another item's share.
struct allocation_item {
	float basis{};
	axis_constraint bounds{};
	float grow{}, shrink{};
	float length{};

	constexpr float natural() const noexcept { return bounds.clamp(basis); }
	constexpr float minimum() const noexcept { return shrink > 0 ? bounds.min : natural(); }
};

struct allocation_result {
	float used{}, spare{}, overflow{};
};

inline allocation_result allocate(std::span<allocation_item> items, float available) {
	float natural{};
	for(auto& a : items) natural += a.length = a.natural();
	if(!std::isfinite(available)) return {natural};
	const bool growing = available > natural;
	auto weight = [growing](const allocation_item& a) { return growing ? a.grow : a.shrink; };
	float total{}, base{};
	for(auto& a : items){
		total += weight(a);
		base += weight(a) > 0 ? a.basis : a.length;
	}
	auto place = [&](float delta){
		float used{};
		for(auto& a : items) used += a.length = a.bounds.clamp(a.basis + delta * weight(a));
		return used;
	};
	float used = natural;
	if(total > 0 && available != natural){
		float delta = (available - base) / total;
		used = place(delta);
		// Piecewise linear projection. Recompute the slope only when a bound
		// changes the unconstrained solution. Each pass freezes at least one item.
		if(std::abs(used - available) > .001f){
			float lo = -pending_size, hi = pending_size;
			for(std::size_t i=0; i<=items.size(); ++i){
				if(used < available) lo = delta;
				else hi = delta;
				float fixed_sum{}, slope{};
				for(const auto& a : items){
					const float w = weight(a);
					if(w == 0 || a.basis + hi*w <= a.bounds.min || a.basis + lo*w >= a.bounds.max)
						fixed_sum += a.length;
					else {
						slope += w;
						fixed_sum += a.basis;
					}
				}
				if(slope == 0) break;
				const float next = (available - fixed_sum) / slope;
				if(next == delta) break;
				delta = next;
				used = place(delta);
				if(std::abs(used - available) <= .001f) break;
			}
		}
	}
	return {used, std::fdim(available, used), std::fdim(used, available)};
}

struct distribution { float offset{}, gap{}; };
inline distribution distribute(justify mode, float spare, std::size_t count) noexcept {
	if(count == 0 || spare <= 0) return {};
	const float n = static_cast<float>(count);
	switch(mode){
	case justify::start: return {};
	case justify::end: return {spare};
	case justify::center: return {spare/2};
	case justify::space_between: return {0, count > 1 ? spare/(n-1) : 0};
	case justify::space_around: return {spare/(2*n), spare/n};
	case justify::space_evenly: return {spare/(n+1), spare/(n+1)};
	}
	std::unreachable();
}

inline float fit_scale(fit_mode mode, math::vec2 natural, math::vec2 box) noexcept {
	if(mode == fit_mode::none || natural.x <= 0 || natural.y <= 0) return 1;
	const float x = box.x/natural.x, y = box.y/natural.y;
	const float k = mode == fit_mode::cover ? std::max(x,y) : std::min(x,y);
	return mode == fit_mode::scale_down ? std::min(1.f,k) : k;
}
}

export{
	template <typename T>
	struct paired_target{
		T cross;
		T main;
	};

	template <typename T = float>
	[[nodiscard]] constexpr auto get_vec_ptr(direction policy) noexcept{
		if(policy == direction::horizontal){
			return paired_target{
					&math::vector2<T>::y,
					&math::vector2<T>::x,
				};
		} else{
			return paired_target{
					&math::vector2<T>::x,
					&math::vector2<T>::y,
				};
		}
	}

}
}

namespace mo_yanxi::gui{

export
[[nodiscard]] constexpr inline layout::constraints clip_border_from(layout::constraints extent, math::vec2 border) noexcept {
	return extent.deflate(border);
}
}
