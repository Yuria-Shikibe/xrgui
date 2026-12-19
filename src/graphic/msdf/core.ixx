module;

#include <cmath>
#include <cstdint>

export module mo_yanxi.msdf.core;

export import mo_yanxi.math.vector2;
import std;

namespace mo_yanxi::msdf {

export using vec2 = math::vector2<double>;
export using point2 = vec2;

export constexpr inline double default_min_deviation_ratio = 1.11111111111111111;
export constexpr inline double default_min_improve_ratio = 1.11111111111111111;
export constexpr inline double corner_dot_epsilon = 0.000001;
export constexpr inline double deconverge_overshoot = 1.11111111111111111;
export constexpr inline double large_distance = 1e240;
export constexpr inline int cubic_search_starts = 4;
export constexpr inline int cubic_search_steps = 4;
export constexpr inline int edge_length_precision = 4;

export [[nodiscard]] constexpr int sign_of(const double n) noexcept {
    return (0.0 < n) - (n < 0.0);
}

export [[nodiscard]] constexpr int non_zero_sign(const double n) noexcept {
    return 2 * static_cast<int>(n > 0.0) - 1;
}

export [[nodiscard]] constexpr double median(const double a, const double b, const double c) noexcept {
    return std::max(std::min(a, b), std::min(std::max(a, b), c));
}

export [[nodiscard]] constexpr double mix(const double a, const double b, const double weight) noexcept {
    return (1.0 - weight) * a + weight * b;
}

export [[nodiscard]] constexpr vec2 mix(const vec2 a, const vec2 b, const double weight) noexcept {
    return vec2{(1.0 - weight) * a.x + weight * b.x, (1.0 - weight) * a.y + weight * b.y};
}

export [[nodiscard]] constexpr double dot_product(const vec2 a, const vec2 b) noexcept {
    return a.x * b.x + a.y * b.y;
}

export [[nodiscard]] constexpr double cross_product(const vec2 a, const vec2 b) noexcept {
    return a.x * b.y - a.y * b.x;
}

export [[nodiscard]] constexpr double squared_length(const vec2 v) noexcept {
    return v.x * v.x + v.y * v.y;
}

export [[nodiscard]] inline double length(const vec2 v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y);
}

export [[nodiscard]] constexpr bool is_zero(const vec2 v) noexcept {
    return v.x == 0.0 && v.y == 0.0;
}

export [[nodiscard]] inline vec2 normalize(const vec2 v, const bool allow_zero = false) noexcept {
    if (const double len = length(v); len != 0.0) {
        return vec2{v.x / len, v.y / len};
    }
    return vec2{0.0, allow_zero ? 0.0 : 1.0};
}

export [[nodiscard]] constexpr vec2 orthogonal(const vec2 v, const bool polarity = true) noexcept {
    return polarity ? vec2{-v.y, v.x} : vec2{v.y, -v.x};
}

export [[nodiscard]] inline vec2 orthonormal(const vec2 v, const bool polarity = true, const bool allow_zero = false) noexcept {
    if (const double len = length(v); len != 0.0) {
        return polarity ? vec2{-v.y / len, v.x / len} : vec2{v.y / len, -v.x / len};
    }
    return polarity ? vec2{0.0, allow_zero ? 0.0 : 1.0} : vec2{0.0, allow_zero ? 0.0 : -1.0};
}

export enum class edge_color : std::uint8_t {
    black = 0,
    red = 1,
    green = 2,
    yellow = 3,
    blue = 4,
    magenta = 5,
    cyan = 6,
    white = 7,
};

export [[nodiscard]] constexpr edge_color operator|(const edge_color a, const edge_color b) noexcept {
    return static_cast<edge_color>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
}

export [[nodiscard]] constexpr edge_color operator&(const edge_color a, const edge_color b) noexcept {
    return static_cast<edge_color>(static_cast<std::uint8_t>(a) & static_cast<std::uint8_t>(b));
}

export [[nodiscard]] constexpr edge_color operator^(const edge_color a, const edge_color b) noexcept {
    return static_cast<edge_color>(static_cast<std::uint8_t>(a) ^ static_cast<std::uint8_t>(b));
}

export [[nodiscard]] constexpr bool has_channel(const edge_color color, const edge_color channel) noexcept {
    return (static_cast<std::uint8_t>(color) & static_cast<std::uint8_t>(channel)) != 0u;
}

export enum class y_axis_orientation : std::uint8_t {
    upward = 0,
    downward = 1,
};

export enum class fill_rule : std::uint8_t {
    non_zero = 0,
    odd = 1,
    positive = 2,
    negative = 3,
};

export [[nodiscard]] constexpr bool interpret_fill_rule(const int intersections, const fill_rule rule) noexcept {
    switch (rule) {
        case fill_rule::non_zero: return intersections != 0;
        case fill_rule::odd: return (intersections & 1) != 0;
        case fill_rule::positive: return intersections > 0;
        case fill_rule::negative: return intersections < 0;
    }
    return false;
}

export enum class field_mode : std::uint8_t {
    sdf = 0,
    psdf = 1,
    msdf = 2,
    mtsdf = 3,
};

export enum class error_correction_mode : std::uint8_t {
    disabled = 0,
    indiscriminate = 1,
    edge_priority = 2,
    edge_only = 3,
};

export enum class distance_check_mode : std::uint8_t {
    none = 0,
    at_edge = 1,
    always = 2,
};

export struct error_correction_config {
    error_correction_mode mode = error_correction_mode::edge_priority;
    distance_check_mode distance_check = distance_check_mode::at_edge;
    double min_deviation_ratio = default_min_deviation_ratio;
    double min_improve_ratio = default_min_improve_ratio;
};

export struct generator_config {
    bool overlap_support = true;
    error_correction_config error_correction{};
};

export struct signed_distance {
    double distance = -large_distance;
    double dot = 0.0;

    [[nodiscard]] constexpr bool operator<(const signed_distance other) const noexcept {
        return std::abs(distance) < std::abs(other.distance) ||
               (std::abs(distance) == std::abs(other.distance) && dot < other.dot);
    }

    [[nodiscard]] constexpr bool operator>(const signed_distance other) const noexcept {
        return std::abs(distance) > std::abs(other.distance) ||
               (std::abs(distance) == std::abs(other.distance) && dot > other.dot);
    }

    [[nodiscard]] constexpr bool operator<=(const signed_distance other) const noexcept {
        return std::abs(distance) < std::abs(other.distance) ||
               (std::abs(distance) == std::abs(other.distance) && dot <= other.dot);
    }

    [[nodiscard]] constexpr bool operator>=(const signed_distance other) const noexcept {
        return std::abs(distance) > std::abs(other.distance) ||
               (std::abs(distance) == std::abs(other.distance) && dot >= other.dot);
    }
};

export struct bounds {
    double left = large_distance;
    double bottom = large_distance;
    double right = -large_distance;
    double top = -large_distance;

    constexpr void expand(const point2 p) noexcept {
        if (p.x < left) left = p.x;
        if (p.y < bottom) bottom = p.y;
        if (p.x > right) right = p.x;
        if (p.y > top) top = p.y;
    }
};

export struct range {
    double lower = 0.0;
    double upper = 0.0;

    [[nodiscard]] constexpr range() noexcept = default;
    [[nodiscard]] constexpr explicit range(const double symmetrical_width) noexcept
        : lower(-0.5 * symmetrical_width), upper(0.5 * symmetrical_width) {}
    [[nodiscard]] constexpr range(const double lower_bound, const double upper_bound) noexcept
        : lower(lower_bound), upper(upper_bound) {}

    [[nodiscard]] constexpr range& operator*=(const double factor) noexcept {
        lower *= factor;
        upper *= factor;
        return *this;
    }

    [[nodiscard]] constexpr range& operator/=(const double divisor) noexcept {
        lower /= divisor;
        upper /= divisor;
        return *this;
    }

    [[nodiscard]] friend constexpr range operator*(const range r, const double factor) noexcept {
        return range{r.lower * factor, r.upper * factor};
    }

    [[nodiscard]] friend constexpr range operator/(const range r, const double divisor) noexcept {
        return range{r.lower / divisor, r.upper / divisor};
    }
};

export struct projection {
    vec2 scale{1.0, 1.0};
    vec2 translate{0.0, 0.0};

    [[nodiscard]] constexpr point2 project(const point2 coord) const noexcept {
        return vec2{scale.x * (coord.x + translate.x), scale.y * (coord.y + translate.y)};
    }

    [[nodiscard]] constexpr point2 unproject(const point2 coord) const noexcept {
        return vec2{coord.x / scale.x - translate.x, coord.y / scale.y - translate.y};
    }

    [[nodiscard]] constexpr vec2 project_vector(const vec2 vector) const noexcept {
        return vec2{scale.x * vector.x, scale.y * vector.y};
    }

    [[nodiscard]] constexpr vec2 unproject_vector(const vec2 vector) const noexcept {
        return vec2{vector.x / scale.x, vector.y / scale.y};
    }

    [[nodiscard]] constexpr double project_x(const double x) const noexcept {
        return scale.x * (x + translate.x);
    }

    [[nodiscard]] constexpr double project_y(const double y) const noexcept {
        return scale.y * (y + translate.y);
    }

    [[nodiscard]] constexpr double unproject_x(const double x) const noexcept {
        return x / scale.x - translate.x;
    }

    [[nodiscard]] constexpr double unproject_y(const double y) const noexcept {
        return y / scale.y - translate.y;
    }
};

export struct distance_mapping {
    double scale = 1.0;
    double translate = 0.0;

    [[nodiscard]] constexpr distance_mapping() noexcept = default;
    [[nodiscard]] constexpr explicit distance_mapping(const range r) noexcept
        : scale(1.0 / (r.upper - r.lower)), translate(-r.lower) {}
    [[nodiscard]] constexpr distance_mapping(const double s, const double t) noexcept
        : scale(s), translate(t) {}

    [[nodiscard]] constexpr double operator()(const double d) const noexcept {
        return scale * (d + translate);
    }

    [[nodiscard]] constexpr double map_delta(const double d) const noexcept {
        return scale * d;
    }

    [[nodiscard]] constexpr distance_mapping inverse() const noexcept {
        return distance_mapping{1.0 / scale, -scale * translate};
    }
};

export struct sdf_transformation {
    projection proj{};
    distance_mapping mapping{};

    [[nodiscard]] constexpr sdf_transformation() noexcept = default;
    [[nodiscard]] constexpr sdf_transformation(const projection p, const distance_mapping m) noexcept
        : proj(p), mapping(m) {}
    [[nodiscard]] constexpr sdf_transformation(const projection p, const range r) noexcept
        : proj(p), mapping(r) {}
};

export struct polynomial_roots {
    std::array<double, 3> values{};
    int count = 0; // -1 indicates infinitely many solutions (0 == 0)
};

export [[nodiscard]] inline polynomial_roots solve_quadratic(const double a, const double b, const double c) noexcept {
    polynomial_roots result{};
    if (a == 0.0 || std::abs(b) > 1e12 * std::abs(a)) {
        if (b == 0.0) {
            result.count = (c == 0.0) ? -1 : 0;
            return result;
        }
        result.values[0] = -c / b;
        result.count = 1;
        return result;
    }
    const double dscr = b * b - 4.0 * a * c;
    if (dscr > 0.0) {
        const double root = std::sqrt(dscr);
        result.values[0] = (-b + root) / (2.0 * a);
        result.values[1] = (-b - root) / (2.0 * a);
        result.count = 2;
    } else if (dscr == 0.0) {
        result.values[0] = -b / (2.0 * a);
        result.count = 1;
    }
    return result;
}

export [[nodiscard]] inline polynomial_roots solve_cubic_normed(double a, const double b, const double c) noexcept {
    polynomial_roots result{};
    const double a2 = a * a;
    double q = (1.0 / 9.0) * (a2 - 3.0 * b);
    const double r = (1.0 / 54.0) * (a * (2.0 * a2 - 9.0 * b) + 27.0 * c);
    const double r2 = r * r;
    const double q3 = q * q * q;
    a *= (1.0 / 3.0);
    if (r2 < q3) {
        double t = r / std::sqrt(q3);
        t = std::clamp(t, -1.0, 1.0);
        t = std::acos(t);
        q = -2.0 * std::sqrt(q);
        result.values[0] = q * std::cos((1.0 / 3.0) * t) - a;
        result.values[1] = q * std::cos((1.0 / 3.0) * (t + 2.0 * std::numbers::pi)) - a;
        result.values[2] = q * std::cos((1.0 / 3.0) * (t - 2.0 * std::numbers::pi)) - a;
        result.count = 3;
    } else {
        const double u = (r < 0.0 ? 1.0 : -1.0) * std::pow(std::abs(r) + std::sqrt(r2 - q3), 1.0 / 3.0);
        const double v = (u == 0.0) ? 0.0 : q / u;
        result.values[0] = (u + v) - a;
        if (u == v || std::abs(u - v) < 1e-12 * std::abs(u + v)) {
            result.values[1] = -0.5 * (u + v) - a;
            result.count = 2;
        } else {
            result.count = 1;
        }
    }
    return result;
}

export [[nodiscard]] inline polynomial_roots solve_cubic(const double a, const double b, const double c, const double d) noexcept {
    if (a != 0.0) {
        const double bn = b / a;
        if (std::abs(bn) < 1e6) {
            return solve_cubic_normed(bn, c / a, d / a);
        }
    }
    return solve_quadratic(b, c, d);
}

} // namespace mo_yanxi::msdf
