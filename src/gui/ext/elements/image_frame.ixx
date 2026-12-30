export module mo_yanxi.gui.elem.image_frame;

export import mo_yanxi.gui.infrastructure;
export import mo_yanxi.gui.image_regions;
export import mo_yanxi.gui.region_drawable;
export import mo_yanxi.gui.region_drawable.derives;
export import mo_yanxi.graphic.color;
export import mo_yanxi.math;
export import align;

import std;

namespace mo_yanxi::gui{
[[nodiscard]] inline math::vec2 get_expected_size(
	const drawable_base& drawable,
	const image_display_style& style,
	const math::vec2 bound) noexcept{
	if(const auto sz = drawable.get_preferred_extent()){
		return align::embed_to(style.scaling, sz, bound);
	}

	return bound;
}


export
struct image_frame : public elem{
	image_display_style default_style{};

protected:
	std::size_t current_frame_index_{};
	mr::heap_vector<styled_drawable> drawables_{};

public:
	[[nodiscard]] inline image_frame(scene& scene, elem* parent)
	: elem(scene, parent){
	}

	inline std::size_t get_drawable_size() const noexcept{
		return drawables_.size();
	}

	inline bool is_drawable_empty() const noexcept{
		return drawables_.empty();
	}

	template <std::derived_from<drawable_base> Ty, typename... T>
		requires (std::constructible_from<Ty, T...>)
	void set_drawable(const std::size_t idx, image_display_style style, T&&... args){
		drawables_.resize(math::max(drawables_.size(), idx + 1));
		drawables_[idx] = styled_drawable{
			style,
			mo_yanxi::make_allocate_aware_poly_unique<Ty, drawable_base>(this->get_heap_allocator<Ty>(), std::forward<T>(args)...)
		};
	}

	template <std::derived_from<drawable_base> Ty, typename... T>
		requires (std::constructible_from<Ty, T...>)
	void set_drawable(const std::size_t idx, T&&... args){
		this->set_drawable<Ty>(idx, default_style, std::forward<T>(args)...);
	}

	template <std::derived_from<drawable_base> Ty, typename... T>
		requires (std::constructible_from<Ty, T...>)
	void set_drawable(T&&... args){
		this->set_drawable<Ty>(0, std::forward<T>(args)...);
	}

	[[nodiscard]] inline std::size_t get_index() const noexcept{
		return current_frame_index_;
	}

	virtual inline bool set_index(std::size_t idx) {
		if(idx >= drawables_.size()){
			throw std::out_of_range("set_frame_index");
		}

		//TODO notify layout change if needed?
		if(util::try_modify(current_frame_index_, idx)){
			return true;

		}
		return false;

	}

	inline void record_draw_layer(draw_recorder& call_stack_builder) const override{
		elem::record_draw_layer(call_stack_builder);
		call_stack_builder.push_call_noop(*this, [](const image_frame& s, const draw_call_param& param,
		                                            const draw_immut_args& args){
			if(args.layer == 0){
				s.draw_content_impl(util::get_final_draw_opacity(s, param));
			}
		});
	}


protected:
	inline void try_swap_image(const std::size_t ldx, const std::size_t rdx){
		if(ldx >= drawables_.size() || rdx >= drawables_.size()) return;

		std::swap(drawables_[ldx], drawables_[rdx]);
	}

	inline void draw_content_impl(float opacityScl) const{
		auto drawable = get_region();
		if(!drawable || !drawable->drawable) return;
		const auto sz = get_expected_size(*drawable->drawable, drawable->style, content_extent());
		const auto off = align::get_offset_of(default_style.align, sz, content_bound_abs());

		//TODO support stylized color
		graphic::color scl{graphic::colors::white};
		scl.mul_a(opacityScl);
		drawable->drawable->draw(get_scene().renderer(), math::raw_frect{off, sz}, scl);
	}

	[[nodiscard]] inline const styled_drawable* get_region() const noexcept{
		if(current_frame_index_ < drawables_.size()){
			return &drawables_[current_frame_index_];
		}
		return nullptr;
	}

	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints extent) override{
		const auto* region = get_region();
		if(!region || !region->drawable) return std::nullopt;
		const auto pref = region->drawable->get_preferred_extent();
		if(!pref) return std::nullopt;
		const math::vec2 scaled = pref.value_or() * get_scaling();
		if(scaled.x <= 0.f || scaled.y <= 0.f) return std::nullopt;
		const math::vec2 pot = extent.potential_extent();
		if(extent.x.bounded() || extent.y.bounded()){
			const math::vec2 box{extent.x.bounded() ? pot.x : scaled.x, extent.y.bounded() ? pot.y : scaled.y};
			return extent.clamp(align::embed_to(align::scale::fit_smaller, scaled, box));
		}
		return extent.clamp(scaled);
	}
};



//



//




//




export
template <std::derived_from<drawable_base> T>
struct image_frame_single : public elem{
	using drawable_type = T;

	image_display_style style{};

protected:
	T drawable_{};

public:
	graphic::color scale_color{graphic::colors::white};

	[[nodiscard]] image_frame_single(scene& scene, elem* group,
		drawable_type drawable = {},
		const image_display_style& style = {})
	: elem(scene, group), style(style), drawable_(std::move(drawable)){
	}

	void set_drawable(T icon) noexcept{
		drawable_ = std::move(icon);
		invalidate_layout_content();
	}

protected:
	std::optional<math::vec2> pre_acquire_size_impl(layout::constraints extent) override{
		const auto pref = drawable_.get_preferred_extent();
		if(!pref) return std::nullopt;
		const math::vec2 scaled = pref.value_or() * get_scaling();
		if(scaled.x <= 0.f || scaled.y <= 0.f) return std::nullopt;
		const math::vec2 pot = extent.potential_extent();
		if(extent.x.bounded() || extent.y.bounded()){
			const math::vec2 box{extent.x.bounded() ? pot.x : scaled.x, extent.y.bounded() ? pot.y : scaled.y};
			return extent.clamp(align::embed_to(align::scale::fit_smaller, scaled, box));
		}
		return extent.clamp(scaled);
	}

public:

	void record_draw_layer(draw_recorder& call_stack_builder) const override{
		elem::record_draw_layer(call_stack_builder);
		call_stack_builder.push_call_noop(*this, [](const image_frame_single& s, const draw_call_param& param,
		                                            const draw_immut_args& args){
			if(args.layer.is_top()){
				auto sz = gui::get_expected_size(s.drawable_, s.style, s.content_extent());
				auto off = align::get_offset_of(s.style.align, sz, s.content_bound_abs());

				//TODO support stylized color
				auto col = auto{s.scale_color}.mul_a(util::get_final_draw_opacity(s, param));
				s.drawable_.draw(s.get_scene().renderer(), math::raw_frect{off, sz}, col);
			}
		});
	}
};

export
struct icon_frame : image_frame_single<icon<>>{
	[[nodiscard]] inline icon_frame(scene& scene, elem* group, const constant_image_region_borrow& icon_image = {}, const image_display_style& style = {})
	: image_frame_single(scene, group, icon<>{icon_image}, style){
	}


	[[nodiscard]] icon_frame(scene& scene, elem* group, std::size_t iconID, const image_display_style& style = {});

	template <typename T>
		requires (std::is_enum_v<T>)
	[[nodiscard]] icon_frame(scene& scene, elem* group, T iconID, const image_display_style& style = {}) : icon_frame(scene, group, std::to_underlying(iconID), style){};
};



export
struct row_separator : image_frame_single<drawable_row_patch<component::batch_draw_mode>>{
public:
	inline void set_default_appearance() override{
		image_frame_single<drawable_row_patch<component::batch_draw_mode>>::set_default_appearance();
		set_style_assume_synced();
	}

	[[nodiscard]] inline row_separator(
		scene& scene, elem* group,
		const image_row_patch& patch = assets::builtin::get_separator_row_patch(),
		const image_display_style& style = {align::scale::stretch, align::pos::center})
	: image_frame_single(scene, group, drawable_row_patch{patch, component::combined_components<component::batch_draw_mode>{fx::batch_draw_mode::msdf}}, style){
	}
};

}
