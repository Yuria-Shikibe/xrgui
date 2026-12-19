module;

#include <cstdint>

export module mo_yanxi.msdf.geometry;

export import mo_yanxi.msdf.core;
import std;

namespace mo_yanxi::msdf {

export struct linear_segment {
    static constexpr std::uint32_t edge_type = 1;

    std::array<point2, 2> p{};
    edge_color color = edge_color::white;

    [[nodiscard]] constexpr linear_segment() noexcept = default;
    [[nodiscard]] constexpr linear_segment(const point2 p0, const point2 p1, const edge_color c = edge_color::white) noexcept
        : p{p0, p1}, color(c) {}

    [[nodiscard]] constexpr point2 point(const double param) const noexcept {
        return mix(p[0], p[1], param);
    }

    [[nodiscard]] constexpr vec2 direction(double) const noexcept {
        return p[1] - p[0];
    }

    [[nodiscard]] constexpr vec2 direction_change(double) const noexcept {
        return vec2{0.0, 0.0};
    }

    [[nodiscard]] double arc_length() const noexcept;
    [[nodiscard]] signed_distance signed_distance_to(point2 origin, double& param) const noexcept;
    [[nodiscard]] int scanline_intersections(double x[3], int dy[3], double y) const noexcept;
    void expand_bounds(bounds& b) const noexcept;
    void reverse() noexcept;
    void move_start_point(point2 to) noexcept;
    void move_end_point(point2 to) noexcept;
    [[nodiscard]] std::array<linear_segment, 3> split_in_thirds() const noexcept;
};

export struct cubic_segment;

export struct quadratic_segment {
    static constexpr std::uint32_t edge_type = 2;

    std::array<point2, 3> p{};
    edge_color color = edge_color::white;

    [[nodiscard]] constexpr quadratic_segment() noexcept = default;
    [[nodiscard]] constexpr quadratic_segment(const point2 p0, const point2 p1, const point2 p2,
                                              const edge_color c = edge_color::white) noexcept
        : p{p0, p1, p2}, color(c) {}

    [[nodiscard]] constexpr point2 point(const double param) const noexcept {
        return mix(mix(p[0], p[1], param), mix(p[1], p[2], param), param);
    }

    [[nodiscard]] constexpr vec2 direction(const double param) const noexcept {
        const vec2 tangent = mix(p[1] - p[0], p[2] - p[1], param);
        if (is_zero(tangent)) return p[2] - p[0];
        return tangent;
    }

    [[nodiscard]] constexpr vec2 direction_change(double) const noexcept {
        return (p[2] - p[1]) - (p[1] - p[0]);
    }

    [[nodiscard]] double arc_length() const noexcept;
    [[nodiscard]] signed_distance signed_distance_to(point2 origin, double& param) const noexcept;
    [[nodiscard]] int scanline_intersections(double x[3], int dy[3], double y) const noexcept;
    void expand_bounds(bounds& b) const noexcept;
    void reverse() noexcept;
    void move_start_point(point2 to) noexcept;
    void move_end_point(point2 to) noexcept;
    [[nodiscard]] std::array<quadratic_segment, 3> split_in_thirds() const noexcept;
    [[nodiscard]] cubic_segment convert_to_cubic() const noexcept;
};

export struct cubic_segment {
    static constexpr std::uint32_t edge_type = 3;

    std::array<point2, 4> p{};
    edge_color color = edge_color::white;

    [[nodiscard]] constexpr cubic_segment() noexcept = default;
    [[nodiscard]] constexpr cubic_segment(const point2 p0, const point2 p1, const point2 p2, const point2 p3,
                                          const edge_color c = edge_color::white) noexcept
        : p{p0, p1, p2, p3}, color(c) {}

    [[nodiscard]] constexpr point2 point(const double param) const noexcept {
        const vec2 p12 = mix(p[1], p[2], param);
        return mix(mix(mix(p[0], p[1], param), p12, param), mix(p12, mix(p[2], p[3], param), param), param);
    }

    [[nodiscard]] constexpr vec2 direction(const double param) const noexcept {
        const vec2 tangent = mix(mix(p[1] - p[0], p[2] - p[1], param), mix(p[2] - p[1], p[3] - p[2], param), param);
        if (is_zero(tangent)) {
            if (param == 0.0) return p[2] - p[0];
            if (param == 1.0) return p[3] - p[1];
        }
        return tangent;
    }

    [[nodiscard]] constexpr vec2 direction_change(const double param) const noexcept {
        return mix((p[2] - p[1]) - (p[1] - p[0]), (p[3] - p[2]) - (p[2] - p[1]), param);
    }

    [[nodiscard]] signed_distance signed_distance_to(point2 origin, double& param) const noexcept;
    [[nodiscard]] int scanline_intersections(double x[3], int dy[3], double y) const noexcept;
    void expand_bounds(bounds& b) const noexcept;
    void reverse() noexcept;
    void move_start_point(point2 to) noexcept;
    void move_end_point(point2 to) noexcept;
    [[nodiscard]] std::array<cubic_segment, 3> split_in_thirds() const noexcept;
};

export using edge_segment = std::variant<linear_segment, quadratic_segment, cubic_segment>;

export [[nodiscard]] constexpr edge_segment make_edge(const point2 p0, const point2 p1,
                                                      const edge_color color = edge_color::white) noexcept {
    return linear_segment{p0, p1, color};
}

export [[nodiscard]] constexpr edge_segment make_edge(const point2 p0, const point2 p1, const point2 p2,
                                                      const edge_color color = edge_color::white) noexcept {
    if (cross_product(p1 - p0, p2 - p1) == 0.0) {
        return linear_segment{p0, p2, color};
    }
    return quadratic_segment{p0, p1, p2, color};
}

export [[nodiscard]] constexpr edge_segment make_edge(const point2 p0, const point2 p1, const point2 p2, const point2 p3,
                                                      const edge_color color = edge_color::white) noexcept {
    const vec2 p12 = p2 - p1;
    if (cross_product(p1 - p0, p12) == 0.0 && cross_product(p12, p3 - p2) == 0.0) {
        return linear_segment{p0, p3, color};
    }
    const point2 q1 = p1 * 1.5 - p0 * 0.5;
    const point2 q2 = p2 * 1.5 - p3 * 0.5;
    if (q1.x == q2.x && q1.y == q2.y) {
        return quadratic_segment{p0, q1, p3, color};
    }
    return cubic_segment{p0, p1, p2, p3, color};
}

export [[nodiscard]] constexpr edge_color color_of(const edge_segment& edge) noexcept {
    return std::visit([](const auto& seg) noexcept { return seg.color; }, edge);
}

export constexpr void set_color(edge_segment& edge, const edge_color color) noexcept {
    std::visit([color](auto& seg) noexcept { seg.color = color; }, edge);
}

export [[nodiscard]] constexpr std::uint32_t type_of(const edge_segment& edge) noexcept {
    return std::visit([]<class T>(const T&) noexcept { return T::edge_type; }, edge);
}

export [[nodiscard]] constexpr point2 point(const edge_segment& edge, const double param) noexcept {
    return std::visit([param](const auto& seg) noexcept { return seg.point(param); }, edge);
}

export [[nodiscard]] constexpr vec2 direction(const edge_segment& edge, const double param) noexcept {
    return std::visit([param](const auto& seg) noexcept { return seg.direction(param); }, edge);
}

export [[nodiscard]] constexpr vec2 direction_change(const edge_segment& edge, const double param) noexcept {
    return std::visit([param](const auto& seg) noexcept { return seg.direction_change(param); }, edge);
}

export [[nodiscard]] inline signed_distance signed_distance_to(const edge_segment& edge, const point2 origin,
                                                               double& param) noexcept {
    return std::visit([origin, &param](const auto& seg) noexcept { return seg.signed_distance_to(origin, param); }, edge);
}

export [[nodiscard]] inline int scanline_intersections(const edge_segment& edge, double x[3], int dy[3],
                                                       const double y) noexcept {
    return std::visit([x, dy, y](const auto& seg) noexcept { return seg.scanline_intersections(x, dy, y); }, edge);
}

export inline void expand_bounds(const edge_segment& edge, bounds& b) noexcept {
    std::visit([&b](const auto& seg) noexcept { seg.expand_bounds(b); }, edge);
}

export inline void reverse(edge_segment& edge) noexcept {
    std::visit([](auto& seg) noexcept { seg.reverse(); }, edge);
}

export inline void move_start_point(edge_segment& edge, const point2 to) noexcept {
    std::visit([to](auto& seg) noexcept { seg.move_start_point(to); }, edge);
}

export inline void move_end_point(edge_segment& edge, const point2 to) noexcept {
    std::visit([to](auto& seg) noexcept { seg.move_end_point(to); }, edge);
}

export [[nodiscard]] inline std::array<edge_segment, 3> split_in_thirds(const edge_segment& edge) noexcept {
    return std::visit(
        [](const auto& seg) noexcept -> std::array<edge_segment, 3> {
            auto parts = seg.split_in_thirds();
            return {edge_segment{parts[0]}, edge_segment{parts[1]}, edge_segment{parts[2]}};
        },
        edge);
}

export [[nodiscard]] int convergent_curve_ordering(const edge_segment& a, const edge_segment& b) noexcept;

export struct scanline {
    struct intersection {
        double x = 0.0;
        int direction = 0;
    };

    std::vector<intersection> intersections{};
    mutable std::size_t last_index = 0;

    void set_intersections(std::vector<intersection> list);
    [[nodiscard]] int count_intersections(double x) const noexcept;
    [[nodiscard]] int sum_intersections(double x) const noexcept;
    [[nodiscard]] bool filled(double x, fill_rule rule = fill_rule::non_zero) const noexcept;

private:
    void preprocess();
    [[nodiscard]] int move_to(double x) const noexcept;
};

export struct contour {
    std::vector<edge_segment> edges{};

    edge_segment& add_edge(const edge_segment& edge) {
        return edges.emplace_back(edge);
    }

    edge_segment& add_edge(edge_segment&& edge) {
        return edges.emplace_back(std::move(edge));
    }

    template <class... Args>
        requires requires(Args&&... args) { make_edge(std::forward<Args>(args)...); }
    edge_segment& add_edge(Args&&... args) {
        return edges.emplace_back(make_edge(std::forward<Args>(args)...));
    }

    void expand_bounds(bounds& b) const noexcept;
    void expand_bounds_miters(bounds& b, double border, double miter_limit, int polarity) const noexcept;
    [[nodiscard]] int winding() const noexcept;
    void reverse() noexcept;
};

export struct shape {
    std::vector<contour> contours{};
    y_axis_orientation y_orientation = y_axis_orientation::upward;

    contour& add_contour() {
        return contours.emplace_back();
    }

    contour& add_contour(const contour& c) {
        return contours.emplace_back(c);
    }

    contour& add_contour(contour&& c) {
        return contours.emplace_back(std::move(c));
    }

    [[nodiscard]] bool validate() const noexcept;
    void normalize();
    void expand_bounds(bounds& b) const noexcept;
    void expand_bounds_miters(bounds& b, double border, double miter_limit, int polarity) const noexcept;
    [[nodiscard]] bounds get_bounds(double border = 0.0, double miter_limit = 0.0, int polarity = 0) const noexcept;
    void compute_scanline(scanline& line, double y) const;
    [[nodiscard]] std::size_t edge_count() const noexcept;
    void orient_contours();
};

} // namespace mo_yanxi::msdf
