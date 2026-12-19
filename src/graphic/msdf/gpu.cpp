module;

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <cstdint>
#include <cstring>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

module mo_yanxi.msdf.gpu;

import std;

namespace mo_yanxi::msdf {

namespace {

struct push_constants_t {
    std::uint32_t job_count;
    std::uint32_t corner_count;
};
static_assert(sizeof(push_constants_t) == 8);

void check_vk(const VkResult res, const char* what) {
    if (res != VK_SUCCESS) {
        throw std::runtime_error(std::format("Vulkan error ({}) in msdf.gpu: {}", static_cast<int>(res), what));
    }
}

[[nodiscard]] std::vector<std::uint32_t> read_spv_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const auto size = in.tellg();
    if (size <= 0 || (size % 4) != 0) return {};
    std::vector<std::uint32_t> words(static_cast<std::size_t>(size) / 4u);
    if (!in.seekg(0).read(reinterpret_cast<char*>(words.data()), size)) return {};
    return words;
}

[[nodiscard]] std::filesystem::path executable_dir() {
#ifdef _WIN32
    std::array<wchar_t, 4096> buf{};
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len > 0 && len < buf.size()) {
        return std::filesystem::path(buf.data(), buf.data() + len).parent_path();
    }
#endif
    return std::filesystem::current_path();
}

[[nodiscard]] VkPipeline create_compute_pipeline(
    const VkDevice device,
    const VkPipelineLayout layout,
    std::span<const std::uint32_t> spirv) {
    VkShaderModuleCreateInfo sm_ci{
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = spirv.size_bytes(),
        .pCode = spirv.data(),
    };
    VkShaderModule mod = VK_NULL_HANDLE;
    check_vk(vkCreateShaderModule(device, &sm_ci, nullptr, &mod), "vkCreateShaderModule");

    VkComputePipelineCreateInfo cp_ci{
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = mod,
            .pName = "main",
        },
        .layout = layout,
    };
    VkPipeline pipe = VK_NULL_HANDLE;
    const VkResult res = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cp_ci, nullptr, &pipe);
    vkDestroyShaderModule(device, mod, nullptr);
    check_vk(res, "vkCreateComputePipelines");
    return pipe;
}

template <class T>
void upload_or_grow(
    vk::allocator& alloc,
    std::optional<vk::buffer_cpu_to_gpu>& buf,
    std::span<const T> data,
    bool& dirty) {
    const VkDeviceSize needed = std::max<VkDeviceSize>(sizeof(T), data.size_bytes());
    if (!buf || buf->get_size() < needed) {
        const VkDeviceSize cap = std::max<VkDeviceSize>(256, needed * 2);
        buf.emplace(alloc, cap, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        dirty = true;
    }
    if (!data.empty()) {
        std::memcpy(buf->get_mapped_ptr(), data.data(), data.size_bytes());
        buf->flush();
    }
}

void ensure_gpu_ssbo(
    vk::allocator& alloc,
    std::optional<vk::buffer>& buf,
    const VkDeviceSize needed,
    const VkBufferUsageFlags usage,
    bool& dirty) {
    const VkDeviceSize actual = std::max<VkDeviceSize>(256, needed);
    if (!buf || buf->get_size() < actual) {
        const VkDeviceSize cap = std::max<VkDeviceSize>(256, actual * 2);
        buf.emplace(
            alloc,
            VkBufferCreateInfo{
                .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                .size = cap,
                .usage = usage,
            },
            VmaAllocationCreateInfo{
                .usage = VMA_MEMORY_USAGE_GPU_ONLY,
            });
        dirty = true;
    }
}

} // namespace

msdf_spirv_set load_msdf_spirv_set(const std::filesystem::path& spv_dir) {
    std::vector<std::filesystem::path> candidates;
    if (!spv_dir.empty()) {
        candidates.push_back(spv_dir);
    } else {
        const auto exe = executable_dir();
        candidates.push_back(exe / "assets" / "shader" / "spv");
        candidates.push_back(exe / "shader" / "spv");
        candidates.push_back(std::filesystem::current_path() / "assets" / "shader" / "spv");
        candidates.push_back(std::filesystem::current_path() / "external" / "xrgui" / "properties" / "assets" / "shader" / "spv");
        candidates.push_back(std::filesystem::current_path() / "properties" / "assets" / "shader" / "spv");
#ifdef MO_YANXI_MSDF_SPV_DIR
        candidates.emplace_back(MO_YANXI_MSDF_SPV_DIR);
#endif
    }

    for (const auto& dir : candidates) {
        const auto gen_path = dir / "msdf.generate.spv";
        const auto cor_path = dir / "msdf.protect_corners.spv";
        const auto ec_path = dir / "msdf.error_correct.spv";
        if (std::filesystem::is_regular_file(gen_path) &&
            std::filesystem::is_regular_file(cor_path) &&
            std::filesystem::is_regular_file(ec_path)) {
            msdf_spirv_set set{
                .generate = read_spv_file(gen_path),
                .protect_corners = read_spv_file(cor_path),
                .error_correct = read_spv_file(ec_path),
            };
            if (set.valid()) return set;
        }
    }
    throw std::runtime_error("Failed to locate MSDF compute SPIR-V shaders (msdf.generate/protect_corners/error_correct.spv)");
}

// ---------------------------------------------------------------------------
// gpu_msdf_pipeline
// ---------------------------------------------------------------------------

gpu_msdf_pipeline::gpu_msdf_pipeline(
    const VkDevice dev,
    vk::allocator& alloc,
    const msdf_spirv_set& spirv,
    const std::size_t slot_count)
    : device(dev), allocator(&alloc) {
    if (!spirv.valid()) {
        throw std::invalid_argument("Invalid MSDF SPIR-V set");
    }

    try {
        std::array<VkDescriptorSetLayoutBinding, 7> bindings{};
        for (std::uint32_t i = 0; i < 6; ++i) {
            bindings[i] = VkDescriptorSetLayoutBinding{
                .binding = i,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
            };
        }
        bindings[6] = VkDescriptorSetLayoutBinding{
            .binding = 6,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        };

        VkDescriptorSetLayoutCreateInfo dsl_ci{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<std::uint32_t>(bindings.size()),
            .pBindings = bindings.data(),
        };
        check_vk(vkCreateDescriptorSetLayout(device, &dsl_ci, nullptr, &descriptor_set_layout),
                 "vkCreateDescriptorSetLayout");

        VkPushConstantRange pc_range{
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
            .offset = 0,
            .size = sizeof(push_constants_t),
        };
        VkPipelineLayoutCreateInfo pl_ci{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1,
            .pSetLayouts = &descriptor_set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &pc_range,
        };
        check_vk(vkCreatePipelineLayout(device, &pl_ci, nullptr, &pipeline_layout), "vkCreatePipelineLayout");

        generate_pipeline = create_compute_pipeline(device, pipeline_layout, spirv.generate);
        protect_corners_pipeline = create_compute_pipeline(device, pipeline_layout, spirv.protect_corners);
        error_correct_pipeline = create_compute_pipeline(device, pipeline_layout, spirv.error_correct);

        const std::uint32_t count = static_cast<std::uint32_t>(std::max<std::size_t>(1, slot_count));
        std::array<VkDescriptorPoolSize, 2> pool_sizes{{
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, count * 6u},
            {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, count},
        }};
        VkDescriptorPoolCreateInfo dp_ci{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = count,
            .poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size()),
            .pPoolSizes = pool_sizes.data(),
        };
        check_vk(vkCreateDescriptorPool(device, &dp_ci, nullptr, &descriptor_pool), "vkCreateDescriptorPool");

        std::vector<VkDescriptorSetLayout> layouts(count, descriptor_set_layout);
        std::vector<VkDescriptorSet> sets(count, VK_NULL_HANDLE);
        VkDescriptorSetAllocateInfo ds_ai{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptor_pool,
            .descriptorSetCount = count,
            .pSetLayouts = layouts.data(),
        };
        check_vk(vkAllocateDescriptorSets(device, &ds_ai, sets.data()), "vkAllocateDescriptorSets");

        slots.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            slots[i].descriptor_set = sets[i];
        }
    } catch (...) {
        destroy();
        throw;
    }
}

gpu_msdf_pipeline::~gpu_msdf_pipeline() {
    destroy();
}

gpu_msdf_pipeline::gpu_msdf_pipeline(gpu_msdf_pipeline&& other) noexcept
    : device(std::exchange(other.device, VK_NULL_HANDLE)),
      allocator(std::exchange(other.allocator, nullptr)),
      descriptor_set_layout(std::exchange(other.descriptor_set_layout, VK_NULL_HANDLE)),
      pipeline_layout(std::exchange(other.pipeline_layout, VK_NULL_HANDLE)),
      descriptor_pool(std::exchange(other.descriptor_pool, VK_NULL_HANDLE)),
      generate_pipeline(std::exchange(other.generate_pipeline, VK_NULL_HANDLE)),
      protect_corners_pipeline(std::exchange(other.protect_corners_pipeline, VK_NULL_HANDLE)),
      error_correct_pipeline(std::exchange(other.error_correct_pipeline, VK_NULL_HANDLE)),
      slots(std::move(other.slots)),
      next_slot(std::exchange(other.next_slot, 0)) {}

gpu_msdf_pipeline& gpu_msdf_pipeline::operator=(gpu_msdf_pipeline&& other) noexcept {
    if (this != &other) {
        destroy();
        device = std::exchange(other.device, VK_NULL_HANDLE);
        allocator = std::exchange(other.allocator, nullptr);
        descriptor_set_layout = std::exchange(other.descriptor_set_layout, VK_NULL_HANDLE);
        pipeline_layout = std::exchange(other.pipeline_layout, VK_NULL_HANDLE);
        descriptor_pool = std::exchange(other.descriptor_pool, VK_NULL_HANDLE);
        generate_pipeline = std::exchange(other.generate_pipeline, VK_NULL_HANDLE);
        protect_corners_pipeline = std::exchange(other.protect_corners_pipeline, VK_NULL_HANDLE);
        error_correct_pipeline = std::exchange(other.error_correct_pipeline, VK_NULL_HANDLE);
        slots = std::move(other.slots);
        next_slot = std::exchange(other.next_slot, 0);
    }
    return *this;
}

void gpu_msdf_pipeline::destroy() noexcept {
    slots.clear();
    if (device != VK_NULL_HANDLE) {
        if (error_correct_pipeline) vkDestroyPipeline(device, error_correct_pipeline, nullptr);
        if (protect_corners_pipeline) vkDestroyPipeline(device, protect_corners_pipeline, nullptr);
        if (generate_pipeline) vkDestroyPipeline(device, generate_pipeline, nullptr);
        if (descriptor_pool) vkDestroyDescriptorPool(device, descriptor_pool, nullptr);
        if (pipeline_layout) vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
        if (descriptor_set_layout) vkDestroyDescriptorSetLayout(device, descriptor_set_layout, nullptr);
    }
    error_correct_pipeline = VK_NULL_HANDLE;
    protect_corners_pipeline = VK_NULL_HANDLE;
    generate_pipeline = VK_NULL_HANDLE;
    descriptor_pool = VK_NULL_HANDLE;
    pipeline_layout = VK_NULL_HANDLE;
    descriptor_set_layout = VK_NULL_HANDLE;
    device = VK_NULL_HANDLE;
    allocator = nullptr;
}

void gpu_msdf_pipeline::ensure_slot_buffers(
    gpu_msdf_slot& slot,
    const gpu_batch_builder& batch,
    const VkImageView dst_view) {
    bool dirty = slot.descriptors_dirty || (slot.bound_image_view != dst_view);

    upload_or_grow(*allocator, slot.jobs_buf, std::span<const gpu_job>{batch.jobs}, dirty);
    upload_or_grow(*allocator, slot.contours_buf, std::span<const gpu_contour>{batch.contours}, dirty);
    upload_or_grow(*allocator, slot.edges_buf, std::span<const gpu_edge>{batch.edges}, dirty);
    upload_or_grow(*allocator, slot.corners_buf, std::span<const gpu_corner>{batch.corners}, dirty);

    const VkDeviceSize raw_bytes = std::max<VkDeviceSize>(1, batch.total_raw_pixels) * sizeof(float) * 4u;
    const VkDeviceSize stencil_bytes = std::max<VkDeviceSize>(1, batch.total_raw_pixels) * sizeof(std::uint32_t);
    ensure_gpu_ssbo(*allocator, slot.raw_sdf_buf, raw_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, dirty);
    ensure_gpu_ssbo(*allocator, slot.stencil_buf, stencil_bytes,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, dirty);

    if (dirty) {
        std::array<VkDescriptorBufferInfo, 6> buf_infos{{
            {static_cast<VkBuffer>(*slot.jobs_buf), 0, VK_WHOLE_SIZE},
            {static_cast<VkBuffer>(*slot.contours_buf), 0, VK_WHOLE_SIZE},
            {static_cast<VkBuffer>(*slot.edges_buf), 0, VK_WHOLE_SIZE},
            {static_cast<VkBuffer>(*slot.corners_buf), 0, VK_WHOLE_SIZE},
            {static_cast<VkBuffer>(*slot.raw_sdf_buf), 0, VK_WHOLE_SIZE},
            {static_cast<VkBuffer>(*slot.stencil_buf), 0, VK_WHOLE_SIZE},
        }};
        VkDescriptorImageInfo img_info{
            .sampler = VK_NULL_HANDLE,
            .imageView = dst_view,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        };
        std::array<VkWriteDescriptorSet, 7> writes{};
        for (std::uint32_t i = 0; i < 6; ++i) {
            writes[i] = VkWriteDescriptorSet{
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = slot.descriptor_set,
                .dstBinding = i,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pBufferInfo = &buf_infos[i],
            };
        }
        writes[6] = VkWriteDescriptorSet{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = slot.descriptor_set,
            .dstBinding = 6,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .pImageInfo = &img_info,
        };
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
        slot.bound_image_view = dst_view;
        slot.descriptors_dirty = false;
    }
}

std::uint32_t gpu_msdf_pipeline::record_to_storage_image(
    const VkCommandBuffer cmd,
    const VkImageView dst_view,
    const gpu_batch_builder& batch) {
    if (batch.empty()) return 0;

    auto& slot = slots[next_slot % slots.size()];
    next_slot = (next_slot + 1) % slots.size();

    ensure_slot_buffers(slot, batch, dst_view);

    std::uint32_t dispatches = 0;
    const push_constants_t pc{
        .job_count = static_cast<std::uint32_t>(batch.jobs.size()),
        .corner_count = static_cast<std::uint32_t>(batch.corners.size()),
    };

    if (batch.has_error_correction && batch.total_raw_pixels > 0) {
        const VkDeviceSize stencil_bytes = (static_cast<VkDeviceSize>(batch.total_raw_pixels) * sizeof(std::uint32_t) + 3u) & ~VkDeviceSize{3};
        vkCmdFillBuffer(cmd, static_cast<VkBuffer>(*slot.stencil_buf), 0, stencil_bytes, 0);
        VkBufferMemoryBarrier2 fill_bar{
            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = static_cast<VkBuffer>(*slot.stencil_buf),
            .offset = 0,
            .size = stencil_bytes,
        };
        VkDependencyInfo dep{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .bufferMemoryBarrierCount = 1,
            .pBufferMemoryBarriers = &fill_bar,
        };
        vkCmdPipelineBarrier2(cmd, &dep);
    }

    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout, 0, 1, &slot.descriptor_set, 0, nullptr);
    vkCmdPushConstants(cmd, pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);

    // Pass 1: Distance field evaluation (+ padding fill, + direct write when EC is disabled)
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, generate_pipeline);
    const std::uint32_t gx = (batch.max_job_padded_width + 7u) / 8u;
    const std::uint32_t gy = (batch.max_job_padded_height + 7u) / 8u;
    const std::uint32_t gz = static_cast<std::uint32_t>(batch.jobs.size());
    vkCmdDispatch(cmd, gx, gy, gz);
    ++dispatches;

    if (batch.has_error_correction) {
        // Pass 2: Corner protection scatter (if any corners)
        if (!batch.corners.empty()) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, protect_corners_pipeline);
            vkCmdDispatch(cmd, (static_cast<std::uint32_t>(batch.corners.size()) + 63u) / 64u, 1u, 1u);
            ++dispatches;
        }

        // Barrier: raw_sdf + stencil writes -> error_correct reads
        std::array<VkBufferMemoryBarrier2, 2> bars{{
            {
                .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .buffer = static_cast<VkBuffer>(*slot.raw_sdf_buf),
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            },
            {
                .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .buffer = static_cast<VkBuffer>(*slot.stencil_buf),
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            },
        }};
        VkDependencyInfo dep{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .bufferMemoryBarrierCount = static_cast<std::uint32_t>(bars.size()),
            .pBufferMemoryBarriers = bars.data(),
        };
        vkCmdPipelineBarrier2(cmd, &dep);

        // Pass 3: Error correction + RGBA8 quantize write to dst_view
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, error_correct_pipeline);
        vkCmdDispatch(cmd, gx, gy, gz);
        ++dispatches;
    }

    return dispatches;
}

void gpu_msdf_pipeline::execute_to_rgba8(
    const VkQueue queue,
    const std::uint32_t queue_family,
    const gpu_batch_builder& batch,
    const std::uint32_t target_width,
    const std::uint32_t target_height,
    std::span<std::byte> out_rgba) {
    const std::size_t expected_bytes = static_cast<std::size_t>(target_width) * target_height * 4u;
    if (out_rgba.size() != expected_bytes) {
        throw std::invalid_argument("MSDF GPU readback buffer size mismatch");
    }
    if (batch.empty() || target_width == 0 || target_height == 0) {
        std::ranges::fill(out_rgba, std::byte{0});
        return;
    }

    vk::image dst_img{
        *allocator,
        VkExtent3D{target_width, target_height, 1},
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        VK_FORMAT_R8G8B8A8_UNORM,
        1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TYPE_2D
    };
    vk::image_view dst_view{
        device,
        VkImageViewCreateInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = static_cast<VkImage>(dst_img),
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = VK_FORMAT_R8G8B8A8_UNORM,
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
        }
    };
    vk::buffer readback{
        *allocator,
        VkBufferCreateInfo{
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = expected_bytes,
            .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        },
        VmaAllocationCreateInfo{
            .usage = VMA_MEMORY_USAGE_GPU_TO_CPU,
        }
    };

    vk::command_pool pool{device, queue_family, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT};
    vk::command_buffer cmd = pool.obtain();
    vk::fence fence{device, false};

    {
        vk::scoped_recorder rec{cmd};

        VkImageMemoryBarrier2 to_general{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
            .srcAccessMask = 0,
            .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = static_cast<VkImage>(dst_img),
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
        };
        VkDependencyInfo dep0{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &to_general,
        };
        vkCmdPipelineBarrier2(cmd, &dep0);

        record_to_storage_image(cmd, static_cast<VkImageView>(dst_view), batch);

        VkImageMemoryBarrier2 to_src{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = static_cast<VkImage>(dst_img),
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
        };
        VkDependencyInfo dep1{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &to_src,
        };
        vkCmdPipelineBarrier2(cmd, &dep1);

        VkBufferImageCopy copy{
            .bufferOffset = 0,
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageOffset = {0, 0, 0},
            .imageExtent = {target_width, target_height, 1},
        };
        vkCmdCopyImageToBuffer(cmd, static_cast<VkImage>(dst_img), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               static_cast<VkBuffer>(readback), 1, &copy);
    }

    VkCommandBufferSubmitInfo cmd_info{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = static_cast<VkCommandBuffer>(cmd),
    };
    VkSubmitInfo2 submit{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmd_info,
    };
    check_vk(vkQueueSubmit2(queue, 1, &submit, static_cast<VkFence>(fence)), "vkQueueSubmit2");
    fence.wait();

    void* mapped = readback.map();
    readback.invalidate();
    std::memcpy(out_rgba.data(), mapped, expected_bytes);
    readback.unmap();
}

// ---------------------------------------------------------------------------
// headless_vulkan_context
// ---------------------------------------------------------------------------

headless_vulkan_context::headless_vulkan_context() {
    try {
        VkApplicationInfo app_info{
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "mo_yanxi_msdf_headless",
            .applicationVersion = VK_MAKE_VERSION(1, 0, 0),
            .pEngineName = "xrgui",
            .engineVersion = VK_MAKE_VERSION(1, 0, 0),
            .apiVersion = VK_API_VERSION_1_3,
        };
        VkInstanceCreateInfo inst_ci{
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pApplicationInfo = &app_info,
        };
        check_vk(vkCreateInstance(&inst_ci, nullptr, &instance), "vkCreateInstance");

        std::uint32_t dev_count = 0;
        check_vk(vkEnumeratePhysicalDevices(instance, &dev_count, nullptr), "vkEnumeratePhysicalDevices(count)");
        if (dev_count == 0) {
            throw std::runtime_error("No Vulkan physical devices available for MSDF GPU compute");
        }
        std::vector<VkPhysicalDevice> devices(dev_count);
        check_vk(vkEnumeratePhysicalDevices(instance, &dev_count, devices.data()), "vkEnumeratePhysicalDevices");

        int best_score = -1;
        for (const VkPhysicalDevice pd : devices) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(pd, &props);
            if (props.apiVersion < VK_API_VERSION_1_3) continue;

            std::uint32_t q_count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &q_count, nullptr);
            std::vector<VkQueueFamilyProperties> q_props(q_count);
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &q_count, q_props.data());

            std::uint32_t chosen_q = UINT32_MAX;
            for (std::uint32_t qi = 0; qi < q_count; ++qi) {
                if ((q_props[qi].queueFlags & VK_QUEUE_COMPUTE_BIT) && (q_props[qi].queueFlags & VK_QUEUE_TRANSFER_BIT)) {
                    chosen_q = qi;
                    break;
                }
            }
            if (chosen_q == UINT32_MAX) continue;

            int score = 1;
            if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score = 100;
            else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 50;
            if (score > best_score) {
                best_score = score;
                physical_device = pd;
                compute_family = chosen_q;
            }
        }
        if (physical_device == VK_NULL_HANDLE) {
            throw std::runtime_error("No Vulkan 1.3 compute-capable GPU found");
        }

        const float priority = 1.0f;
        VkDeviceQueueCreateInfo q_ci{
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = compute_family,
            .queueCount = 1,
            .pQueuePriorities = &priority,
        };
        VkPhysicalDeviceVulkan13Features feat13{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
            .synchronization2 = VK_TRUE,
        };
        VkDeviceCreateInfo dev_ci{
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext = &feat13,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &q_ci,
        };
        check_vk(vkCreateDevice(physical_device, &dev_ci, nullptr, &device), "vkCreateDevice");
        vkGetDeviceQueue(device, compute_family, 0, &compute_queue);

        allocator.emplace(vk::context_info{instance, physical_device, device});
    } catch (...) {
        destroy();
        throw;
    }
}

headless_vulkan_context::~headless_vulkan_context() {
    destroy();
}

headless_vulkan_context::headless_vulkan_context(headless_vulkan_context&& other) noexcept
    : instance(std::exchange(other.instance, VK_NULL_HANDLE)),
      physical_device(std::exchange(other.physical_device, VK_NULL_HANDLE)),
      device(std::exchange(other.device, VK_NULL_HANDLE)),
      compute_queue(std::exchange(other.compute_queue, VK_NULL_HANDLE)),
      compute_family(std::exchange(other.compute_family, 0)),
      allocator(std::move(other.allocator)) {}

headless_vulkan_context& headless_vulkan_context::operator=(headless_vulkan_context&& other) noexcept {
    if (this != &other) {
        destroy();
        instance = std::exchange(other.instance, VK_NULL_HANDLE);
        physical_device = std::exchange(other.physical_device, VK_NULL_HANDLE);
        device = std::exchange(other.device, VK_NULL_HANDLE);
        compute_queue = std::exchange(other.compute_queue, VK_NULL_HANDLE);
        compute_family = std::exchange(other.compute_family, 0);
        allocator = std::move(other.allocator);
    }
    return *this;
}

void headless_vulkan_context::destroy() noexcept {
    if (device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device);
    }
    allocator.reset();
    if (device != VK_NULL_HANDLE) {
        vkDestroyDevice(device, nullptr);
        device = VK_NULL_HANDLE;
    }
    if (instance != VK_NULL_HANDLE) {
        vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
    }
    physical_device = VK_NULL_HANDLE;
    compute_queue = VK_NULL_HANDLE;
}

} // namespace mo_yanxi::msdf
