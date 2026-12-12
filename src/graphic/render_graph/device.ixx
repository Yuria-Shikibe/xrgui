module;
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

export module mo_yanxi.graphic.render_graph.device;
import std;
export import mo_yanxi.graphic.render_graph;
export import mo_yanxi.graphic.render_graph.memory;
export import mo_yanxi.graphic.render_graph.frame;
import mo_yanxi.vk;
export import mo_yanxi.vk.cmd;
import mo_yanxi.vk.util;

export namespace mo_yanxi::graphic::render_graph {

struct device_execution_plan {
    std::vector<vk::cmd::barrier_batch> before;
    vk::cmd::barrier_batch after;
};

struct allocation_deleter {
    VmaAllocator allocator;
    void operator()(VmaAllocation allocation) const noexcept { vmaFreeMemory(allocator, allocation); }
};
using allocation_owner = std::unique_ptr<std::remove_pointer_t<VmaAllocation>, allocation_deleter>;
using owned_resource = std::variant<std::monostate, vk::image, vk::aliased_image, vk::buffer, vk::aliased_buffer>;

class resource_bindings {
    struct device_resource {
        union { VkImage image; VkBuffer buffer; };
        VkDeviceAddress address{};
        explicit device_resource(const resource_description& desc) {
            if (std::holds_alternative<image_desc>(desc.description)) image = VK_NULL_HANDLE;
            else buffer = VK_NULL_HANDLE;
        }
    };
    static_assert(sizeof(void*) != 8 || sizeof(device_resource) == 16);
    const compiled_graph* graph_;
    std::vector<device_resource> slots_;

    void require_type(std::size_t index, bool image) const {
        if (is_image(index) != image) throw graph_error{"physical binding resource type mismatch"};
    }
    void require_source(const resource_bindings& source) const {
        if (graph_ != source.graph_) throw graph_error{"physical bindings belong to different graphs"};
    }
public:
    explicit resource_bindings(const compiled_graph& graph) : graph_(&graph) {
        slots_.reserve(graph.resources().size());
        for (const auto& desc : graph.resources()) slots_.emplace_back(desc);
    }
    resource_bindings(const resource_bindings&) = delete;
    resource_bindings& operator=(const resource_bindings&) = delete;
    resource_bindings(resource_bindings&&) noexcept = default;
    resource_bindings& operator=(resource_bindings&&) noexcept = default;

    bool is_image(std::size_t index) const {
        if (index >= slots_.size()) throw graph_error{"physical binding index out of range"};
        return std::holds_alternative<image_desc>(graph_->resources()[index].description);
    }
    VkImage image(std::size_t index) const {
        require_type(index, true);
        return slots_[index].image;
    }
    std::pair<VkBuffer, VkDeviceAddress> buffer(std::size_t index) const {
        require_type(index, false);
        return {slots_[index].buffer, slots_[index].address};
    }
    bool set_image(std::size_t index, VkImage image) {
        require_type(index, true);
        auto& slot = slots_[index];
        if (slot.image == image) return false;
        slot.image = image;
        return true;
    }
    bool set_buffer(std::size_t index, VkBuffer buffer, VkDeviceAddress address) {
        require_type(index, false);
        auto& slot = slots_[index];
        if (slot.buffer == buffer && slot.address == address) return false;
        slot.buffer = buffer;
        slot.address = address;
        return true;
    }
    bool same(std::size_t index, const resource_bindings& source) const {
        require_source(source);
        if (is_image(index)) return image(index) == source.image(index);
        return buffer(index) == source.buffer(index);
    }
    void copy_from(std::size_t index, const resource_bindings& source) {
        require_source(source);
        slots_.at(index) = source.slots_.at(index);
    }
};

struct cached_image_view {
    std::uint32_t resource;
    image_range range;
    VkImageViewType type;
    vk::image_view view;
};

struct resource_vault {
    std::vector<VkSampler> samplers;
    std::vector<std::size_t> pending, changed;
    std::vector<bool> queued, force, changed_flags;
    struct barrier_location { std::size_t pass, element; };
    std::vector<std::vector<barrier_location>> barrier_locations;
    // An empty plan is valid for a graph without passes, so cache presence is distinct from its value.
    std::optional<device_execution_plan> execution;
    memory_plan plan;
    std::vector<allocation_owner> allocations;
    std::vector<owned_resource> owned;
    resource_bindings handles;
    std::vector<cached_image_view> views;
    explicit resource_vault(const compiled_graph& graph) : handles(graph) {}
};

class graph_resources {
    friend class graph_execution;
    vk::allocator_usage allocator_;
    mo_yanxi::referenced_ptr<const compiled_graph> graph_;
    resource_vault persistent_;
    mutable std::vector<resource_vault> frames_;
    resource_bindings desired_;
    std::vector<VkSampler> desired_samplers_;
    bool recording_{};
    void require_mutable() const;
    void dirty(std::size_t index, bool force = false);
    void begin_recording(const recording_frame& frame);
    void end_recording(const recording_frame& frame, bool success) noexcept;
public:
    graph_resources(vk::allocator_usage allocator, mo_yanxi::referenced_ptr<const compiled_graph> graph, std::uint32_t frame_count);
    ~graph_resources() = default;
    graph_resources(const graph_resources&) = delete;
    graph_resources& operator=(const graph_resources&) = delete;
    graph_resources(graph_resources&&) noexcept = default;
    graph_resources& operator=(graph_resources&&) noexcept = default;

    [[nodiscard]] const compiled_graph& graph() const noexcept;
    [[nodiscard]] VkDevice device() const noexcept;
    [[nodiscard]] VkDeviceSize committed_bytes() const noexcept;
    [[nodiscard]] VkDeviceSize unaliased_bytes() const noexcept;
    void bind_image(image_ref resource, VkImage image);
    void bind_sampler(sampler_ref resource, VkSampler sampler);
    [[nodiscard]] VkSampler sampler(const recording_frame& frame, sampler_ref resource) const;
    void bind_buffer(resource_key resource, VkBuffer buffer, VkDeviceAddress address);
    void invalidate_binding(resource_key resource);
    void invalidate_binding(image_ref resource) { invalidate_binding(resource.key()); }
    void invalidate_binding(sampler_ref resource);
    template<class T> void invalidate_binding(buffer_ref<T> resource) { invalidate_binding(resource.key()); }
    // Resource indices followed by sampler indices, applied to this frame slot.
    [[nodiscard]] std::span<const std::size_t> changed_bindings(frame_slot frame) const;
    template<class T>
    void bind_buffer(buffer_ref<T> resource, VkBuffer buffer, VkDeviceAddress address) {
        this->bind_buffer(resource.key(), buffer, address);
    }
    [[nodiscard]] VkImage image(frame_slot frame, resource_key resource) const;
    [[nodiscard]] VkImage image(frame_slot frame, image_ref resource) const { return this->image(frame, resource.key()); }
    [[nodiscard]] vk::buffer_range buffer(frame_slot frame, resource_key resource, buffer_range range) const;
    template<class T>
    [[nodiscard]] vk::buffer_range buffer(frame_slot frame, buffer_view<T> view) const {
        return this->buffer(frame, view.buffer.key(), view.range);
    }
    [[nodiscard]] VkImageView prepare_view(const recording_frame& frame, image_view view, VkImageViewType type);
    [[nodiscard]] const device_execution_plan& bake(const recording_frame& frame) const;
};

}
