module;
#include <cassert>
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.frame;
import std;
export import mo_yanxi.graphic.render_graph;
export import mo_yanxi.graphic.recorded_command;
import mo_yanxi.vk;
import mo_yanxi.vk.util;
import mo_yanxi.vk.queue_access;

export namespace mo_yanxi::graphic::render_graph {

class frame_scheduler;

struct submission_ticket {
    VkSemaphore timeline;
    std::uint64_t value;
};

class recording_frame {
    friend frame_scheduler;
    frame_scheduler* owner_;
    frame_slot slot_;
    std::uint64_t serial_;
    recording_frame(frame_scheduler& owner, frame_slot slot, std::uint64_t serial) noexcept
        : owner_(&owner), slot_(slot), serial_(serial) {}
public:
    recording_frame(const recording_frame&) = delete;
    recording_frame& operator=(const recording_frame&) = delete;
    recording_frame(recording_frame&& other) noexcept
        : owner_(std::exchange(other.owner_, nullptr)), slot_(other.slot_), serial_(other.serial_) {}
    recording_frame& operator=(recording_frame&&) = delete;
    [[nodiscard]] frame_slot slot() const noexcept { assert(owner_); return slot_; }
    [[nodiscard]] std::uint64_t serial() const noexcept { assert(owner_); return serial_; }
};

struct presentation_sync {
    VkSemaphore acquired{VK_NULL_HANDLE};
    VkPipelineStageFlags2 first_use{};
    VkSemaphore rendered{VK_NULL_HANDLE};
    [[nodiscard]] explicit operator bool() const noexcept { return acquired != VK_NULL_HANDLE; }
};

class frame_scheduler {
    struct frame_storage {
        std::vector<vk::command_pool> pools;
        std::vector<vk::command_buffer> commands;
        std::uint64_t completion{};
        std::vector<referenced_ptr<const image_registry_snapshot>> images;
        std::vector<VkCommandBufferSubmitInfo> buffers;
        std::vector<VkSemaphoreSubmitInfo> waits;
    };
    struct retired_resource {
        std::uint64_t completion;
        std::move_only_function<void() noexcept> dispose;
    };

    VkDevice device_; //TODO redundant

    VkQueue queue_;
    vk::semaphore timeline_;
    vk::queue_submission& submission_;
    std::uint32_t family_;
    std::vector<frame_storage> frames_;
    std::vector<retired_resource> retired_;
    std::uint64_t submitted_{};
    std::uint64_t serial_{};
    bool recording_{};

    void check_frame(const recording_frame& frame) const noexcept {
        assert(recording_ && frame.owner_ == this && frame.serial_ == serial_);
    }
    void collect() {
        const auto completed = timeline_.get_counter_value();
        for (auto& frame : frames_) if (frame.completion <= completed) { frame.images.clear(); }
        std::erase_if(retired_, [completed](retired_resource& entry) {
            if (entry.completion > completed) return false;
            entry.dispose();
            return true;
        });
    }
public:
    frame_scheduler(vk::queue_submission& queue, std::uint32_t family,
        std::uint32_t frame_count = 3, std::uint32_t recording_workers = 2)
        : device_(queue.device), queue_(queue.queue), timeline_(queue.device, std::uint64_t{0}), submission_(queue), family_(family) {
        if (frame_count == 0 || recording_workers == 0)
            throw graph_error{"frame and recording worker counts must be positive"};
        frames_.resize(frame_count);
        for (auto& frame : frames_) {
            frame.pools.reserve(recording_workers);
            frame.commands.reserve(recording_workers);
            for (std::uint32_t worker = 0; worker < recording_workers; ++worker) {
                frame.pools.emplace_back(device_, family, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT);
                frame.commands.emplace_back(device_, frame.pools.back());
            }
        }
    }
    frame_scheduler(const frame_scheduler&) = delete;
    frame_scheduler& operator=(const frame_scheduler&) = delete;
    ~frame_scheduler() { this->wait_idle(); }

    [[nodiscard]] std::uint32_t frame_count() const noexcept { return static_cast<std::uint32_t>(frames_.size()); }
    [[nodiscard]] std::uint64_t completed_value() const { return timeline_.get_counter_value(); }
    [[nodiscard]] VkSemaphore timeline() const noexcept { return timeline_.get(); }

    [[nodiscard]] recording_frame begin_frame() {
        assert(!recording_);
        const frame_slot slot{static_cast<std::uint32_t>(serial_ % frames_.size())};
        auto& frame = frames_[slot.value];
        timeline_.wait(frame.completion);
        this->collect();
        for (const auto& pool : frame.pools) {
            if (const auto result = vkResetCommandPool(device_, pool, 0); result != VK_SUCCESS)
                throw vk::vk_error{result, "reset render graph command pool"};
        }
        recording_ = true;
        ++serial_;
        return {*this, slot, serial_};
    }
    [[nodiscard]] VkCommandBuffer command(const recording_frame& frame, std::uint32_t worker = 0) const noexcept {
        this->check_frame(frame);
        assert(worker < frames_[frame.slot_.value].commands.size());
        return frames_[frame.slot_.value].commands[worker];
    }
    [[nodiscard]] VkCommandPool command_pool(const recording_frame& frame, std::uint32_t worker = 0) const noexcept {
        this->check_frame(frame);
        assert(worker < frames_[frame.slot_.value].pools.size());
        return frames_[frame.slot_.value].pools[worker];
    }
    [[nodiscard]] submission_ticket submit(recording_frame&& frame, std::span<const graphic::recorded_command> commands,
        presentation_sync presentation = {},
        std::span<const VkSemaphoreSubmitInfo> external_waits = {}) {
        this->check_frame(frame);
        if (presentation && (presentation.rendered == VK_NULL_HANDLE || presentation.first_use == 0))
            throw graph_error{"presentation synchronization requires both semaphores and a first-use stage"};
        auto& storage = frames_[frame.slot_.value];
        auto& buffers = storage.buffers; buffers.clear();
        auto& images = storage.images; images.clear();
        const auto value = submitted_ + 1;
        try {
            buffers.reserve(commands.size()); images.reserve(commands.size());
            for (const auto& command : commands) {
                buffers.push_back({VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, command.command, 0});
                if (command.images) images.push_back(command.images);
            }
            auto& waits = storage.waits; waits.assign(external_waits.begin(), external_waits.end());
            if (presentation) waits.push_back({VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr,
                presentation.acquired, 0, presentation.first_use, 0});
            std::array signals{
                VkSemaphoreSubmitInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, timeline_.get(), value, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0},
                VkSemaphoreSubmitInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}
            };
            if (presentation) signals[1] = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr,
                presentation.rendered, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0};
            const VkSubmitInfo2 info{
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                .waitSemaphoreInfoCount = static_cast<std::uint32_t>(waits.size()),
                .pWaitSemaphoreInfos = waits.data(),
                .commandBufferInfoCount = static_cast<std::uint32_t>(buffers.size()),
                .pCommandBufferInfos = buffers.data(),
                .signalSemaphoreInfoCount = presentation ? 2u : 1u,
                .pSignalSemaphoreInfos = signals.data()
            };
            if (const auto result = submission_.submit(info); result != VK_SUCCESS) {
                throw vk::vk_error{result, "submit render graph frame"};
            }
        } catch (...) {
            images.clear();
            throw;
        }
        submitted_ = value;
        frames_[frame.slot_.value].completion = value;
        frame.owner_ = nullptr;
        recording_ = false;
        return {timeline_.get(), value};
    }
    [[nodiscard]] submission_ticket submit(recording_frame&& frame, std::span<const VkCommandBuffer> commands,
        presentation_sync presentation = {},
        std::span<const VkSemaphoreSubmitInfo> external_waits = {}) {
        std::vector<graphic::recorded_command> packets;
        packets.reserve(commands.size());
        for (auto command : commands) packets.emplace_back(command);
        return submit(std::move(frame), std::span<const graphic::recorded_command>{packets}, presentation, external_waits);
    }
    void cancel(recording_frame&& frame) noexcept {
        this->check_frame(frame);
        frame.owner_ = nullptr;
        recording_ = false;
    }
    void wait(submission_ticket ticket) const {
        assert(ticket.timeline == timeline_.get() && ticket.value <= submitted_);
        timeline_.wait(ticket.value);
    }
    void wait_idle() {
        timeline_.wait(submitted_);
        this->collect();
    }
    void retire(submission_ticket ticket, std::move_only_function<void() noexcept> dispose) {
        assert(ticket.timeline == timeline_.get() && ticket.value <= submitted_);
        retired_.push_back({ticket.value, std::move(dispose)});
    }
};

}
