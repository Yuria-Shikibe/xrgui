module;

#include <hb.h>
#include <hb-ft.h>
#include <mo_yanxi/adapted_attributes.hpp>

#ifndef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
#include <gch/small_vector.hpp>
#endif


export module mo_yanxi.typesetting:misc;

#ifdef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
import <gch/small_vector.hpp>;
#endif

import std;
import mo_yanxi.typesetting.util;

import mo_yanxi.math.vector2;
import mo_yanxi.math;
import mo_yanxi.math.rect_ortho;
import mo_yanxi.graphic.color;
import mo_yanxi.font;
import mo_yanxi.font.manager;
import mo_yanxi.hb.wrap;
import mo_yanxi.cond_exist;

import mo_yanxi.typesetting.rich_text;

namespace mo_yanxi::typesetting{
using typst_szt = unsigned;

export enum struct layout_direction : std::uint8_t{ ltr, rtl, ttb, btt, deduced };

export enum struct linefeed_type : std::uint8_t{ lf, crlf };

export enum struct line_alignment : std::uint8_t{ start, center, end, justify };


export enum class wrap_mode { word, cluster, none };
export enum class overflow_mode { truncate, ellipsis };
export enum class trailing_space_mode { trim_on_wrap, preserve, trim };
export enum class layout_stop { complete, width, height, line_limit };

export struct layout_measurement {
	math::vec2 extent{};
	layout_stop stop{layout_stop::complete};
	typst_szt line_count{};
	typst_szt consumed{};
};

export struct glyph_elem{
	math::frect aabb;
	graphic::color color;
	font::glyph_borrow texture;
	float slant_factor_asc;
	float slant_factor_desc;
	float weight_offset;
	typst_szt gap_count{};
};

export
struct sub_line_decoration{
	typst_szt line_index{};
	typst_szt start_gap_count;
	typst_szt end_gap_count;

	static bool chunk_by_line(const sub_line_decoration& lhs, const sub_line_decoration& rhs) noexcept{
		return lhs.line_index == rhs.line_index;
	}
};

export struct underline : sub_line_decoration{
	math::vec2 start;
	math::vec2 end;
	float thickness;
	graphic::color color;
};

export struct wrap_frame : sub_line_decoration{
	math::vec2 start;
	math::vec2 end;
	graphic::color color;
	rich_text_token::wrap_frame_type type;
};

export struct subrange{
	typst_szt pos{};
	typst_szt size{};
};

export struct logical_cluster{
	typst_szt cluster_index;
	typst_szt cluster_span;
	math::frect logical_rect;
	typst_szt gap_count{};
};

export struct line_align_result{
	math::vec2 start_pos;
	math::vec2 letter_spacing;

	[[nodiscard]] math::vec2 origin(typst_szt gaps) const noexcept {
		return start_pos + letter_spacing * static_cast<float>(gaps);
	}

	[[nodiscard]] math::frect bounds(const logical_cluster& c) const noexcept {
		auto rect = c.logical_rect;
		rect.move(origin(c.gap_count));
		return rect;
	}

	[[nodiscard]] float caret_position(const logical_cluster& c, typst_szt index, layout_direction dir) const noexcept {
		const auto rect = bounds(c);
		const bool vertical = dir == layout_direction::ttb || dir == layout_direction::btt;
		const float lo = vertical ? rect.vert_00().y : rect.vert_00().x;
		const float hi = vertical ? rect.vert_11().y : rect.vert_11().x;
		const auto offset = std::clamp(index, c.cluster_index, c.cluster_index + c.cluster_span) - c.cluster_index;
		const float t = c.cluster_span ? static_cast<float>(offset) / c.cluster_span : 0.f;
		return std::lerp(lo, hi, dir == layout_direction::rtl || dir == layout_direction::btt ? 1.f-t : t);
	}
};

export struct line{
	subrange glyph_range;
	subrange cluster_range;
	typst_szt justify_gap_count{};

	layout_rect rect;
	math::vec2 start_pos;

	[[nodiscard]] constexpr line_align_result calculate_alignment(
		math::vec2 extent,
		line_alignment align,
		layout_direction dir) const noexcept{
		line_align_result result{start_pos, math::vec2{}};
		const bool is_vertical = (dir == layout_direction::ttb || dir == layout_direction::btt);
		const bool is_reversed = (dir == layout_direction::rtl || dir == layout_direction::btt);

		const float container_width = is_vertical ? extent.y : extent.x;
		const float abs_content = math::abs(rect.width);
		const float remaining = container_width - abs_content;

		float align_offset = 0.f;
		float spacing = 0.f;

		if(!math::isinf(container_width) && remaining > 0.001f){
			float factor = 0.f; // 0.f 代表起点，0.5f 代表居中，1.0f 代表终点

			switch(align){
			case line_alignment::start : factor = is_reversed ? 1.f : 0.f;
				break;
			case line_alignment::center : factor = 0.5f;
				break;
			case line_alignment::end : factor = is_reversed ? 0.f : 1.f;
				break;
			case line_alignment::justify : factor = is_reversed ? 1.f : 0.f;
				if(justify_gap_count) spacing = remaining / static_cast<float>(justify_gap_count);
				break;
			}

			// 统一计算位移
			align_offset = is_reversed ? (container_width - remaining * (1.f - factor)) : (remaining * factor);
		} else if(is_reversed){
			align_offset = math::isinf(container_width) ? abs_content : container_width;
		}

		if(is_vertical){
			result.start_pos.y += align_offset;
			result.letter_spacing.y = (dir == layout_direction::ttb) ? spacing : -spacing;
		} else{
			result.start_pos.x += align_offset;
			result.letter_spacing.x = (dir == layout_direction::ltr) ? spacing : -spacing;
		}

		return result;
	}
};

export struct glyph_layout_draw_only{
	std::vector<glyph_elem> elems;
	std::vector<line> lines;
	math::vec2 extent{}; // Logical size. Bounds below use start alignment.
	std::optional<math::frect> ink_bounds;
	std::optional<math::frect> draw_bounds;
	layout_stop stop{layout_stop::complete};
	typst_szt consumed{};

	void clear() noexcept{
		elems.clear();
		lines.clear();
		extent = {};
		ink_bounds.reset();
		draw_bounds.reset();
		stop = layout_stop::complete;
		consumed = 0;
	}
};

export struct glyph_layout : glyph_layout_draw_only{
	std::vector<underline> underlines;
	std::vector<logical_cluster> clusters;
	std::vector<wrap_frame> wrap_frames;

	layout_direction direction{};
	bool is_exhausted{};

	void clear() noexcept{
		glyph_layout_draw_only::clear();
		underlines.clear();
		clusters.clear();
		wrap_frames.clear();
		direction = {};
		is_exhausted = {};
	}

	struct hit_result{
		const line* source_line;
		const logical_cluster* source;
		typst_szt span_offset;
		bool is_hit;

		constexpr explicit operator bool() const noexcept{
			return source != nullptr;
		}
	};

	constexpr bool empty() const noexcept{
		return lines.empty();
	}

	[[nodiscard]] hit_result hit_test(math::vec2 pos, line_alignment line_align) const noexcept{
		if(lines.empty() || clusters.empty()) return {};

		const bool is_vertical = (direction == layout_direction::ttb || direction == layout_direction::btt);

		auto get_line_cross_center = [&](const line& l){
			auto align = l.calculate_alignment(extent, line_align, direction);
			if(is_vertical){
				return align.start_pos.x + (l.rect.descender - l.rect.ascender) / 2.0f;
			} else{
				return align.start_pos.y + (l.rect.descender - l.rect.ascender) / 2.0f;
			}
		};

		const auto line_it = std::ranges::lower_bound(lines, is_vertical ? pos.x : pos.y, {}, get_line_cross_center);

		typst_szt best_line_idx = 0;
		if(line_it == lines.end()){
			best_line_idx = (typst_szt)(lines.size() - 1);
		} else if(line_it == lines.begin()){
			best_line_idx = 0;
		} else{
			auto prev_it = std::ranges::prev(line_it);
			float dist_current = std::abs(get_line_cross_center(*line_it) - (is_vertical ? pos.x : pos.y));
			float dist_prev = std::abs(get_line_cross_center(*prev_it) - (is_vertical ? pos.x : pos.y));
			best_line_idx = (dist_prev < dist_current)
				                ? (typst_szt)std::ranges::distance(lines.begin(), prev_it)
				                : (typst_szt)std::ranges::distance(lines.begin(), line_it);
		}

		const auto& best_line = lines[best_line_idx];
		if(best_line.cluster_range.size == 0) return {};

		const auto align = best_line.calculate_alignment(extent, line_align, direction);
		// Offsets and negative tracking can make cluster centers non-monotonic.
		const logical_cluster* best = nullptr;
		float distance = std::numeric_limits<float>::infinity();
		float ratio = 0.f;
		bool inside = false;
		for(const auto& c : std::span{clusters}.subspan(best_line.cluster_range.pos, best_line.cluster_range.size)){
			const auto rect = align.bounds(c);
			const auto a = rect.vert_00();
			const auto b = rect.vert_11();
			const float lo = is_vertical ? a.y : a.x;
			const float hi = is_vertical ? b.y : b.x;
			const float p = is_vertical ? pos.y : pos.x;
			const float delta = std::abs(p - std::clamp(p, lo, hi));
			const bool hit = rect.contains_loose(pos);
			if(best && (inside || !hit) && delta >= distance) continue;
			best = &c;
			inside = hit;
			distance = delta;
			ratio = hi > lo ? std::clamp((p - lo) / (hi - lo), 0.f, 1.f) : 0.f;
			if(direction == layout_direction::rtl || direction == layout_direction::btt) ratio = 1.f - ratio;
		}
		return {&best_line, best, static_cast<typst_szt>(std::round(ratio * best->cluster_span)), inside};
	}
};

// Common multi-codepoint editing units, independent of font ligatures.
export inline bool is_edit_boundary(std::u32string_view text, std::size_t i) noexcept {
	if(i == 0 || i >= text.size()) return true;
	const auto prev = text[i-1], ch = text[i];
	if(prev == U'\r' && ch == U'\n') return false;
	if(prev < 32 || ch < 32) return true;
	if(ch == 0x200D || prev == 0x200D || (ch >= 0x1F3FB && ch <= 0x1F3FF)) return false;
	const auto category = hb_unicode_general_category(hb_unicode_funcs_get_default(), ch);
	if(category == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK ||
	   category == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK ||
	   category == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK) return false;
	const auto regional = [](char32_t c){ return c >= 0x1F1E6 && c <= 0x1F1FF; };
	if(regional(ch) && regional(prev)){
		auto start = i;
		while(start && regional(text[start-1])) --start;
		return (i-start) % 2 == 0;
	}
	return true;
}

enum struct line_break_class : std::uint8_t{
	word,
	space,
	glue,
	mandatory,
	ideograph,
	open_punctuation,
	close_punctuation,
	hyphen
};

template <std::size_t N>
FORCE_INLINE CONST_FN constexpr bool in_ranges(
	const char32_t c,
	const char32_t (&starts)[N],
	const char32_t (&ends)[N]) noexcept{
	for(std::size_t i = 0; i < N; ++i){
		if(c >= starts[i] && c <= ends[i]) return true;
	}
	return false;
}

FORCE_INLINE CONST_FN constexpr bool is_ideographic_line_break_char(const char32_t c) noexcept{
	constexpr char32_t starts[] = {
			0x1100, 0x2E80, 0x3040, 0x3100, 0x31F0, 0x3400,
			0x4E00, 0xAC00, 0xF900, 0x20000, 0x2A700, 0x2B740, 0x2B820, 0x2CEB0, 0x30000
		};
	constexpr char32_t ends[] = {
			0x11FF, 0x2FDF, 0x30FF, 0x31BF, 0x31FF, 0x4DBF,
			0x9FFF, 0xD7AF, 0xFAFF, 0x2A6DF, 0x2B73F, 0x2B81F, 0x2CEAF, 0x2EBEF, 0x3134F
		};
	return in_ranges(c, starts, ends);
}

FORCE_INLINE CONST_FN constexpr bool is_open_punctuation_line_break_char(const char32_t c) noexcept{
	switch(c){
	case U'(':
	case U'[':
	case U'{':
	case 0x2018:
	case 0x201C:
	case 0x3008:
	case 0x300A:
	case 0x300C:
	case 0x300E:
	case 0x3010:
	case 0x3014:
	case 0x3016:
	case 0x3018:
	case 0x301A:
	case 0xFF08:
	case 0xFF3B:
	case 0xFF5B:
		return true;
	default:
		return false;
	}
}

FORCE_INLINE CONST_FN constexpr bool is_close_punctuation_line_break_char(const char32_t c) noexcept{
	switch(c){
	case U',':
	case U'.':
	case U';':
	case U':':
	case U'!':
	case U'?':
	case U')':
	case U']':
	case U'}':
	case 0x2019:
	case 0x201D:
	case 0x2025:
	case 0x2026:
	case 0x3001:
	case 0x3002:
	case 0x3009:
	case 0x300B:
	case 0x300D:
	case 0x300F:
	case 0x3011:
	case 0x3015:
	case 0x3017:
	case 0x3019:
	case 0x301B:
	case 0xFF01:
	case 0xFF09:
	case 0xFF0C:
	case 0xFF0E:
	case 0xFF1A:
	case 0xFF1B:
	case 0xFF1F:
	case 0xFF3D:
	case 0xFF5D:
		return true;
	default:
		return false;
	}
}

FORCE_INLINE CONST_FN constexpr bool is_hyphen_line_break_char(const char32_t c) noexcept{
	switch(c){
	case U'-':
	case 0x2010:
	case 0x2012:
	case 0x2013:
	case 0x2014:
	case 0x2212:
	case 0xFF0D:
		return true;
	default:
		return false;
	}
}

FORCE_INLINE CONST_FN constexpr bool is_glue_line_break_char(const char32_t c) noexcept{
	switch(c){
	case 0x00A0:
	case 0x2011:
	case 0x202F:
		return true;
	default:
		return false;
	}
}

FORCE_INLINE CONST_FN constexpr line_break_class classify_line_break(const char32_t c) noexcept{
	if(c < 0x80){
		switch(c){
		case U'\r':
		case U'\n':
			return line_break_class::mandatory;
		case U' ':
		case U'\t':
			return line_break_class::space;
		case U'(':
		case U'[':
		case U'{':
			return line_break_class::open_punctuation;
		case U',':
		case U'.':
		case U';':
		case U':':
		case U'!':
		case U'?':
		case U')':
		case U']':
		case U'}':
			return line_break_class::close_punctuation;
		case U'-':
			return line_break_class::hyphen;
		default:
			return line_break_class::word;
		}
	}
	if(is_glue_line_break_char(c)) return line_break_class::glue;
	if(is_open_punctuation_line_break_char(c)) return line_break_class::open_punctuation;
	if(is_close_punctuation_line_break_char(c)) return line_break_class::close_punctuation;
	if(is_hyphen_line_break_char(c)) return line_break_class::hyphen;
	if(is_ideographic_line_break_char(c)) return line_break_class::ideograph;
	return line_break_class::word;
}

FORCE_INLINE CONST_FN constexpr bool can_break_before(
	const line_break_class prev,
	const line_break_class curr) noexcept{
	if(curr == line_break_class::mandatory) return true;
	if(prev == line_break_class::mandatory) return false;
	if(prev == line_break_class::glue || curr == line_break_class::glue) return false;
	if(curr == line_break_class::space) return true;
	if(prev == line_break_class::space) return false;
	if(curr == line_break_class::close_punctuation) return false;
	if(prev == line_break_class::open_punctuation) return false;
	if(prev == line_break_class::hyphen) return true;
	if(curr == line_break_class::open_punctuation) return true;
	if(prev == line_break_class::close_punctuation) return curr != line_break_class::close_punctuation;
	return prev == line_break_class::ideograph || curr == line_break_class::ideograph;
}

FORCE_INLINE CONST_FN constexpr bool is_line_break_space(const line_break_class cls) noexcept{
	return cls == line_break_class::space;
}

FORCE_INLINE CONST_FN constexpr bool is_mandatory_line_break(const line_break_class cls) noexcept{
	return cls == line_break_class::mandatory;
}

FORCE_INLINE CONST_FN constexpr bool is_separator(char32_t c) noexcept{
	const auto cls = classify_line_break(c);
	return cls == line_break_class::ideograph ||
	       cls == line_break_class::open_punctuation ||
	       cls == line_break_class::close_punctuation ||
	       cls == line_break_class::hyphen;
}

font::hb::font_ptr create_harfbuzz_font(const font::font_face_handle& face){
	hb_font_t* font = hb_ft_font_create_referenced(face);
	return font::hb::font_ptr{font};
}

export struct layout_span {
	typst_szt elem_start{};
	typst_szt ul_start{};
	typst_szt cluster_start{};
	typst_szt wrap_start{};
};

struct layout_state_t {
	math::vec2 default_font_size{};
	float default_line_thickness{};
	float default_ascender{};
	float default_descender{};
	float default_space_width{};
	float math::vec2::* major_p = &math::vec2::x;
	float math::vec2::* minor_p = &math::vec2::y;
	hb_direction_t target_hb_dir = HB_DIRECTION_INVALID;
	bool is_vertical_mode{};
};

export struct layout_config{
	layout_direction direction{layout_direction::ltr};
	math::vec2 max_extent = math::vectors::constant2<float>::inf_positive_vec2;
	math::optional_vec2<float> default_font_size{math::nullopt_vec2<float>};
	linefeed_type line_feed_type{linefeed_type::lf};
	float tab_scale = 4.f;
	float line_spacing_scale = 1.1f;
	float line_spacing_fixed_distance = 0.f;
	char32_t wrap_indicator_char = U'\u2925';
	math::optional_vec2<float> screen_ppi{math::nullopt_vec2<float>};
	rich_text_fallback_style rich_text_fallback_style;
	wrap_mode wrap{wrap_mode::word};
	overflow_mode overflow{overflow_mode::truncate};
	trailing_space_mode trailing_spaces{trailing_space_mode::trim_on_wrap};
	typst_szt max_lines{}; // Zero is unlimited.
	float letter_spacing{}; // Pixels between clusters.
	float word_spacing{};   // Additional pixels per space.

	[[nodiscard]] math::vec2 get_default_font_size() const noexcept{
		return default_font_size.value_or(
			glyph_size::get_glyph_std_size_at(glyph_size::standard_size, get_screen_ppi()));
	}

	[[nodiscard]] math::vec2 get_screen_ppi() const noexcept{
		return screen_ppi.value_or(glyph_size::screen_ppi);
	}

	[[nodiscard]] constexpr bool has_wrap_indicator() const noexcept{ return wrap_indicator_char != 0; }
	constexpr friend bool operator==(const layout_config&, const layout_config&) noexcept = default;


	bool set_max_extent(math::vec2 ext){
		if(max_extent == ext) return false;
		max_extent = ext;
		return true;
	}
};


namespace concepts{
template <typename T>
concept ClusterPolicy = requires(){
	{ T::enabled } -> std::convertible_to<bool>;
};

template <typename T, typename StateType>
concept RichTextPolicy = requires(){
	{ T::enabled } -> std::convertible_to<bool>;
};
}

namespace policies{
export struct ignore_clusters{
	static constexpr bool enabled = false;

	// 签名同步修改，但不做任何操作
	static constexpr void push(glyph_layout& results, const logical_cluster& cluster) noexcept{
	}

	static constexpr void reserve(glyph_layout& results, std::size_t size) noexcept{
	}
};

export
struct store_clusters{
	static constexpr bool enabled = true;

	// 直接操作 results 中的 clusters 数组
	static constexpr void push(glyph_layout& results, const logical_cluster& cluster){
		results.clusters.push_back(cluster);
	}

	static constexpr void reserve(glyph_layout& results, std::size_t size){
		results.clusters.reserve(results.clusters.size() + size);
	}
};

export struct plain_text_only { static constexpr bool enabled = false; };
export struct rich_text_enabled { static constexpr bool enabled = true; };
}
}
