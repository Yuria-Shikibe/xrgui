module;

#include <cmath>
#include <cstdint>

module mo_yanxi.msdf.geometry;

import std;

namespace mo_yanxi::msdf {

// ---------------------------------------------------------------------------
// linear_segment
// ---------------------------------------------------------------------------

double linear_segment::arc_length() const noexcept {
    return length(p[1] - p[0]);
}

signed_distance linear_segment::signed_distance_to(const point2 origin, double& param) const noexcept {
    const vec2 aq = origin - p[0];
    const vec2 ab = p[1] - p[0];
    param = dot_product(aq, ab) / dot_product(ab, ab);
    const vec2 eq = p[param > 0.5 ? 1 : 0] - origin;
    const double endpoint_distance = length(eq);
    if (param > 0.0 && param < 1.0) {
        const double ortho_distance = dot_product(orthonormal(ab, false), aq);
        if (std::abs(ortho_distance) < endpoint_distance) {
            return signed_distance{ortho_distance, 0.0};
        }
    }
    return signed_distance{
        non_zero_sign(cross_product(aq, ab)) * endpoint_distance,
        std::abs(dot_product(normalize(ab), normalize(eq)))
    };
}

int linear_segment::scanline_intersections(double x[3], int dy[3], const double y) const noexcept {
    if ((y >= p[0].y && y < p[1].y) || (y >= p[1].y && y < p[0].y)) {
        const double param = (y - p[0].y) / (p[1].y - p[0].y);
        x[0] = mix(p[0].x, p[1].x, param);
        dy[0] = sign_of(p[1].y - p[0].y);
        return 1;
    }
    return 0;
}

void linear_segment::expand_bounds(bounds& b) const noexcept {
    b.expand(p[0]);
    b.expand(p[1]);
}

void linear_segment::reverse() noexcept {
    std::swap(p[0], p[1]);
}

void linear_segment::move_start_point(const point2 to) noexcept {
    p[0] = to;
}

void linear_segment::move_end_point(const point2 to) noexcept {
    p[1] = to;
}

std::array<linear_segment, 3> linear_segment::split_in_thirds() const noexcept {
    const point2 m1 = point(1.0 / 3.0);
    const point2 m2 = point(2.0 / 3.0);
    return {
        linear_segment{p[0], m1, color},
        linear_segment{m1, m2, color},
        linear_segment{m2, p[1], color},
    };
}

// ---------------------------------------------------------------------------
// quadratic_segment
// ---------------------------------------------------------------------------

double quadratic_segment::arc_length() const noexcept {
    const vec2 ab = p[1] - p[0];
    const vec2 br = p[2] - p[1] - ab;
    const double abab = dot_product(ab, ab);
    const double abbr = dot_product(ab, br);
    const double brbr = dot_product(br, br);
    const double ab_len = std::sqrt(abab);
    const double br_len = std::sqrt(brbr);
    const double crs = cross_product(ab, br);
    const double h = std::sqrt(abab + abbr + abbr + brbr);
    return (br_len * ((abbr + brbr) * h - abbr * ab_len) +
            crs * crs * std::log((br_len * h + abbr + brbr) / (br_len * ab_len + abbr))) /
           (brbr * br_len);
}

signed_distance quadratic_segment::signed_distance_to(const point2 origin, double& param) const noexcept {
    const vec2 qa = p[0] - origin;
    const vec2 ab = p[1] - p[0];
    const vec2 br = p[2] - p[1] - ab;
    const double a = dot_product(br, br);
    const double b = 3.0 * dot_product(ab, br);
    const double c = 2.0 * dot_product(ab, ab) + dot_product(qa, br);
    const double d = dot_product(qa, ab);
    const auto roots = solve_cubic(a, b, c, d);

    vec2 ep_dir = direction(0.0);
    double min_dist = non_zero_sign(cross_product(ep_dir, qa)) * length(qa);
    param = -dot_product(qa, ep_dir) / dot_product(ep_dir, ep_dir);
    {
        const vec2 qb = p[2] - origin;
        const double dist = length(qb);
        if (dist < std::abs(min_dist)) {
            ep_dir = direction(1.0);
            min_dist = non_zero_sign(cross_product(ep_dir, qb)) * dist;
            param = dot_product(origin - p[1], ep_dir) / dot_product(ep_dir, ep_dir);
        }
    }
    for (int i = 0; i < roots.count; ++i) {
        const double t = roots.values[i];
        if (t > 0.0 && t < 1.0) {
            const vec2 qe = qa + ab * (2.0 * t) + br * (t * t);
            const double dist = length(qe);
            if (dist <= std::abs(min_dist)) {
                min_dist = non_zero_sign(cross_product(ab + br * t, qe)) * dist;
                param = t;
            }
        }
    }

    if (param >= 0.0 && param <= 1.0) {
        return signed_distance{min_dist, 0.0};
    }
    if (param < 0.5) {
        return signed_distance{min_dist, std::abs(dot_product(normalize(direction(0.0)), normalize(qa)))};
    }
    return signed_distance{min_dist, std::abs(dot_product(normalize(direction(1.0)), normalize(p[2] - origin)))};
}

int quadratic_segment::scanline_intersections(double x[3], int dy[3], const double y) const noexcept {
    int total = 0;
    int next_dy = y > p[0].y ? 1 : -1;
    x[total] = p[0].x;
    if (p[0].y == y) {
        if (p[0].y < p[1].y || (p[0].y == p[1].y && p[0].y < p[2].y)) {
            dy[total++] = 1;
        } else {
            next_dy = 1;
        }
    }
    {
        const vec2 ab = p[1] - p[0];
        const vec2 br = p[2] - p[1] - ab;
        auto roots = solve_quadratic(br.y, 2.0 * ab.y, p[0].y - y);
        if (roots.count >= 2 && roots.values[0] > roots.values[1]) {
            std::swap(roots.values[0], roots.values[1]);
        }
        for (int i = 0; i < roots.count && total < 2; ++i) {
            const double t = roots.values[i];
            if (t >= 0.0 && t <= 1.0) {
                x[total] = p[0].x + 2.0 * t * ab.x + t * t * br.x;
                if (next_dy * (ab.y + t * br.y) >= 0.0) {
                    dy[total++] = next_dy;
                    next_dy = -next_dy;
                }
            }
        }
    }
    if (p[2].y == y) {
        if (next_dy > 0 && total > 0) {
            --total;
            next_dy = -1;
        }
        if ((p[2].y < p[1].y || (p[2].y == p[1].y && p[2].y < p[0].y)) && total < 2) {
            x[total] = p[2].x;
            if (next_dy < 0) {
                dy[total++] = -1;
                next_dy = 1;
            }
        }
    }
    if (next_dy != (y >= p[2].y ? 1 : -1)) {
        if (total > 0) {
            --total;
        } else {
            if (std::abs(p[2].y - y) < std::abs(p[0].y - y)) {
                x[total] = p[2].x;
            }
            dy[total++] = next_dy;
        }
    }
    return total;
}

void quadratic_segment::expand_bounds(bounds& b) const noexcept {
    b.expand(p[0]);
    b.expand(p[2]);
    const vec2 bot = (p[1] - p[0]) - (p[2] - p[1]);
    if (bot.x != 0.0) {
        const double param = (p[1].x - p[0].x) / bot.x;
        if (param > 0.0 && param < 1.0) b.expand(point(param));
    }
    if (bot.y != 0.0) {
        const double param = (p[1].y - p[0].y) / bot.y;
        if (param > 0.0 && param < 1.0) b.expand(point(param));
    }
}

void quadratic_segment::reverse() noexcept {
    std::swap(p[0], p[2]);
}

void quadratic_segment::move_start_point(const point2 to) noexcept {
    const vec2 orig_sdir = p[0] - p[1];
    const point2 orig_p1 = p[1];
    p[1] = p[1] + (p[2] - p[1]) * (cross_product(p[0] - p[1], to - p[0]) / cross_product(p[0] - p[1], p[2] - p[1]));
    p[0] = to;
    if (dot_product(orig_sdir, p[0] - p[1]) < 0.0) {
        p[1] = orig_p1;
    }
}

void quadratic_segment::move_end_point(const point2 to) noexcept {
    const vec2 orig_edir = p[2] - p[1];
    const point2 orig_p1 = p[1];
    p[1] = p[1] + (p[0] - p[1]) * (cross_product(p[2] - p[1], to - p[2]) / cross_product(p[2] - p[1], p[0] - p[1]));
    p[2] = to;
    if (dot_product(orig_edir, p[2] - p[1]) < 0.0) {
        p[1] = orig_p1;
    }
}

std::array<quadratic_segment, 3> quadratic_segment::split_in_thirds() const noexcept {
    const point2 m1 = point(1.0 / 3.0);
    const point2 m2 = point(2.0 / 3.0);
    return {
        quadratic_segment{p[0], mix(p[0], p[1], 1.0 / 3.0), m1, color},
        quadratic_segment{m1, mix(mix(p[0], p[1], 5.0 / 9.0), mix(p[1], p[2], 4.0 / 9.0), 0.5), m2, color},
        quadratic_segment{m2, mix(p[1], p[2], 2.0 / 3.0), p[2], color},
    };
}

cubic_segment quadratic_segment::convert_to_cubic() const noexcept {
    return cubic_segment{p[0], mix(p[0], p[1], 2.0 / 3.0), mix(p[1], p[2], 1.0 / 3.0), p[2], color};
}

// ---------------------------------------------------------------------------
// cubic_segment
// ---------------------------------------------------------------------------

signed_distance cubic_segment::signed_distance_to(const point2 origin, double& param) const noexcept {
    const vec2 qa = p[0] - origin;
    const vec2 ab = p[1] - p[0];
    const vec2 br = p[2] - p[1] - ab;
    const vec2 as = (p[3] - p[2]) - (p[2] - p[1]) - br;

    vec2 ep_dir = direction(0.0);
    double min_dist = non_zero_sign(cross_product(ep_dir, qa)) * length(qa);
    param = -dot_product(qa, ep_dir) / dot_product(ep_dir, ep_dir);
    {
        const vec2 qb = p[3] - origin;
        const double dist = length(qb);
        if (dist < std::abs(min_dist)) {
            ep_dir = direction(1.0);
            min_dist = non_zero_sign(cross_product(ep_dir, qb)) * dist;
            param = dot_product(ep_dir - qb, ep_dir) / dot_product(ep_dir, ep_dir);
        }
    }

    for (int i = 0; i <= cubic_search_starts; ++i) {
        double t = (1.0 / cubic_search_starts) * i;
        vec2 qe = qa + ab * (3.0 * t) + br * (3.0 * t * t) + as * (t * t * t);
        vec2 d1 = ab * 3.0 + br * (6.0 * t) + as * (3.0 * t * t);
        vec2 d2 = br * 6.0 + as * (6.0 * t);
        double improved_t = t - dot_product(qe, d1) / (dot_product(d1, d1) + dot_product(qe, d2));
        if (improved_t > 0.0 && improved_t < 1.0) {
            int remaining = cubic_search_steps;
            do {
                t = improved_t;
                qe = qa + ab * (3.0 * t) + br * (3.0 * t * t) + as * (t * t * t);
                d1 = ab * 3.0 + br * (6.0 * t) + as * (3.0 * t * t);
                if (!--remaining) break;
                d2 = br * 6.0 + as * (6.0 * t);
                improved_t = t - dot_product(qe, d1) / (dot_product(d1, d1) + dot_product(qe, d2));
            } while (improved_t > 0.0 && improved_t < 1.0);
            const double dist = length(qe);
            if (dist < std::abs(min_dist)) {
                min_dist = non_zero_sign(cross_product(d1, qe)) * dist;
                param = t;
            }
        }
    }

    if (param >= 0.0 && param <= 1.0) {
        return signed_distance{min_dist, 0.0};
    }
    if (param < 0.5) {
        return signed_distance{min_dist, std::abs(dot_product(normalize(direction(0.0)), normalize(qa)))};
    }
    return signed_distance{min_dist, std::abs(dot_product(normalize(direction(1.0)), normalize(p[3] - origin)))};
}

int cubic_segment::scanline_intersections(double x[3], int dy[3], const double y) const noexcept {
    int total = 0;
    int next_dy = y > p[0].y ? 1 : -1;
    x[total] = p[0].x;
    if (p[0].y == y) {
        if (p[0].y < p[1].y || (p[0].y == p[1].y && (p[0].y < p[2].y || (p[0].y == p[2].y && p[0].y < p[3].y)))) {
            dy[total++] = 1;
        } else {
            next_dy = 1;
        }
    }
    {
        const vec2 ab = p[1] - p[0];
        const vec2 br = p[2] - p[1] - ab;
        const vec2 as = (p[3] - p[2]) - (p[2] - p[1]) - br;
        auto roots = solve_cubic(as.y, 3.0 * br.y, 3.0 * ab.y, p[0].y - y);
        if (roots.count >= 2) {
            if (roots.values[0] > roots.values[1]) std::swap(roots.values[0], roots.values[1]);
            if (roots.count >= 3 && roots.values[1] > roots.values[2]) {
                std::swap(roots.values[1], roots.values[2]);
                if (roots.values[0] > roots.values[1]) std::swap(roots.values[0], roots.values[1]);
            }
        }
        for (int i = 0; i < roots.count && total < 3; ++i) {
            const double t = roots.values[i];
            if (t >= 0.0 && t <= 1.0) {
                x[total] = p[0].x + 3.0 * t * ab.x + 3.0 * t * t * br.x + t * t * t * as.x;
                if (next_dy * (ab.y + 2.0 * t * br.y + t * t * as.y) >= 0.0) {
                    dy[total++] = next_dy;
                    next_dy = -next_dy;
                }
            }
        }
    }
    if (p[3].y == y) {
        if (next_dy > 0 && total > 0) {
            --total;
            next_dy = -1;
        }
        if ((p[3].y < p[2].y || (p[3].y == p[2].y && (p[3].y < p[1].y || (p[3].y == p[1].y && p[3].y < p[0].y)))) && total < 3) {
            x[total] = p[3].x;
            if (next_dy < 0) {
                dy[total++] = -1;
                next_dy = 1;
            }
        }
    }
    if (next_dy != (y >= p[3].y ? 1 : -1)) {
        if (total > 0) {
            --total;
        } else {
            if (std::abs(p[3].y - y) < std::abs(p[0].y - y)) {
                x[total] = p[3].x;
            }
            dy[total++] = next_dy;
        }
    }
    return total;
}

void cubic_segment::expand_bounds(bounds& b) const noexcept {
    b.expand(p[0]);
    b.expand(p[3]);
    const vec2 a0 = p[1] - p[0];
    const vec2 a1 = (p[2] - p[1] - a0) * 2.0;
    const vec2 a2 = p[3] - p[2] * 3.0 + p[1] * 3.0 - p[0];
    const auto rx = solve_quadratic(a2.x, a1.x, a0.x);
    for (int i = 0; i < rx.count; ++i) {
        if (rx.values[i] > 0.0 && rx.values[i] < 1.0) b.expand(point(rx.values[i]));
    }
    const auto ry = solve_quadratic(a2.y, a1.y, a0.y);
    for (int i = 0; i < ry.count; ++i) {
        if (ry.values[i] > 0.0 && ry.values[i] < 1.0) b.expand(point(ry.values[i]));
    }
}

void cubic_segment::reverse() noexcept {
    std::swap(p[0], p[3]);
    std::swap(p[1], p[2]);
}

void cubic_segment::move_start_point(const point2 to) noexcept {
    p[1] = p[1] + (to - p[0]);
    p[0] = to;
}

void cubic_segment::move_end_point(const point2 to) noexcept {
    p[2] = p[2] + (to - p[3]);
    p[3] = to;
}

std::array<cubic_segment, 3> cubic_segment::split_in_thirds() const noexcept {
    const point2 m1 = point(1.0 / 3.0);
    const point2 m2 = point(2.0 / 3.0);
    const bool p01_eq = (p[0].x == p[1].x && p[0].y == p[1].y);
    const bool p23_eq = (p[2].x == p[3].x && p[2].y == p[3].y);
    return {
        cubic_segment{
            p[0],
            p01_eq ? p[0] : mix(p[0], p[1], 1.0 / 3.0),
            mix(mix(p[0], p[1], 1.0 / 3.0), mix(p[1], p[2], 1.0 / 3.0), 1.0 / 3.0),
            m1,
            color
        },
        cubic_segment{
            m1,
            mix(mix(mix(p[0], p[1], 1.0 / 3.0), mix(p[1], p[2], 1.0 / 3.0), 1.0 / 3.0),
                mix(mix(p[1], p[2], 1.0 / 3.0), mix(p[2], p[3], 1.0 / 3.0), 1.0 / 3.0), 2.0 / 3.0),
            mix(mix(mix(p[0], p[1], 2.0 / 3.0), mix(p[1], p[2], 2.0 / 3.0), 2.0 / 3.0),
                mix(mix(p[1], p[2], 2.0 / 3.0), mix(p[2], p[3], 2.0 / 3.0), 2.0 / 3.0), 1.0 / 3.0),
            m2,
            color
        },
        cubic_segment{
            m2,
            mix(mix(p[1], p[2], 2.0 / 3.0), mix(p[2], p[3], 2.0 / 3.0), 2.0 / 3.0),
            p23_eq ? p[3] : mix(p[2], p[3], 2.0 / 3.0),
            p[3],
            color
        },
    };
}

// ---------------------------------------------------------------------------
// convergent_curve_ordering
// ---------------------------------------------------------------------------

namespace {

[[nodiscard]] constexpr bool eq_pt(const point2 a, const point2 b) noexcept {
    return a.x == b.x && a.y == b.y;
}

void simplify_degenerate_curve(point2* control_points, int& order) noexcept {
    if (order == 3 &&
        (eq_pt(control_points[1], control_points[0]) || eq_pt(control_points[1], control_points[3])) &&
        (eq_pt(control_points[2], control_points[0]) || eq_pt(control_points[2], control_points[3]))) {
        control_points[1] = control_points[3];
        order = 1;
    }
    if (order == 2 && (eq_pt(control_points[1], control_points[0]) || eq_pt(control_points[1], control_points[2]))) {
        control_points[1] = control_points[2];
        order = 1;
    }
    if (order == 1 && eq_pt(control_points[0], control_points[1])) {
        order = 0;
    }
}

int convergent_curve_ordering_impl(const point2* corner, const int before, const int after) noexcept {
    if (!(before > 0 && after > 0)) return 0;
    vec2 a1{}, a2{}, a3{}, b1{}, b2{}, b3{};
    a1 = *(corner - 1) - *corner;
    b1 = *(corner + 1) - *corner;
    if (before >= 2) a2 = *(corner - 2) - *(corner - 1) - a1;
    if (after >= 2) b2 = *(corner + 2) - *(corner + 1) - b1;
    if (before >= 3) {
        a3 = *(corner - 3) - *(corner - 2) - (*(corner - 2) - *(corner - 1)) - a2;
        a2 = a2 * 3.0;
    }
    if (after >= 3) {
        b3 = *(corner + 3) - *(corner + 2) - (*(corner + 2) - *(corner + 1)) - b2;
        b2 = b2 * 3.0;
    }
    a1 = a1 * static_cast<double>(before);
    b1 = b1 * static_cast<double>(after);

    if (!is_zero(a1) && !is_zero(b1)) {
        const double as = length(a1);
        const double bs = length(b1);
        if (const double d = as * cross_product(a1, b2) + bs * cross_product(a2, b1); d != 0.0) return sign_of(d);
        if (const double d = as * as * cross_product(a1, b3) + as * bs * cross_product(a2, b2) + bs * bs * cross_product(a3, b1); d != 0.0) return sign_of(d);
        if (const double d = as * cross_product(a2, b3) + bs * cross_product(a3, b2); d != 0.0) return sign_of(d);
        return sign_of(cross_product(a3, b3));
    }

    int s = 1;
    if (!is_zero(a1)) {
        b1 = a1;
        a1 = b2; b2 = a2; a2 = a1;
        a1 = b3; b3 = a3; a3 = a1;
        s = -1;
    }
    if (!is_zero(b1)) {
        if (const double d = cross_product(a3, b1); d != 0.0) return s * sign_of(d);
        if (const double d = cross_product(a2, b2); d != 0.0) return s * sign_of(d);
        if (const double d = cross_product(a3, b2); d != 0.0) return s * sign_of(d);
        if (const double d = cross_product(a2, b3); d != 0.0) return s * sign_of(d);
        return s * sign_of(cross_product(a3, b3));
    }
    if (const double d = std::sqrt(length(a2)) * cross_product(a2, b3) + std::sqrt(length(b2)) * cross_product(a3, b2); d != 0.0) {
        return sign_of(d);
    }
    return sign_of(cross_product(a3, b3));
}

void copy_control_points(const edge_segment& edge, point2* dst, int& order) noexcept {
    std::visit(
        [dst, &order]<class T>(const T& seg) noexcept {
            order = static_cast<int>(T::edge_type);
            for (int i = 0; i <= order; ++i) dst[i] = seg.p[static_cast<std::size_t>(i)];
        },
        edge);
}

void deconverge_edge(edge_segment& edge, const int param, const vec2 vector) noexcept {
    if (auto* quad = std::get_if<quadratic_segment>(&edge)) {
        edge = quad->convert_to_cubic();
    }
    if (auto* cubic = std::get_if<cubic_segment>(&edge)) {
        if (param == 0) {
            cubic->p[1] = cubic->p[1] + vector * length(cubic->p[1] - cubic->p[0]);
        } else if (param == 1) {
            cubic->p[2] = cubic->p[2] + vector * length(cubic->p[2] - cubic->p[3]);
        }
    }
}

[[nodiscard]] constexpr double shoelace(const point2 a, const point2 b) noexcept {
    return (b.x - a.x) * (a.y + b.y);
}

} // namespace

int convergent_curve_ordering(const edge_segment& a, const edge_segment& b) noexcept {
    std::array<point2, 12> control_points{};
    point2* corner = control_points.data() + 4;
    point2* a_tmp = control_points.data() + 8;
    int a_order = 0;
    int b_order = 0;
    copy_control_points(a, a_tmp, a_order);
    copy_control_points(b, corner, b_order);
    if (!eq_pt(a_tmp[a_order], *corner)) return 0;
    simplify_degenerate_curve(a_tmp, a_order);
    simplify_degenerate_curve(corner, b_order);
    for (int i = 0; i < a_order; ++i) {
        corner[i - a_order] = a_tmp[i];
    }
    return convergent_curve_ordering_impl(corner, a_order, b_order);
}

// ---------------------------------------------------------------------------
// scanline
// ---------------------------------------------------------------------------

void scanline::preprocess() {
    last_index = 0;
    if (!intersections.empty()) {
        std::ranges::sort(intersections, [](const intersection& a, const intersection& b) noexcept {
            return a.x < b.x;
        });
        int total_direction = 0;
        for (auto& isec : intersections) {
            total_direction += isec.direction;
            isec.direction = total_direction;
        }
    }
}

void scanline::set_intersections(std::vector<intersection> list) {
    intersections = std::move(list);
    preprocess();
}

int scanline::move_to(const double x) const noexcept {
    if (intersections.empty()) return -1;
    std::size_t index = last_index;
    if (x < intersections[index].x) {
        do {
            if (index == 0) {
                last_index = 0;
                return -1;
            }
            --index;
        } while (x < intersections[index].x);
    } else {
        while (index + 1 < intersections.size() && x >= intersections[index + 1].x) {
            ++index;
        }
    }
    last_index = index;
    return static_cast<int>(index);
}

int scanline::count_intersections(const double x) const noexcept {
    return move_to(x) + 1;
}

int scanline::sum_intersections(const double x) const noexcept {
    const int index = move_to(x);
    return index >= 0 ? intersections[static_cast<std::size_t>(index)].direction : 0;
}

bool scanline::filled(const double x, const fill_rule rule) const noexcept {
    return interpret_fill_rule(sum_intersections(x), rule);
}

// ---------------------------------------------------------------------------
// contour
// ---------------------------------------------------------------------------

void contour::expand_bounds(bounds& b) const noexcept {
    for (const auto& edge : edges) {
        msdf::expand_bounds(edge, b);
    }
}

void contour::expand_bounds_miters(bounds& b, const double border, const double miter_limit,
                                   const int polarity) const noexcept {
    if (edges.empty()) return;
    vec2 prev_dir = normalize(direction(edges.back(), 1.0), true);
    for (const auto& edge : edges) {
        const vec2 dir = normalize(direction(edge, 0.0), true) * -1.0;
        if (polarity * cross_product(prev_dir, dir) >= 0.0) {
            double miter_length = miter_limit;
            const double q = 0.5 * (1.0 - dot_product(prev_dir, dir));
            if (q > 0.0) {
                miter_length = std::min(1.0 / std::sqrt(q), miter_limit);
            }
            const point2 miter = point(edge, 0.0) + normalize(prev_dir + dir, true) * (border * miter_length);
            b.expand(miter);
        }
        prev_dir = normalize(direction(edge, 1.0), true);
    }
}

int contour::winding() const noexcept {
    if (edges.empty()) return 0;
    double total = 0.0;
    if (edges.size() == 1) {
        const point2 a = point(edges[0], 0.0);
        const point2 b = point(edges[0], 1.0 / 3.0);
        const point2 c = point(edges[0], 2.0 / 3.0);
        total += shoelace(a, b) + shoelace(b, c) + shoelace(c, a);
    } else if (edges.size() == 2) {
        const point2 a = point(edges[0], 0.0);
        const point2 b = point(edges[0], 0.5);
        const point2 c = point(edges[1], 0.0);
        const point2 d = point(edges[1], 0.5);
        total += shoelace(a, b) + shoelace(b, c) + shoelace(c, d) + shoelace(d, a);
    } else {
        point2 prev = point(edges.back(), 0.0);
        for (const auto& edge : edges) {
            const point2 cur = point(edge, 0.0);
            total += shoelace(prev, cur);
            prev = cur;
        }
    }
    return sign_of(total);
}

void contour::reverse() noexcept {
    std::ranges::reverse(edges);
    for (auto& edge : edges) {
        msdf::reverse(edge);
    }
}

// ---------------------------------------------------------------------------
// shape
// ---------------------------------------------------------------------------

bool shape::validate() const noexcept {
    for (const auto& c : contours) {
        if (!c.edges.empty()) {
            point2 corner = point(c.edges.back(), 1.0);
            for (const auto& edge : c.edges) {
                const point2 start = point(edge, 0.0);
                if (!eq_pt(start, corner)) return false;
                corner = point(edge, 1.0);
            }
        }
    }
    return true;
}

void shape::normalize() {
    for (auto& c : contours) {
        if (c.edges.size() == 1) {
            auto parts = split_in_thirds(c.edges[0]);
            c.edges.clear();
            c.edges.reserve(3);
            for (auto& part : parts) c.edges.push_back(std::move(part));
        } else if (!c.edges.empty()) {
            edge_segment* prev_edge = &c.edges.back();
            for (auto& edge : c.edges) {
                const vec2 prev_dir = msdf::normalize(direction(*prev_edge, 1.0));
                const vec2 cur_dir = msdf::normalize(direction(edge, 0.0));
                if (dot_product(prev_dir, cur_dir) < corner_dot_epsilon - 1.0) {
                    const double factor = deconverge_overshoot *
                        std::sqrt(1.0 - (corner_dot_epsilon - 1.0) * (corner_dot_epsilon - 1.0)) /
                        (corner_dot_epsilon - 1.0);
                    vec2 axis = msdf::normalize(cur_dir - prev_dir) * factor;
                    if (convergent_curve_ordering(*prev_edge, edge) < 0) {
                        axis = axis * -1.0;
                    }
                    deconverge_edge(*prev_edge, 1, orthogonal(axis, true));
                    deconverge_edge(edge, 0, orthogonal(axis, false));
                }
                prev_edge = &edge;
            }
        }
    }
}

void shape::expand_bounds(bounds& b) const noexcept {
    for (const auto& c : contours) {
        c.expand_bounds(b);
    }
}

void shape::expand_bounds_miters(bounds& b, const double border, const double miter_limit,
                                 const int polarity) const noexcept {
    for (const auto& c : contours) {
        c.expand_bounds_miters(b, border, miter_limit, polarity);
    }
}

bounds shape::get_bounds(const double border, const double miter_limit, const int polarity) const noexcept {
    bounds b{};
    expand_bounds(b);
    if (border > 0.0) {
        b.left -= border;
        b.bottom -= border;
        b.right += border;
        b.top += border;
        if (miter_limit > 0.0) {
            expand_bounds_miters(b, border, miter_limit, polarity);
        }
    }
    return b;
}

void shape::compute_scanline(scanline& line, const double y) const {
    std::vector<scanline::intersection> intersections;
    double x[3]{};
    int dy[3]{};
    for (const auto& c : contours) {
        for (const auto& edge : c.edges) {
            const int n = scanline_intersections(edge, x, dy, y);
            for (int i = 0; i < n; ++i) {
                intersections.push_back(scanline::intersection{x[i], dy[i]});
            }
        }
    }
    line.set_intersections(std::move(intersections));
}

std::size_t shape::edge_count() const noexcept {
    std::size_t total = 0;
    for (const auto& c : contours) {
        total += c.edges.size();
    }
    return total;
}

void shape::orient_contours() {
    struct contour_intersection {
        double x = 0.0;
        int direction = 0;
        std::size_t contour_index = 0;
    };

    const double ratio = 0.5 * (std::sqrt(5.0) - 1.0);
    std::vector<int> orientations(contours.size(), 0);
    std::vector<contour_intersection> intersections;

    for (std::size_t i = 0; i < contours.size(); ++i) {
        if (orientations[i] == 0 && !contours[i].edges.empty()) {
            const double y0 = point(contours[i].edges.front(), 0.0).y;
            double y1 = y0;
            for (const auto& edge : contours[i].edges) {
                if (y0 != y1) break;
                y1 = point(edge, 1.0).y;
            }
            for (const auto& edge : contours[i].edges) {
                if (y0 != y1) break;
                y1 = point(edge, ratio).y;
            }
            const double y = mix(y0, y1, ratio);

            double x[3]{};
            int dy[3]{};
            for (std::size_t j = 0; j < contours.size(); ++j) {
                for (const auto& edge : contours[j].edges) {
                    const int n = scanline_intersections(edge, x, dy, y);
                    for (int k = 0; k < n; ++k) {
                        intersections.push_back(contour_intersection{x[k], dy[k], j});
                    }
                }
            }

            if (!intersections.empty()) {
                std::ranges::sort(intersections, [](const contour_intersection& a, const contour_intersection& b) noexcept {
                    return a.x < b.x;
                });
                for (std::size_t j = 1; j < intersections.size(); ++j) {
                    if (intersections[j].x == intersections[j - 1].x) {
                        intersections[j].direction = 0;
                        intersections[j - 1].direction = 0;
                    }
                }
                for (std::size_t j = 0; j < intersections.size(); ++j) {
                    if (intersections[j].direction != 0) {
                        const int bit = (static_cast<int>(j & 1u)) ^ static_cast<int>(intersections[j].direction > 0);
                        orientations[intersections[j].contour_index] += 2 * bit - 1;
                    }
                }
                intersections.clear();
            }
        }
    }

    for (std::size_t i = 0; i < contours.size(); ++i) {
        if (orientations[i] < 0) {
            contours[i].reverse();
        }
    }
}

} // namespace mo_yanxi::msdf
