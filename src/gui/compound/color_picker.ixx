module;

#include <cassert>

export module mo_yanxi.gui.compound.color_picker;

import std;

export import mo_yanxi.gui.infrastructure;
export import mo_yanxi.graphic.color;

import mo_yanxi.gui.elem.head_body_elem;
import mo_yanxi.gui.elem.slider;
import mo_yanxi.react_flow.common;
import mo_yanxi.gui.elem.label;
import mo_yanxi.gui.elem.sequence;
import mo_yanxi.gui.elem.text_edit;
import mo_yanxi.gui.compound.numeric_input_area;


import mo_yanxi.gui.util.observable_value;
import mo_yanxi.graphic.g2d;
import mo_yanxi.gui.layout.policies;
import mo_yanxi.graphic.g2d.fringe;

namespace mo_yanxi::gui{
export
struct slider_gradient_drawer{
	using target_type = slider1d;

	graphic::color src;
	graphic::color dst;

	void operator()(const style::typed_draw_param<target_type>& p) const{
		if(p.immut_args.layer.is_top()){
			auto srca = src.copy().mul_a(p->opacity_scl);
			auto dsta = dst.copy().mul_a(p->opacity_scl);
			p.subject().renderer() << graphic::g2d::rect_aabb{
					.v00 = p->draw_bound.get_src(),
					.v11 = p->draw_bound.get_end(),
					.vert_color = {srca, dsta, srca, dsta}
				};
		}

		style::draw_slider1d_default{}(p);
	}
};

struct hue_gradient_drawer final {
	using target_type = slider1d;

	void operator()(const style::typed_draw_param<target_type>& p) const{
		if(p.immut_args.layer.is_top()){
			const auto& element = p.subject();
			auto region = p->draw_bound;
			float opacityScl = p->opacity_scl;
			static constexpr int segs_size = 128;
			graphic::g2d::fringe::inplace_line_context<segs_size + 4> context{};

			float math::vec2::* major;
			float math::vec2::* minor;

			if(element.is_vertical()){
				major = &math::vec2::y;
				minor = &math::vec2::x;
			} else{
				major = &math::vec2::x;
				minor = &math::vec2::y;
			}

			math::vec2 start = region.get_src();
			const float stroke = region.extent().*minor;
			const float marching = region.extent().*major / (segs_size - 1);

			start.*minor += stroke * .5f;

			for(int i = 0; i < segs_size; ++i){
				auto pos = start.copy();
				pos.*major = math::fma(marching, i, pos.*major);
				auto color = graphic::color{}.from_hsv({
						static_cast<float>(i) / static_cast<float>(segs_size - 1), 1, 1
					}).set_a(opacityScl);
				context.push(pos, stroke * .6f, color);
			}

			context.add_cap(0.1f, 0.1f);
			element.renderer() << context.mid(graphic::g2d::line_segments{});
		}

		style::draw_slider1d_default{}(p);
	}
};

struct alpha_gradient_drawer {
	using target_type = slider1d;

	void operator()(const style::typed_draw_param<target_type>& p) const{
		if(p.immut_args.layer.is_top()){
			const auto& element = p.subject();
			auto region = p->draw_bound;

			using namespace graphic::g2d;

			constexpr auto color_base = graphic::colors::light_gray.create_lerp(graphic::colors::gray, .75f);
			constexpr auto color_front = graphic::colors::gray.create_lerp(graphic::colors::dark_gray, .75f);

			element.renderer().push(rect_aabb{
					.v00 = region.vert_00(),
					.v11 = region.vert_11(),
					.vert_color = {color_base}
				});

			element.renderer().push(fx::slide_line_config{
					.angle = 45,
					.spacing = 8,
					.stroke = 8,
					.speed = 0,
					.phase = 8,
				});

			if(element.is_vertical()){
				element.renderer().push(rect_aabb{
						.generic = {.mode = std::to_underlying(fx::primitive_draw_mode::draw_slide_line)},
						.v00 = region.vert_00(),
						.v11 = region.vert_11(),
						.vert_color = {
							color_front.make_transparent(), color_front.make_transparent(),
							color_front, color_front,
						}
					});

				element.renderer().push(rect_aabb{
						.v00 = region.vert_00(),
						.v11 = region.vert_11(),
						.vert_color = {
							color_base, color_base,
							color_base.make_transparent(), color_base.make_transparent()
						}
					});
			} else{
				element.renderer().push(rect_aabb{
						.generic = {.mode = std::to_underlying(fx::primitive_draw_mode::draw_slide_line)},
						.v00 = region.vert_00(),
						.v11 = region.vert_11(),
						.vert_color = {
							graphic::colors::gray.make_transparent(), graphic::colors::gray,
							graphic::colors::gray.make_transparent(), graphic::colors::gray
						}
					});

				element.renderer().push(rect_aabb{
						.v00 = region.vert_00(),
						.v11 = region.vert_11(),
						.vert_color = {
							graphic::colors::light_gray, graphic::colors::light_gray.make_transparent(),
							graphic::colors::light_gray, graphic::colors::light_gray.make_transparent()
						}
					});
			}
		}

		style::draw_slider1d_default{}(p);
	}
};

inline auto make_hue_gradient_slider_style(){
	return style::make_tree_node_ptr(style::tree_leaf{hue_gradient_drawer{}});
}

inline auto make_alpha_gradient_slider_style(){
	return style::make_tree_node_ptr(style::tree_leaf{alpha_gradient_drawer{}});
}

namespace cpd{
// A color surface samples the pointer position, unlike a relative slider.
template<class Slider>
struct color_surface : Slider{
	using Slider::Slider;
	std::optional<typename Slider::array_type> original_;

	void sample(math::vec2 pos){
		const auto handle = this->get_bar_handle_extent();
		const auto span = this->get_bar_handle_movable_extent();
		const auto progress = (pos - handle * .5f) / span.copy().max({1.f, 1.f});
		if(this->bar.set_progress(this->extract_vec2(progress))) this->on_changed();
	}

	void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override{
		if(!ctx.is_target_or_bubble_phase() || event.key.as_mouse() != input_handle::mouse::LMB) return;
		elem::on_pointer_button(ctx, event);
		if(event.key.action == input_handle::act::press){
			original_ = this->bar.get_progress();
			this->set_focused_key(true);
			sample(event.get_content_pos(ctx, *this));
		}else if(event.key.on_release()){
			original_.reset();
			this->set_focused_key(false);
		}
		ctx.consume(*this);
	}

	void on_pointer_drag(events::event_context& ctx, const events::pointer_drag_event& event) override{
		if(!ctx.is_target_or_bubble_phase() || !original_ || event.key.as_mouse() != input_handle::mouse::LMB) return;
		sample(event.local_dst - this->content_src_offset());
		ctx.consume(*this);
	}

	events::dispatch_result on_esc() override{
		if(!original_) return events::dispatch_result::unhandled;
		const auto initial = *original_;
		original_.reset();
		this->set_focused_key(false);
		if(this->bar.set_progress(initial)) this->on_changed();
		return events::dispatch_result::handled;
	}

	void on_last_clicked_changed(bool focused) override{
		if(!focused) on_esc();
	}
};

template <typename... Fns>
struct obv_slider : color_surface<slider1d>{
	util::observable_value<float, std::decay_t<Fns>...> target;

	template <typename... FnTys>
	obv_slider(scene& scene, elem* parent, FnTys&&... fns)
		: color_surface<slider1d>(scene, parent), target(std::forward<FnTys>(fns)...){
	}

protected:
	void on_changed() override{
		auto val = bar.get_progress()[0];
		target(val);
	}
};

template <typename... FnTys>
obv_slider(scene& scene, elem* parent, FnTys&&... fns) -> obv_slider<std::decay_t<FnTys>...>;

template <typename... FnTys>
elem_ptr make_obv_slider(elem& parent, FnTys&&... fns){
	return elem_ptr{
			parent.get_scene(), &parent, std::in_place_type<obv_slider<std::decay_t<FnTys>>...>,
			std::forward<FnTys>(fns)...
		};
}

export
struct hsv_picker : head_body{
private:
	struct sv_selection : color_surface<slider2d>{
		hsv_picker& get_picker() const noexcept{
			return parent_ref<hsv_picker>();
		}

		sv_selection(scene& scene, elem* parent)
			: color_surface<slider2d>(scene, parent){
		}

	protected:
		void on_changed() override{
			auto [s, v] = bar.get_progress();
			get_picker().set_color_sv(math::vec2{s, 1 - v});
		}

	public:
		void record_draw_layer(draw_recorder& call_stack_builder) const override{
			call_stack_builder.push_call_noop(*this, [](const sv_selection& s, const draw_call_param& param,
			                                            const draw_immut_args& args){
				if(!args.layer.is_top()) return;
				if(!util::is_draw_param_valid(s, param)) return;
				const float opacityScl = util::get_final_draw_opacity(s, param);


				using namespace graphic;
				using namespace graphic::g2d;


				auto hue = s.get_picker().hsv_.h;
				auto contentext = s.content_bound_abs();
				auto v00_full = contentext.vert_00() + s.get_bar_handle_extent(s.content_extent()) / 2;
				auto v11_full = contentext.vert_11() - s.get_bar_handle_extent(s.content_extent()) / 2;
				auto& r = s.renderer();

				s.renderer().push(rect_aabb{
						.v00 = contentext.vert_00(),
						.v11 = contentext.vert_11(),
						.vert_color = {colors::dark_gray.copy().mul_a(opacityScl)}
					});

				auto [grid_size_x, grid_size_y] = (contentext.extent() / 64.f).ceil().as<int>().max({1, 1});

				for(int iy = 0; iy < grid_size_y; ++iy){
					const float ty0 = static_cast<float>(iy) / grid_size_y;
					const float ty1 = static_cast<float>(iy + 1) / grid_size_y;

					for(int ix = 0; ix < grid_size_x; ++ix){
						const float tx0 = static_cast<float>(ix) / grid_size_x;
						const float tx1 = static_cast<float>(ix + 1) / grid_size_x;

						const auto sub_v00 = math::lerp(v00_full, v11_full, math::vec2{tx0, ty0});
						const auto sub_v11 = math::lerp(v00_full, v11_full, math::vec2{tx1, ty1});


						auto c_tl = color{0, 0, 0, 1}.from_hsv({hue, tx0, 1.0f - ty0});
						auto c_tr = color{0, 0, 0, 1}.from_hsv({hue, tx1, 1.0f - ty0});
						auto c_bl = color{0, 0, 0, 1}.from_hsv({hue, tx0, 1.0f - ty1});
						auto c_br = color{0, 0, 0, 1}.from_hsv({hue, tx1, 1.0f - ty1});

						s.renderer().push(rect_aabb{
								.v00 = sub_v00,
								.v11 = sub_v11,
								.vert_color = {
									c_tl.mul_a(opacityScl), c_tr.mul_a(opacityScl),
									c_bl.mul_a(opacityScl), c_br.mul_a(opacityScl)
								}
							});
					}

					const auto region = s.content_bound_abs();
					const auto extent = s.get_bar_handle_extent(s.content_extent());


					auto draw_at = [&](math::vec2 progress, float opacity, bool expand){
						opacity *= opacityScl;
						auto radius = extent.get_min() + (expand ? 6.f : 0.f);

						const auto pos = region.src + progress * region.extent().fdim(extent) + extent * .5f;
						progress.y = 1 - progress.y;
						auto color = s.get_picker().get_color_at_current_hue(progress);
						r.push(poly{
								.pos = pos,
								.segments = 12,
								.radius = {0, radius},
								.color = {color.copy_set_a(opacity), color.copy_set_a(opacity)}
							});

						const poly instr1{
								.pos = pos,
								.segments = 12u + (expand ? 4u : 0u),
								.radius = {radius, radius + 3},
								.color = {colors::white.copy_set_a(opacity), colors::white.copy_set_a(opacity)}
							};

					r << instr1;
					r << graphic::g2d::fringe::poly_fringe_at_to(instr1, 1.f);
					r << graphic::g2d::fringe::poly(poly{
					                 .pos = pos,
					                 .segments = 12u + (expand ? 4u : 0u),
					                 .radius = {radius - .25f, radius + .25f},
					                 .color = {
						                 colors::black.copy_set_a(opacity), colors::black.copy_set_a(opacity)
					                 }
					         }, 1.f);
					};
					draw_at(math::vec2{s.bar.get_progress()[0], s.bar.get_progress()[1]}, .5f, false);
					draw_at(math::vec2{s.bar.get_temp_progress()[0], s.bar.get_temp_progress()[1]}, 1.f,
					        s.cursor_state().pressed);
				}
			});
		}
	};

	graphic::hsv hsv_{0, 0, 1};
	slider1d* slider_HUE_{};
	slider1d* slider_alpha_{};

	graphic::color result_color_{1, 1, 1, 1};

private:
	graphic::color get_color_at_current_hue(math::vec2 sv) const noexcept{
		return graphic::color{{.a = 1}}.from_hsv({hsv_.h, sv.x, sv.y});
	}

public:
	auto& get_slider_HUE() const noexcept{
		return *slider_HUE_;
	}

	auto* get_slider_alpha() const noexcept{
		return slider_alpha_;
	}

	hsv_picker(scene& scene, elem* parent, layout::direction direction, bool has_alpha)
		: head_body(scene, parent, direction){
		interactivity = interactivity_flag::children_only;

		create_head([](sv_selection& s){
			s.set_style();
			s.bar_handle_extent[0] /= 1.3f;
			s.bar_handle_extent[1] /= 1.3f;
		});

		if(has_alpha){
			create_body([&](head_body_no_invariant& sliders){
				sliders.interactivity = interactivity_flag::children_only;
				sliders.set_style();

				{
					auto& s = sliders.set_head_elem<slider1d>(make_obv_slider(sliders, [this](float hue){
						set_color_hue(hue);
					}));
					s.set_style();
					s.set_vertical(layout::transpose_layout(direction));
					s.set_drawer(make_hue_gradient_slider_style());
					slider_HUE_ = &s;
				}

				{
					auto& s = sliders.set_body_elem<slider1d>(make_obv_slider(sliders, [this](float a){
						set_color_alpha(a);
					}));
					s.set_style();
					s.set_vertical(layout::transpose_layout(direction));
					s.set_drawer(make_alpha_gradient_slider_style());
					slider_alpha_ = &s;
				}
			}, direction);
			set_body_size(layout::fixed(56));
		} else{
			auto& s = set_body_elem<slider1d>(make_obv_slider(*this, [this](float hue){
				set_color_hue(hue);
			}));
			s.set_style();
			s.set_vertical(layout::transpose_layout(direction));
			s.set_drawer(make_hue_gradient_slider_style());
			slider_HUE_ = &s;
			set_body_size(layout::fixed(28));
		}
		sync_sliders();
	}

	hsv_picker(scene& scene, elem* parent)
		: hsv_picker(scene, parent, layout::direction::horizontal, true){
	}

	graphic::color get_current_color() const noexcept{
		return result_color_;
	}

	bool set_current_color_no_propagate(graphic::color color) noexcept{
		if(!util::try_modify(result_color_, color))return false;

		auto hsv = result_color_.to_hsv();
		if(hsv.s == 0 || hsv.v == 0) hsv.h = hsv_.h;
		if(hsv.v == 0) hsv.s = hsv_.s;
		hsv_ = hsv;
		sync_sliders();
		return true;
	}

	graphic::hsv current_hsv() const noexcept { return hsv_; }

	void cancel_selection(){
		head().on_esc();
		slider_HUE_->on_esc();
		if(slider_alpha_) slider_alpha_->on_esc();
	}

	void set_hsv(graphic::hsv hsv){
		hsv_ = hsv;
		result_color_.from_hsv(hsv);
		sync_sliders();
		on_color_changed(result_color_);
	}

	void sync_sliders(){
		if(slider_HUE_){
			slider_HUE_->bar.set_progress(0, hsv_.h);
		}

		if(slider_alpha_){
			slider_alpha_->bar.set_progress(0, 1.0f - result_color_.a);
		}

		auto& sv_slider = elem_cast<sv_selection, true>(head());
		sv_slider.bar.set_progress({hsv_.s, 1.0f - hsv_.v});
	}
	void set_current_color(graphic::color color) noexcept{
		if(!set_current_color_no_propagate(color))return;
		on_color_changed(result_color_);
	}

protected:
	virtual void on_color_changed(graphic::color color){

	}

private:
	void set_color_alpha(float a){
		if(util::try_modify(result_color_.a, 1 - a)){
			on_color_changed(result_color_);
		}
	}

	void set_color_hue(float hue){
		if(util::try_modify(hsv_.h, hue)){
			result_color_.from_hsv(hsv_);
			on_color_changed(result_color_);
		}
	}

	void set_color_sv(math::vec2 sv){
		bool changed = false;
		if(util::try_modify(hsv_.s, sv.x)){
			changed = true;
		}
		if(util::try_modify(hsv_.v, sv.y)){
			changed = true;
		}
		if(changed){
			result_color_.from_hsv(hsv_);
			on_color_changed(result_color_);
		}
	}
};

export
struct precise_color_picker : head_body{
private:
	enum struct hex_parse_status{
		valid,
		incomplete,
		invalid
	};

	enum struct hex_parse_mode{
		editing,
		commit
	};

	struct hex_parse_result{
		hex_parse_status status{};
		graphic::color color{};
	};

	static constexpr int hex_digit_value(char32_t ch) noexcept{
		if(ch >= U'0' && ch <= U'9')return static_cast<int>(ch - U'0');
		if(ch >= U'a' && ch <= U'f')return static_cast<int>(ch - U'a') + 10;
		if(ch >= U'A' && ch <= U'F')return static_cast<int>(ch - U'A') + 10;
		return -1;
	}

	static constexpr bool parse_hex_byte(std::u32string_view text, std::uint8_t& value) noexcept{
		assert(text.size() == 2);
		const int hi = hex_digit_value(text[0]);
		const int lo = hex_digit_value(text[1]);
		if(hi < 0 || lo < 0)return false;
		value = static_cast<std::uint8_t>((hi << 4) | lo);
		return true;
	}

	static constexpr graphic::color color_from_rgba8(std::array<std::uint8_t, 4> rgba) noexcept{
		return {
				static_cast<float>(rgba[0]) / graphic::color::max_val_f,
				static_cast<float>(rgba[1]) / graphic::color::max_val_f,
				static_cast<float>(rgba[2]) / graphic::color::max_val_f,
				static_cast<float>(rgba[3]) / graphic::color::max_val_f,
			};
	}

	static hex_parse_result parse_hex_color(std::u32string_view text, bool has_alpha, hex_parse_mode mode) noexcept{
		if(text.empty())return {.status = hex_parse_status::incomplete};

		if(text.front() == U'#'){
			text.remove_prefix(1);
		}

		if(text.empty())return {.status = hex_parse_status::incomplete};
		if(std::ranges::contains(text, U'#'))return {.status = hex_parse_status::invalid};

		if(has_alpha && mode == hex_parse_mode::editing && text.size() == 6){
			return {.status = hex_parse_status::incomplete};
		}

		const bool has_explicit_alpha = text.size() == 8;
		const bool valid_length = text.size() == 6 || (has_alpha && has_explicit_alpha);
		if(!valid_length){
			const auto target = has_alpha ? 8uz : 6uz;
			if(text.size() < target)return {.status = hex_parse_status::incomplete};
			return {.status = hex_parse_status::invalid};
		}

		std::array<std::uint8_t, 4> rgba{0, 0, 0, std::numeric_limits<std::uint8_t>::max()};
		for(std::size_t i = 0; i < (has_explicit_alpha ? 4uz : 3uz); ++i){
			if(!parse_hex_byte(text.substr(i * 2, 2), rgba[i])){
				return {.status = hex_parse_status::invalid};
			}
		}

		return {.status = hex_parse_status::valid, .color = color_from_rgba8(rgba)};
	}

	static std::array<std::uint8_t, 4> color_to_rgba8(graphic::color color) noexcept{
		auto rgba = color.to_rgba8888();
		if constexpr (std::endian::native == std::endian::little){
			rgba = std::byteswap(rgba);
		}
		return std::bit_cast<std::array<std::uint8_t, 4>>(rgba);
	}

	static std::u32string format_hex_color(graphic::color color, bool has_alpha){
		static constexpr std::u32string_view hex_digits{U"0123456789ABCDEF"};
		const auto rgba = color_to_rgba8(color);
		std::u32string result{};
		result.reserve(has_alpha ? 9 : 7);
		result.push_back(U'#');

		const int channel_count = has_alpha ? 4 : 3;
		for(int i = 0; i < channel_count; ++i){
			const auto byte = rgba[i];
			result.push_back(hex_digits[byte >> 4]);
			result.push_back(hex_digits[byte & 0x0f]);
		}

		return result;
	}

	struct hex_text_edit final : text_edit{
		precise_color_picker* picker_{};
		bool syncing_{};
		std::optional<graphic::color> original_;

		[[nodiscard]] hex_text_edit(scene& scene, elem* parent, precise_color_picker& picker)
			: text_edit(scene, parent), picker_{&picker}{
			set_on_changed_interval(0);
			set_character_filter_mode(true);
			set_filter_characters(std::u32string_view{U"#0123456789abcdefABCDEF"});
			set_max_code_points(9);
			set_hint_text(std::u32string_view{picker.has_alpha_ ? U"#RRGGBBAA" : U"#RRGGBB"});
		}

		precise_color_picker& get_picker() const noexcept{
			return *picker_;
		}

		void cancel_edit(){ on_esc(); }

		void sync_from_color(graphic::color color){
			const auto formatted = precise_color_picker::format_hex_color(color, get_picker().has_alpha_);
			syncing_ = true;
			apply_edit([&](std::u32string& text){
				if(text == formatted)return false;
				text = formatted;
				return true;
			});
			syncing_ = false;
		}

	protected:
		void on_changed() override{
			if(syncing_)return;

			auto parsed = precise_color_picker::parse_hex_color(
				get_text(), get_picker().has_alpha_, hex_parse_mode::editing);
			switch(parsed.status){
			case hex_parse_status::valid:
				get_picker().set_color_from_hex_input(parsed.color);
				break;
			case hex_parse_status::invalid:
				set_input_invalid();
				break;
			case hex_parse_status::incomplete:
				break;
			default:
				std::unreachable();
			}
		}

		void action_enter() override{
			if(commit_text()) close();
		}

		events::dispatch_result on_esc() override{
			if(!original_) return events::dispatch_result::unhandled;
			get_picker().head().set_current_color(*original_);
			close();
			return events::dispatch_result::handled;
		}

		void on_last_clicked_changed(bool isFocused) override{
			if(isFocused){
				text_edit::on_last_clicked_changed(true);
				original_ = get_picker().head().get_current_color();
				core_.reset_state();
				action_select_all();
			} else if(original_){
				if(!commit_text()) get_picker().head().set_current_color(*original_);
				close();
			}
		}

	private:
		void close(){
			original_.reset();
			sync_from_color(get_picker().head().get_current_color());
			text_edit::on_last_clicked_changed(false);
		}

		bool commit_text(){
			auto parsed = precise_color_picker::parse_hex_color(
				get_text(), get_picker().has_alpha_, hex_parse_mode::commit);
			if(parsed.status == hex_parse_status::valid){
				get_picker().set_color_from_hex_input(parsed.color);
				return true;
			}

			set_input_invalid();
			return false;
		}
	};

	std::array<numeric_input_area<float>*, 7> channels_{};
	hex_text_edit* hex_input_{};
	bool has_alpha_{true};

	void sync_channels(graphic::color color){
		const auto hsv = head().current_hsv();
		const float values[]{color.r, color.g, color.b, color.a, hsv.h, hsv.s, hsv.v};
		for(std::size_t i = 0; i < channels_.size(); ++i){
			if(auto c = channels_[i]) c->set_value_no_propagate(values[i]);
		}
		if(!hex_input_->is_focused_key()) hex_input_->sync_from_color(color);
	}

	void change_channel(int i, float value){
		if(i < 4){
			auto c = head().get_current_color();
			float* channels[]{&c.r, &c.g, &c.b, &c.a};
			*channels[i] = value;
			head().set_current_color(c);
		}else{
			auto hsv = head().current_hsv();
			float* channels[]{&hsv.h, &hsv.s, &hsv.v};
			*channels[i - 4] = value;
			head().set_hsv(hsv);
		}
	}

	void set_color_from_hex_input(graphic::color color){
		head().set_current_color(color);
	}

protected:
	virtual void on_color_changed(graphic::color color){
		if(changed) changed(color);

	}
public:
	std::function<void(graphic::color)> changed;

	void set_color(graphic::color color){
		if(hex_input_->is_focused_key()) return;
		for(auto* input : channels_) if(input && input->editing()) return;
		if(head().set_current_color_no_propagate(color)) sync_channels(color);
	}

	void cancel_edit(){
		head().cancel_selection();
		for(auto* input : channels_) if(input) input->cancel_edit();
		if(hex_input_) hex_input_->cancel_edit();
	}

	struct precise_hsv_picker final : hsv_picker{
		precise_color_picker& parent_ref() const noexcept{
			return elem::parent_ref<precise_color_picker, true>();
		}

		using hsv_picker::hsv_picker;

	protected:
		void on_color_changed(graphic::color color) override{
			auto& p = parent_ref();
			p.sync_channels(color);
			p.on_color_changed(color);
		}
	};

	precise_hsv_picker& head() const{
		return elem_cast<precise_hsv_picker, true>(head_body::head());
	}

	[[nodiscard]] precise_color_picker(scene& scene, elem* parent, const layout::directional_layout_specifier direction, float input_area_height, bool has_alpha = true)
	: head_body(scene, parent, direction), has_alpha_{has_alpha}{
		create_head([](precise_hsv_picker& s){
			s.set_style();
		}, layout::direction::horizontal, has_alpha);

		const bool side = get_direction() == layout::direction::horizontal;
		auto& controls = emplace_body<sequence>(layout::direction::vertical);
		controls.set_style();
		auto add_row = [&]() -> sequence& {
			auto row = controls.emplace_back<sequence>(layout::direction::horizontal);
			row.cell().fill();
			row.elem().set_style();
			row.elem().template_cell.set_pad({2, 2});
			return row.elem();
		};
		auto caption = [](sequence& row, std::u32string_view name){
			row.create_back([name](direct_label& label){
				label.set_style();
				label.set_fit_type(label_fit_type::scl);
				label.set_tokenized_text({name});
			}).cell().set_size(name.size() > 1 ? 36.f : 20.f);
		};
		auto add_channel = [&](sequence& row, int i){
			constexpr std::u32string_view titles[]{U"R", U"G", U"B", U"A", U"H", U"S", U"V"};
			caption(row, titles[i]);
			row.create_back([&, i](numeric_input_area<float>& input){
				channels_[i] = &input;
				input.set_style();
				input.configure({.minimum = 0, .maximum = 1, .pixels_per_step = 2,
					.snap = i < 3 ? 1. : 0., .precision = i < 3 ? 0 : 1, .buttons = !side,
					.wrap = i == 4, .unit = i < 3 ? numeric_unit{255} :
						i == 4 ? numeric_unit{360, "\u00b0"} : numeric_unit::percent()});
				auto& listener = react_flow::attach(input, react_flow::make_listener(
					[this, i](float value){ change_channel(i, value); }));
				react_flow::connect_chain(input.get_provider(), listener);
			}).cell().fill();
		};
		for(int i = 0; i < 3; ++i){
			auto& row = add_row();
			add_channel(row, i);
			add_channel(row, i + 4);
		}
		auto& last = add_row();
		if(has_alpha) add_channel(last, 3);
		caption(last, U"HEX");
		last.create_back([&](hex_text_edit& e){
			e.set_style();
			e.set_view_type(text_edit_view_type::align_y);
			e.text_entire_align = align::pos::center;
			hex_input_ = &e;
		}, *this).cell().fill(1.35f);
		set_body_size(side ? input_area_height : input_area_height * 4);
		sync_channels(head().get_current_color());
	}

	[[nodiscard]] precise_color_picker(scene& scene, elem* parent)
		: precise_color_picker(scene, parent, layout::directional_layout_specifier::fixed(layout::direction::horizontal), 240, true){
	}
};

}
}
