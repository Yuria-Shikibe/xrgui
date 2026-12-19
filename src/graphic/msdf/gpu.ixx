module;

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <cstdint>

export module mo_yanxi.msdf.gpu;

export import mo_yanxi.msdf.gpu_pack;
import mo_yanxi.vk;
import std;

namespace mo_yanxi::msdf {

export struct msdf_spirv_set {
    std::vector<std::uint32_t> generate{};
    std::vector<std::uint32_t> protect_corners{};
    std::vector<std::uint32_t> error_correct{};

    [[nodiscard]] bool valid() const noexcept {
        return !generate.empty() && !protect_corners.empty() && !error_correct.empty();
    }
};

export [[nodiscard]] msdf_spirv_set load_msdf_spirv_set(const std::filesystem::path& spv_dir = {});

export struct gpu_msdf_slot {
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    std::optional<vk::buffer_cpu_to_gpu> jobs_buf{};
    std::optional<vk::buffer_cpu_to_gpu> contours_buf{};
    std::optional<vk::buffer_cpu_to_gpu> edges_buf{};
    std::optional<vk::buffer_cpu_to_gpu> corners_buf{};
    std::optional<vk::buffer> raw_sdf_buf{};
    std::optional<vk::buffer> stencil_buf{};
    VkImageView bound_image_view = VK_NULL_HANDLE;
    bool descriptors_dirty = true;
};

export struct gpu_msdf_pipeline {
    static constexpr std::size_t default_slot_count = 16;

    VkDevice device = VK_NULL_HANDLE;
    vk::allocator* allocator = nullptr;
    VkDescriptorSetLayout descriptor_set_layout = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
    VkPipeline generate_pipeline = VK_NULL_HANDLE;
    VkPipeline protect_corners_pipeline = VK_NULL_HANDLE;
    VkPipeline error_correct_pipeline = VK_NULL_HANDLE;
    std::vector<gpu_msdf_slot> slots{};
    std::size_t next_slot = 0;

    [[nodiscard]] gpu_msdf_pipeline() noexcept = default;
    gpu_msdf_pipeline(VkDevice dev, vk::allocator& alloc, const msdf_spirv_set& spirv,
                      std::size_t slot_count = default_slot_count);
    ~gpu_msdf_pipeline();

    gpu_msdf_pipeline(const gpu_msdf_pipeline&) = delete;
    gpu_msdf_pipeline& operator=(const gpu_msdf_pipeline&) = delete;
    gpu_msdf_pipeline(gpu_msdf_pipeline&& other) noexcept;
    gpu_msdf_pipeline& operator=(gpu_msdf_pipeline&& other) noexcept;

    [[nodiscard]] explicit operator bool() const noexcept {
        return device != VK_NULL_HANDLE && generate_pipeline != VK_NULL_HANDLE;
    }

    // Records MSDF compute passes targeting `dst_view` (must be in VK_IMAGE_LAYOUT_GENERAL).
    // Returns the number of compute dispatches recorded.
    std::uint32_t record_to_storage_image(
        VkCommandBuffer cmd,
        VkImageView dst_view,
        const gpu_batch_builder& batch);

    // Executes a single-image batch synchronously on `queue` and reads RGBA8 pixels back into `out_rgba`.
    void execute_to_rgba8(
        VkQueue queue,
        std::uint32_t queue_family,
        const gpu_batch_builder& batch,
        std::uint32_t target_width,
        std::uint32_t target_height,
        std::span<std::byte> out_rgba);

    void destroy() noexcept;

private:
    void ensure_slot_buffers(gpu_msdf_slot& slot, const gpu_batch_builder& batch, VkImageView dst_view);
};

// Lightweight headless Vulkan 1.3 compute context (no window / no swapchain).
// Intended for CLI tools such as msdf_cli so they share the exact same GPU compute pipeline.
export struct headless_vulkan_context {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue compute_queue = VK_NULL_HANDLE;
    std::uint32_t compute_family = 0;
    std::optional<vk::allocator> allocator{};

    [[nodiscard]] headless_vulkan_context();
    ~headless_vulkan_context();

    headless_vulkan_context(const headless_vulkan_context&) = delete;
    headless_vulkan_context& operator=(const headless_vulkan_context&) = delete;
    headless_vulkan_context(headless_vulkan_context&& other) noexcept;
    headless_vulkan_context& operator=(headless_vulkan_context&& other) noexcept;

    void destroy() noexcept;
};

} // namespace mo_yanxi::msdf
