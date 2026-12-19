module;

#include <cstdint>

export module mo_yanxi.msdf.coloring;

export import mo_yanxi.msdf.geometry;
import std;

namespace mo_yanxi::msdf {

export enum class edge_coloring_strategy : std::uint8_t {
    by_distance,
    simple,
    ink_trap,
    none,
};

export struct edge_coloring_config {
    edge_coloring_strategy strategy = edge_coloring_strategy::by_distance;
    double angle_threshold = 3.0;
    std::uint64_t seed = 0;
};

export void edge_coloring_simple(shape& s, double angle_threshold, std::uint64_t seed = 0);
export void edge_coloring_ink_trap(shape& s, double angle_threshold, std::uint64_t seed = 0);
export void edge_coloring_by_distance(shape& s, double angle_threshold, std::uint64_t seed = 0);

export inline void apply_edge_coloring(shape& s, const edge_coloring_config config) {
    switch (config.strategy) {
        case edge_coloring_strategy::by_distance:
            edge_coloring_by_distance(s, config.angle_threshold, config.seed);
            break;
        case edge_coloring_strategy::simple:
            edge_coloring_simple(s, config.angle_threshold, config.seed);
            break;
        case edge_coloring_strategy::ink_trap:
            edge_coloring_ink_trap(s, config.angle_threshold, config.seed);
            break;
        case edge_coloring_strategy::none:
            break;
    }
}

} // namespace mo_yanxi::msdf
