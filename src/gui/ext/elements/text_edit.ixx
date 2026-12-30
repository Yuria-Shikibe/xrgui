module;

#include <cassert>
#include <mo_yanxi/enum_operator_gen.hpp>
#include <mo_yanxi/adapted_attributes.hpp>

export module mo_yanxi.gui.elem.text_edit;

import std;
export import mo_yanxi.gui.text_edit_core;
export import mo_yanxi.gui.text_render;
import mo_yanxi.typesetting.rich_text;
import mo_yanxi.gui.infrastructure;
import mo_yanxi.graphic.color;
import mo_yanxi.math;
import mo_yanxi.unicode;

namespace mo_yanxi::gui{
export constexpr inline std::string_view text_edit_key_binding_name{"_text_edit_bind"};

export struct text_edit_key_binding;

enum struct text_edit_change_type : std::uint32_t{
	none = 0,
	text = 1 << 0,
	max_extent = 1 << 1,
	config = 1 << 2,
};

BITMASK_OPS(export, text_edit_change_type);

struct text_layout_result{
	math::vec2 required_extent;
	bool updated;
};

struct caret_cache{
	math::frect caret_rect_{};
	math::frect selection_rects_[3]{};
	unsigned selection_rect_count_{0};
	caret_section last_cached_caret_{};
};

struct ime_composition_state{
	bool active{};
	caret_section replacement{};
	std::u32string text{};
	std::uint32_t cursor{};
};

export enum struct text_edit_view_type : std::uint8_t {
	fix,
	fit,
	dyn,
	align_x,
	align_y
};
export struct text_edit : elem{
private:
	static constexpr math::vec2 viewport_padding{ 16.0f, 16.0f };

protected:
	text_editor_core core_{};
	typesetting::tokenized_text tokenized_text_{};
	typesetting::tokenized_text ime_display_tokenized_text_{};
	std::u32string ime_display_text_{};
	ime_composition_state ime_composition_{};
	typesetting::layout_config layout_config_{};
	typesetting::glyph_layout glyph_layout_{};
	text_render_cache render_cache_{};

	text_edit_change_type change_mark_{};
	text_edit_view_type view_mode_{text_edit_view_type::fix};
	bool is_idle_{true};
	bool apply_tokens_{false};

	bool is_code_filter_whitelist_{false};
	mr::heap_uset<char32_t> filter_code_points{mr::get_default_heap_allocator()};
	std::size_t maximum_code_points_{std::numeric_limits<std::size_t>::max()};


	float failed_hint_timer_{};
	float caret_blink_timer_{};

	float on_changed_interval_{30.f};
	float on_changed_timer_{};

	std::u32string hint_text_when_idle_{U">_..."};

	math::vec2 scale_{1.0f, 1.0f};

	math::optional_vec2<float> last_drag_dst_{math::nullopt_vec2<float>};
	math::vec2 scroll_offset_{};
	math::vec2 target_scroll_offset_{};
	caret_cache caret_cache_{};

	struct text_transform_params {
        math::vec2 scale;
        math::vec2 offset_abs;
        math::vec2 offset_local;

        [[nodiscard]] inline math::vec2 forward_abs(math::vec2 p) const noexcept{ return p * scale + offset_abs; }
        [[nodiscard]] inline math::vec2 forward_local(math::vec2 p) const noexcept{ return p * scale + offset_local; }

        [[nodiscard]] inline math::frect forward_abs(const math::frect& r) const noexcept{
            math::vec2 p0 = forward_abs(r.vert_00());
            math::vec2 p1 = forward_abs(r.vert_11());
            return math::frect{
                    tags::unchecked, tags::from_vertex,
                    {std::min(p0.x, p1.x), std::min(p0.y, p1.y)},
                    {std::max(p0.x, p1.x), std::max(p0.y, p1.y)}
                };
        }

        [[nodiscard]] inline math::frect forward_local(const math::frect& r) const noexcept{
            math::vec2 p0 = forward_local(r.vert_00());
            math::vec2 p1 = forward_local(r.vert_11());
            return math::frect{
                    tags::unchecked, tags::from_vertex,
                    {std::min(p0.x, p1.x), std::min(p0.y, p1.y)},
                    {std::max(p0.x, p1.x), std::max(p0.y, p1.y)}
                };
        }

        [[nodiscard]] inline math::vec2 inverse_local(math::vec2 p) const noexcept{
            math::vec2 res = p - offset_local;
            if(std::abs(scale.x) > 1e-6f) res.x /= scale.x;
            else res.x = 0.f;
            if(std::abs(scale.y) > 1e-6f) res.y /= scale.y;
            else res.y = 0.f;
            return res;
        }
    };

	[[nodiscard]] inline bool is_scrollable_mode() const noexcept {
		return view_mode_ == text_edit_view_type::dyn ||
			   view_mode_ == text_edit_view_type::align_x ||
			   view_mode_ == text_edit_view_type::align_y;
	}

	[[nodiscard]] inline text_transform_params get_transform_params() const noexcept{
		const math::vec2 raw_ext = glyph_layout_.extent;
		const math::vec2 abs_scale = scale_.copy().to_abs() * get_scaling();
		const math::vec2 trans_ext = raw_ext * abs_scale;
		const math::vec2 reg_ext = get_glyph_draw_extent();
		math::vec2 c_scale = scale_;



		if((view_mode_ == text_edit_view_type::fit ||
			view_mode_ == text_edit_view_type::align_x ||
			view_mode_ == text_edit_view_type::align_y) && trans_ext.x > 0.f && trans_ext.y > 0.f){
			c_scale *= (reg_ext / trans_ext);
			}


		math::vec2 current_scroll = is_scrollable_mode() ? scroll_offset_ : math::vec2{0.f, 0.f};

		math::vec2 offset_abs = get_glyph_src_abs() + reg_ext * 0.5f - raw_ext * 0.5f * c_scale - current_scroll;
		math::vec2 offset_local = get_glyph_src_local() + reg_ext * 0.5f - raw_ext * 0.5f * c_scale - current_scroll;

		return {c_scale, offset_abs, offset_local};
	}

	void apply_paste_text(std::string text);
	void apply_committed_text(std::u32string text);

	[[nodiscard]] inline bool has_active_ime_composition() const noexcept{
		return ime_composition_.active;
	}

	[[nodiscard]] inline std::u32string_view get_layout_text() const noexcept{
		return has_active_ime_composition() ? std::u32string_view{ime_display_text_} : tokenized_text_.get_text();
	}

	[[nodiscard]] caret_section get_effective_caret() const noexcept{
		if(!has_active_ime_composition()){
			return core_.get_caret();
		}
		const auto replacement = ime_composition_.replacement.get_ordered();
		const auto cursor = std::min<std::size_t>(ime_composition_.cursor, ime_composition_.text.size());
		const auto caret_pos = static_cast<unsigned>(replacement.src + cursor);
		return {caret_pos, caret_pos};
	}

	typesetting::tokenized_text& prepare_layout_text_source();
	void begin_ime_composition();
	void cancel_ime_composition_preview();
	void mark_ime_composition_layout_changed();

public:
	graphic::color text_color_scl{graphic::colors::white};

	[[nodiscard]] text_edit(scene& scene, elem* parent)
		: elem(scene, parent){
		interactivity = interactivity_flag::enabled;
		extend_focus_until_mouse_drop = true;
		set_text_internal(hint_text_when_idle_);
	}

	~text_edit() override{
		set_focus(false);
	}

	template <typename StrTy>
		requires std::constructible_from<std::u32string, StrTy&&>
	void set_hint_text(StrTy&& ty){
		hint_text_when_idle_ = std::forward<StrTy>(ty);
		if(is_idle_){
			set_text_internal(hint_text_when_idle_);
		}
	}

	[[nodiscard]] std::u32string_view get_text() const noexcept{
		if(is_idle_) return {};
		return tokenized_text_.get_text();
	}

	[[nodiscard]] bool is_idle() const noexcept{ return is_idle_; }
	[[nodiscard]] bool is_failed() const noexcept{ return failed_hint_timer_ > 0.f; }
	[[nodiscard]] bool is_ime_composition_active() const noexcept{ return has_active_ime_composition(); }

	[[nodiscard]] text_edit_view_type get_view_type() const noexcept { return view_mode_; }

	void set_view_type(text_edit_view_type type){
		if(util::try_modify(view_mode_, type)){
			change_mark_ |= text_edit_change_type::max_extent | text_edit_change_type::config;
			invalidate_layout(layout_invalidation::self_and_ancestors);
		}
	}

#pragma region TypeSetting_Settings
	align::pos text_entire_align{align::pos::top_left};

	[[nodiscard]] math::vec2 get_scale() const noexcept{ return scale_; }

	void set_scale(const math::vec2 scale){
		if(util::try_modify(scale_, scale)){
			change_mark_ |= text_edit_change_type::max_extent;
			invalidate_layout_content();
		}
	}

	void set_apply_tokens(const bool allow){
		if(util::try_modify(apply_tokens_, allow)){
			change_mark_ |= text_edit_change_type::text;
			invalidate_layout_content();
		}
	}

	void set_typesetting_config(const typesetting::layout_config& config){
		if(util::try_modify(layout_config_, config)){
			change_mark_ |= text_edit_change_type::config;
			invalidate_layout_content();
		}
	}

	template <typename T>
	void set_typesetting_config(T typesetting::layout_config::* proj, const std::type_identity_t<T>& value){
		if(util::try_modify(std::invoke(proj, layout_config_), value)){
			change_mark_ |= text_edit_change_type::config;
			invalidate_layout_content();
		}
	}

	void set_font_size(const float px){
		if(px > 0.f){
			set_typesetting_config(&typesetting::layout_config::default_font_size, math::optional_vec2<float>{px, px});
		}
	}

	[[nodiscard]] math::vec2 get_font_size() const noexcept{
		return layout_config_.get_default_font_size();
	}

	[[nodiscard]] graphic::color get_draw_scl_color(float opacityScl) const noexcept{
		auto scl = (is_disabled() ? .5f : 1.f) * opacityScl;
		if(is_idle_){
			return graphic::colors::light_gray.copy().mul_a(0.65f * scl);
		}
		return text_color_scl.copy().mul_a(scl);
	}

	void set_line_align(typesetting::line_alignment align){
		if(render_cache_.set_line_align(align)){
			render_cache_.update_buffer(glyph_layout_);
			update_caret_cache();
		}
	}
#pragma endregion

#pragma region EditActions
	template <std::predicate<std::u32string&> Action>
	void apply_edit(Action&& action){
		if(has_active_ime_composition()){
			return;
		}

		bool actually_changed = tokenized_text_.modify(apply_tokens_ ? typesetting::tokenize_tag::kep : typesetting::tokenize_tag::raw,
			[&](std::u32string& text) -> bool{
				return std::invoke(std::forward<Action>(action), text);
			});

		if(actually_changed){
			if(is_idle()){
				is_idle_ = false;
			}
			change_mark_ |= text_edit_change_type::text;
			if(is_scrollable_mode()) invalidate_layout_self();
			else invalidate_layout_content();

			if(view_mode_ == text_edit_view_type::dyn)get_scene().update_cursor_type();

			if(on_changed_interval_ > 0.f){
				on_changed_timer_ = on_changed_interval_;
			} else{
				on_changed_timer_ = 0.f;
				on_changed();
			}
		}
	}

	void undo(){ apply_edit([&](std::u32string& text){ return core_.undo(text); }); }
	void redo(){ apply_edit([&](std::u32string& text){ return core_.redo(text); }); }

	void action_do_insert(std::u32string_view str){
		apply_edit([&](std::u32string& text){ return core_.insert_text(text, str); });
	}

	void action_do_delete(){ apply_edit([&](std::u32string& text){ return core_.action_delete(text); }); }
	void action_do_backspace(){ apply_edit([&](std::u32string& text){ return core_.action_backspace(text); }); }

	virtual void action_enter(){
		if(is_character_allowed(U'\n')){
			apply_edit([&](std::u32string& text){ return core_.insert_text(text, U"\n"); });
		} else{
			set_input_invalid();
		}
	}

	void action_tab(){
		if(is_character_allowed(U'\t')){
			apply_edit([&](std::u32string& text){ return core_.insert_text(text, U"\t"); });
		} else{
			set_input_invalid();
		}
	}

	void action_move_left(bool select, bool jump){
		if(has_active_ime_composition()) return;
		if(jump) core_.action_jump_left(glyph_layout_, tokenized_text_.get_text(), select);
		else core_.action_move_left(tokenized_text_.get_text(), select);
		reset_blink();
	}

	void action_move_right(bool select, bool jump){
		if(has_active_ime_composition()) return;
		if(jump) core_.action_jump_right(glyph_layout_, tokenized_text_.get_text(), select);
		else core_.action_move_right(tokenized_text_.get_text(), select);
		reset_blink();
	}

	void action_move_up(bool select){
		if(has_active_ime_composition()) return;
		core_.action_move_up(glyph_layout_, tokenized_text_.get_text(), render_cache_.get_line_align(), select);
		reset_blink();
	}

	void action_move_down(bool select){
		if(has_active_ime_composition()) return;
		core_.action_move_down(glyph_layout_, tokenized_text_.get_text(), render_cache_.get_line_align(), select);
		reset_blink();
	}

	void action_move_line_begin(bool select){
		if(has_active_ime_composition()) return;
		core_.action_move_line_begin(glyph_layout_, tokenized_text_.get_text(), select);
		reset_blink();
	}

	void action_move_line_end(bool select){
		if(has_active_ime_composition()) return;
		core_.action_move_line_end(glyph_layout_, tokenized_text_.get_text(), select);
		reset_blink();
	}

	void action_select_all(){
		if(has_active_ime_composition()) return;
		core_.action_select_all(tokenized_text_.get_text());
		reset_blink();
	}

	void action_copy() const;
	void action_paste();
	void action_cut();

#pragma endregion

	template <std::ranges::range Rng = std::initializer_list<char32_t>>
		requires (std::convertible_to<std::ranges::range_reference_t<Rng>, char32_t>)
	void set_filter_characters(Rng&& chars){
		filter_code_points.clear();
		for (char32_t char_ : chars){
			filter_code_points.insert(char_);
		}
	}

	void set_character_filter_mode(bool is_whitelist) noexcept{
		is_code_filter_whitelist_ = is_whitelist;
	}

	[[nodiscard]] bool is_character_allowed(char32_t ch) const noexcept{
		bool contains = filter_code_points.contains(ch);
		return is_code_filter_whitelist_ ? contains : !contains;
	}

	[[nodiscard]] std::size_t get_max_code_points() const noexcept{
		return maximum_code_points_;
	}

	void set_max_code_points(std::size_t max_code_points){
		if(maximum_code_points_ == max_code_points) return;
		maximum_code_points_ = max_code_points;

		if(!is_idle_ && tokenized_text_.get_text().size() > maximum_code_points_){
			apply_edit([this](std::u32string& text){
				text.resize(maximum_code_points_);
				return true;
			});
			core_.action_move_line_end(glyph_layout_, tokenized_text_.get_text(), false);
		}
	}

	void set_on_changed_interval(float interval_ticks) noexcept{
		on_changed_interval_ = interval_ticks;
	}

	virtual void on_changed(){
	}

protected:
	void update_caret_cache();


	bool is_layout_expired_() const noexcept{
		return change_mark_ != text_edit_change_type::none;
	}

	void on_resized() override;
	math::vec2 measure_text_(math::vec2 bound);
	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints extent) override;
	text_layout_result layout_text(math::vec2 bound);

	[[nodiscard]] math::vec2 get_glyph_draw_extent() const noexcept{
		math::vec2 abs_scale = math::vec2{std::abs(scale_.x), std::abs(scale_.y)} * get_scaling();
		math::vec2 base_ext = glyph_layout_.extent * abs_scale;
		if(view_mode_ == text_edit_view_type::fit){
			return mo_yanxi::gui::align::embed_to(align::scale::fit_smaller, base_ext, content_extent());
		} else if (view_mode_ == text_edit_view_type::align_x) {
			if (base_ext.x > 0.f) return base_ext * (content_extent().x / base_ext.x);
			return base_ext;
		} else if (view_mode_ == text_edit_view_type::align_y) {
			if (base_ext.y > 0.f) return base_ext * (content_extent().y / base_ext.y);
			return base_ext;
		} else {
			return base_ext;
		}
	}

	[[nodiscard]] math::vec2 get_glyph_src_local() const noexcept{
		const auto sz = get_glyph_draw_extent();
		const math::vec2 vp = content_extent();

		if (is_scrollable_mode()) {
			math::vec2 align_offset = mo_yanxi::gui::align::get_offset_of(text_entire_align, sz, rect{vp});
			return {sz.x <= vp.x ? align_offset.x : 0.f,
					sz.y <= vp.y ? align_offset.y : 0.f};
		}
		return mo_yanxi::gui::align::get_offset_of(text_entire_align, sz, rect{vp});
	}

	[[nodiscard]] math::vec2 get_glyph_src_abs() const noexcept{
		return get_glyph_src_local() + content_src_pos_abs();
	}

public:

	void record_draw_layer(draw_recorder& call_stack_builder) const override;

	void layout_elem() override;
	bool update(float delta_in_ticks) override;

	[[nodiscard]] align::padding2d<bool> get_scrollable_directions() const noexcept {
		if (!is_scrollable_mode()) {
			return align::padding2d<bool>{};
		}

		const math::vec2 sz = get_glyph_draw_extent();
		const math::vec2 vp = content_extent();


		const math::vec2 max_scroll = {
			sz.x > vp.x ? math::fdim(sz.x + viewport_padding.x, vp.x) : 0.f,
			sz.y > vp.y ? math::fdim(sz.y + viewport_padding.y, vp.y) : 0.f
		};
		constexpr float epsilon = 1.f;

		return align::padding2d<bool>{
			.left   = scroll_offset_.x > epsilon,
			.right  = scroll_offset_.x < max_scroll.x - epsilon,
			.bottom = scroll_offset_.y < max_scroll.y - epsilon,
			.top    = scroll_offset_.y > epsilon
		};
	}

	void on_wheel(events::event_context& ctx, const events::wheel_event& event) override;

	void on_pointer_drag(events::event_context& ctx, const events::pointer_drag_event& event) override;

	void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override{
		elem::on_pointer_button(ctx, event);
		if(!ctx.is_target_or_bubble_phase()) return;
		if(!event.key.on_release()){
			if(has_active_ime_composition()){
				cancel_ime_composition_preview();
				reset_blink();
				ctx.consume(*this);
				return;
			}

			auto t_params = get_transform_params();
			math::vec2 raw_hit_pos = t_params.inverse_local(event.local_pos);

			if(core_.action_hit_test(glyph_layout_, tokenized_text_.get_text(), raw_hit_pos,
				render_cache_.get_line_align(), false)){
				reset_blink();
				if(!is_layout_expired_()){
					update_caret_cache();
					scroll_to_caret();
					update_ime_position();
				}
				ctx.consume(*this);
				return;
			}
		}else {
			last_drag_dst_.reset();
		}
	}

	void on_key(events::event_context& ctx, const events::key_event& event) override;
	void on_text(events::event_context& ctx, const events::text_event& event) override;
	void on_ime(events::event_context& ctx, const events::ime_event& event) override;
	events::dispatch_result on_esc() override;

	void update_ime_position() const;

	void on_last_clicked_changed(bool isFocused) override{
		set_focused_key(isFocused);
		set_focus(isFocused);
	}

private:
	void scroll_to_caret();
	void clamp_scroll_offset();

	void set_focus(bool keyFocused);
	void set_text_internal(std::u32string_view str);

protected:
	void reset_blink(){
		caret_blink_timer_ = 0.f;
	}

	void set_input_invalid(){
		reset_blink();
		failed_hint_timer_ = 10.f;
	}

	void draw_selection_and_caret(float opacityScl) const;
	[[nodiscard]] math::frect get_caret_local_aabb() const;

public:

	style::cursor_style get_cursor_type(math::vec2 cursor_pos_at_content_local) const noexcept override{
		auto dir = get_scrollable_directions();
		style::cursor_style rst{style::cursor_type::textarea};
		if(dir.left)rst.push_dcor(style::cursor_decoration_type::to_left);
		if(dir.right)rst.push_dcor(style::cursor_decoration_type::to_right);
		if(dir.top)rst.push_dcor(style::cursor_decoration_type::to_up);
		if(dir.bottom)rst.push_dcor(style::cursor_decoration_type::to_down);
		return rst;
	}
};

void load_default_text_edit_v2_key_binding(text_edit_key_binding& bind);

struct text_edit_key_binding : input_handle::key_mapping<text_edit&>{
	using key_mapping::key_mapping;

	void use_default_setting(){
		load_default_text_edit_v2_key_binding(*this);
	}
};

export struct text_edit_prov : text_edit{
private:
	struct trans{
		static std::u32string_view operator()(const text_edit_prov* src) noexcept{
			assert(src != nullptr);
			return src->get_text();
		}
	};

	react_flow::node_holder_pinned<react_flow::provider_cached<const text_edit_prov*, std::u32string_view, trans>> prov_;

public:
	[[nodiscard]] text_edit_prov(scene& scene, elem* parent)
		: text_edit(scene, parent){
		prov_->update_value(this);
	}

	template <typename S>
	auto& get_provider(this S& self) noexcept{
		return self.prov_.node;
	}

	void on_changed() override{
		prov_->pull_and_push(false);
	}

};
}
