module;

#ifndef MO_YANXI_USE_COMPLEX_SVG
#define MO_YANXI_USE_COMPLEX_SVG 0
#endif

#include <nanosvg/nanosvg.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#if MO_YANXI_USE_COMPLEX_SVG
#include FT_STROKER_H
#include FT_OUTLINE_H
#include <clipper2/clipper.h>
#endif

#include <mo_yanxi/adapted_attributes.hpp>

module mo_yanxi.graphic.msdf;

import std;

namespace {

mo_yanxi::msdf::shape process_nsvg_basic(NSVGimage* svg_image, mo_yanxi::msdf::shape& final_shape) {
    if (!svg_image) return final_shape;

    for (const NSVGshape* nsvg_shape = svg_image->shapes; nsvg_shape; nsvg_shape = nsvg_shape->next) {
        const bool has_fill = (nsvg_shape->fill.type != NSVG_PAINT_NONE);
        if (!has_fill) continue;

        for (const NSVGpath* path = nsvg_shape->paths; path != nullptr; path = path->next) {
            if (path->npts < 4) continue;
            auto& contour = final_shape.add_contour();
            for (const auto& [p1, p2, p3, p4] :
                 std::span{path->pts, static_cast<std::size_t>(path->npts) * 2uz}
                 | std::views::adjacent<2> | std::views::stride(2)
                 | std::views::transform([](auto&& p) {
                     auto [x, y] = p;
                     return mo_yanxi::math::vec2{x, y};
                 })
                 | std::views::adjacent<4> | std::views::stride(3)) {
                const auto chord = p4 - p1;
                const float chord_len2 = chord.length2();
                if (chord_len2 <= 1.e-10f) continue;

                const auto d2 = p2 - p1;
                const auto d3 = p3 - p1;
                const float cross_tol = 1.e-5f * chord_len2;
                const bool collinear =
                    std::abs(d2.cross(chord)) <= cross_tol &&
                    std::abs(d3.cross(chord)) <= cross_tol;
                if (collinear) {
                    const float t2 = d2.dot(chord) / chord_len2;
                    const float t3 = d3.dot(chord) / chord_len2;
                    if (t2 >= -1.e-3f && t2 <= 1.001f && t3 >= -1.e-3f && t3 <= 1.001f) {
                        contour.add_edge(mo_yanxi::msdf::linear_segment{
                            mo_yanxi::msdf::point2{p1.x, p1.y},
                            mo_yanxi::msdf::point2{p4.x, p4.y}
                        });
                        continue;
                    }
                }

                contour.add_edge(mo_yanxi::msdf::cubic_segment{
                    mo_yanxi::msdf::point2{p1.x, p1.y},
                    mo_yanxi::msdf::point2{p2.x, p2.y},
                    mo_yanxi::msdf::point2{p3.x, p3.y},
                    mo_yanxi::msdf::point2{p4.x, p4.y}
                });
            }
        }
    }
    return final_shape;
}

[[nodiscard]] std::optional<float> parse_svg_px_length(std::string_view value) noexcept {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) value.remove_prefix(1);
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.remove_suffix(1);
    if (value.empty()) return std::nullopt;
    float parsed{};
    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (ec != std::errc{} || !std::isfinite(parsed) || parsed <= 0.f) return std::nullopt;
    const std::string_view suffix{ptr, static_cast<std::size_t>(value.data() + value.size() - ptr)};
    if (suffix.empty() || suffix == "px") return parsed;
    return std::nullopt;
}

[[nodiscard]] std::optional<mo_yanxi::math::vec2> try_parse_svg_header_extent(const std::string_view text) noexcept {
    const auto tag_pos = text.find("<svg");
    if (tag_pos == std::string_view::npos) return std::nullopt;
    const auto tag_end = text.find('>', tag_pos);
    if (tag_end == std::string_view::npos) return std::nullopt;
    const std::string_view tag = text.substr(tag_pos + 4, tag_end - (tag_pos + 4));

    auto find_attr = [tag](const std::string_view name) -> std::optional<std::string_view> {
        std::size_t pos = 0;
        while (pos < tag.size()) {
            pos = tag.find(name, pos);
            if (pos == std::string_view::npos) return std::nullopt;
            const bool boundary_before = pos == 0 || std::isspace(static_cast<unsigned char>(tag[pos - 1]));
            std::size_t cur = pos + name.size();
            if (!boundary_before) {
                pos = cur;
                continue;
            }
            while (cur < tag.size() && std::isspace(static_cast<unsigned char>(tag[cur]))) ++cur;
            if (cur >= tag.size() || tag[cur] != '=') {
                pos = cur;
                continue;
            }
            ++cur;
            while (cur < tag.size() && std::isspace(static_cast<unsigned char>(tag[cur]))) ++cur;
            if (cur >= tag.size() || (tag[cur] != '"' && tag[cur] != '\'')) {
                pos = cur;
                continue;
            }
            const char quote = tag[cur++];
            const auto close = tag.find(quote, cur);
            if (close == std::string_view::npos) return std::nullopt;
            return tag.substr(cur, close - cur);
        }
        return std::nullopt;
    };

    std::optional<float> width;
    std::optional<float> height;
    if (const auto attr = find_attr("width")) width = parse_svg_px_length(*attr);
    if (const auto attr = find_attr("height")) height = parse_svg_px_length(*attr);
    if (width && height) return mo_yanxi::math::vec2{*width, *height};

    if (const auto vb = find_attr("viewBox")) {
        std::array<float, 4> nums{};
        std::size_t count = 0;
        std::size_t cur = 0;
        while (cur < vb->size() && count < 4) {
            while (cur < vb->size() && (std::isspace(static_cast<unsigned char>((*vb)[cur])) || (*vb)[cur] == ',')) ++cur;
            if (cur >= vb->size()) break;
            float v{};
            const auto [ptr, ec] = std::from_chars(vb->data() + cur, vb->data() + vb->size(), v);
            if (ec != std::errc{} || !std::isfinite(v)) break;
            nums[count++] = v;
            cur = static_cast<std::size_t>(ptr - vb->data());
        }
        if (count == 4 && nums[2] > 0.f && nums[3] > 0.f) {
            return mo_yanxi::math::vec2{width.value_or(nums[2]), height.value_or(nums[3])};
        }
    }
    return std::nullopt;
}

} // namespace

namespace mo_yanxi::graphic::msdf {

void append_shape_gpu_job(
    gpu_batch_builder& batch,
    const svg_info& info,
    const std::uint32_t dst_x,
    const std::uint32_t dst_y,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::uint32_t padded_width,
    const std::uint32_t padded_height,
    const double range,
    const std::uint32_t border,
    const field_mode mode,
    const msdf_projection_mode projection_mode,
    const std::array<std::byte, 4> padding_rgba) {
    if (!width || !height || border >= (width + 1) / 2 || border >= (height + 1) / 2 ||
        !std::isfinite(info.size.x) || !std::isfinite(info.size.y) || info.size.x <= 0.f || info.size.y <= 0.f) {
        throw std::invalid_argument("MSDF shape extent");
    }

    const double sx = static_cast<double>(width - border * 2) / static_cast<double>(info.size.x);
    const double sy = static_cast<double>(height - border * 2) / static_cast<double>(info.size.y);

    if (projection_mode == msdf_projection_mode::exact_viewbox) {
        const mo_yanxi::msdf::projection proj{
            mo_yanxi::msdf::vec2{sx, sy},
            mo_yanxi::msdf::vec2{static_cast<double>(border) / sx, static_cast<double>(border) / sy}
        };
        const mo_yanxi::msdf::sdf_transformation transform{proj, mo_yanxi::msdf::range{range}};
        batch.append_job(info.shape, transform, gpu_job_desc{
            .dst_x = dst_x,
            .dst_y = dst_y,
            .width = width,
            .height = height,
            .padded_width = padded_width,
            .padded_height = padded_height,
            .mode = mode,
            .output_y_orientation = mo_yanxi::msdf::y_axis_orientation::downward,
            .config = mo_yanxi::msdf::generator_config{},
            .padding_rgba = padding_rgba,
        });
        return;
    }

    const auto bound = info.shape.get_bounds();
    const mo_yanxi::msdf::projection proj{
        mo_yanxi::msdf::vec2{sx, -sy},
        mo_yanxi::msdf::vec2{static_cast<double>(border) / sx, -bound.top - bound.bottom - static_cast<double>(border) / sy}
    };
    const mo_yanxi::msdf::sdf_transformation transform{proj, mo_yanxi::msdf::range{range}};
    batch.append_job(info.shape, transform, gpu_job_desc{
        .dst_x = dst_x,
        .dst_y = dst_y,
        .width = width,
        .height = height,
        .padded_width = padded_width,
        .padded_height = padded_height,
        .mode = mode,
        .output_y_orientation = mo_yanxi::msdf::y_axis_orientation::upward,
        .config = mo_yanxi::msdf::generator_config{},
        .padding_rgba = padding_rgba,
    });
}

void append_glyph_gpu_job(
    gpu_batch_builder& batch,
    const FT_Face face,
    const std::uint32_t glyph_index,
    const std::uint32_t dst_x,
    const std::uint32_t dst_y,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::uint32_t padded_width,
    const std::uint32_t padded_height,
    const std::uint32_t border,
    const double font_w,
    const double font_h,
    const double range,
    const field_mode mode,
    const std::array<std::byte, 4> padding_rgba) {
    mo_yanxi::msdf::shape s;
    if (!mo_yanxi::msdf::load_glyph(s, face, glyph_index, mo_yanxi::msdf::font_coordinate_scaling::em_normalized)) {
        // Empty glyph: still emit an empty-contour job so GPU writes background/padding cleanly.
        const mo_yanxi::msdf::sdf_transformation transform{
            mo_yanxi::msdf::projection{mo_yanxi::msdf::vec2{1.0, 1.0}, mo_yanxi::msdf::vec2{0.0, 0.0}},
            mo_yanxi::msdf::range{range}
        };
        batch.append_job(s, transform, gpu_job_desc{
            .dst_x = dst_x,
            .dst_y = dst_y,
            .width = width,
            .height = height,
            .padded_width = padded_width,
            .padded_height = padded_height,
            .mode = mode,
            .output_y_orientation = mo_yanxi::msdf::y_axis_orientation::upward,
            .config = mo_yanxi::msdf::generator_config{.overlap_support = true, .error_correction = {.mode = mo_yanxi::msdf::error_correction_mode::disabled}},
            .padding_rgba = padding_rgba,
        });
        return;
    }

    s.orient_contours();
    s.normalize();
    const auto bound = s.get_bounds();
    mo_yanxi::msdf::edge_coloring_by_distance(s, 3.0);

    const mo_yanxi::msdf::projection proj{
        mo_yanxi::msdf::vec2{font_w, -font_h},
        mo_yanxi::msdf::vec2{-bound.left + static_cast<double>(border) / font_w,
                             -bound.top - static_cast<double>(border) / font_h}
    };
    const mo_yanxi::msdf::sdf_transformation transform{proj, mo_yanxi::msdf::range{range}};
    batch.append_job(s, transform, gpu_job_desc{
        .dst_x = dst_x,
        .dst_y = dst_y,
        .width = width,
        .height = height,
        .padded_width = padded_width,
        .padded_height = padded_height,
        .mode = mode,
        .output_y_orientation = mo_yanxi::msdf::y_axis_orientation::upward,
        .config = mo_yanxi::msdf::generator_config{},
        .padding_rgba = padding_rgba,
    });
}

namespace {

svg_info handle_nanosvg(NSVGimage* svg_image, const bool orient_contours, const edge_coloring_config coloring = {}) {
    if (!svg_image) return {};

    mo_yanxi::msdf::shape s;
    try {
        process_nsvg_basic(svg_image, s);
    } catch (...) {
        nsvgDelete(svg_image);
        return {};
    }

    const math::vec2 sz{svg_image->width, svg_image->height};
    nsvgDelete(svg_image);

    s.y_orientation = mo_yanxi::msdf::y_axis_orientation::downward;
    if (orient_contours) s.orient_contours();
    mo_yanxi::msdf::apply_edge_coloring(s, coloring);
    s.normalize();

    return svg_info{std::move(s), sz};
}

svg_info svg_to_shape(const char* path, const bool orient_contours, const edge_coloring_config coloring = {}) {
    NSVGimage* svg_image = nsvgParseFromFile(path, "px", 96.0f);
    return handle_nanosvg(svg_image, orient_contours, coloring);
}

svg_info svg_to_shape(const char* data, const std::size_t size, const bool orient_contours,
                      const edge_coloring_config coloring = {}) {
    auto cpy_data = std::string(data, size);
    NSVGimage* svg_image = nsvgParse(cpy_data.data(), "px", 96.0f);
    return handle_nanosvg(svg_image, orient_contours, coloring);
}

math::vec2 get_svg_extent(const char* path) {
    if (!path || !*path) return {};
    if (std::ifstream in(path, std::ios::binary); in) {
        std::array<char, 4096> header{};
        in.read(header.data(), static_cast<std::streamsize>(header.size()));
        const auto read_count = static_cast<std::size_t>(in.gcount());
        if (const auto parsed = try_parse_svg_header_extent({header.data(), read_count})) {
            return *parsed;
        }
    }
    NSVGimage* svg_image = nsvgParseFromFile(path, "px", 96.0f);
    if (!svg_image) return {};
    const math::vec2 sz{svg_image->width, svg_image->height};
    nsvgDelete(svg_image);
    return sz;
}

math::vec2 get_svg_extent(const char* data, const std::size_t size) {
    if (!data || !size) return {};
    if (const auto parsed = try_parse_svg_header_extent({data, std::min<std::size_t>(size, 4096)})) {
        return *parsed;
    }
    auto cpy_data = std::string(data, size);
    NSVGimage* svg_image = nsvgParse(cpy_data.data(), "px", 96.0f);
    if (!svg_image) return {};
    const math::vec2 sz{svg_image->width, svg_image->height};
    nsvgDelete(svg_image);
    return sz;
}

void add_ring_contour_split(mo_yanxi::msdf::shape& s, const double size, double radius,
                            const double margin = 0.0, const double offset = 0.0) {
    using mo_yanxi::msdf::point2;
    using mo_yanxi::msdf::vec2;
    using mo_yanxi::msdf::linear_segment;
    using mo_yanxi::msdf::cubic_segment;

    radius = std::max(0.0, radius);
    auto& c = s.add_contour();

    constexpr double sq2 = 0.7071067811865475244;
    constexpr double k45 = 0.2652164898395440093;
    const double len = radius * k45;
    const double shift = offset * sq2;

    const point2 c_bl{margin + radius - shift, margin + radius - shift};
    const point2 c_br{size - margin - radius + shift, margin + radius - shift};
    const point2 c_tr{size - margin - radius + shift, size - margin - radius + shift};
    const point2 c_tl{margin + radius - shift, size - margin - radius + shift};

    auto add_split_corner = [&](const point2 center, const vec2 p_start, const vec2 p_end,
                                const vec2 d_start, const vec2 d_end) {
        const vec2 p_mid{(p_start.x + p_end.x) * sq2, (p_start.y + p_end.y) * sq2};
        const vec2 d_mid{(d_start.x + d_end.x) * sq2, (d_start.y + d_end.y) * sq2};

        const point2 p0 = center + p_start * radius;
        const point2 p1 = center + p_mid * radius;
        const point2 p2 = center + p_end * radius;

        c.add_edge(cubic_segment{p0, p0 + d_start * len, p1 - d_mid * len, p1});
        c.add_edge(cubic_segment{p1, p1 + d_mid * len, p2 - d_end * len, p2});
    };

    c.add_edge(linear_segment{c_bl + vec2{0.0, -radius}, c_br + vec2{0.0, -radius}});
    add_split_corner(c_br, {0.0, -1.0}, {1.0, 0.0}, {1.0, 0.0}, {0.0, 1.0});

    c.add_edge(linear_segment{c_br + vec2{radius, 0.0}, c_tr + vec2{radius, 0.0}});
    add_split_corner(c_tr, {1.0, 0.0}, {0.0, 1.0}, {0.0, 1.0}, {-1.0, 0.0});

    c.add_edge(linear_segment{c_tr + vec2{0.0, radius}, c_tl + vec2{0.0, radius}});
    add_split_corner(c_tl, {0.0, 1.0}, {-1.0, 0.0}, {-1.0, 0.0}, {0.0, -1.0});

    c.add_edge(linear_segment{c_tl + vec2{-radius, 0.0}, c_bl + vec2{-radius, 0.0}});
    add_split_corner(c_bl, {-1.0, 0.0}, {0.0, -1.0}, {0.0, -1.0}, {1.0, 0.0});
}

} // namespace

const svg_info& msdf_generator::get_shape() const {
    switch (state_) {
        case msdf_generator_state::done: break;
        case msdf_generator_state::path:
            shape = svg_to_shape(path.c_str(), orient_contours, coloring);
            state_ = msdf_generator_state::done;
            break;
        case msdf_generator_state::memory:
            shape = svg_to_shape(path.data(), path.size(), orient_contours, coloring);
            state_ = msdf_generator_state::done;
            break;
        default: std::unreachable();
    }
    return shape;
}

math::vec2 msdf_generator::get_extent() const noexcept {
    switch (state_) {
        case msdf_generator_state::done: return shape.size;
        case msdf_generator_state::path: return get_svg_extent(path.c_str());
        case msdf_generator_state::memory: return get_svg_extent(path.data(), path.size());
        default: std::unreachable();
    }
}

msdf_generator::msdf_generator(svg_info&& shape, const bool orient_contours, const double range, const int border,
                               const msdf_projection_mode projection, const field_mode mode)
    : shape(std::move(shape)), range(range), border(border), orient_contours(orient_contours),
      projection(projection), mode(mode) {}

msdf_generator::msdf_generator(std::string str, const bool is_memory_data, const bool orient_contours,
                               const double range, const int border, const edge_coloring_config coloring,
                               const msdf_projection_mode projection, const field_mode mode)
    : path(std::move(str)), state_(is_memory_data ? msdf_generator_state::memory : msdf_generator_state::path),
      range(range), border(border), orient_contours(orient_contours), coloring(coloring),
      projection(projection), mode(mode) {}

svg_info create_border(const double radius, const double width, double) {
    mo_yanxi::msdf::shape s;
    s.y_orientation = mo_yanxi::msdf::y_axis_orientation::downward;

    add_ring_contour_split(s, border_size, radius);
    const double inner_radius = std::max(0.0, radius - width);
    add_ring_contour_split(s, border_size, inner_radius, width, -1.0);

    if (!s.validate()) return {};
    s.orient_contours();
    mo_yanxi::msdf::edge_coloring_simple(s, 3.0);
    s.normalize();
    return svg_info{std::move(s), {border_size, border_size}};
}

svg_info create_solid_border(const double radius, double) {
    mo_yanxi::msdf::shape s;
    s.y_orientation = mo_yanxi::msdf::y_axis_orientation::downward;
    add_ring_contour_split(s, border_size, radius);
    if (!s.validate()) return {};
    s.orient_contours();
    mo_yanxi::msdf::edge_coloring_by_distance(s, 2.0);
    s.normalize();
    return svg_info{std::move(s), {border_size, border_size}};
}

constexpr double k_circle = 0.5522847498;

svg_info create_capsule(const double r, const double w) {
    using mo_yanxi::msdf::point2;
    using mo_yanxi::msdf::linear_segment;
    using mo_yanxi::msdf::cubic_segment;

    mo_yanxi::msdf::shape s;
    s.y_orientation = mo_yanxi::msdf::y_axis_orientation::upward;
    auto& c = s.add_contour();
    const double h = r * k_circle;

    const point2 p_bot_left{r, 0.0};
    const point2 p_bot_right{r + w, 0.0};
    const point2 p_right_mid{r + w + r, r};
    const point2 p_top_right{r + w, 2.0 * r};
    const point2 p_top_left{r, 2.0 * r};
    const point2 p_left_mid{0.0, r};

    c.add_edge(linear_segment{p_bot_left, p_bot_right});
    c.add_edge(cubic_segment{p_bot_right, {r + w + h, 0.0}, {r + w + r, r - h}, p_right_mid});
    c.add_edge(cubic_segment{p_right_mid, {r + w + r, r + h}, {r + w + h, 2.0 * r}, p_top_right});
    c.add_edge(linear_segment{p_top_right, p_top_left});
    c.add_edge(cubic_segment{p_top_left, {r - h, 2.0 * r}, {0.0, r + h}, p_left_mid});
    c.add_edge(cubic_segment{p_left_mid, {0.0, r - h}, {r - h, 0.0}, p_bot_left});

    if (!s.validate()) return {};
    s.orient_contours();
    mo_yanxi::msdf::edge_coloring_simple(s, 3.0);
    s.normalize();
    return svg_info{std::move(s), math::vector2{w + 2.0 * r, 2.0 * r}.as<float>()};
}

svg_info create_capsule_smooth(const double width, const double height, const double exponent) {
    using mo_yanxi::msdf::point2;
    using mo_yanxi::msdf::linear_segment;

    mo_yanxi::msdf::shape s;
    auto& c = s.add_contour();

    const double a = width * 0.5;
    const double b = height * 0.5;
    constexpr int segments = 32;
    const double step = (2.0 * std::numbers::pi) / segments;

    std::vector<point2> pts;
    pts.reserve(segments + 1);
    for (int i = 0; i < segments; ++i) {
        const double theta = i * step;
        const double cs = std::cos(theta);
        const double sn = std::sin(theta);
        const double dx = std::copysign(1.0, cs) * std::pow(std::abs(cs), 2.0 / exponent) * a;
        const double dy = std::copysign(1.0, sn) * std::pow(std::abs(sn), 2.0 / exponent) * b;
        pts.push_back(point2{a + dx, b + dy});
    }
    pts.push_back(pts.front());

    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
        c.add_edge(linear_segment{pts[i], pts[i + 1]});
    }

    if (!s.validate()) return {};
    s.orient_contours();
    mo_yanxi::msdf::edge_coloring_simple(s, 3.0);
    s.normalize();
    return svg_info{std::move(s), math::vector2{width, height}.as<float>()};
}

svg_info create_circle(const double radius) {
    using mo_yanxi::msdf::point2;
    using mo_yanxi::msdf::cubic_segment;

    mo_yanxi::msdf::shape s;
    s.y_orientation = mo_yanxi::msdf::y_axis_orientation::downward;
    auto& c = s.add_contour();
    const double h = radius * k_circle;

    const point2 p_top{radius, 2.0 * radius};
    const point2 p_right{2.0 * radius, radius};
    const point2 p_bottom{radius, 0.0};
    const point2 p_left{0.0, radius};

    c.add_edge(cubic_segment{p_top, {radius + h, 2.0 * radius}, {2.0 * radius, radius + h}, p_right});
    c.add_edge(cubic_segment{p_right, {2.0 * radius, radius - h}, {radius + h, 0.0}, p_bottom});
    c.add_edge(cubic_segment{p_bottom, {radius - h, 0.0}, {0.0, radius - h}, p_left});
    c.add_edge(cubic_segment{p_left, {0.0, radius + h}, {radius - h, 2.0 * radius}, p_top});

    if (!s.validate()) return {};
    s.orient_contours();
    mo_yanxi::msdf::edge_coloring_simple(s, 3.0);
    s.normalize();
    return svg_info{std::move(s), math::vector2{2.0 * radius, 2.0 * radius}.as<float>()};
}

} // namespace mo_yanxi::graphic::msdf
