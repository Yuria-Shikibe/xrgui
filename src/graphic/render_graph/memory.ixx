module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.memory;
import std;
export import mo_yanxi.graphic.render_graph;

export namespace mo_yanxi::graphic::render_graph {

struct memory_request {
    std::uint32_t resource;
    resource_type type;
    VkDeviceSize size;
    VkDeviceSize alignment;
    std::uint32_t memory_type;
    std::uint32_t first_pass;
    std::uint32_t last_pass;
    bool aliasable;
    bool dedicated;
};

struct memory_placement {
    std::uint32_t resource;
    std::uint32_t block;
    VkDeviceSize offset;
    VkDeviceSize size;
    std::uint32_t first_pass;
    std::uint32_t last_pass;
    bool aliasable;
};

struct memory_block {
    resource_type type;
	bool dedicated;

    std::uint32_t memory_type;
    VkDeviceSize size;
    VkDeviceSize alignment;
};

struct alias_handoff {
    std::uint32_t previous_resource;
    std::uint32_t next_resource;
    std::uint32_t before_pass;
};

struct memory_plan {
    std::vector<memory_block> blocks{};
    std::vector<memory_placement> placements{};
    std::vector<alias_handoff> handoffs{};
    VkDeviceSize committed_bytes{};
    VkDeviceSize unaliased_bytes{};
};

[[nodiscard]] inline VkDeviceSize align_memory(VkDeviceSize value, VkDeviceSize alignment) {
    if (value > std::numeric_limits<VkDeviceSize>::max() - (alignment - 1))
        throw graph_error{"memory placement overflows VkDeviceSize"};
    return (value + alignment - 1) & ~(alignment - 1);
}

[[nodiscard]] inline memory_plan plan_memory(std::span<const memory_request> input) {
    std::vector requests{std::from_range, input};
    std::ranges::stable_sort(requests, std::greater{}, &memory_request::size);
    memory_plan result;

    for (const auto& request : requests) {
        if (request.size == 0
        	|| !std::has_single_bit(request.alignment)
        	|| request.memory_type >= 32 /*TODO wtf is 32??*/
        	|| request.first_pass > request.last_pass
        	|| request.type == resource_type::unknown)
            throw graph_error{"invalid memory allocation request"};

        if (std::ranges::contains(result.placements, request.resource, &memory_placement::resource))
            throw graph_error{"duplicate memory allocation request"};

        auto block = static_cast<std::uint32_t>(result.blocks.size());
        if (!request.dedicated) {
            for (std::uint32_t i = 0; i < result.blocks.size(); ++i) {
                const auto& candidate = result.blocks[i];
                // Buffer and optimal image allocations never share a block, satisfying bufferImageGranularity.
                if (!candidate.dedicated && candidate.type == request.type && candidate.memory_type == request.memory_type) {
                    block = i;
                    break;
                }
            }
        }
        if (block == result.blocks.size()) {
            result.blocks.push_back({request.type, request.dedicated, request.memory_type, 0, request.alignment});
        }
        std::vector<buffer_range> occupied;
        for (const auto& existing : result.placements) {
            if (existing.block != block) continue;
            const bool live_together = request.first_pass <= existing.last_pass && existing.first_pass <= request.last_pass;
            if (live_together || !request.aliasable || !existing.aliasable)
                occupied.push_back({existing.offset, existing.size});
        }
        std::ranges::sort(occupied, {}, &buffer_range::offset);
        const auto offset = [&]{
        	VkDeviceSize off{};
        	for (const auto& range : occupied) {
        		off = align_memory(off, request.alignment);
        		if (off <= range.offset && request.size <= range.offset - off) break;
        		off = std::max(off, range.offset + range.size);
        	}
        	return align_memory(off, request.alignment);
        }();

        if (request.size > std::numeric_limits<VkDeviceSize>::max() - offset ||
            request.size > std::numeric_limits<VkDeviceSize>::max() - result.unaliased_bytes)
            throw graph_error{"memory plan size overflows VkDeviceSize"};

        auto& target = result.blocks[block];
        target.size = std::max(target.size, offset + request.size);
        target.alignment = std::max(target.alignment, request.alignment);
        result.unaliased_bytes += request.size;
        result.placements.push_back({request.resource, block, offset, request.size,
            request.first_pass, request.last_pass, request.aliasable});
    }

    for (const auto& next : result.placements) for (const auto& previous : result.placements) {
        if (previous.block == next.block && previous.last_pass < next.first_pass &&
            overlaps(buffer_range{previous.offset, previous.size}, buffer_range{next.offset, next.size}))
            result.handoffs.push_back({previous.resource, next.resource, next.first_pass});
    }

    for (const auto& block : result.blocks) {
        if (block.size > std::numeric_limits<VkDeviceSize>::max() - result.committed_bytes)
            throw graph_error{"committed memory overflows VkDeviceSize"};

        result.committed_bytes += block.size;
    }

    return result;
}

}
