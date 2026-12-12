module;

#include <mo_yanxi/adapted_attributes.hpp>

export module mo_yanxi.gui.style.tree.draw;

import std;
import mo_yanxi.math;
export import mo_yanxi.gui.style.tree;
export import mo_yanxi.gui.style.palette;
export import mo_yanxi.gui.fx.instruction_extension;
import mo_yanxi.react_flow.flexible_value;
import mo_yanxi.gui.infrastructure;

namespace mo_yanxi::gui::style::primitives{

export template<class Patch, class Color>
struct patch_entry {
	Patch patch{};
	Color pal{};
};

export using nine_patch_draw_entry = patch_entry<reactive<image_nine_region>, reactive<palette>>;
export using fixed_patch_entry = patch_entry<image_nine_region, palette>;
export using themed_patch_entry = patch_entry<image_nine_region, theme_ref<palette>>;

export template<bool Hollow, class Entry>
struct patch_draw {
	using target_type = elem;
	Entry entry;

	void operator()(const typed_draw_param<elem>& p) const {
		const auto& patch = read_value(entry.patch);
		if(!patch.image_view) return;
		const auto& e = p.subject();
		auto& r = e.renderer();
		r.update_state(fx::push_constant{fx::batch_draw_mode::msdf});
		using command = std::conditional_t<Hollow, fx::nine_patch_hollow_draw<>, fx::nine_patch_draw<>>;
		r << command{
			.patch = std::addressof(patch),
			.region = p->draw_bound,
			.color = read_value(entry.pal).on_instance(e).mul_a(p->opacity_scl),
		};
	}
};

export using draw_nine_patch = patch_draw<false, nine_patch_draw_entry>;
export using draw_nine_patch_hollow = patch_draw<true, nine_patch_draw_entry>;

export template<bool Hollow = false, class Entry>
[[nodiscard]] auto patch(Entry entry) {
	return style::draw(patch_draw<Hollow, Entry>{std::move(entry)});
}

export
struct draw_row_patch{
	react_flow::flexible_value_holder<image_row_patch> patch{};
	react_flow::flexible_value_holder<palette> pal{};
	graphic::g2d::row_patch_flags flags{};

	void operator()(const typed_draw_param<elem>& p) const{
		if(!patch->get_value().get_image_view()) return;
		const elem& e = p.subject();
		auto& r = e.renderer();
		e.renderer().update_state(fx::push_constant{fx::batch_draw_mode::msdf});
		auto color = pal->get_value().on_instance(e).mul_a(p->opacity_scl);
		e.renderer() << fx::row_patch_draw{
			.patch = std::addressof(patch->get_value()),
			.region = p->draw_bound,
			.color = color,
			.flags = flags,
		};
	}
};

}
