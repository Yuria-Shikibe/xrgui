module;

#define MSDFGEN_USE_CPP11
#include <msdfgen/msdfgen.h>
#include <msdfgen/msdfgen-ext.h>

export module mo_yanxi.graphic.msdf;

export import mo_yanxi.bitmap;

import mo_yanxi.math;
import std;

namespace mo_yanxi::graphic::msdf{
export constexpr inline int sdf_image_border = 4;
export constexpr inline double sdf_image_range = 4.;



export msdfgen::FreetypeHandle* HACK_get_ft_library_from(const void* address_of_ft_lib) noexcept{
	return static_cast<msdfgen::FreetypeHandle*>(const_cast<void*>(address_of_ft_lib));
}

export msdfgen::FontHandle* HACK_get_face_from(void* address_of_ft_face) noexcept{
	return static_cast<msdfgen::FontHandle*>(address_of_ft_face);
}

export
struct svg_info{
	msdfgen::Shape shape{};
	math::vec2 size{};
};

export
[[nodiscard]] bitmap load_shape(
	const svg_info& shape,
	unsigned w, unsigned h,
	double range = sdf_image_range,
	int border = sdf_image_border);


export
[[nodiscard]] bitmap load_glyph(
	msdfgen::FontHandle* face,
	msdfgen::GlyphIndex code,
	unsigned target_w,
	unsigned target_h,
	int border,
	double font_w,
	double font_h,
	double range = sdf_image_range
);

export void write_shape_into(std::span<std::byte> output, unsigned width, unsigned height,
    const svg_info& shape, double range, unsigned border, std::span<float> scratch);
export void write_glyph_into(std::span<std::byte> output, unsigned width, unsigned height,
    msdfgen::FontHandle* face, msdfgen::GlyphIndex code, unsigned border,
    double font_w, double font_h, double range, std::span<float> scratch);

export template<class Allocator>
void write_shape_into(std::span<std::byte> output, unsigned width, unsigned height,
    const svg_info& shape, double range, unsigned border, std::vector<float, Allocator>& scratch) {
    scratch.resize(std::size_t(width) * height * 3);
    write_shape_into(output, width, height, shape, range, border, std::span<float>{scratch});
}
export template<class Allocator>
void write_glyph_into(std::span<std::byte> output, unsigned width, unsigned height,
    msdfgen::FontHandle* face, msdfgen::GlyphIndex code, unsigned border,
    double font_w, double font_h, double range, std::vector<float, Allocator>& scratch) {
    scratch.resize(std::size_t(width) * height * 3);
    write_glyph_into(output, width, height, face, code, border, font_w, font_h, range, std::span<float>{scratch});
}

enum struct msdf_generator_state{
	done,
	path,
	memory,
};

export
struct msdf_generator{
private:
	std::string path{};
	mutable svg_info shape{};
	mutable msdf_generator_state state_{};

public:
	double range = sdf_image_range;
	int border = sdf_image_border;
	bool orient_contours = false;

	[[nodiscard]] const svg_info& get_shape() const;

	math::vec2 get_extent() const noexcept;

	[[nodiscard]] msdf_generator() = default;

	[[nodiscard]] msdf_generator(svg_info&& shape, bool orient_contours = false, double range = sdf_image_range, int border = sdf_image_border);

	[[nodiscard]] msdf_generator(std::string str, bool is_memory_data = false, bool orient_contours = false, double range = sdf_image_range, int border = sdf_image_border);

    template<class Allocator>
    void write_into(std::span<std::byte> output, unsigned w, unsigned h, unsigned level, std::vector<float, Allocator>& scratch) const {
        scratch.resize(std::size_t(w) * h * 3);
        const auto scale = 1u << level;
        auto b = static_cast<unsigned>(border) / scale;
        if (b * 2 >= w || b * 2 >= h) b = 0;
        write_shape_into(output, w, h, get_shape(), math::max(range / double(scale), 0.25), b, scratch);
    }
	bitmap operator ()(const unsigned w, const unsigned h, const unsigned mip_lv) const{
		auto scl = 1u << mip_lv;
		auto b = border / scl;
		if(b * 2 >= w || b * 2 >= h){
			b = 0;
		}
		return load_shape(get_shape(), w - b * 2, h - b * 2, math::max(range / static_cast<double>(scl), 0.25), b);
	}

	bitmap operator ()(const unsigned w, const unsigned h) const{
		return load_shape(get_shape(), w, h, range, border);
	}
};

constexpr unsigned border_size = 96;
constexpr double border_range = 4;

export
svg_info create_border(double radius = 15., double width = 2., double k = 0.5522847498);

export
svg_info create_solid_border(double radius = 15., double k = 0.5522847498);

/**
 * @brief 创建超椭圆 (更平滑的胶囊/圆角矩形)
 * @param width 总宽度
 * @param height 总高度
 * @param exponent 指数 n。n=2 是椭圆，n>2 趋向矩形。
 * 对于像胶囊一样但更平滑的形状，推荐 3.0 到 5.0 之间。
 * 如果想要非常接近矩形但转角极其平滑，尝试 4.0 或更高。
 * @return svg_info
 */
export
svg_info create_capsule_smooth(double width, double height, double exponent = 3.5);

export
svg_info create_circle(double radius);

/**
	* @brief 创建标准胶囊形 (两头半圆，中间矩形)
	* @param r 半圆半径 (radius)
	* @param w 中间矩形的宽度 (rect width)，即两个圆心的距离
	* @return svg_info
*/
export
svg_info create_capsule(double r, double w);


}
