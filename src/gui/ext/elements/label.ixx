module;

#include <mo_yanxi/enum_operator_gen.hpp>

export module mo_yanxi.gui.elem.label;

import std;
export import mo_yanxi.typesetting;
export import mo_yanxi.gui.infrastructure;
export import mo_yanxi.font;
export import mo_yanxi.typesetting.rich_text;
export import mo_yanxi.graphic.g2d.recorder;
export import mo_yanxi.gui.text_render;
import mo_yanxi.concurrent.atomic_shared_mutex;
import mo_yanxi.math;
import mo_yanxi.math.matrix3;
import mo_yanxi.unicode;

namespace mo_yanxi::gui{
struct text_layout_result{
	math::vec2 required_extent;
	bool updated;
};

enum struct change_type : std::uint32_t{
	none = 0,
	text = 1 << 0,
	max_extent = 1 << 1,
	config = 1 << 2,
};

BITMASK_OPS(export, change_type);

export enum struct label_fit_type : std::uint8_t {
	fix,
	fit,
	scl
};

export enum struct text_rotation : std::uint8_t{
	deg_0 = 0,
	deg_90,
	deg_180,
	deg_270
};

export struct text_transform_config{
	text_rotation rotation{text_rotation::deg_0};
	math::vec2 scale{1.0f, 1.0f};

	constexpr bool is_vertical() const noexcept{
		return rotation == text_rotation::deg_90 || rotation == text_rotation::deg_270;
	}
};

export struct label;
export struct direct_label;

export struct label_text_prov : react_flow::terminal<std::string>{
	label_text_prov() = default;

	explicit inline label_text_prov(label& label)
		: terminal(react_flow::propagate_type::eager), label(&label){
	}

	inline void set_label(label& l){
		label = std::addressof(l);
	}

protected:
	label* label;
	void on_update(react_flow::data_carrier<std::string>& data) override;
};

export struct direct_label_text_prov : react_flow::terminal<typesetting::tokenized_text>{
	direct_label_text_prov() = default;

	explicit inline direct_label_text_prov(direct_label& label)
		: terminal(react_flow::propagate_type::eager), label(&label){
	}

protected:
	direct_label* label;
	void on_update(react_flow::data_carrier<typesetting::tokenized_text>& data) override;
};

//TODO provide a convenient constructor

export struct direct_label : elem{

protected:
	typesetting::tokenized_text tokenized_text_{};

private:
	typesetting::glyph_layout glyph_layout_{};
	typesetting::layout_config layout_config_{};

	text_render_cache render_cache_{};
	text_transform_config transform_config_{};

protected:
	change_type change_mark_{};

private:

	label_fit_type fit_type_{label_fit_type::fix};


	inline bool is_layout_expired_() const noexcept{
		return change_mark_ != change_type{};
	}

public:
	align::pos text_entire_align{align::pos::top_left};
	math::vec2 max_fit_scale_bound{math::vectors::constant2<float>::inf_positive_vec2};
	graphic::color text_color_scl{graphic::colors::white};

	using elem::elem;

	[[nodiscard]] inline graphic::color get_draw_scl_color(float opacityScl) const noexcept{
		return text_color_scl.copy().mul_a((is_disabled() ? .5f : 1.f) * opacityScl);
	}

#pragma region LabelSetter

	[[nodiscard]] inline label_fit_type get_fit_type() const noexcept{
		return fit_type_;
	}


	inline void set_fit_type(const label_fit_type type){
		if(util::try_modify(fit_type_, type)){
			change_mark_ |= change_type::max_extent | change_type::config;
			invalidate_layout(layout_invalidation::self_and_ancestors);
		}
	}


	inline void set_fit(bool fit = true){
		set_fit_type(fit ? label_fit_type::fit : label_fit_type::fix);
	}

	inline const typesetting::tokenized_text& get_tokenized_text() const noexcept{
		return tokenized_text_;
	}

	inline void set_line_align(typesetting::line_alignment line_alignment){
		if(render_cache_.set_line_align(line_alignment)){
			render_cache_.update_buffer(glyph_layout_);
		}
	}


	inline void set_tokenized_text(typesetting::tokenized_text&& tokenized_text){
		if(util::try_modify(tokenized_text_, std::move(tokenized_text))){
			change_mark_ |= change_type::text;
			invalidate_layout_content();
		}
	}

	inline void set_tokenized_text(const typesetting::tokenized_text& tokenized_text){
		if(util::try_modify(tokenized_text_, tokenized_text)){
			change_mark_ |= change_type::text;
			invalidate_layout_content();
		}
	}

	inline void set_tokenized_text_quiet(typesetting::tokenized_text&& tokenized_text){
		tokenized_text_ = std::move(tokenized_text);
	}

	[[nodiscard]] inline text_transform_config get_transform_config() const noexcept{
		return transform_config_;
	}

	inline void set_transform_config(const text_transform_config& config){
		const bool rot_changed_axis = transform_config_.is_vertical() != config.is_vertical();
		transform_config_ = config;

		if(rot_changed_axis){
			change_mark_ |= change_type::max_extent;
			invalidate_layout_content();
		}
	}

	inline void set_typesetting_config(const typesetting::layout_config& config){
		if(util::try_modify(layout_config_, config)){
			change_mark_ |= change_type::config;
			invalidate_layout_content();
		}
	}

	template <typename T>
	void set_typesetting_config(T typesetting::layout_config::* proj, const T& value){
		if(util::try_modify(std::invoke(proj, layout_config_), value)){
			change_mark_ |= change_type::config;
			invalidate_layout_content();
		}
	}

	template <typename T>
	void set_typesetting_config(T typesetting::layout_config::* proj, T&& value){
		if(util::try_modify(std::invoke(proj, layout_config_), value)){
			change_mark_ |= change_type::config;
			invalidate_layout_content();
		}
	}

	inline void set_font_size(const float px){
		if(px > 0.f){
			set_typesetting_config(&typesetting::layout_config::default_font_size, math::optional_vec2<float>{px, px});
		}
	}

	[[nodiscard]] inline math::vec2 get_font_size() const noexcept{
		return layout_config_.get_default_font_size();
	}

#pragma endregion

	inline void layout_elem() override{
		elem::layout_elem();
		layout_text(content_extent());
	}

	inline void record_draw_layer(draw_recorder& call_stack_builder) const override{
		elem::record_draw_layer(call_stack_builder);

		call_stack_builder.push_call_noop(*this, [](const direct_label& s, const draw_call_param& p,
		                                            const draw_immut_args& args) static{
			if(!args.layer.is_top()) return;
			if(!util::is_draw_param_valid(s, p)) return;

			s.draw_text(util::get_final_draw_opacity(s, p));
		});
	}

protected:

	inline void on_resized() override{
		layout_text(content_extent());
	}

	inline math::vec2 measure_text_(math::vec2 bound){
		const bool swap_axes = transform_config_.is_vertical();
		const math::vec2 abs_scale = math::vec2{std::abs(transform_config_.scale.x), std::abs(transform_config_.scale.y)} * get_scaling();
		math::vec2 local_bound = (fit_type_ != label_fit_type::fix)
			? mo_yanxi::math::vectors::constant2<float>::inf_positive_vec2
			: bound;
		if(fit_type_ == label_fit_type::fix && local_bound.area() < 32.0f) return {};
		if(swap_axes) local_bound.swap_xy();
		if(abs_scale.x > 0.0001f && abs_scale.y > 0.0001f){
			local_bound /= abs_scale;
		}
		if(!is_layout_expired_() && layout_config_.max_extent == local_bound){
			math::vec2 ext = glyph_layout_.extent * abs_scale;
			if(swap_axes) ext.swap_xy();
			return ext;
		}
		auto cfg = layout_config_;
		cfg.set_max_extent(local_bound);
		typesetting::glyph_layout probe{};
		get_scene().resources().object_pool.acquire<typesetting::layout_context>()->layout(tokenized_text_, cfg, probe);
		math::vec2 ext = probe.extent * abs_scale;
		if(swap_axes) ext.swap_xy();
		return ext;
	}

	inline std::optional<math::vec2> pre_acquire_size_impl(layout::constraints extent) override{
		if(fit_type_ == label_fit_type::fix){
			return extent.clamp(measure_text_(extent.potential_extent()));
		}
		const math::vec2 nat_ext = measure_text_(mo_yanxi::math::vectors::constant2<float>::inf_positive_vec2);
		if(fit_type_ == label_fit_type::fit){
			math::vec2 target = nat_ext;
			const math::vec2 cap = extent.potential_extent().min(max_fit_scale_bound);
			if(std::isfinite(cap.x) || std::isfinite(cap.y)){
				const math::vec2 box{std::isfinite(cap.x) ? cap.x : nat_ext.x, std::isfinite(cap.y) ? cap.y : nat_ext.y};
				target = align::embed_to(align::scale::fit_smaller, nat_ext, box);
			}
			return extent.clamp(target);
		}
		// label_fit_type::scl
		const math::vec2 pot_ext = extent.potential_extent();
		const bool x_tight = extent.x.tight();
		const bool y_tight = extent.y.tight();
		math::vec2 target_ext = nat_ext;
		if(x_tight && !y_tight && nat_ext.x > 0.0001f){
			const float ratio = pot_ext.x / nat_ext.x;
			target_ext = {pot_ext.x, nat_ext.y * ratio};
		} else if(!x_tight && y_tight && nat_ext.y > 0.0001f){
			const float ratio = pot_ext.y / nat_ext.y;
			target_ext = {nat_ext.x * ratio, pot_ext.y};
		} else if(x_tight && y_tight){
			const float ratio = align::get_fit_embed_scale(nat_ext, pot_ext);
			target_ext = {nat_ext.x * ratio, nat_ext.y * ratio};
		} else if(extent.x.bounded() || extent.y.bounded()){
			const math::vec2 box{extent.x.bounded() ? pot_ext.x : nat_ext.x, extent.y.bounded() ? pot_ext.y : nat_ext.y};
			target_ext = align::embed_to(align::scale::fit_smaller, nat_ext, box);
		}
		target_ext = target_ext.min(max_fit_scale_bound);
		return extent.clamp(target_ext);
	}


	[[nodiscard]] inline math::vec2 get_glyph_draw_extent() const noexcept{
		math::vec2 base_ext = glyph_layout_.extent;

		base_ext *= math::vec2{std::abs(transform_config_.scale.x), std::abs(transform_config_.scale.y)} * get_scaling();

		if(transform_config_.is_vertical()){
			base_ext.swap_xy();
		}

		if(fit_type_ == label_fit_type::fit){
			return mo_yanxi::gui::align::embed_to(align::scale::fit_smaller, base_ext,
				content_extent().min(max_fit_scale_bound));
		} else if(fit_type_ == label_fit_type::scl){

			return mo_yanxi::gui::align::embed_to(align::scale::fit, base_ext,
				content_extent().min(max_fit_scale_bound));
		} else{
			return base_ext;
		}
	}

	[[nodiscard]] inline math::vec2 get_glyph_src_local() const noexcept{
		const auto sz = get_glyph_draw_extent();

		return mo_yanxi::gui::align::get_offset_of(text_entire_align, sz, rect{content_extent()});
	}

	[[nodiscard]] inline math::vec2 get_glyph_src_abs() const noexcept{
		return get_glyph_src_local() + content_src_pos_abs();
	}

	[[nodiscard]] inline math::vec2 get_glyph_src_rel() const noexcept{
		return get_glyph_src_local() + content_src_pos_rel();
	}

	inline text_layout_result layout_text(math::vec2 bound){
		if(fit_type_ == label_fit_type::fix && bound.area() < 32.0f) return {};

		math::vec2 local_bound = bound;
		const bool swap_axes = transform_config_.is_vertical();

		if(swap_axes){
			local_bound.swap_xy();
		}


		math::vec2 abs_scale = math::vec2{std::abs(transform_config_.scale.x), std::abs(transform_config_.scale.y)} * get_scaling();
		if(abs_scale.x > 0.0001f && abs_scale.y > 0.0001f){
			local_bound /= abs_scale;
		}


		auto process_result_ext = [&]() -> math::vec2 {
			math::vec2 ext = glyph_layout_.extent;
			ext *= abs_scale;
			if(swap_axes) ext.swap_xy();
			return ext;
		};

		auto get_layout = [&](){
			return get_scene().resources().object_pool.acquire<typesetting::layout_context>();
		};

		if(fit_type_ != label_fit_type::fix){
			if((change_mark_ & change_type::max_extent) != change_type{}){
				if(layout_config_.set_max_extent(mo_yanxi::math::vectors::constant2<float>::inf_positive_vec2)){
				} else{
					change_mark_ &= ~change_type::max_extent;
				}
			}

			if(is_layout_expired_()){
				if(layout_config_.set_max_extent(mo_yanxi::math::vectors::constant2<float>::inf_positive_vec2) ||
					((change_mark_ & change_type::config) != change_type{}) || ((change_mark_ & change_type::text) !=
						change_type{})){
					get_layout()->layout(tokenized_text_, layout_config_, glyph_layout_);
					render_cache_.update_buffer(glyph_layout_);
					change_mark_ = change_type::none;

					return {process_result_ext(), true};
				}
				change_mark_ = change_type::none;
			}
		} else if(layout_config_.set_max_extent(local_bound) || is_layout_expired_()){
			get_layout()->layout(tokenized_text_, layout_config_, glyph_layout_);
			render_cache_.update_buffer(glyph_layout_);
			change_mark_ = change_type::none;

			return {process_result_ext(), true};
		}

		return {process_result_ext(), false};
	}

	void draw_text(float opacityScl) const;
};

export struct label : direct_label {
private:
	std::basic_string<char, std::char_traits<char>, mr::heap_allocator<char>> raw_string_{get_heap_allocator<char>()};
	typesetting::tokenize_tag tokenize_tag_{typesetting::tokenize_tag::def};

	template <typename StrTy>
	void update_tokenized_text_(StrTy&& str) {
		tokenized_text_.reset(std::forward<StrTy>(str), tokenize_tag_);
		change_mark_ |= change_type::text;
		invalidate_layout_content();
	}

public:
	using direct_label::direct_label;

	void set_tokenized_text(typesetting::tokenized_text&& tokenized_text) = delete;
	void set_tokenized_text(const typesetting::tokenized_text& tokenized_text) = delete;
	void set_tokenized_text_quiet(typesetting::tokenized_text&& tokenized_text) = delete;

	template <typename StrTy>
		requires (std::constructible_from<std::string_view, const StrTy&>)
	void set_text(StrTy&& str){
		if(raw_string_ != std::string_view{std::as_const(str)}){
			raw_string_ = std::forward<StrTy>(str);
			update_tokenized_text_(raw_string_);
		}
	}

	inline bool set_text_quiet(std::string_view text){
		if(util::try_modify(raw_string_, text)){
			raw_string_ = text;
			update_tokenized_text_(raw_string_);
			return true;
		}
		return false;
	}

	inline void set_tokenizer_tag(const typesetting::tokenize_tag tag){
		if(util::try_modify(tokenize_tag_, tag)){
			update_tokenized_text_(raw_string_);
		}
	}

	[[nodiscard]] inline std::string_view get_text() const noexcept{
		return raw_string_;
	}
};

}
