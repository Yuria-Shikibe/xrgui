module mo_yanxi.gui.cfg.builtin.scene;

import mo_yanxi.gui.cfg.builtin.constants;
import mo_yanxi.gui.md_builder;
import mo_yanxi.gui.style.elem_style_draw_primitives;
import mo_yanxi.gui.style.tree.bounds;

void mo_yanxi::gui::cfg::builtin::set_cursors(scene& scene){
	auto& cm = scene.resources().cursor_collection_manager;

	cm.add_cursor<assets::builtin::cursor::default_cursor_regular>(style::cursor_type::regular);
	cm.add_cursor<assets::builtin::cursor::default_cursor_drag>(style::cursor_type::drag);
	cm.add_cursor<assets::builtin::cursor::default_cursor_clickable>(style::cursor_type::clickable);
	cm.add_cursor<image_cursor>(style::cursor_type::textarea,
	                            assets::builtin::get_page()[assets::builtin::shape_id::textarea].value_or({}));
	cm.add_cursor<assets::builtin::cursor::default_cursor_scroll>(style::cursor_type::scroll_hori, true, false);
	cm.add_cursor<assets::builtin::cursor::default_cursor_scroll>(style::cursor_type::scroll_vert, false, true);
	cm.add_cursor<assets::builtin::cursor::default_cursor_scroll>(style::cursor_type::scroll, true, true);

	cm.add_cursor<assets::builtin::cursor::default_cursor_tooltip>(style::cursor_decoration_type::tooltip);
	cm.add_cursor<assets::builtin::cursor::default_cursor_arrow>(style::cursor_decoration_type::to_left,
	                                                             style::cursor_arrow_direction::left);
	cm.add_cursor<assets::builtin::cursor::default_cursor_arrow>(style::cursor_decoration_type::to_right,
	                                                             style::cursor_arrow_direction::right);
	cm.add_cursor<assets::builtin::cursor::default_cursor_arrow>(style::cursor_decoration_type::to_up,
	                                                             style::cursor_arrow_direction::up);
	cm.add_cursor<assets::builtin::cursor::default_cursor_arrow>(style::cursor_decoration_type::to_down,
	                                                             style::cursor_arrow_direction::down);

	scene.update_cursor_type();
}

mo_yanxi::gui::cfg::builtin::make_style_result mo_yanxi::gui::cfg::builtin::make_styles(scene_resources& scene){
	auto pal_front_distributor_ptr = react_flow::node_pointer(react_flow::provider_cached<style::palette>{});
	auto pal_back_distributor_ptr = react_flow::node_pointer(react_flow::provider_cached<style::palette>{});

	auto& pal_front_distributor = static_cast<make_style_result::node_type&>(*pal_front_distributor_ptr);
	auto& pal_back_distributor = static_cast<make_style_result::node_type&>(*pal_back_distributor_ptr);

	pal_front_distributor.update_value(math::lerp(style::pal::white, style::pal::dark, .155f));
	pal_back_distributor.update_value(style::pal::dark);
	react_flow::node_pointer pal_front_distributor_cursor_ignored{
			react_flow::make_transformer([](style::palette palette){
				return palette.set_cursor_ignored();
			})
		};
	pal_front_distributor_cursor_ignored->connect_predecessor(pal_front_distributor);

	{
		auto& manager = scene.style_tree_manager;
		manager.register_style<slider1d>(style::spec::make_round_slider_style({
				.handle_shape = assets::round_square::base(),
				.bar_shape = assets::round_square::base(),
				.handle_palette = style::make_theme_palette(graphic::colors::ROYAL.create_lerp(graphic::colors::aqua, .3f)),
				.bar_palette = style::make_theme_palette(graphic::colors::ROYAL.create_lerp(graphic::colors::aqua, .3f)),
				.bar_back_palette = style::make_theme_palette(graphic::colors::ROYAL.create_lerp(graphic::colors::aqua, .3f)),
				.bar_margin = 4.f,
				.vert_margin = 5.f
			}));

		manager.register_style<slider2d>(style::make_default_slider2d_style());
		manager.register_style<progress_bar>(style::make_default_progress_style());
		manager.register_style<scroll_adaptor_base>(style::spec::make_round_scroll_bar_style({
				.bar_shape = assets::builtin::get_separator_row_patch(),
				.bar_palette = style::pal::white.copy().mul_rgb(.8f),
				.back_palette = {},
			}));

#pragma region ElemStyles
		{
			style::spec::palette_entry e{
				.edge = {assets::round_square::thin_border(), {pal_front_distributor}},
				.base = {},
				.back = {assets::round_square::base(), {pal_back_distributor}}
			};

			auto slice = manager.register_style<elem>(style::make_style(e.make_general()));

			slice.set_default(style::family_variant::edge_only, style::make_tree_node_ptr(e.make_edge_only()));
			slice.set_default(style::family_variant::base_only, style::make_tree_node_ptr(e.make_back_only()));

			static constexpr auto color_to_dark = [](graphic::color c){
				return c.set_value(.12f).shift_saturation(-.05f);
			};

			{
				auto gst = e;
				auto& cursor_ignored_node = *pal_front_distributor_cursor_ignored;
				gst.edge.pal = {cursor_ignored_node};
				auto back_pal = gst.back.pal.node.get_value().copy();
				back_pal.set_cursor_ignored();
				gst.back.pal = {back_pal};
				slice.set_default(style::family_variant::general_static,
									   style::make_tree_node_ptr(gst.make_general()));
			}

			const auto add_accent = [&](style::family_variant variant, graphic::color color) {
				style::spec::fixed_entry fixed{
					.edge = {e.edge.patch, style::make_theme_palette(color)},
					.back = {e.back.patch, style::make_theme_palette(color_to_dark(color))},
					.border = e.border
				};
				slice.set_default(variant, style::make_style(fixed.make_general()));
			};
			add_accent(style::family_variant::accent, graphic::colors::aqua.create_lerp(graphic::colors::AQUA_SKY, .5f));
			add_accent(style::family_variant::invalid, graphic::colors::red_dusted.create_lerp(graphic::colors::white, .1f));
			add_accent(style::family_variant::warning,
				graphic::color::from_rgba8888(0XDBBB6AFF).create_lerp(graphic::colors::pale_yellow, .5f));
			add_accent(style::family_variant::accepted, graphic::colors::pale_green);

			{
				auto gst = e;
				gst.base.patch = assets::round_square::base();
				auto base_pal = gst.back.pal.node.get_value().copy();
				base_pal.mul_alpha(2.f);
				gst.base.pal = {base_pal};
				slice.set_default(style::family_variant::solid,
									   style::make_tree_node_ptr(gst.make_general_with_base()));
			}
		}
#pragma endregion

		{
			style::spec::fixed_entry e{
					.base = {assets::round_square::base(), style::pal::pastel_gray.copy().mul_rgb(.3f).mul_alpha(.5f)},
				};

			auto slice = manager.get_slice<elem>().value();
			style::style_family<elem> markdown{style::make_empty_elem_style()};
			markdown.set(md::styles::code_block, style::make_tree_node_ptr(e.make_base_only()));

			static constexpr auto quote_bar_color = graphic::colors::ROYAL.create_lerp(graphic::colors::aqua, .3f);
			static constexpr auto quote_bg_color  = graphic::colors::dark_gray.copy_set_a(.5f);
			static constexpr float quote_bar_width = 6.f;

			markdown.set(md::styles::quote, style::make_style(style::sequence(
				style::layer<1>(style::sequence(
					style::draw(style::primitives::draw_filled_rect{quote_bg_color}),
					style::side_strip<style::bounds::side_dir::left>(quote_bar_width,
						style::draw(style::primitives::draw_filled_rect{quote_bar_color})))),
				style::metrics(gui::default_border))));
			slice["markdown"] = std::move(markdown);
		}
	}

	return {std::move(pal_front_distributor_ptr), std::move(pal_back_distributor_ptr)};
}

namespace mo_yanxi::gui::cfg::builtin{

#pragma region Scene
void example_scene::draw_at(math::frect clipspace, draw_call_stack& call_stack){
	auto c = get_region().intersection_with(clipspace);
	const auto bound = c.round<int>();

	auto& cfg = pass_config;

	for(unsigned pass = 0; pass < cfg.size(); ++pass){
        const unsigned i = single_target ? cfg.size() - 1 - pass : pass;
		renderer().update_state(cfg[i].begin_config);
		renderer().update_state(fx::push_constant{gpip::default_draw_constants{}});
		const draw_immut_args immut_args{
			.layer = {i}
		};

		call_stack.each({
				.current_subject = this,
				.draw_bound = c,
				.opacity_scl = 1
			}, immut_args);

		if(cfg[i].end_config)
			renderer().update_state(fx::blit_config{
					.blit_region = {bound.src, bound.extent()},
					.pipe_info = cfg[i].end_config.value()
				});
	}


	if(auto tail = cfg.get_tail_blit())
		renderer().update_state(fx::blit_config{
				.blit_region = {bound.src, bound.extent()},
				.pipe_info = tail.value()
			});
}

void example_scene::draw_impl(rect clip){
	if(auto flags = check_display_state_changed(); flags != elem_tree_channel{}){
		if((flags & elem_tree_channel::regular) != elem_tree_channel{}){
			draw_recorder rec{call_stack_regular_};
			root().record_subtree(rec);
		}

		if((flags & elem_tree_channel::tooltip) != elem_tree_channel{}){
			auto seq = tooltips().get_draw_sequence();
			call_stack_tooltip_.resize(seq.size());
			for(auto&& [idx, elem] : seq | std::views::enumerate){
				draw_recorder rec{call_stack_tooltip_[idx]};
				elem.element->record_subtree(rec);
			}
		}

		if((flags & elem_tree_channel::overlay) != elem_tree_channel{}){
			auto seq = overlays().get_draw_sequence();
			call_stack_overlay_.resize(seq.size());
			for(auto&& [idx, elem] : seq | std::views::enumerate){
				draw_recorder rec{call_stack_overlay_[idx]};
				elem->record_subtree(rec);
			}
		}
	}

	renderer().init_timeline_variable();


	{
		viewport_guard _{renderer(), get_region()};

		for(const auto& [tooltip, stack] : std::ranges::views::zip(tooltips().get_draw_sequence(),
		                                                           call_stack_tooltip_)){
			if(!tooltip.belowScene) continue;
			draw_at(tooltip.element->bound_abs(), stack);
		}

		draw_at(root().bound_abs(), call_stack_regular_);

		for(const auto& [overlay, stack] : std::ranges::views::zip(overlays().get_draw_sequence(),
		                                                           call_stack_overlay_)){
			draw_at(overlay->bound_abs(), stack);
		}

		for(const auto& [tooltip, stack] : std::ranges::views::zip(tooltips().get_draw_sequence(),
		                                                           call_stack_tooltip_)){
			if(tooltip.belowScene) continue;
			draw_at(tooltip.element->bound_abs(), stack);
		}
	}

	if(inputs().is_cursor_inbound()){
		renderer().update_state(renderer().get_full_screen_scissor());
		renderer().update_state(renderer().get_full_screen_viewport());
		renderer().update_state(fx::blend::pma::standard);
		renderer().update_state(fx::make_blend_write_mask(true), 0);
		renderer().update_state(fx::pipeline_config{
				.pipeline_index = gpip::idx::cursor_outline,
				.draw_targets = {0b1}
			});

		renderer().update_state(fx::push_constant{1.f});

		auto region = draw_cursor();

		renderer().update_state(fx::blit_config{
				{
					.src = region.src.as<int>(),
					.extent = region.extent().as<int>()
				},
				{.pipeline_index = cpip_idx::blend}
			});
	}
}
#pragma endregion

}
