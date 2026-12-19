module;

#include <cstdint>

export module mo_yanxi.msdf.gpu_pack;

export import mo_yanxi.msdf.geometry;
import std;

namespace mo_yanxi::msdf {

// Bit layout for gpu_job::flags:
//   bits [0..1]   : field_mode (0=sdf, 1=psdf, 2=msdf, 3=mtsdf)
//   bit  [2]      : overlap_support (0/1)
//   bits [3..4]   : error_correction_mode (0=disabled, 1=indiscriminate, 2=edge_priority, 3=edge_only)
//   bits [5..6]   : distance_check_mode (0=none, 1=at_edge, 2=always)
//   bit  [7]      : flip_y (1 when output y orientation differs from shape y orientation)

export constexpr inline std::uint32_t job_flag_mode_mask = 0x3u;
export constexpr inline std::uint32_t job_flag_overlap_bit = 1u << 2u;
export constexpr inline std::uint32_t job_flag_ec_mode_shift = 3u;
export constexpr inline std::uint32_t job_flag_ec_mode_mask = 0x3u << 3u;
export constexpr inline std::uint32_t job_flag_dist_check_shift = 5u;
export constexpr inline std::uint32_t job_flag_dist_check_mask = 0x3u << 5u;
export constexpr inline std::uint32_t job_flag_flip_y_bit = 1u << 7u;

export struct alignas(16) gpu_edge {
    float p0_x{};
    float p0_y{};
    float p1_x{};
    float p1_y{};
    float p2_x{};
    float p2_y{};
    float p3_x{};
    float p3_y{};
    std::uint32_t type{};   // 1 = linear, 2 = quadratic, 3 = cubic
    std::uint32_t color{};  // edge_color bitmask
    std::uint32_t pad0{};
    std::uint32_t pad1{};
};
static_assert(sizeof(gpu_edge) == 48);

export struct alignas(16) gpu_contour {
    std::uint32_t edge_offset{};
    std::uint32_t edge_count{};
    std::int32_t winding{};
    std::uint32_t pad{};
};
static_assert(sizeof(gpu_contour) == 16);

export struct alignas(16) gpu_corner {
    std::int32_t texel_x{}; // floor(projected_x - 0.5)
    std::int32_t texel_y{}; // floor(projected_y - 0.5) in output row space
    std::uint32_t job_index{};
    std::uint32_t pad{};
};
static_assert(sizeof(gpu_corner) == 16);

export struct alignas(16) gpu_job {
    std::uint32_t dst_x{};
    std::uint32_t dst_y{};
    std::uint32_t width{};
    std::uint32_t height{};

    std::uint32_t padded_width{};
    std::uint32_t padded_height{};
    std::uint32_t contour_offset{};
    std::uint32_t contour_count{};

    std::uint32_t raw_offset{};
    std::uint32_t flags{};
    std::uint32_t padding_rgba{};
    std::uint32_t pad0{};

    // Centered isotropic local space: q = s * (p - shape_center),
    // where sample point for pixel (x, y) is:
    //   q = float2((x + 0.5 - 0.5*width) * step_x, (y_eff + 0.5 - 0.5*height) * step_y)
    float step_x{};
    float step_y{};
    float mapping_scale{};     // distance_mapping::scale / s
    float mapping_translate{}; // distance_mapping::translate * s

    float inv_range_x{}; // |mapping_scale * step_x| = distance-field delta per 1 texel along X
    float inv_range_y{}; // |mapping_scale * step_y| = distance-field delta per 1 texel along Y
    float min_deviation_ratio{};
    float min_improve_ratio{};
};
static_assert(sizeof(gpu_job) == 80);

export struct gpu_job_desc {
    std::uint32_t dst_x = 0;
    std::uint32_t dst_y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t padded_width = 0;  // 0 => same as width
    std::uint32_t padded_height = 0; // 0 => same as height
    field_mode mode = field_mode::msdf;
    y_axis_orientation output_y_orientation = y_axis_orientation::upward;
    generator_config config{};
    std::array<std::byte, 4> padding_rgba{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0}};
};

export struct gpu_batch_builder {
    std::vector<gpu_job> jobs{};
    std::vector<gpu_contour> contours{};
    std::vector<gpu_edge> edges{};
    std::vector<gpu_corner> corners{};
    std::uint32_t total_raw_pixels = 0;
    std::uint32_t max_job_padded_width = 0;
    std::uint32_t max_job_padded_height = 0;
    bool has_error_correction = false;

    void clear() noexcept {
        jobs.clear();
        contours.clear();
        edges.clear();
        corners.clear();
        total_raw_pixels = 0;
        max_job_padded_width = 0;
        max_job_padded_height = 0;
        has_error_correction = false;
    }

    [[nodiscard]] bool empty() const noexcept {
        return jobs.empty();
    }

    void append_job(const shape& s, const sdf_transformation& transform, const gpu_job_desc& desc);
    void append_batch(const gpu_batch_builder& other);
};

} // namespace mo_yanxi::msdf
