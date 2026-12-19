module;

#include <cstdint>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

module mo_yanxi.msdf.freetype;

namespace mo_yanxi::msdf {

namespace {

struct ft_decompose_context {
    double scale = 1.0;
    point2 position{};
    shape* target_shape = nullptr;
    contour* active_contour = nullptr;
};

[[nodiscard]] constexpr point2 ft_point(const FT_Vector& v, const double scale) noexcept {
    return point2{scale * static_cast<double>(v.x), scale * static_cast<double>(v.y)};
}

int ft_move_to(const FT_Vector* to, void* user) noexcept {
    auto* ctx = static_cast<ft_decompose_context*>(user);
    if (!(ctx->active_contour && ctx->active_contour->edges.empty())) {
        ctx->active_contour = &ctx->target_shape->add_contour();
    }
    ctx->position = ft_point(*to, ctx->scale);
    return 0;
}

int ft_line_to(const FT_Vector* to, void* user) noexcept {
    auto* ctx = static_cast<ft_decompose_context*>(user);
    const point2 endpoint = ft_point(*to, ctx->scale);
    if (endpoint.x != ctx->position.x || endpoint.y != ctx->position.y) {
        ctx->active_contour->add_edge(ctx->position, endpoint);
        ctx->position = endpoint;
    }
    return 0;
}

int ft_conic_to(const FT_Vector* control, const FT_Vector* to, void* user) noexcept {
    auto* ctx = static_cast<ft_decompose_context*>(user);
    const point2 endpoint = ft_point(*to, ctx->scale);
    if (endpoint.x != ctx->position.x || endpoint.y != ctx->position.y) {
        ctx->active_contour->add_edge(ctx->position, ft_point(*control, ctx->scale), endpoint);
        ctx->position = endpoint;
    }
    return 0;
}

int ft_cubic_to(const FT_Vector* control1, const FT_Vector* control2, const FT_Vector* to, void* user) noexcept {
    auto* ctx = static_cast<ft_decompose_context*>(user);
    const point2 endpoint = ft_point(*to, ctx->scale);
    const point2 c1 = ft_point(*control1, ctx->scale);
    const point2 c2 = ft_point(*control2, ctx->scale);
    if (endpoint.x != ctx->position.x || endpoint.y != ctx->position.y || cross_product(c1 - endpoint, c2 - endpoint) != 0.0) {
        ctx->active_contour->add_edge(ctx->position, c1, c2, endpoint);
        ctx->position = endpoint;
    }
    return 0;
}

[[nodiscard]] double font_coordinate_scale(const FT_Face face, const font_coordinate_scaling scaling) noexcept {
    switch (scaling) {
        case font_coordinate_scaling::none:
            return 1.0;
        case font_coordinate_scaling::em_normalized:
            return 1.0 / static_cast<double>(face->units_per_EM ? face->units_per_EM : 1);
        case font_coordinate_scaling::legacy:
            return legacy_font_coordinate_scale;
    }
    return 1.0;
}

} // namespace

FT_Error read_freetype_outline(shape& out, const FT_Outline& outline, const double scale) noexcept {
    out.contours.clear();
    out.y_orientation = y_axis_orientation::upward;

    ft_decompose_context ctx{
        .scale = scale,
        .position = {},
        .target_shape = &out,
        .active_contour = nullptr,
    };

    static constexpr FT_Outline_Funcs funcs{
        .move_to = &ft_move_to,
        .line_to = &ft_line_to,
        .conic_to = &ft_conic_to,
        .cubic_to = &ft_cubic_to,
        .shift = 0,
        .delta = 0,
    };

    auto mutable_outline = outline;
    const FT_Error error = FT_Outline_Decompose(&mutable_outline, &funcs, &ctx);
    if (!out.contours.empty() && out.contours.back().edges.empty()) {
        out.contours.pop_back();
    }
    return error;
}

bool load_glyph(shape& out, const FT_Face face, const std::uint32_t glyph_index,
                const font_coordinate_scaling scaling, double* out_advance) noexcept {
    if (!face) return false;
    if (FT_Load_Glyph(face, glyph_index, FT_LOAD_NO_SCALE) != 0) {
        return false;
    }
    const double scale = font_coordinate_scale(face, scaling);
    if (out_advance) {
        *out_advance = scale * static_cast<double>(face->glyph->advance.x);
    }
    return read_freetype_outline(out, face->glyph->outline, scale) == 0;
}

} // namespace mo_yanxi::msdf
