module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.recorded_command;

import std;
export import mo_yanxi.graphic.image_view_registry;

export namespace mo_yanxi::graphic {
// A recorded draw keeps the exact image mapping used when encoding commands.
// Submitting a bare VkCommandBuffer requires caller-managed resource lifetime.
struct recorded_command {
    VkCommandBuffer command{};
    referenced_ptr<const image_registry_snapshot> images;

    explicit(false) recorded_command(VkCommandBuffer command,
        referenced_ptr<const image_registry_snapshot> images = {}) noexcept
        : command(command), images(std::move(images)) {}
};
}
