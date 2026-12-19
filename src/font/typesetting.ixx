module;

#include <hb.h>
#include <hb-ft.h>
#include <freetype/freetype.h>
#include <cassert>
#include <mo_yanxi/adapted_attributes.hpp>

export module mo_yanxi.typesetting;

import std;
export import :misc;

export import mo_yanxi.typesetting.rich_text;
export import mo_yanxi.graphic.color;
import mo_yanxi.font;
import mo_yanxi.font.manager;
import mo_yanxi.typesetting.util;
import mo_yanxi.hb.wrap;
import mo_yanxi.math;
import mo_yanxi.graphic.image_region;
import mo_yanxi.math.vector2;
import mo_yanxi.cache;
import mo_yanxi.math.rect_ortho;

namespace mo_yanxi::typesetting{
struct run_metrics{
	float run_font_asc;
	float run_font_desc;
	float ul_position;
	float ul_thickness;
	math::vec2 req_size_vec;
	font::glyph_size_type snapped_size;
	math::vec2 run_scale_factor;
};

struct run_style_state{
	font::font_face_handle* face;
	bool synthetic_italic;
	bool synthetic_bold;

	constexpr bool operator==(const run_style_state&) const noexcept = default;
};

struct hb_font_cache_key{
	font::font_face_handle* face{};
	font::glyph_size_type size{};

	constexpr bool operator==(const hb_font_cache_key&) const noexcept = default;
};

struct no_buffer_init_t{};
export constexpr inline no_buffer_init_t no_buffer_init;

export
struct layout_ctx_base{
protected:
	font::font_manager* manager_{font::default_font_manager};
	lru_cache<hb_font_cache_key, font::hb::font_ptr, 8> hb_cache_;
	font::hb::buffer_ptr hb_buffer_{font::hb::make_buffer()};
	std::vector<hb_feature_t> feature_stack_{};
	layout_state_t state_{};
public:
	layout_ctx_base() = default;

	explicit layout_ctx_base(no_buffer_init_t) : hb_buffer_(){}

	explicit layout_ctx_base(font::font_manager& m)
		: manager_(&m){
	}

	[[nodiscard]] FORCE_INLINE inline layout_direction
	get_actual_direction(const layout_config& config_) const noexcept{
		if(config_.direction != layout_direction::deduced) return config_.direction;
		switch(state_.target_hb_dir){
		case HB_DIRECTION_LTR : return layout_direction::ltr;
		case HB_DIRECTION_RTL : return layout_direction::rtl;
		case HB_DIRECTION_TTB : return layout_direction::ttb;
		case HB_DIRECTION_BTT : return layout_direction::btt;
		default : return layout_direction::ltr;
		}
	}

	[[nodiscard]] FORCE_INLINE inline bool is_reversed() const noexcept{
		return state_.target_hb_dir == HB_DIRECTION_RTL || state_.target_hb_dir == HB_DIRECTION_BTT;
	}

	[[nodiscard]] FORCE_INLINE inline bool is_vertical() const noexcept{
		return state_.target_hb_dir == HB_DIRECTION_TTB || state_.target_hb_dir == HB_DIRECTION_BTT;
	}

	[[nodiscard]] FORCE_INLINE inline hb_font_t* get_hb_font(
		font::font_face_handle* face,
		font::glyph_size_type snapped_size) noexcept{
		const hb_font_cache_key key{face, snapped_size};
		if(const auto ptr = hb_cache_.get(key)){
			hb_ft_font_changed(ptr->get());
			return ptr->get();
		}
		auto new_hb_font = create_harfbuzz_font(*face);
		hb_ft_font_set_load_flags(new_hb_font.get(), FT_LOAD_NO_HINTING);
		hb_ft_font_changed(new_hb_font.get());
		const auto rst = new_hb_font.get();
		hb_cache_.put(key, std::move(new_hb_font));
		return rst;
	}

};

export
template <
	concepts::ClusterPolicy ClusterPol = policies::store_clusters,
	concepts::RichTextPolicy<layout_state_t> RichTextPol = policies::rich_text_enabled>
class layout_context_impl : public layout_ctx_base{
public:
	using layout_ctx_base::layout_ctx_base;

	//used for heap resource reuse
	[[nodiscard]] explicit(false) layout_context_impl(layout_ctx_base&& base) noexcept
		: layout_ctx_base(std::move(base)){
	}

private:

	using frame_type = rich_text_token::wrap_frame_type;
	struct shaped_glyph {
		font::glyph_index_t id;
		math::vec2 offset;
	};
	struct shaped_run {
		run_style_state style;
		run_metrics metrics;
	};
	struct item {
		typst_szt index{}, span{}, run{}, first{}, count{};
		float advance{};
		math::vec2 offset{};
		graphic::color color{};
		frame_type frame{};
		bool underline{};
		bool boundary{true};
		char32_t ch{};
		bool hard() const { return ch == U'\n' || ch == U'\r'; }
		bool blank() const { return ch == U' ' || ch == U'\t'; }
		float pad() const { return rich_text_token::set_wrap_frame{frame}.get_pad_at_major(); }
	};
	struct row {
		typst_szt first{}, end{}, visible_end{};
		layout_rect rect{};
		float baseline{};
		bool prefix{}, suffix{}, soft_wrap{};
	};
	// Scratch stays with the pooled context. Glyphs hold no atlas leases.
	std::vector<shaped_run> runs_;
	std::vector<shaped_glyph> glyphs_;
	std::vector<item> items_;
	std::vector<row> rows_;
	item indicator_{}, ellipsis_{};
	rich_text_context rich_;
	ADAPTED_NO_UNIQUE_ADDRESS ClusterPol cluster_policy_;

	math::vec2 get_font_size_() const noexcept {
		return rich_.get_size(state_.default_font_size);
	}
	math::vec2 axes(float major, float minor = 0.f) const noexcept {
		return is_vertical() ? math::vec2{minor, major} : math::vec2{major, minor};
	}
	float direction_sign() const noexcept { return is_reversed() ? -1.f : 1.f; }

	run_metrics calculate_metrics(const font::font_face_handle& face) const noexcept{
		run_metrics m{};
		m.req_size_vec = (get_font_size_()).max({1, 1});
		m.snapped_size = get_snapped_size_vec(m.req_size_vec);
		m.run_scale_factor = m.req_size_vec / m.snapped_size.as<float>();

		auto ft_face = face.get();
		(void)face.set_size(m.snapped_size);

		if(this->is_vertical()){
			m.run_font_asc = m.req_size_vec.x / 2.f;
			m.run_font_desc = m.req_size_vec.x / 2.f;
		} else{
			const float raw_asc = font::normalize_len(ft_face->size->metrics.ascender) * m.run_scale_factor.y;
			const float raw_desc = std::abs(
				font::normalize_len(ft_face->size->metrics.descender) * m.run_scale_factor.y);
			const float raw_height = raw_asc + raw_desc;

			if(raw_height > 0.001f){
				const float em_scale = m.req_size_vec.y / raw_height;
				m.run_font_asc = raw_asc * em_scale;
				m.run_font_desc = raw_desc * em_scale;
			} else{
				m.run_font_asc = m.req_size_vec.y * 0.88f;
				m.run_font_desc = m.req_size_vec.y * 0.12f;
			}
		}

		if(ft_face->units_per_EM != 0){
			const float em_scale = m.req_size_vec.y / static_cast<float>(ft_face->units_per_EM);
			m.ul_position = this->is_vertical()
				                ? static_cast<float>(ft_face->descender) * em_scale
				                : static_cast<float>(ft_face->underline_position) * em_scale;
			m.ul_thickness = static_cast<float>(ft_face->underline_thickness) * em_scale;
		}

		if(m.ul_thickness <= 0.0f) m.ul_thickness = std::max(1.0f, m.req_size_vec.y / 14.0f);
		else m.ul_thickness = std::max(m.ul_thickness, 1.0f);
		if(m.ul_position == 0.0f) m.ul_position = -m.req_size_vec.y / 10.0f;

		return m;
	}

	void initialize_state(const tokenized_text_view& full_text, const layout_config& config_){
		assert(manager_ != nullptr);
		assert(hb_buffer_ != nullptr);
		auto base_view = manager_->use_family(config_.rich_text_fallback_style.family
			                                      ? config_.rich_text_fallback_style.family
			                                      : manager_->get_default_family());
		if(base_view.view.empty()){
			throw std::runtime_error{"failed to find a usable font family"};
		}

		state_ = {};
		const auto& features = config_.rich_text_fallback_style.features;
		feature_stack_.assign(features.begin(), features.end());
		feature_stack_.reserve(8);

		if(config_.direction != layout_direction::deduced){
			switch(config_.direction){
			case layout_direction::ltr : state_.target_hb_dir = HB_DIRECTION_LTR;
				break;
			case layout_direction::rtl : state_.target_hb_dir = HB_DIRECTION_RTL;
				break;
			case layout_direction::ttb : state_.target_hb_dir = HB_DIRECTION_TTB;
				break;
			case layout_direction::btt : state_.target_hb_dir = HB_DIRECTION_BTT;
				break;
			default : std::unreachable();
			}
		} else{
			hb_buffer_clear_contents(hb_buffer_.get());
			hb_buffer_add_utf32(hb_buffer_.get(), reinterpret_cast<const std::uint32_t*>(full_text.get_text().data()),
				static_cast<int>(full_text.get_text().size()), 0, -1);
			hb_buffer_guess_segment_properties(hb_buffer_.get());
			state_.target_hb_dir = hb_buffer_get_direction(hb_buffer_.get());
			if(state_.target_hb_dir == HB_DIRECTION_INVALID) state_.target_hb_dir = HB_DIRECTION_LTR;
		}

		if(this->is_vertical()){
			state_.major_p = &math::vec2::y;
			state_.minor_p = &math::vec2::x;
			state_.is_vertical_mode = true;
		} else{
			state_.major_p = &math::vec2::x;
			state_.minor_p = &math::vec2::y;
			state_.is_vertical_mode = false;
		}

		state_.default_font_size = config_.get_default_font_size().max({1,1});
		const auto snapped_base_size = get_snapped_size_vec(state_.default_font_size);
		auto& primary_face = base_view.view.face();

		(void)primary_face.set_size(snapped_base_size);
		FT_Load_Char(primary_face, FT_ULong{' '}, FT_LOAD_NO_HINTING);
		const math::vec2 base_scale_factor = state_.default_font_size / snapped_base_size.as<float>();

		if(this->is_vertical()){
			state_.default_ascender = state_.default_font_size.x / 2.f;
			state_.default_descender = state_.default_font_size.x / 2.f;
			state_.default_line_thickness = font::normalize_len(primary_face->size->metrics.max_advance) *
				base_scale_factor.x;
			state_.default_space_width = state_.default_line_thickness;
		} else{
			const float raw_asc = font::normalize_len(primary_face->size->metrics.ascender) * base_scale_factor.y;
			const float raw_desc = std::abs(
				font::normalize_len(primary_face->size->metrics.descender) * base_scale_factor.y);
			const float raw_height = raw_asc + raw_desc;

			if(raw_height > 0.001f){
				state_.default_ascender = raw_asc;
				state_.default_descender = raw_desc;
			} else{
				state_.default_ascender = state_.default_font_size.y * 0.88f;
				state_.default_descender = state_.default_font_size.y * 0.12f;
			}

			state_.default_line_thickness = font::normalize_len(primary_face->size->metrics.height) * base_scale_factor.
				y;
			state_.default_space_width = font::normalize_len(primary_face->glyph->advance.x) * base_scale_factor.x;
		}


		rich_.clear();
		runs_.clear();
		items_.clear();
		glyphs_.clear();
		rows_.clear();
		indicator_ = {};
		ellipsis_ = {};
	}

	void apply_tokens(const layout_config& cfg, tokenized_text_view::token_span tokens, context_update_mode mode){
		if(tokens.empty()) return;
		const auto scale = get_current_relative_scale();
		rich_.update(*manager_, {state_.default_font_size, state_.default_ascender * scale,
			state_.default_descender * scale, is_vertical()}, cfg.rich_text_fallback_style, tokens, mode,
			[&](hb_feature_t feature){
				feature.start = HB_FEATURE_GLOBAL_START;
				feature.end = HB_FEATURE_GLOBAL_END;
				feature_stack_.push_back(feature);
			},
			[&](unsigned count){
				const auto base = cfg.rich_text_fallback_style.features.size();
				feature_stack_.resize(feature_stack_.size() - std::min<std::size_t>(count, feature_stack_.size() - base));
			});
	}

	font::resolved_glyph_entry resolve(const layout_config& cfg, char32_t ch) const {
		const auto& base = cfg.rich_text_fallback_style;
		const auto& family = rich_.get_font(base, manager_->get_default_family());
		return manager_->resolve_codepoint(&family,
			font::make_font_style(rich_.is_italic_enabled(base), rich_.is_bold_enabled(base)), ch);
	}

	// Preserve logical order for wrapping and editing, and HarfBuzz order inside each cluster.
	void shape_run(const tokenized_text_view& view, const layout_config& cfg, run_style_state style,
		typst_szt begin, typst_szt end, tokenized_text_view::token_iterator& soft){
		const auto text = view.get_text();
		const auto run = static_cast<typst_szt>(runs_.size());
		const auto m = calculate_metrics(*style.face);
		runs_.push_back({style, m});
		const auto& base = cfg.rich_text_fallback_style;
		auto next = begin;
		auto sync = [&](typst_szt limit){
			if constexpr(RichTextPol::enabled){
				while(next < limit && soft != view.token_end()){
					const auto group = view.take_tokens(next++, soft);
					apply_tokens(cfg, group, context_update_mode::soft_only);
				}
			}
		};
		auto start_item = [&](typst_szt index, typst_szt span) -> item& {
			sync(index + 1);
			auto& c = items_.emplace_back();
			c.index = index;
			c.span = span;
			c.ch = text[index];
			c.boundary = is_edit_boundary(text, index);
			c.run = run;
			c.first = static_cast<typst_szt>(glyphs_.size());
			c.color = rich_.get_color(base);
			c.offset = rich_.get_offset(base);
			c.frame = rich_.get_wrap_frame_state(base).type;
			c.underline = rich_.is_underline_enabled(base);
			return c;
		};
		if(text[begin] == U'\r' || text[begin] == U'\n' || text[begin] == U'\t'){
			start_item(begin, end-begin);
			sync(end);
			return;
		}

		auto* buffer = hb_buffer_.get();
		hb_buffer_clear_contents(buffer);
		hb_buffer_add_utf32(buffer, reinterpret_cast<const std::uint32_t*>(text.data()),
			static_cast<int>(text.size()), begin, static_cast<int>(end-begin));
		hb_buffer_set_direction(buffer, state_.target_hb_dir);
		hb_buffer_guess_segment_properties(buffer);
		hb_shape(get_hb_font(style.face, m.snapped_size), buffer, feature_stack_.data(),
			static_cast<unsigned>(feature_stack_.size()));
		unsigned n{};
		const auto* infos = hb_buffer_get_glyph_infos(buffer, &n);
		const auto* positions = hb_buffer_get_glyph_positions(buffer, &n);
		const bool backwards = is_reversed();
		auto glyph_index = [=](unsigned i){ return backwards ? n-1-i : i; };
		for(unsigned i = 0; i < n; ){
			const auto index = infos[glyph_index(i)].cluster;
			unsigned j = i + 1;
			while(j < n && infos[glyph_index(j)].cluster == index) ++j;
			auto& c = start_item(index, (j == n ? end : infos[glyph_index(j)].cluster) - index);
			math::vec2 pen{};
			for(auto k = backwards ? n-j : i; k < (backwards ? n-i : j); ++k){
				const auto& pos = positions[k];
				const math::vec2 offset{font::normalize_len(pos.x_offset), -font::normalize_len(pos.y_offset)};
				if(!c.blank()){
					glyphs_.push_back({infos[k].codepoint, pen + offset * m.run_scale_factor});
					++c.count;
				}
				pen += math::vec2{font::normalize_len(pos.x_advance), -font::normalize_len(pos.y_advance)} * m.run_scale_factor;
			}
			c.advance = std::abs(pen.*state_.major_p);
			i = j;
		}
		sync(end);
	}

	item make_marker(const layout_config& cfg, char32_t ch){
		if(!ch) return {};
		const auto resolved = resolve(cfg, ch);
		if(!resolved.glyph_index) return {};
		tokenized_text_view marker{std::u32string_view{&ch,1}, tokenized_text_view::token_span{}, 0u};
		auto soft = marker.get_init_token();
		shape_run(marker, cfg, {resolved.face, resolved.synthetic_italic, resolved.synthetic_bold}, 0, 1, soft);
		if(items_.empty()) return {};
		auto result = items_.back();
		items_.pop_back();
		result.offset = {};
		result.frame = frame_type::none;
		result.underline = false;
		return result;
	}

	void shape(const tokenized_text_view& view, const layout_config& cfg){
		const auto text = view.get_text();
		if(text.empty()) return;
		items_.reserve(text.size());
		glyphs_.reserve(text.size());
		if(cfg.wrap != wrap_mode::none && std::isfinite(cfg.max_extent.*state_.major_p)){
			indicator_ = make_marker(cfg, cfg.wrap_indicator_char);
			indicator_.color = graphic::colors::white * .68f;
		}
		if(cfg.overflow == overflow_mode::ellipsis)
			ellipsis_ = make_marker(cfg, U'\u2026');

		if constexpr(RichTextPol::enabled){
			auto prefix = view.prefix_tokens();
			while(!prefix.empty()){
				std::size_t size = 1;
				while(size < prefix.size() && prefix[size].pos == prefix.front().pos) ++size;
				apply_tokens(cfg, prefix.first(size), context_update_mode::all);
				prefix = prefix.subspan(size);
			}
		}

		auto hard = view.get_init_token(), soft = hard;
		run_style_state style{};
		typst_szt begin = 0;
		auto flush = [&](typst_szt end){
			if(begin < end) shape_run(view, cfg, style, begin, end, soft);
			begin = end;
		};
		for(typst_szt i = 0; i < text.size(); ++i){
			if constexpr(RichTextPol::enabled){
				if(hard != view.token_end()){
					const auto tokens = view.take_tokens(i, hard);
					if(check_token_group_need_another_run(tokens)){
						flush(i);
						apply_tokens(cfg, tokens, context_update_mode::hard_only);
					}
				}
			}
			const auto ch = text[i];
			const auto resolved = resolve(cfg, ch);
			if(!resolved.face) throw std::runtime_error{"no usable font for text run"};
			run_style_state selected{resolved.face, resolved.synthetic_italic, resolved.synthetic_bold};
			if(ch == U'\t' || ch == U'\n' || ch == U'\r'){
				flush(i);
				style = selected;
				// CRLF occupies one editing and line-break unit, including across font fallback.
				if(ch == U'\r' && i+1 < text.size() && text[i+1] == U'\n') ++i;
				flush(i+1);
			} else {
				if(i != begin && selected != style) flush(i);
				style = selected;
			}
		}
		flush(static_cast<typst_szt>(text.size()));
	}

	struct cursor {
		float pen{}, pad{};
		frame_type frame{};
		float width() const { return pen + pad; }
	};
	struct placement { float start, end; };

	placement place(cursor& cur, const item& c, bool first, const layout_config& cfg) const {
		if(c.frame != cur.frame){
			cur.pen += cur.pad + c.pad();
			cur.pad = c.pad();
			cur.frame = c.frame;
		}
		if(!first && c.boundary && !c.hard()) cur.pen = std::max(0.f, cur.pen + cfg.letter_spacing);
		const auto start = cur.pen;
		if(c.ch == U'\t'){
			const float step = cfg.tab_scale * state_.default_space_width;
			if(step > 0.001f) cur.pen = (std::floor(cur.pen / step) + 1.f) * step;
		} else {
			cur.pen += std::max(0.f, c.advance + (c.ch == U' ' ? cfg.word_spacing : 0.f));
		}
		return {start, cur.pen};
	}

	bool break_before(typst_szt i) const {
		const auto& prev = items_[i-1];
		const auto& c = items_[i];
		return c.boundary && !c.blank() && !c.hard() &&
			(prev.blank() || can_break_before(classify_line_break(prev.ch), classify_line_break(c.ch)));
	}

	// Scan one line without publishing glyphs, decorations or any partially fitted data.
	row fit(typst_szt first, bool prefix, const layout_config& cfg, bool& stopped) const {
		const auto limit = cfg.max_extent.*state_.major_p;
		row r{first, first, first};
		r.prefix = prefix && indicator_.advance <= limit;
		cursor cur{r.prefix ? indicator_.advance : 0.f};
		typst_szt last_break = first;
		const bool preserve = cfg.trailing_spaces == trailing_space_mode::preserve;
		for(auto i = first; i < items_.size(); ++i){
			const auto& c = items_[i];
			if(c.hard()){
				r.end = i+1;
				break;
			}
			if(i != first && break_before(i)) last_break = i;
			place(cur, c, i == first, cfg);
			if(cur.width() > limit + 0.001f && !(c.blank() && !preserve)){
				// Never break an editing unit, even if font fallback split it into runs.
				auto cut = i;
				while(cut > first && !items_[cut].boundary) --cut;
				if(r.prefix && cut == first) return fit(first, false, cfg, stopped);
				if(cfg.wrap == wrap_mode::word && last_break > first) cut = last_break;
				r.end = cut;
				stopped = cut == first || cfg.wrap == wrap_mode::none;
				r.soft_wrap = !stopped;
				break;
			}
			r.end = i+1;
		}
		r.visible_end = r.end;
		if(r.visible_end > first && items_[r.visible_end-1].hard()) --r.visible_end;
		if(!preserve){
			auto last = r.visible_end;
			while(last > first && items_[last-1].blank()) --last;
			if(r.soft_wrap || stopped || cfg.trailing_spaces == trailing_space_mode::trim ||
				cur.width() > limit + 0.001f) r.visible_end = last;
		}
		return r;
	}

	void measure_row(row& r, const layout_config& cfg, const row* previous) const {
		cursor cur{r.prefix ? indicator_.advance : 0.f};
		r.rect = {0.f, state_.default_ascender, state_.default_descender};
		for(auto i = r.first; i < r.end; ++i){
			const auto& c = items_[i];
			if(i < r.visible_end) place(cur, c, i == r.first, cfg);
			const auto& m = runs_[c.run].metrics;
			const float offset = c.offset.*state_.minor_p;
			r.rect.max_height(m.run_font_asc - offset, m.run_font_desc + offset);
		}
		r.rect.width = cur.width() + (r.suffix ? ellipsis_.advance : 0.f);
		r.baseline = previous ? previous->baseline + (previous->rect.descender + r.rect.ascender) *
			cfg.line_spacing_scale + cfg.line_spacing_fixed_distance : r.rect.ascender;
	}

	void add_ellipsis(row& r, const layout_config& cfg, const row* previous) const {
		const float limit = cfg.max_extent.*state_.major_p;
		if(!ellipsis_.count || ellipsis_.advance > limit + 0.001f) return;
		if(r.prefix && indicator_.advance + ellipsis_.advance > limit) r.prefix = false;
		cursor cur{r.prefix ? indicator_.advance : 0.f};
		auto end = r.first;
		for(auto i = r.first; i < r.visible_end; ++i){
			const auto& c = items_[i];
			place(cur, c, i == r.first, cfg);
			if(cur.width() + ellipsis_.advance > limit + 0.001f) break;
			if(!c.blank() && (i+1 == r.visible_end || items_[i+1].boundary)) end = i+1;
		}
		r.visible_end = r.end = end;
		r.suffix = true;
		measure_row(r, cfg, previous);
	}

	layout_measurement compose(const tokenized_text_view& view, const layout_config& cfg){
		if(view.get_text().size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
			throw std::length_error{"text exceeds HarfBuzz buffer length"};
		initialize_state(view, cfg);
		shape(view, cfg);
		layout_measurement result;
		typst_szt first = 0;
		for(;;){
			if(cfg.max_lines && rows_.size() >= cfg.max_lines){
				result.stop = layout_stop::line_limit;
				break;
			}
			const auto* prev = rows_.empty() ? nullptr : &rows_.back();
			bool stopped = false;
			auto r = fit(first, prev && prev->soft_wrap && indicator_.count, cfg, stopped);
			measure_row(r, cfg, prev);
			if(r.baseline + r.rect.descender > cfg.max_extent.*state_.minor_p + 0.001f){
				result.stop = layout_stop::height;
				break;
			}
			if(stopped){
				result.stop = layout_stop::width;
				if(r.end > first || (cfg.overflow == overflow_mode::ellipsis && ellipsis_.count &&
					ellipsis_.advance <= cfg.max_extent.*state_.major_p)) rows_.push_back(r);
				break;
			}
			rows_.push_back(r);
			first = r.end;
			if(first == items_.size() && (r.first == first || !items_[first-1].hard())) break;
		}
		if(result.stop != layout_stop::complete && cfg.overflow == overflow_mode::ellipsis && !rows_.empty())
			add_ellipsis(rows_.back(), cfg, rows_.size() > 1 ? &rows_[rows_.size()-2] : nullptr);
		for(const auto& r : rows_){
			result.extent.max(axes(r.rect.width, r.baseline + r.rect.descender));
			if(r.end){
				const auto& last = items_[r.end-1];
				result.consumed = last.index + last.span;
			}
		}
		result.line_count = static_cast<typst_szt>(rows_.size());
		return result;
	}

	static void include(std::optional<math::frect>& bounds, math::frect rect, math::vec2 origin){
		rect.move(origin);
		if(bounds) bounds->expand_by(rect);
		else bounds = rect;
	}

	void emit_glyphs(glyph_layout& out, const item& c, float start, typst_szt gaps, math::vec2 origin){
		const auto& run = runs_[c.run];
		const auto& m = run.metrics;
		const auto base = axes(is_reversed() ? -start - c.advance : start) + c.offset;
		for(typst_szt k = 0; k < c.count; ++k){
			const auto& g = glyphs_[c.first+k];
			auto loaded = manager_->get_glyph_exact(*run.style.face, {g.id, m.snapped_size});
			if(!loaded->view) continue;
			const auto ink = loaded.metrics().place_to(base + g.offset, m.run_scale_factor);
			auto draw = ink;
			draw.expand(font::font_draw_expand * m.run_scale_factor);
			const float slant = run.style.synthetic_italic ? 0.25f * m.run_scale_factor.y : 0.f;
			const auto up = loaded.metrics().ascender() * slant;
			const auto down = loaded.metrics().descender() * slant;
			const float weight = run.style.synthetic_bold ? m.req_size_vec.y * 0.03f : 0.f;
			include(out.ink_bounds, ink, origin);
			include(out.draw_bounds, draw, origin);
			out.elems.push_back({draw, c.color, std::move(loaded), up, down, weight, gaps});
		}
	}

	void emit_row(glyph_layout& out, const row& r, const layout_config& cfg){
		const auto line_index = static_cast<typst_szt>(out.lines.size());
		line l{};
		l.glyph_range.pos = static_cast<typst_szt>(out.elems.size());
		l.cluster_range.pos = static_cast<typst_szt>(out.clusters.size());
		l.start_pos = axes(0, r.baseline);
		l.rect = r.rect;
		const auto origin = l.calculate_alignment(out.extent, line_alignment::start, out.direction).start_pos;
		const float sign = direction_sign();
		cursor cur{};
		if(r.prefix){
			emit_glyphs(out, indicator_, 0, 0, origin);
			cur.pen = indicator_.advance;
		}
		typst_szt gaps = 0;
		const item* prev = nullptr;
		for(auto i = r.first; i < r.end; ++i){
			const auto& c = items_[i];
			const bool visible = i < r.visible_end;
			if(visible && prev && break_before(i)) ++gaps;
			const auto p = visible ? place(cur, c, i == r.first, cfg) : placement{cur.width(), cur.width()};
			const float lo = is_reversed() ? -p.end : p.start;
			const float hi = is_reversed() ? -p.start : p.end;
			const auto& m = runs_[c.run].metrics;
			if constexpr(ClusterPol::enabled){
				math::frect rect{tags::from_vertex, axes(lo, -m.run_font_asc) + c.offset,
					axes(hi, m.run_font_desc) + c.offset};
				cluster_policy_.push(out, logical_cluster{c.index, c.span, rect, gaps});
			}
			if(!visible) continue;
			emit_glyphs(out, c, p.start, gaps, origin);
			if(c.underline){
				const auto start = axes(sign*p.start, -m.ul_position) + c.offset;
				const auto end = axes(sign*p.end, -m.ul_position) + c.offset;
				if(prev && prev->underline && c.color == prev->color && c.offset == prev->offset &&
					c.frame == prev->frame && c.run == prev->run){
					auto& ul = out.underlines.back();
					ul.end = end;
					ul.end_gap_count = gaps;
				} else {
					out.underlines.push_back({{line_index, gaps, gaps}, start, end, m.ul_thickness, c.color});
				}
			}
			if(c.frame != frame_type::none){
				const float pad = 0.5f*c.pad();
				const auto start = axes(lo-pad, -r.rect.ascender-pad);
				const auto end = axes(hi+pad, r.rect.descender+pad);
				if(prev && prev->frame == c.frame){
					auto& frame = out.wrap_frames.back();
					if(is_reversed()){
						frame.start = start;
						frame.start_gap_count = gaps;
					} else {
						frame.end = end;
						frame.end_gap_count = gaps;
					}
				} else {
					out.wrap_frames.push_back({{line_index, gaps, gaps}, start, end, c.color, c.frame});
				}
			}
			prev = &c;
		}
		if(r.suffix) emit_glyphs(out, ellipsis_, cur.width(), gaps, origin);
		l.justify_gap_count = gaps;
		l.glyph_range.size = static_cast<typst_szt>(out.elems.size()) - l.glyph_range.pos;
		l.cluster_range.size = static_cast<typst_szt>(out.clusters.size()) - l.cluster_range.pos;
		out.lines.push_back(l);
	}

public:
	[[nodiscard]] layout_measurement measure(const tokenized_text_view& text, const layout_config& cfg = {}){
		return compose(text, cfg);
	}

	void layout(const tokenized_text_view& text, const layout_config& cfg, glyph_layout& out){
		const auto measured = compose(text, cfg);
		out.clear();
		out.direction = get_actual_direction(cfg);
		out.extent = measured.extent;
		out.stop = measured.stop;
		out.consumed = measured.consumed;
		out.is_exhausted = measured.stop == layout_stop::complete;
		out.lines.reserve(rows_.size());
		out.elems.reserve(measured.consumed);
		cluster_policy_.reserve(out, measured.consumed);
		for(const auto& r : rows_) emit_row(out, r, cfg);
		for(const auto& frame : out.wrap_frames){
			const auto origin = out.lines[frame.line_index].calculate_alignment(out.extent, line_alignment::start, out.direction).start_pos;
			include(out.draw_bounds, math::frect{tags::from_vertex, frame.start, frame.end}, origin);
		}
		for(const auto& ul : out.underlines){
			const auto origin = out.lines[ul.line_index].calculate_alignment(out.extent, line_alignment::start, out.direction).start_pos;
			const auto pad = axes(0, ul.thickness * 0.5f);
			include(out.draw_bounds, math::frect{tags::from_vertex, math::min(ul.start, ul.end)-pad, math::max(ul.start, ul.end)+pad}, origin);
		}
	}

	void layout(const tokenized_text_view& full_text, const layout_config& config_, glyph_layout_draw_only& draw_only){
		glyph_layout results{std::move(draw_only)};
		this->layout(full_text, config_, results);
		draw_only = static_cast<glyph_layout_draw_only&&>(std::move(results));
	}

	[[nodiscard]] glyph_layout layout(const tokenized_text_view& full_text, const layout_config& config_){
		glyph_layout results{};
		this->layout(full_text, config_, results);
		return results;
	}

	[[nodiscard]] FORCE_INLINE inline font::glyph_size_type get_current_snapped_size() const noexcept{
		return layout_context_impl::get_snapped_size_vec(get_font_size_());
	}

	[[nodiscard]] FORCE_INLINE static font::glyph_size_type get_snapped_size_vec(font::glyph_size_type v) noexcept{
		return {font::get_snapped_size(v.x), font::get_snapped_size(v.y)};
	}

	[[nodiscard]] FORCE_INLINE static font::glyph_size_type get_snapped_size_vec(math::vec2 v) noexcept{
		return get_snapped_size_vec(v.as<font::glyph_size_type::value_type>());
	}

	[[nodiscard]] FORCE_INLINE inline float get_current_relative_scale() const noexcept{
		return get_font_size_().y / state_.default_font_size.y;
	}

	[[nodiscard]] FORCE_INLINE inline float get_scaled_default_line_thickness() const noexcept{
		return state_.default_line_thickness * this->get_current_relative_scale();
	}

	[[nodiscard]] FORCE_INLINE inline float get_scaled_default_space_width() const noexcept{
		return state_.default_space_width * this->get_current_relative_scale();
	}
};

export using layout_context = layout_context_impl<
	policies::store_clusters,
	policies::rich_text_enabled
>;

export using fast_plain_layout_context = layout_context_impl<
	policies::ignore_clusters,
	policies::plain_text_only
>;
}
