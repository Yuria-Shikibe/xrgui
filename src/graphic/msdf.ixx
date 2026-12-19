module;

#include <cstdint>
#include <ft2build.h>
#include FT_FREETYPE_H

export module mo_yanxi.graphic.msdf;

export import mo_yanxi.bitmap;
export import mo_yanxi.msdf.core;
export import mo_yanxi.msdf.geometry;
export import mo_yanxi.msdf.coloring;
export import mo_yanxi.msdf.freetype;
export import mo_yanxi.msdf.gpu_pack;

import mo_yanxi.math;
import std;

namespace mo_yanxi::graphic::msdf {

export constexpr inline int sdf_image_border = 4;
export constexpr inline double sdf_image_range = 4.0;

export using edge_coloring_strategy = mo_yanxi::msdf::edge_coloring_strategy;
export using edge_coloring_config = mo_yanxi::msdf::edge_coloring_config;
export using field_mode = mo_yanxi::msdf::field_mode;
export using gpu_batch_builder = mo_yanxi::msdf::gpu_batch_builder;
export using gpu_job_desc = mo_yanxi::msdf::gpu_job_desc;

export enum class msdf_projection_mode : std::uint8_t {
    centered_bounds,
    exact_viewbox,
};

export struct svg_info {
    mo_yanxi::msdf::shape shape{};
    math::vec2 size{};
};

export void append_shape_gpu_job(
    gpu_batch_builder& batch,
    const svg_info& info,
    std::uint32_t dst_x,
    std::uint32_t dst_y,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t padded_width,
    std::uint32_t padded_height,
    double range,
    std::uint32_t border,
    field_mode mode = field_mode::msdf,
    msdf_projection_mode projection_mode = msdf_projection_mode::centered_bounds,
    std::array<std::byte, 4> padding_rgba = {});

export void append_glyph_gpu_job(
    gpu_batch_builder& batch,
    FT_Face face,
    std::uint32_t glyph_index,
    std::uint32_t dst_x,
    std::uint32_t dst_y,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t padded_width,
    std::uint32_t padded_height,
    std::uint32_t border,
    double font_w,
    double font_h,
    double range,
    field_mode mode = field_mode::msdf,
    std::array<std::byte, 4> padding_rgba = {});

enum struct msdf_generator_state {
    done,
    path,
    memory,
};

export struct msdf_generator {
private:
    std::string path{};
    mutable svg_info shape{};
    mutable msdf_generator_state state_{};

public:
    double range = sdf_image_range;
    int border = sdf_image_border;
    bool orient_contours = false;
    edge_coloring_config coloring{};
    msdf_projection_mode projection = msdf_projection_mode::centered_bounds;
    field_mode mode = field_mode::msdf;

    [[nodiscard]] const svg_info& get_shape() const;
    [[nodiscard]] math::vec2 get_extent() const noexcept;

    [[nodiscard]] msdf_generator() = default;

    [[nodiscard]] msdf_generator(
        svg_info&& shape,
        bool orient_contours = false,
        double range = sdf_image_range,
        int border = sdf_image_border,
        msdf_projection_mode projection = msdf_projection_mode::centered_bounds,
        field_mode mode = field_mode::msdf);

    [[nodiscard]] msdf_generator(
        std::string str,
        bool is_memory_data = false,
        bool orient_contours = false,
        double range = sdf_image_range,
        int border = sdf_image_border,
        edge_coloring_config coloring = {},
        msdf_projection_mode projection = msdf_projection_mode::centered_bounds,
        field_mode mode = field_mode::msdf);

    void append_gpu_job(
        gpu_batch_builder& batch,
        std::uint32_t dst_x,
        std::uint32_t dst_y,
        std::uint32_t w,
        std::uint32_t h,
        std::uint32_t padded_w,
        std::uint32_t padded_h,
        std::uint32_t level,
        std::array<std::byte, 4> padding_rgba = {}) const {
        const auto scale = 1u << level;
        auto b = static_cast<std::uint32_t>(border) / scale;
        if (b * 2 >= w || b * 2 >= h) b = 0;
        append_shape_gpu_job(
            batch, get_shape(), dst_x, dst_y, w, h, padded_w, padded_h,
            math::max(range / static_cast<double>(scale), 0.25), b, mode, projection, padding_rgba);
    }
};

constexpr unsigned border_size = 96;
constexpr double border_range = 4.0;

export svg_info create_border(double radius = 15.0, double width = 2.0, double k = 0.5522847498);
export svg_info create_solid_border(double radius = 15.0, double k = 0.5522847498);
export svg_info create_capsule_smooth(double width, double height, double exponent = 3.5);
export svg_info create_circle(double radius);
export svg_info create_capsule(double r, double w);

} // namespace mo_yanxi::graphic::msdf
