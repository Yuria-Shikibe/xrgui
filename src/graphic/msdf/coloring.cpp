module;

#include <cmath>
#include <cstdint>
#include <cstring>

module mo_yanxi.msdf.coloring;

import std;

namespace mo_yanxi::msdf {

namespace {

constexpr int max_recolor_steps = 16;
constexpr int edge_distance_precision = 16;

[[nodiscard]] int symmetrical_trichotomy(const int position, const int n) noexcept {
    return static_cast<int>(3.0 + 2.875 * position / (n - 1) - 1.4375 + 0.5) - 3;
}

[[nodiscard]] bool is_corner(const vec2 a_dir, const vec2 b_dir, const double cross_threshold) noexcept {
    return dot_product(a_dir, b_dir) <= 0.0 || std::abs(cross_product(a_dir, b_dir)) > cross_threshold;
}

[[nodiscard]] double estimate_edge_length(const edge_segment& edge) noexcept {
    double len = 0.0;
    point2 prev = point(edge, 0.0);
    for (int i = 1; i <= edge_length_precision; ++i) {
        const point2 cur = point(edge, static_cast<double>(i) / edge_length_precision);
        len += length(cur - prev);
        prev = cur;
    }
    return len;
}

[[nodiscard]] int seed_extract_2(std::uint64_t& seed) noexcept {
    const int v = static_cast<int>(seed & 1u);
    seed >>= 1u;
    return v;
}

[[nodiscard]] int seed_extract_3(std::uint64_t& seed) noexcept {
    const int v = static_cast<int>(seed % 3u);
    seed /= 3u;
    return v;
}

[[nodiscard]] edge_color init_color(std::uint64_t& seed) noexcept {
    static constexpr std::array<edge_color, 3> colors{edge_color::cyan, edge_color::magenta, edge_color::yellow};
    return colors[static_cast<std::size_t>(seed_extract_3(seed))];
}

void switch_color(edge_color& color, std::uint64_t& seed) noexcept {
    const int shifted = static_cast<int>(color) << (1 + seed_extract_2(seed));
    color = static_cast<edge_color>((shifted | (shifted >> 3)) & static_cast<int>(edge_color::white));
}

void switch_color(edge_color& color, std::uint64_t& seed, const edge_color banned) noexcept {
    const edge_color combined = color & banned;
    if (combined == edge_color::red || combined == edge_color::green || combined == edge_color::blue) {
        color = combined ^ edge_color::white;
    } else {
        switch_color(color, seed);
    }
}

void color_teardrop_split(contour& c, const int corner, const std::array<edge_color, 3>& colors) {
    std::array<edge_segment, 6> parts{};
    const auto first = split_in_thirds(c.edges[0]);
    const int base0 = 3 * corner;
    parts[static_cast<std::size_t>(base0 + 0)] = first[0];
    parts[static_cast<std::size_t>(base0 + 1)] = first[1];
    parts[static_cast<std::size_t>(base0 + 2)] = first[2];

    const std::size_t count = c.edges.size() >= 2 ? 6 : 3;
    if (c.edges.size() >= 2) {
        const auto second = split_in_thirds(c.edges[1]);
        const int base1 = 3 - 3 * corner;
        parts[static_cast<std::size_t>(base1 + 0)] = second[0];
        parts[static_cast<std::size_t>(base1 + 1)] = second[1];
        parts[static_cast<std::size_t>(base1 + 2)] = second[2];
        set_color(parts[0], colors[0]);
        set_color(parts[1], colors[0]);
        set_color(parts[2], colors[1]);
        set_color(parts[3], colors[1]);
        set_color(parts[4], colors[2]);
        set_color(parts[5], colors[2]);
    } else {
        set_color(parts[0], colors[0]);
        set_color(parts[1], colors[1]);
        set_color(parts[2], colors[2]);
    }

    c.edges.clear();
    c.edges.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        c.edges.push_back(std::move(parts[i]));
    }
}

[[nodiscard]] bool eq_pt(const point2 a, const point2 b) noexcept {
    return a.x == b.x && a.y == b.y;
}

[[nodiscard]] double edge_to_edge_distance(const edge_segment& a, const edge_segment& b, const int precision) noexcept {
    const point2 a0 = point(a, 0.0);
    const point2 a1 = point(a, 1.0);
    const point2 b0 = point(b, 0.0);
    const point2 b1 = point(b, 1.0);
    if (eq_pt(a0, b0) || eq_pt(a0, b1) || eq_pt(a1, b0) || eq_pt(a1, b1)) return 0.0;

    const double inv_p = 1.0 / precision;
    double min_dist = length(b0 - a0);
    for (int i = 0; i <= precision; ++i) {
        double param = inv_p * i;
        const double d = std::abs(signed_distance_to(a, point(b, param), param).distance);
        min_dist = std::min(min_dist, d);
    }
    for (int i = 0; i <= precision; ++i) {
        double param = inv_p * i;
        const double d = std::abs(signed_distance_to(b, point(a, param), param).distance);
        min_dist = std::min(min_dist, d);
    }
    return min_dist;
}

struct edge_ref {
    std::size_t contour_idx = 0;
    std::size_t edge_idx = 0;
};

[[nodiscard]] double spline_to_spline_distance(const shape& s, const std::vector<edge_ref>& refs,
                                               const int a_start, const int a_end,
                                               const int b_start, const int b_end, const int precision) noexcept {
    double min_dist = std::numeric_limits<double>::max();
    for (int ai = a_start; ai < a_end; ++ai) {
        const auto& ea = s.contours[refs[static_cast<std::size_t>(ai)].contour_idx]
                             .edges[refs[static_cast<std::size_t>(ai)].edge_idx];
        for (int bi = b_start; bi < b_end && min_dist > 0.0; ++bi) {
            const auto& eb = s.contours[refs[static_cast<std::size_t>(bi)].contour_idx]
                                 .edges[refs[static_cast<std::size_t>(bi)].edge_idx];
            min_dist = std::min(min_dist, edge_to_edge_distance(ea, eb, precision));
        }
    }
    return min_dist;
}

void color_second_degree_graph(int* coloring, const int* edge_matrix, const int vertex_count, std::uint64_t seed) noexcept {
    for (int i = 0; i < vertex_count; ++i) {
        int possible_colors = 7;
        for (int j = 0; j < i; ++j) {
            if (edge_matrix[i * vertex_count + j]) {
                possible_colors &= ~(1 << coloring[j]);
            }
        }
        int color = 0;
        switch (possible_colors) {
            case 1: color = 0; break;
            case 2: color = 1; break;
            case 3: color = seed_extract_2(seed); break;
            case 4: color = 2; break;
            case 5: color = static_cast<int>(!seed_extract_2(seed)) << 1; break;
            case 6: color = seed_extract_2(seed) + 1; break;
            case 7: color = (seed_extract_3(seed) + i) % 3; break;
            default: break;
        }
        coloring[i] = color;
    }
}

[[nodiscard]] int vertex_possible_colors(const int* coloring, const int* edge_row, const int vertex_count) noexcept {
    int used_colors = 0;
    for (int i = 0; i < vertex_count; ++i) {
        if (edge_row[i] && coloring[i] >= 0) {
            used_colors |= 1 << coloring[i];
        }
    }
    return 7 & ~used_colors;
}

void uncolor_same_neighbors(std::queue<int>& uncolored, int* coloring, const int* edge_matrix,
                            const int vertex, const int vertex_count) {
    const int* row = edge_matrix + vertex * vertex_count;
    for (int i = vertex + 1; i < vertex_count; ++i) {
        if (row[i] && coloring[i] == coloring[vertex]) {
            coloring[i] = -1;
            uncolored.push(i);
        }
    }
    for (int i = 0; i < vertex; ++i) {
        if (row[i] && coloring[i] == coloring[vertex]) {
            coloring[i] = -1;
            uncolored.push(i);
        }
    }
}

bool try_add_edge(int* coloring, int* edge_matrix, const int vertex_count,
                  const int vertex_a, const int vertex_b, int* coloring_buffer) {
    static constexpr std::array<int, 8> first_possible_color{-1, 0, 1, 0, 2, 2, 1, 0};
    edge_matrix[vertex_a * vertex_count + vertex_b] = 1;
    edge_matrix[vertex_b * vertex_count + vertex_a] = 1;
    if (coloring[vertex_a] != coloring[vertex_b]) return true;

    const int b_possible = vertex_possible_colors(coloring, edge_matrix + vertex_b * vertex_count, vertex_count);
    if (b_possible) {
        coloring[vertex_b] = first_possible_color[static_cast<std::size_t>(b_possible)];
        return true;
    }

    std::memcpy(coloring_buffer, coloring, sizeof(int) * static_cast<std::size_t>(vertex_count));
    std::queue<int> uncolored;
    {
        int* buf = coloring_buffer;
        buf[vertex_b] = first_possible_color[static_cast<std::size_t>(7 & ~(1 << buf[vertex_a]))];
        uncolor_same_neighbors(uncolored, buf, edge_matrix, vertex_b, vertex_count);
        int step = 0;
        while (!uncolored.empty() && step < max_recolor_steps) {
            const int i = uncolored.front();
            uncolored.pop();
            const int possible = vertex_possible_colors(buf, edge_matrix + i * vertex_count, vertex_count);
            if (possible) {
                buf[i] = first_possible_color[static_cast<std::size_t>(possible)];
                continue;
            }
            do {
                buf[i] = step++ % 3;
            } while (edge_matrix[i * vertex_count + vertex_a] && buf[i] == buf[vertex_a]);
            uncolor_same_neighbors(uncolored, buf, edge_matrix, i, vertex_count);
        }
    }

    if (!uncolored.empty()) {
        edge_matrix[vertex_a * vertex_count + vertex_b] = 0;
        edge_matrix[vertex_b * vertex_count + vertex_a] = 0;
        return false;
    }
    std::memcpy(coloring, coloring_buffer, sizeof(int) * static_cast<std::size_t>(vertex_count));
    return true;
}

} // namespace

void edge_coloring_simple(shape& s, const double angle_threshold, std::uint64_t seed) {
    const double cross_threshold = std::sin(angle_threshold);
    edge_color color = init_color(seed);
    std::vector<int> corners;

    for (auto& c : s.contours) {
        if (c.edges.empty()) continue;

        corners.clear();
        vec2 prev_dir = direction(c.edges.back(), 1.0);
        for (int index = 0; index < static_cast<int>(c.edges.size()); ++index) {
            const auto& edge = c.edges[static_cast<std::size_t>(index)];
            if (is_corner(normalize(prev_dir), normalize(direction(edge, 0.0)), cross_threshold)) {
                corners.push_back(index);
            }
            prev_dir = direction(edge, 1.0);
        }

        if (corners.empty()) {
            switch_color(color, seed);
            for (auto& edge : c.edges) set_color(edge, color);
        } else if (corners.size() == 1) {
            std::array<edge_color, 3> colors{};
            switch_color(color, seed);
            colors[0] = color;
            colors[1] = edge_color::white;
            switch_color(color, seed);
            colors[2] = color;

            const int corner = corners[0];
            if (c.edges.size() >= 3) {
                const int m = static_cast<int>(c.edges.size());
                for (int i = 0; i < m; ++i) {
                    set_color(c.edges[static_cast<std::size_t>((corner + i) % m)],
                              colors[static_cast<std::size_t>(1 + symmetrical_trichotomy(i, m))]);
                }
            } else {
                color_teardrop_split(c, corner, colors);
            }
        } else {
            const int corner_count = static_cast<int>(corners.size());
            int spline = 0;
            const int start = corners[0];
            const int m = static_cast<int>(c.edges.size());
            switch_color(color, seed);
            const edge_color initial_color = color;
            for (int i = 0; i < m; ++i) {
                const int index = (start + i) % m;
                if (spline + 1 < corner_count && corners[static_cast<std::size_t>(spline + 1)] == index) {
                    ++spline;
                    const edge_color banned = (spline == corner_count - 1) ? initial_color : edge_color::black;
                    switch_color(color, seed, banned);
                }
                set_color(c.edges[static_cast<std::size_t>(index)], color);
            }
        }
    }
}

void edge_coloring_ink_trap(shape& s, const double angle_threshold, std::uint64_t seed) {
    struct ink_trap_corner {
        int index = 0;
        double prev_edge_length = 0.0;
        bool minor = false;
        edge_color color = edge_color::black;
    };

    const double cross_threshold = std::sin(angle_threshold);
    edge_color color = init_color(seed);
    std::vector<ink_trap_corner> corners;

    for (auto& c : s.contours) {
        if (c.edges.empty()) continue;

        double spline_length = 0.0;
        corners.clear();
        vec2 prev_dir = direction(c.edges.back(), 1.0);
        for (int index = 0; index < static_cast<int>(c.edges.size()); ++index) {
            const auto& edge = c.edges[static_cast<std::size_t>(index)];
            if (is_corner(normalize(prev_dir), normalize(direction(edge, 0.0)), cross_threshold)) {
                corners.push_back(ink_trap_corner{index, spline_length, false, edge_color::black});
                spline_length = 0.0;
            }
            spline_length += estimate_edge_length(edge);
            prev_dir = direction(edge, 1.0);
        }

        if (corners.empty()) {
            switch_color(color, seed);
            for (auto& edge : c.edges) set_color(edge, color);
        } else if (corners.size() == 1) {
            std::array<edge_color, 3> colors{};
            switch_color(color, seed);
            colors[0] = color;
            colors[1] = edge_color::white;
            switch_color(color, seed);
            colors[2] = color;

            const int corner = corners[0].index;
            if (c.edges.size() >= 3) {
                const int m = static_cast<int>(c.edges.size());
                for (int i = 0; i < m; ++i) {
                    set_color(c.edges[static_cast<std::size_t>((corner + i) % m)],
                              colors[static_cast<std::size_t>(1 + symmetrical_trichotomy(i, m))]);
                }
            } else {
                color_teardrop_split(c, corner, colors);
            }
        } else {
            const int corner_count = static_cast<int>(corners.size());
            int major_corner_count = corner_count;
            if (corner_count > 3) {
                corners.front().prev_edge_length += spline_length;
                for (int i = 0; i < corner_count; ++i) {
                    const double cur_len = corners[static_cast<std::size_t>(i)].prev_edge_length;
                    const double next_len = corners[static_cast<std::size_t>((i + 1) % corner_count)].prev_edge_length;
                    const double next2_len = corners[static_cast<std::size_t>((i + 2) % corner_count)].prev_edge_length;
                    if (cur_len > next_len && next_len < next2_len) {
                        corners[static_cast<std::size_t>(i)].minor = true;
                        --major_corner_count;
                    }
                }
            }

            edge_color initial_color = edge_color::black;
            for (int i = 0; i < corner_count; ++i) {
                if (!corners[static_cast<std::size_t>(i)].minor) {
                    --major_corner_count;
                    const edge_color banned = (major_corner_count == 0) ? initial_color : edge_color::black;
                    switch_color(color, seed, banned);
                    corners[static_cast<std::size_t>(i)].color = color;
                    if (initial_color == edge_color::black) {
                        initial_color = color;
                    }
                }
            }
            for (int i = 0; i < corner_count; ++i) {
                if (corners[static_cast<std::size_t>(i)].minor) {
                    const edge_color next_color = corners[static_cast<std::size_t>((i + 1) % corner_count)].color;
                    corners[static_cast<std::size_t>(i)].color = (color & next_color) ^ edge_color::white;
                } else {
                    color = corners[static_cast<std::size_t>(i)].color;
                }
            }

            int spline = 0;
            const int start = corners[0].index;
            color = corners[0].color;
            const int m = static_cast<int>(c.edges.size());
            for (int i = 0; i < m; ++i) {
                const int index = (start + i) % m;
                if (spline + 1 < corner_count && corners[static_cast<std::size_t>(spline + 1)].index == index) {
                    color = corners[static_cast<std::size_t>(++spline)].color;
                }
                set_color(c.edges[static_cast<std::size_t>(index)], color);
            }
        }
    }
}

void edge_coloring_by_distance(shape& s, const double angle_threshold, const std::uint64_t seed) {
    std::vector<edge_ref> edge_refs;
    std::vector<int> spline_starts;

    const double cross_threshold = std::sin(angle_threshold);
    std::vector<int> corners;

    for (std::size_t ci = 0; ci < s.contours.size(); ++ci) {
        auto& c = s.contours[ci];
        if (c.edges.empty()) continue;

        corners.clear();
        vec2 prev_dir = direction(c.edges.back(), 1.0);
        for (int index = 0; index < static_cast<int>(c.edges.size()); ++index) {
            const auto& edge = c.edges[static_cast<std::size_t>(index)];
            if (is_corner(normalize(prev_dir), normalize(direction(edge, 0.0)), cross_threshold)) {
                corners.push_back(index);
            }
            prev_dir = direction(edge, 1.0);
        }

        spline_starts.push_back(static_cast<int>(edge_refs.size()));
        if (corners.empty()) {
            for (std::size_t ei = 0; ei < c.edges.size(); ++ei) {
                edge_refs.push_back(edge_ref{ci, ei});
            }
        } else if (corners.size() == 1) {
            const int corner = corners[0];
            if (c.edges.size() >= 3) {
                const int m = static_cast<int>(c.edges.size());
                for (int i = 0; i < m; ++i) {
                    if (i == m / 2) spline_starts.push_back(static_cast<int>(edge_refs.size()));
                    const std::size_t idx = static_cast<std::size_t>((corner + i) % m);
                    if (symmetrical_trichotomy(i, m) != 0) {
                        edge_refs.push_back(edge_ref{ci, idx});
                    } else {
                        set_color(c.edges[idx], edge_color::white);
                    }
                }
            } else {
                const std::array<edge_color, 3> placeholder{edge_color::white, edge_color::white, edge_color::white};
                const bool had_two = c.edges.size() >= 2;
                color_teardrop_split(c, corner, placeholder);
                if (had_two) {
                    edge_refs.push_back(edge_ref{ci, 0});
                    edge_refs.push_back(edge_ref{ci, 1});
                    set_color(c.edges[2], edge_color::white);
                    set_color(c.edges[3], edge_color::white);
                    spline_starts.push_back(static_cast<int>(edge_refs.size()));
                    edge_refs.push_back(edge_ref{ci, 4});
                    edge_refs.push_back(edge_ref{ci, 5});
                } else {
                    edge_refs.push_back(edge_ref{ci, 0});
                    set_color(c.edges[1], edge_color::white);
                    spline_starts.push_back(static_cast<int>(edge_refs.size()));
                    edge_refs.push_back(edge_ref{ci, 2});
                }
            }
        } else {
            const int corner_count = static_cast<int>(corners.size());
            int spline = 0;
            const int start = corners[0];
            const int m = static_cast<int>(c.edges.size());
            for (int i = 0; i < m; ++i) {
                const int index = (start + i) % m;
                if (spline + 1 < corner_count && corners[static_cast<std::size_t>(spline + 1)] == index) {
                    spline_starts.push_back(static_cast<int>(edge_refs.size()));
                    ++spline;
                }
                edge_refs.push_back(edge_ref{ci, static_cast<std::size_t>(index)});
            }
        }
    }
    spline_starts.push_back(static_cast<int>(edge_refs.size()));

    const int segment_count = static_cast<int>(edge_refs.size());
    const int spline_count = static_cast<int>(spline_starts.size()) - 1;
    if (spline_count <= 0) return;

    std::vector<double> dist_matrix(static_cast<std::size_t>(spline_count) * spline_count, 0.0);
    for (int i = 0; i < spline_count; ++i) {
        dist_matrix[static_cast<std::size_t>(i) * spline_count + i] = -1.0;
        for (int j = i + 1; j < spline_count; ++j) {
            const double dist = spline_to_spline_distance(
                s, edge_refs,
                spline_starts[static_cast<std::size_t>(i)], spline_starts[static_cast<std::size_t>(i + 1)],
                spline_starts[static_cast<std::size_t>(j)], spline_starts[static_cast<std::size_t>(j + 1)],
                edge_distance_precision);
            dist_matrix[static_cast<std::size_t>(i) * spline_count + j] = dist;
            dist_matrix[static_cast<std::size_t>(j) * spline_count + i] = dist;
        }
    }

    struct graph_edge {
        double dist;
        int row;
        int col;
    };
    std::vector<graph_edge> graph_edges;
    graph_edges.reserve(static_cast<std::size_t>(spline_count) * (spline_count - 1) / 2);
    for (int i = 0; i < spline_count; ++i) {
        for (int j = i + 1; j < spline_count; ++j) {
            graph_edges.push_back(graph_edge{dist_matrix[static_cast<std::size_t>(i) * spline_count + j], i, j});
        }
    }
    std::ranges::sort(graph_edges, [](const graph_edge& a, const graph_edge& b) noexcept {
        return a.dist < b.dist;
    });

    std::vector<int> edge_matrix(static_cast<std::size_t>(spline_count) * spline_count, 0);
    std::size_t next_edge = 0;
    for (; next_edge < graph_edges.size() && graph_edges[next_edge].dist == 0.0; ++next_edge) {
        const auto [_, row, col] = graph_edges[next_edge];
        edge_matrix[static_cast<std::size_t>(row) * spline_count + col] = 1;
        edge_matrix[static_cast<std::size_t>(col) * spline_count + row] = 1;
    }

    std::vector<int> coloring(static_cast<std::size_t>(2 * spline_count), 0);
    color_second_degree_graph(coloring.data(), edge_matrix.data(), spline_count, seed);
    for (; next_edge < graph_edges.size(); ++next_edge) {
        const auto [_, row, col] = graph_edges[next_edge];
        try_add_edge(coloring.data(), edge_matrix.data(), spline_count, row, col, coloring.data() + spline_count);
    }

    static constexpr std::array<edge_color, 3> colors{edge_color::yellow, edge_color::cyan, edge_color::magenta};
    int spline = -1;
    for (int i = 0; i < segment_count; ++i) {
        if (spline_starts[static_cast<std::size_t>(spline + 1)] == i) ++spline;
        const auto ref = edge_refs[static_cast<std::size_t>(i)];
        set_color(s.contours[ref.contour_idx].edges[ref.edge_idx],
                  colors[static_cast<std::size_t>(coloring[static_cast<std::size_t>(spline)])]);
    }
}

} // namespace mo_yanxi::msdf
