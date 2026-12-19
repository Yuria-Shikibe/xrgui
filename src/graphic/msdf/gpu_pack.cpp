module;

#include <cmath>
#include <cstdint>

module mo_yanxi.msdf.gpu_pack;

import std;

namespace mo_yanxi::msdf {

namespace {

[[nodiscard]] std::uint32_t pack_rgba_bytes(const std::array<std::byte, 4>& rgba) noexcept {
    return static_cast<std::uint32_t>(rgba[0]) |
           (static_cast<std::uint32_t>(rgba[1]) << 8u) |
           (static_cast<std::uint32_t>(rgba[2]) << 16u) |
           (static_cast<std::uint32_t>(rgba[3]) << 24u);
}

[[nodiscard]] std::uint32_t encode_job_flags(const gpu_job_desc& desc, const y_axis_orientation shape_y) noexcept {
    std::uint32_t flags = static_cast<std::uint32_t>(desc.mode) & job_flag_mode_mask;
    if (desc.config.overlap_support) flags |= job_flag_overlap_bit;
    flags |= (static_cast<std::uint32_t>(desc.config.error_correction.mode) << job_flag_ec_mode_shift) & job_flag_ec_mode_mask;
    flags |= (static_cast<std::uint32_t>(desc.config.error_correction.distance_check) << job_flag_dist_check_shift) & job_flag_dist_check_mask;
    if (desc.output_y_orientation != shape_y) flags |= job_flag_flip_y_bit;
    return flags;
}

} // namespace

void gpu_batch_builder::append_job(const shape& s, const sdf_transformation& transform, const gpu_job_desc& desc) {
    if (desc.width == 0 || desc.height == 0) return;

    const std::uint32_t padded_w = desc.padded_width ? desc.padded_width : desc.width;
    const std::uint32_t padded_h = desc.padded_height ? desc.padded_height : desc.height;
    const std::uint32_t job_index = static_cast<std::uint32_t>(jobs.size());

    // Isotropic centered local space:
    //   origin = unproject(0.5 * width, 0.5 * height)
    //   iso_scale = 0.5 * (|sx| + |sy|)
    //   q = iso_scale * (p - origin)
    // Preserves angles, Euclidean distances, and winding signs even when sx != sy or sy < 0.
    const double sx = transform.proj.scale.x;
    const double sy = transform.proj.scale.y;
    const double iso_scale = 0.5 * (std::abs(sx) + std::abs(sy));
    const point2 center_shape = transform.proj.unproject(point2{0.5 * desc.width, 0.5 * desc.height});

    auto to_local = [&](const point2 p) noexcept -> std::pair<float, float> {
        return {
            static_cast<float>((p.x - center_shape.x) * iso_scale),
            static_cast<float>((p.y - center_shape.y) * iso_scale)
        };
    };

    const std::uint32_t contour_offset = static_cast<std::uint32_t>(contours.size());
    const bool need_ec = (desc.mode == field_mode::msdf || desc.mode == field_mode::mtsdf) &&
                         desc.config.error_correction.mode != error_correction_mode::disabled;
    const bool protect_corners = need_ec && desc.config.error_correction.mode == error_correction_mode::edge_priority;
    const bool flip_y = (desc.output_y_orientation != s.y_orientation);

    for (const auto& c : s.contours) {
        if (c.edges.empty()) continue;

        const std::uint32_t edge_offset = static_cast<std::uint32_t>(edges.size());
        const std::uint32_t edge_cnt = static_cast<std::uint32_t>(c.edges.size());

        for (const auto& edge : c.edges) {
            gpu_edge ge{};
            std::visit(
                [&]<class T>(const T& seg) noexcept {
                    ge.type = T::edge_type;
                    ge.color = static_cast<std::uint32_t>(seg.color);
                    auto [x0, y0] = to_local(seg.p[0]);
                    ge.p0_x = x0; ge.p0_y = y0;
                    auto [x1, y1] = to_local(seg.p[1]);
                    ge.p1_x = x1; ge.p1_y = y1;
                    if constexpr (T::edge_type >= 2) {
                        auto [x2, y2] = to_local(seg.p[2]);
                        ge.p2_x = x2; ge.p2_y = y2;
                    }
                    if constexpr (T::edge_type >= 3) {
                        auto [x3, y3] = to_local(seg.p[3]);
                        ge.p3_x = x3; ge.p3_y = y3;
                    }
                },
                edge);
            edges.push_back(ge);
        }

        if (protect_corners) {
            for (std::size_t i = 0; i < c.edges.size(); ++i) {
                const auto& prev_edge = c.edges[(i + c.edges.size() - 1) % c.edges.size()];
                const auto& cur_edge = c.edges[i];
                const std::uint8_t common = static_cast<std::uint8_t>(color_of(prev_edge) & color_of(cur_edge));
                if ((common & (common - 1u)) == 0u) {
                    const point2 proj_pt = transform.proj.project(point(cur_edge, 0.0));
                    const double py = flip_y ? (static_cast<double>(desc.height) - proj_pt.y) : proj_pt.y;
                    const int tx = static_cast<int>(std::floor(proj_pt.x - 0.5));
                    const int ty = static_cast<int>(std::floor(py - 0.5));
                    corners.push_back(gpu_corner{tx, ty, job_index, 0u});
                }
            }
        }

        contours.push_back(gpu_contour{
            .edge_offset = edge_offset,
            .edge_count = edge_cnt,
            .winding = static_cast<std::int32_t>(c.winding()),
            .pad = 0u,
        });
    }

    const std::uint32_t contour_count = static_cast<std::uint32_t>(contours.size()) - contour_offset;
    const double step_x = iso_scale / sx;
    const double step_y = iso_scale / sy;
    const double mapped_scale = transform.mapping.scale / iso_scale;
    const double mapped_translate = transform.mapping.translate * iso_scale;

    gpu_job job{
        .dst_x = desc.dst_x,
        .dst_y = desc.dst_y,
        .width = desc.width,
        .height = desc.height,
        .padded_width = padded_w,
        .padded_height = padded_h,
        .contour_offset = contour_offset,
        .contour_count = contour_count,
        .raw_offset = total_raw_pixels,
        .flags = encode_job_flags(desc, s.y_orientation),
        .padding_rgba = pack_rgba_bytes(desc.padding_rgba),
        .pad0 = 0u,
        .step_x = static_cast<float>(step_x),
        .step_y = static_cast<float>(step_y),
        .mapping_scale = static_cast<float>(mapped_scale),
        .mapping_translate = static_cast<float>(mapped_translate),
        .inv_range_x = static_cast<float>(std::abs(transform.mapping.scale / sx)),
        .inv_range_y = static_cast<float>(std::abs(transform.mapping.scale / sy)),
        .min_deviation_ratio = static_cast<float>(desc.config.error_correction.min_deviation_ratio),
        .min_improve_ratio = static_cast<float>(desc.config.error_correction.min_improve_ratio),
    };

    jobs.push_back(job);
    total_raw_pixels += desc.width * desc.height;
    max_job_padded_width = std::max(max_job_padded_width, padded_w);
    max_job_padded_height = std::max(max_job_padded_height, padded_h);
    has_error_correction = has_error_correction || need_ec;
}

void gpu_batch_builder::append_batch(const gpu_batch_builder& other) {
    if (other.empty()) return;

    const std::uint32_t job_base = static_cast<std::uint32_t>(jobs.size());
    const std::uint32_t contour_base = static_cast<std::uint32_t>(contours.size());
    const std::uint32_t edge_base = static_cast<std::uint32_t>(edges.size());
    const std::uint32_t raw_base = total_raw_pixels;

    edges.insert(edges.end(), other.edges.begin(), other.edges.end());

    contours.reserve(contours.size() + other.contours.size());
    for (auto c : other.contours) {
        c.edge_offset += edge_base;
        contours.push_back(c);
    }

    corners.reserve(corners.size() + other.corners.size());
    for (auto corner : other.corners) {
        corner.job_index += job_base;
        corners.push_back(corner);
    }

    jobs.reserve(jobs.size() + other.jobs.size());
    for (auto job : other.jobs) {
        job.contour_offset += contour_base;
        job.raw_offset += raw_base;
        jobs.push_back(job);
    }

    total_raw_pixels += other.total_raw_pixels;
    max_job_padded_width = std::max(max_job_padded_width, other.max_job_padded_width);
    max_job_padded_height = std::max(max_job_padded_height, other.max_job_padded_height);
    has_error_correction = has_error_correction || other.has_error_correction;
}

} // namespace mo_yanxi::msdf
