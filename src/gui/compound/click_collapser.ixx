//
// Created by Matrix on 2026/4/18.
//

export module mo_yanxi.gui.compound.click_collapser;

import std;
import mo_yanxi.gui.elem.collapser;
import mo_yanxi.gui.elem.arrow_elem;
import mo_yanxi.math;

namespace mo_yanxi::gui::cpd{
export
struct click_collapser : collapser{
private:
	math::range get_rot_angle() const noexcept{
		switch(get_direction()){

		case layout::direction::horizontal:
			return {math::pi, 0};
		default:
			return {-math::pi_half, math::pi_half};
		}
	}
public:

	head_body& head() const{
		return elem_cast<head_body, false>(collapser::head());
	}

	arrow_rotor& get_arrow() const{
		return elem_cast<arrow_rotor, false>(head().head());
	}

	[[nodiscard]] click_collapser(scene& scene, elem* parent, const layout::directional_layout_specifier direction)
		: collapser(scene, parent, direction){
		interactivity = interactivity_flag::children_only;
		settings.expand_enter_spacing = 0;
		settings.expand_exit_spacing = 0;
		set_expand_cond(collapser_expand_cond::click);
	}

	[[nodiscard]] click_collapser(scene& scene, elem* parent)
		: click_collapser(scene, parent, layout::directional_layout_specifier::fixed(layout::direction::vertical)){
	}

	template <elem_create_pacakge HeadPackage, elem_create_pacakge BodyPackage>
	[[nodiscard]] click_collapser(scene& scene, elem* parent, const layout::directional_layout_specifier direction,
		HeadPackage&& hp, BodyPackage&& bp)
		: click_collapser(scene, parent, direction){
		this->create_head([&](head_body_no_invariant& hb){
			hb.set_sizing(layout::sizing::assigned);
			hb.interactivity = interactivity_flag::enabled;
			hb.set_style(style::family_variant::base_only);

			hb.create_head([&](arrow_rotor& a){
				a.rotate_angle = get_rot_angle();
				a.set_style();
			});

			hb.set_head_size(layout::aspect());

			hb.create_body(std::forward<HeadPackage>(hp));

		}, layout::transpose_layout(direction));

		this->create_body(std::forward<BodyPackage>(bp));
	}

	protected:
	bool set_direction_impl(const layout::direction_setting setting) override{
		if(collapser::set_direction_impl(setting)){
			head().propagate_direction(layout::transpose_layout(get_direction()));
			return true;
		}else{
			return false;
		}
	}

	public:

	void on_pointer_button(events::event_context& ctx, const events::pointer_button_event& event) override{
		collapser::on_pointer_button(ctx, event);

		if(is_clicked())get_arrow().arrow_enter(std::identity{});
		else get_arrow().arrow_exit(std::identity{});
	}

};
}
