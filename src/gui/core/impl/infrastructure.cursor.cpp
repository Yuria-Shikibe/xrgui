module;

module mo_yanxi.gui.infrastructure;

import mo_yanxi.graphic.g2d;
import mo_yanxi.gui.fx.instruction_extension;
import mo_yanxi.graphic.g2d.fringe;

namespace mo_yanxi::gui{
 constexpr inline float fringe_range = 2.f;

 rect cursor_drawer::draw(gui::scene& scene, vec2 cursor_size_) const{
	rect region{};
	bool has_region = false;

	if(main){
		region = main->draw(scene.renderer(), {scene.get_cursor_pos(), cursor_size_}, scene.get_inbounds());
		has_region = true;
	}

	for (auto d : dcor){
		if(!d) continue;
		auto reg = d->draw(scene.renderer(), {scene.get_cursor_pos(), cursor_size_}, scene.get_inbounds());
		if(has_region){
			region.expand_by(reg);
		}else{
			region = reg;
			has_region = true;
		}
	}

 	return region;
}

namespace assets::builtin::cursor{
using namespace graphic::g2d;

struct drag_icon_layout {
	std::array<vec2, 6> points;
	float radius;
};

/**
 * @brief 计算矩形内拖拽图标(2x3点阵)的 6 个圆心位置和半径
 * @param src 矩形的左上角/起始坐标
 * @param extent 矩形的尺寸(宽高)
 * @return 包含 6 个点的 std::array 和 1 个 float 半径的结构体
 */
constexpr drag_icon_layout calculate_drag_icon(const vec2& src, const vec2& extent) {

	vec2 center = src + extent * 0.5f;


	float min_dim = math::min(extent.x, extent.y);


	float radius = min_dim * 0.072f;



	float spacing_x = min_dim * 0.4f;
	float spacing_y = min_dim * 0.4f;


	float left_x = center.x - spacing_x * 0.5f;
	float right_x = center.x + spacing_x * 0.5f;


	float top_y = center.y - spacing_y;
	float mid_y = center.y;
	float bottom_y = center.y + spacing_y;


	return drag_icon_layout{
		std::array{
			vec2{left_x, top_y},    vec2{right_x, top_y},
			vec2{left_x, mid_y},    vec2{right_x, mid_y},
			vec2{left_x, bottom_y}, vec2{right_x, bottom_y}
		},
		radius
	};
}

rect default_cursor_regular::draw(renderer_frontend& renderer, math::raw_frect region,
                                  std::span<const elem* const> inbound_stack) const{
	static constexpr float stroke = fringe_range;
	static constexpr float scl = .75f;


	math::section<graphic::float4> color{graphic::colors::white.copy_set_a(0), graphic::colors::white};



	const auto verts = std::to_array({
			region.src + math::vec2{0, region.extent.y * .75f * scl },
			region.src,
			region.src + math::vec2{region.extent.x * .225f * scl, region.extent.y * .5f * scl},
			region.src + region.extent * (1.18f / 2) * scl,
		});

	//Body
	renderer.push(quad{
			.vert = verts,
			.vert_color = {graphic::colors::white}
		});

	//AA
	renderer.push(line_segments_closed{
		              line_segments{
			              .generic = {}
		              }
	              }, line_node{
		              .pos = verts[0],
		              .stroke = stroke,
		              .offset = stroke * -.5f,
		              .color = color,
	              }, line_node{
		              .pos = verts[1],
		              .stroke = stroke,
		              .offset = stroke * -.5f,
		              .color = color,
	              }, line_node{
		              .pos = verts[3],
		              .stroke = stroke,
		              .offset = stroke * -.5f,
		              .color = color,
	              }, line_node{
		              .pos = verts[2],
		              .stroke = stroke,
		              .offset = stroke * -.5f,
		              .color = color,
	              });

	return get_bound(region);
}

rect default_cursor_drag::draw(gui::renderer_frontend& renderer, math::raw_frect region,
                               std::span<const elem* const> inbound_stack) const{
	region.src -= region.extent * .5f;
	region.expand({-2.5, -2.5});

	auto [ps, radius] = calculate_drag_icon(region.src, region.extent);
	fx::circle circle{
			.radius = {0, radius},
			.color = {graphic::colors::white, graphic::colors::white}
		};
	for (const auto & p : ps){
		circle.pos = p;
		renderer << graphic::g2d::fringe::poly(circle, fringe_range);
	}

	return get_bound(region);
}

rect default_cursor_arrow::draw(gui::renderer_frontend& renderer, math::raw_frect region,
                                std::span<const elem* const> inbound_stack) const{
	region.src -= region.extent * .5f;

	auto rst = style::calculate_rect_arrow(region.src, region.extent, direction);
	graphic::g2d::fringe::inplace_line_context<(7 + 4) * 2> context{};
	context.push(rst.p1, 1.8f, graphic::colors::white);
	context.push(rst.p2, 1.8f, graphic::colors::white);
	context.push(rst.p3, 1.8f, graphic::colors::white);
	context.add_cap();
	context.add_fringe_cap(fringe_range, fringe_range);
	renderer << context.mid(line_segments{});
	renderer << context.fringe_inner(line_segments{}, fringe_range);
	renderer << context.fringe_outer(line_segments{}, fringe_range);

	return style::calculate_arrow_aabb(rst);
}

rect default_cursor_clickable::draw(gui::renderer_frontend& renderer, math::raw_frect region,
                                    std::span<const elem* const> inbound_stack) const{
	const auto bound = default_cursor.draw(renderer, region, inbound_stack);
	fx::circle ring{
		.pos = region.src,
		.radius = {2.5f, 4.2f},
		.color = {graphic::colors::white, graphic::colors::white}
	};
	renderer << graphic::g2d::fringe::poly(ring, fringe_range);
	return bound;
}

rect default_cursor_scroll::draw(gui::renderer_frontend& renderer, math::raw_frect region,
                                 std::span<const elem* const> inbound_stack) const{
	fx::circle dot{
		.pos = region.src,
		.radius = {0.f, 2.8f},
		.color = {graphic::colors::white, graphic::colors::white}
	};
	renderer << graphic::g2d::fringe::poly(dot, fringe_range);

	const math::raw_frect centered{region.src - region.extent * .5f, region.extent};
	rect bound = get_bound(centered);
	auto draw_dir = [&](style::cursor_arrow_direction dir){
		const default_cursor_arrow arrow{dir};
		bound.expand_by(arrow.draw(renderer, region, inbound_stack));
	};
	if(horizontal){
		draw_dir(style::cursor_arrow_direction::left);
		draw_dir(style::cursor_arrow_direction::right);
	}
	if(vertical){
		draw_dir(style::cursor_arrow_direction::up);
		draw_dir(style::cursor_arrow_direction::down);
	}
	return bound;
}

rect default_cursor_tooltip::draw(gui::renderer_frontend& renderer, math::raw_frect region,
                                  std::span<const elem* const> inbound_stack) const{
	const vec2 badge = region.src + vec2{region.extent.x * .42f, region.extent.y * .48f};
	fx::circle dot{
		.pos = badge,
		.radius = {1.8f, 3.6f},
		.color = {graphic::colors::white, graphic::colors::white}
	};
	renderer << graphic::g2d::fringe::poly(dot, fringe_range);
	return rect{tags::from_extent, badge - vec2{6.f, 6.f}, vec2{12.f, 12.f}};
}

}

}


