module;
#include <cassert>
#include <cstddef>
#include <mo_yanxi/adapted_attributes.hpp>
export module mo_yanxi.graphic.g2d.geometry;
export import mo_yanxi.graphic.g2d;
import std;

export namespace mo_yanxi::graphic::g2d {
struct resolved_vertex{
	math::vec2 position;
	float depth;
	std::uint32_t timeline_index;
	float4 color;
	math::vec2 uv;
};

struct resolved_primitive{
	std::uint32_t texture_index;
	std::uint32_t sampler_index;
	std::uint32_t draw_mode;
	float sdf_expand;
};


static_assert(sizeof(resolved_vertex) == 48);
static_assert(alignof(resolved_vertex) == alignof(float4));
static_assert(offsetof(resolved_vertex, position) == 0);
static_assert(offsetof(resolved_vertex, depth) == 8);
static_assert(offsetof(resolved_vertex, timeline_index) == 12);
static_assert(offsetof(resolved_vertex, color) == 16);
static_assert(offsetof(resolved_vertex, uv) == 32);
static_assert(sizeof(resolved_primitive) == 16);

using resolved_index_triangle = std::array<std::uint32_t, 3>;

template <typename T>
[[nodiscard]] FORCE_INLINE constexpr const T& select_endpoint_by_bit(const math::section<T>& section, const std::uint32_t index) noexcept{
	return (index & 1U) ? section.to : section.from;
}

[[nodiscard]] FORCE_INLINE constexpr const float4& quad_color_at(const quad_vert_color& colors, const std::uint32_t index) noexcept{
	return colors[index];
}

[[nodiscard]] FORCE_INLINE constexpr float quad_scalar_at(const quad_group<float>& values, const std::uint32_t index) noexcept{
	return values[index];
}

[[nodiscard]] FORCE_INLINE constexpr resolved_primitive make_resolved_primitive(const primitive_generic& generic, float sdf_expand = {}) noexcept{
	return {
		.texture_index = generic.image.image_index,
		.sampler_index = generic.image.sampler_index,
		.draw_mode = generic.mode.value,
		.sdf_expand = sdf_expand,
	};
}

[[nodiscard]] FORCE_INLINE constexpr resolved_vertex make_resolved_vertex(
	const math::vec2 position,
	const float depth,
	const float4& color,
	const math::vec2 uv,
	const std::uint32_t timeline_index) noexcept{
	return {
		.position = position,
		.depth = depth,
		.timeline_index = timeline_index,
		.color = color,
		.uv = uv,
	};
}

struct cpu_geometry_resolver {
    struct geometry_output{
       std::span<resolved_vertex> vertices;
       std::span<resolved_index_triangle> indices;
       std::span<resolved_primitive> primitive_data;
    };

public:
    geometry_output output_{};

    void write_trivial_primitives(
       const std::uint32_t global_vertex_begin,
       const std::uint32_t global_primitive_begin,
       const std::uint32_t primitive_count,
       const resolved_primitive& primitive) noexcept{
       auto* indices = output_.indices.data() + global_primitive_begin;
       auto* primitive_data = output_.primitive_data.data() + global_primitive_begin;
       for(std::uint32_t primitive_idx = 0; primitive_idx < primitive_count; ++primitive_idx){
          const std::uint32_t local_vtx = primitive_idx + 2;
          indices[primitive_idx] = {
             global_vertex_begin + local_vtx - 2,
             global_vertex_begin + local_vtx - 1,
             global_vertex_begin + local_vtx,
          };
          primitive_data[primitive_idx] = primitive;
       }
    }

    void write_nine_patch_primitives(
       const std::uint32_t global_vertex_begin,
       const std::uint32_t global_primitive_begin,
       const resolved_primitive& primitive,
       const bool hollow) noexcept{
       auto* indices = output_.indices.data() + global_primitive_begin;
       auto* primitive_data = output_.primitive_data.data() + global_primitive_begin;
       std::uint32_t primitive_idx = 0;
       for(std::uint32_t cell_y = 0; cell_y < 3U; ++cell_y){
          for(std::uint32_t cell_x = 0; cell_x < 3U; ++cell_x){
             if(hollow && cell_x == 1U && cell_y == 1U){
                continue;
             }
             const std::uint32_t v00 = global_vertex_begin + cell_y * 4U + cell_x;
             const std::uint32_t v10 = v00 + 1U;
             const std::uint32_t v01 = v00 + 4U;
             const std::uint32_t v11 = v01 + 1U;
             indices[primitive_idx] = {v00, v10, v01};
             indices[primitive_idx + 1U] = {v10, v01, v11};
             primitive_data[primitive_idx] = primitive;
             primitive_data[primitive_idx + 1U] = primitive;
             primitive_idx += 2U;
          }
       }
    }

    void write_vertex(
       const std::uint32_t global_vertex_index,
       const math::vec2 position,
       const float depth,
       const float4& color,
       const math::vec2 uv,
       const std::uint32_t timeline_index) noexcept{
       output_.vertices[global_vertex_index] = make_resolved_vertex(position, depth, color, uv, timeline_index);
    }

    void generate_cpu_geometry(
       const instruction_head& head,
       const std::byte* payload,
       const std::uint32_t global_vertex_begin,
       const std::uint32_t global_primitive_begin,
       const std::uint32_t timeline_index){
       switch(head.type){
       case instr_type::poly:
       case instr_type::poly_partial:
       case instr_type::constrained_curve: {
          auto emit = [&]<class T>(const T& q) {
             unsigned n = q.segments.get_original_as_uint32();
             for (unsigned i = 0; i <= n; ++i) {
                const float t = n ? float(i) / n : 0.f;
                for (unsigned k = 0; k != 2; ++k) {
                   float4 c;
                   math::vec2 p;
                   if constexpr (std::same_as<T, poly>)
                      c = k ? q.color.to : q.color.from;
                   else
                      c = math::lerp(q.color[k], q.color[k+2], t);
                   if constexpr (std::same_as<T,parametric_curve>) {
                      const float a = std::lerp(q.margin.from, 1.f-q.margin.to, t);
                      auto point = [a](auto v) { return v.r+a*(v.g+a*(v.b+a*v.a)); };
                      auto slope = [a](auto v) { return v.g+a*(2*v.b+3*a*v.a); };
                      auto [x,y] = q.param.constrain_vector;
                      auto normal = line_segments::safe_normalize({-slope(y),slope(x)});
                      p = math::vec2{point(x),point(y)} + normal *
                           (std::lerp(q.offset.from,q.offset.to,t) + (k ? -.5f : .5f)*std::lerp(q.stroke.from,q.stroke.to,t));
                   } else {
                      float a;
                      if constexpr (std::same_as<T,poly>) a = q.initial_angle + t*2*std::numbers::pi_v<float>;
                      else a = q.range[t]*2*std::numbers::pi_v<float>;
                      p = q.pos + math::vec2{std::cos(a),std::sin(a)} * (k ? q.radius.to : q.radius.from);
                   }
                   write_vertex(global_vertex_begin + 2*i + k,p,q.generic.depth,c,{},timeline_index);
                }
             }
             write_trivial_primitives(global_vertex_begin,global_primitive_begin,head.payload.draw.primitive_count,
                                      make_resolved_primitive(q.generic));
          };
          if (head.type == instr_type::poly) emit(*reinterpret_cast<const poly*>(payload));
          else if (head.type == instr_type::poly_partial) emit(*reinterpret_cast<const poly_partial*>(payload));
          else emit(*reinterpret_cast<const parametric_curve*>(payload));
          break;
       }
       case instr_type::triangle :{
          const auto& instr = *std::launder(reinterpret_cast<const triangle*>(payload));
          write_vertex(global_vertex_begin + 0, instr.p0, instr.generic.depth, instr.c0, instr.uv0, timeline_index);
          write_vertex(global_vertex_begin + 1, instr.p1, instr.generic.depth, instr.c1, instr.uv1, timeline_index);
          write_vertex(global_vertex_begin + 2, instr.p2, instr.generic.depth, instr.c2, instr.uv2, timeline_index);
          write_trivial_primitives(global_vertex_begin, global_primitive_begin, head.payload.draw.primitive_count,
                                   make_resolved_primitive(instr.generic));
          break;
       }
       case instr_type::quad :{
          const auto& instr = *std::launder(reinterpret_cast<const quad*>(payload));
          for(std::uint32_t local_vtx = 0; local_vtx < head.payload.draw.vertex_count; ++local_vtx){
             write_vertex(global_vertex_begin + local_vtx, instr.vert[local_vtx], instr.generic.depth,
                          quad_color_at(instr.vert_color, local_vtx), instr.uv[local_vtx], timeline_index);
          }
          write_trivial_primitives(global_vertex_begin, global_primitive_begin, head.payload.draw.primitive_count,
                                   make_resolved_primitive(instr.generic));
          break;
       }
       case instr_type::rectangle :{
          const auto& instr = *std::launder(reinterpret_cast<const rectangle*>(payload));
          const math::vec2 rot_x{std::cos(instr.angle) * instr.scale * .5f, std::sin(instr.angle) * instr.scale * .5f};
          const math::vec2 rot_y = rot_x.copy().rotate_rt_counter_clockwise();
          const std::array positions{
             instr.pos - instr.extent.x * rot_x - instr.extent.y * rot_y,
             instr.pos + instr.extent.x * rot_x - instr.extent.y * rot_y,
             instr.pos - instr.extent.x * rot_x + instr.extent.y * rot_y,
             instr.pos + instr.extent.x * rot_x + instr.extent.y * rot_y,
          };
          const std::array uvs{
             instr.uv00,
             math::vec2{instr.uv11.x, instr.uv00.y},
             math::vec2{instr.uv00.x, instr.uv11.y},
             instr.uv11,
          };
          for(std::uint32_t local_vtx = 0; local_vtx < head.payload.draw.vertex_count; ++local_vtx){
             write_vertex(global_vertex_begin + local_vtx, positions[local_vtx], instr.generic.depth,
                          quad_color_at(instr.vert_color, local_vtx), uvs[local_vtx], timeline_index);
          }
          write_trivial_primitives(global_vertex_begin, global_primitive_begin, head.payload.draw.primitive_count,
                                   make_resolved_primitive(instr.generic));
          break;
       }
       case instr_type::line :{
          const auto& instr = *std::launder(reinterpret_cast<const line*>(payload));
          const float half_stroke = instr.stroke * .5f;
          const math::vec2 dir = line_segments::safe_normalize(instr.dst - instr.src);
          const math::vec2 normal{dir.y, -dir.x};
          for(std::uint32_t local_vtx = 0; local_vtx < head.payload.draw.vertex_count; ++local_vtx){
             const bool is_dst_end = (local_vtx & 2U) != 0;
             const bool is_neg_normal = (local_vtx & 1U) != 0;
             const float sign_dir = is_dst_end ? instr.cap_length : -instr.cap_length;
             const float sign_norm = is_neg_normal ? -half_stroke : half_stroke;
             const math::vec2 base_pos = is_dst_end ? instr.dst : instr.src;
             const float4& color = is_dst_end ? instr.color.to : instr.color.from;
             write_vertex(global_vertex_begin + local_vtx, base_pos + dir * sign_dir + normal * sign_norm,
                          instr.generic.depth, color, {}, timeline_index);
          }
          write_trivial_primitives(global_vertex_begin, global_primitive_begin, head.payload.draw.primitive_count,
                                   make_resolved_primitive(instr.generic));
          break;
       }
       case instr_type::line_segments :{
          const auto& instr = *std::launder(reinterpret_cast<const line_segments*>(payload));
          const std::uint32_t node_count = (head.payload_size - sizeof(line_segments)) / sizeof(line_node);
          const auto* nodes_begin = std::launder(reinterpret_cast<const line_node*>(payload + sizeof(line_segments)));
          const std::span nodes{nodes_begin, node_count};
          for(std::uint32_t node_index = 1U; node_index + 1U < node_count; ++node_index){
             const line_node& node_l = nodes[node_index - 1U];
             const line_node& node_c = nodes[node_index];
             const line_node& node_r = nodes[node_index + 1U];
             const math::vec2 vert_nor = line_segments::calculate_miter_vector(node_l.pos, node_c.pos, node_r.pos);
             const std::uint32_t local_vtx = (node_index - 1U) * 2U;
             const float offset_a = math::fma(-.5f, node_c.stroke, node_c.offset);
             const float offset_b = math::fma(.5f, node_c.stroke, node_c.offset);
             write_vertex(global_vertex_begin + local_vtx, math::fma(vert_nor, offset_a, node_c.pos),
                          instr.generic.depth, node_c.color.from, {}, timeline_index);
             write_vertex(global_vertex_begin + local_vtx + 1U, math::fma(vert_nor, offset_b, node_c.pos),
                          instr.generic.depth, node_c.color.to, {}, timeline_index);
          }
          write_trivial_primitives(global_vertex_begin, global_primitive_begin, head.payload.draw.primitive_count,
                                   make_resolved_primitive(instr.generic));
          break;
       }
       case instr_type::line_segments_closed :{
          const auto& instr = *std::launder(reinterpret_cast<const line_segments_closed*>(payload));
          const std::uint32_t node_count = (head.payload_size - sizeof(line_segments_closed)) / sizeof(line_node);
          const auto* nodes_begin = std::launder(reinterpret_cast<const line_node*>(payload + sizeof(line_segments_closed)));
          const std::span nodes{nodes_begin, node_count};
          const std::uint32_t pair_count = head.payload.draw.vertex_count / 2U;
          for(std::uint32_t pair_index = 0; pair_index < pair_count; ++pair_index){
             const std::uint32_t node_index = pair_index % node_count;
             const line_node& node_l = nodes[(node_index + node_count - 1U) % node_count];
             const line_node& node_c = nodes[node_index];
             const line_node& node_r = nodes[(node_index + 1U) % node_count];
             const math::vec2 vert_nor = line_segments::calculate_miter_vector(node_l.pos, node_c.pos, node_r.pos);
             const std::uint32_t local_vtx = pair_index * 2U;
             const float offset_a = math::fma(-.5f, node_c.stroke, node_c.offset);
             const float offset_b = math::fma(.5f, node_c.stroke, node_c.offset);
             write_vertex(global_vertex_begin + local_vtx, math::fma(vert_nor, offset_a, node_c.pos),
                          instr.generic.depth, node_c.color.from, {}, timeline_index);
             write_vertex(global_vertex_begin + local_vtx + 1U, math::fma(vert_nor, offset_b, node_c.pos),
                          instr.generic.depth, node_c.color.to, {}, timeline_index);
          }
          write_trivial_primitives(global_vertex_begin, global_primitive_begin, head.payload.draw.primitive_count,
                                   make_resolved_primitive(instr.generic));
          break;
       }
       case instr_type::rect_ortho :{
          const auto& instr = *std::launder(reinterpret_cast<const rect_aabb*>(payload));
          write_vertex(global_vertex_begin + 0, {instr.v00.x + instr.slant_factor_asc, instr.v00.y},
                       instr.generic.depth, instr.vert_color[0], instr.uv00, timeline_index);
          write_vertex(global_vertex_begin + 1, {instr.v11.x + instr.slant_factor_asc, instr.v00.y},
                       instr.generic.depth, instr.vert_color[1], {instr.uv11.x, instr.uv00.y}, timeline_index);
          write_vertex(global_vertex_begin + 2, {instr.v00.x - instr.slant_factor_desc, instr.v11.y},
                       instr.generic.depth, instr.vert_color[2], {instr.uv00.x, instr.uv11.y}, timeline_index);
          write_vertex(global_vertex_begin + 3, {instr.v11.x - instr.slant_factor_desc, instr.v11.y - instr.slant_factor_desc},
                       instr.generic.depth, instr.vert_color[3], instr.uv11, timeline_index);
          write_trivial_primitives(global_vertex_begin, global_primitive_begin, head.payload.draw.primitive_count,
                                   make_resolved_primitive(instr.generic, instr.sdf_expand));
          break;
       }
       case instr_type::rect_ortho_outline :{
          const auto& instr = *std::launder(reinterpret_cast<const rect_aabb_outline*>(payload));
          constexpr std::array<std::uint32_t, 5> idx{0, 1, 3, 2, 0};
          for(std::uint32_t local_vtx = 0; local_vtx < head.payload.draw.vertex_count; ++local_vtx){
             const std::uint32_t corner = idx[local_vtx / 2U];
             const math::vec2 position{
                corner & 1U ? instr.v11.x : instr.v00.x,
                corner & 2U ? instr.v11.y : instr.v00.y,
             };
             const math::vec2 sign{
                corner & 1U ? -1.0f : 1.0f,
                corner & 2U ? -1.0f : 1.0f,
             };
             const float offset = ((local_vtx & 1U) ? -.5f : .5f) * quad_scalar_at(instr.stroke, corner);
             write_vertex(global_vertex_begin + local_vtx, position + sign * offset, instr.generic.depth,
                          quad_color_at(instr.vert_color, corner), {}, timeline_index);
          }
          write_trivial_primitives(global_vertex_begin, global_primitive_begin, head.payload.draw.primitive_count,
                                   make_resolved_primitive(instr.generic));
          break;
       }
       case instr_type::row_patch :{
          const auto& instr = *std::launder(reinterpret_cast<const row_patch*>(payload));
          const std::uint32_t pos_mask_x = (instr.flags & row_patch_flags::flip_major_pos) != row_patch_flags{} ? 3U : 0U;
          const std::uint32_t pos_mask_y = (instr.flags & row_patch_flags::flip_minor_pos) != row_patch_flags{} ? 1U : 0U;
          const std::uint32_t uv_mask_x = (instr.flags & row_patch_flags::flip_major_uv) != row_patch_flags{} ? 3U : 0U;
          const std::uint32_t uv_mask_y = (instr.flags & row_patch_flags::flip_minor_uv) != row_patch_flags{} ? 1U : 0U;
          const bool transposed = (instr.flags & row_patch_flags::transposed) != row_patch_flags{};
          const float inv_major_span = 1.0f / (instr.coords[3] - instr.coords[0]);
          for(std::uint32_t local_vtx = 0; local_vtx < head.payload.draw.vertex_count; ++local_vtx){
             const std::uint32_t coord_x = local_vtx / 2U;
             const std::uint32_t coord_y = local_vtx & 1U;
             const std::uint32_t pos_x = coord_x ^ pos_mask_x;
             const std::uint32_t pos_y = coord_y ^ pos_mask_y;
             const std::uint32_t uv_x = coord_x ^ uv_mask_x;
             const std::uint32_t uv_y = coord_y ^ uv_mask_y;

             math::vec2 position{instr.coords[pos_x], instr.coords[4U + pos_y]};
             position.x += position.y * instr.skew_major;
             position.y += position.x * instr.skew_minor;
             if(transposed){
                std::swap(position.x, position.y);
             }

             const math::vec2 uv{instr.uvs[2U + uv_x], instr.uvs[uv_y]};
             const float mix_major = (instr.coords[coord_x] - instr.coords[0]) * inv_major_span;
             const float4& color_a = instr.vert_color[coord_y ? 2U : 0U];
             const float4& color_b = instr.vert_color[coord_y ? 3U : 1U];
             const float4 color = math::lerp(color_a, color_b, mix_major);
             write_vertex(global_vertex_begin + local_vtx, position, instr.generic.depth,
                          color, uv, timeline_index);
          }
          write_trivial_primitives(global_vertex_begin, global_primitive_begin, head.payload.draw.primitive_count,
                                   make_resolved_primitive(instr.generic));
          break;
       }
       case instr_type::nine_patch :{
          const auto& instr = *std::launder(reinterpret_cast<const nine_patch*>(payload));
          const float x_span = instr.x[3] - instr.x[0];
          const float y_span = instr.y[3] - instr.y[0];
          const float inv_x_span = x_span != 0.0f ? 1.0f / x_span : 0.0f;
          const float inv_y_span = y_span != 0.0f ? 1.0f / y_span : 0.0f;
          for(std::uint32_t local_y = 0; local_y < 4U; ++local_y){
             const float mix_y = (instr.y[local_y] - instr.y[0]) * inv_y_span;
             for(std::uint32_t local_x = 0; local_x < 4U; ++local_x){
                const float mix_x = (instr.x[local_x] - instr.x[0]) * inv_x_span;
                const float4 bottom = math::lerp(instr.vert_color[0], instr.vert_color[1], mix_x);
                const float4 top = math::lerp(instr.vert_color[2], instr.vert_color[3], mix_x);
                write_vertex(
                   global_vertex_begin + local_y * 4U + local_x,
                   {instr.x[local_x], instr.y[local_y]},
                   instr.generic.depth,
                   math::lerp(bottom, top, mix_y),
                   {instr.uvx[local_x], instr.uvy[local_y]},
                   timeline_index);
             }
          }
          const bool hollow = (instr.flags & nine_patch_flags::hollow) != nine_patch_flags{};
          write_nine_patch_primitives(global_vertex_begin, global_primitive_begin,
                                      make_resolved_primitive(instr.generic), hollow);
          break;
       }
       default :
          throw std::runtime_error{"unsupported CPU resolved draw instruction"};
       }
    }
}; 
}
