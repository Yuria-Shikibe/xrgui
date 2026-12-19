module;

#include <cstdint>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

export module mo_yanxi.msdf.freetype;

export import mo_yanxi.msdf.geometry;

namespace mo_yanxi::msdf {

export enum class font_coordinate_scaling : std::uint8_t {
    none = 0,
    em_normalized = 1,
    legacy = 2,
};

export constexpr inline double legacy_font_coordinate_scale = 1.0 / 64.0;

export [[nodiscard]] FT_Error read_freetype_outline(shape& out, const FT_Outline& outline, double scale) noexcept;

export [[nodiscard]] bool load_glyph(
    shape& out,
    FT_Face face,
    std::uint32_t glyph_index,
    font_coordinate_scaling scaling = font_coordinate_scaling::em_normalized,
    double* out_advance = nullptr) noexcept;

} // namespace mo_yanxi::msdf
