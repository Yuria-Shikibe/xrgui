module;

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

export module mo_yanxi.backend.vulkan.context;
import std;

import mo_yanxi.vk.queue_access;

import mo_yanxi.vk;
import mo_yanxi.vk.util;
import mo_yanxi.vk.cmd;
export import mo_yanxi.graphic.render_graph.frame;

import mo_yanxi.backend.glfw.window;

import mo_yanxi.meta_programming;
import mo_yanxi.circular_array;
import mo_yanxi.heterogeneous;

export import mo_yanxi.vk.universal_handle;

using namespace mo_yanxi::vk;

namespace mo_yanxi::backend::vulkan{
struct InFlightData{
	semaphore fetch_semaphore{};
};


struct SwapChainFrameData{
	VkImage image{};
	vk::image_view image_view{};
	VkCommandBuffer post_command{};
	semaphore flush_semaphore{};
};

/**
 * @return All Required Extensions
 */
std::vector<const char*> get_required_extensions();


export
struct swap_chain_staging_image_data{
	VkImage image{};
	VkExtent2D extent{};

	bool clear{};
	bool force_blit{};
	std::uint32_t owner_queue_family{};

	VkPipelineStageFlags2 src_stage{};
	VkAccessFlags2 src_access{};
	VkPipelineStageFlags2 dst_stage{};
	VkAccessFlags2 dst_access{};

	VkImageLayout src_layout{};
	VkImageLayout dst_layout{VK_IMAGE_LAYOUT_UNDEFINED};
};

export
	struct output_frame_token;

export
class context{
private:
	instance instance{};

	window_instance window_{};

	physical_device physical_device{};
	logical_device device{};

	allocator allocator_{};
	validation_entry validationEntry{};


	//Swap Chains
	exclusive_handle_member<VkSwapchainKHR> last_swap_chain{nullptr};
	exclusive_handle_member<VkSwapchainKHR> swap_chain{};
	exclusive_handle_member<VkSurfaceKHR> surface{};
	VkExtent2D swap_chain_extent{};
	VkFormat swapChainImageFormat{};
	std::vector<SwapChainFrameData> swap_chain_frames{};
	std::array<InFlightData, 3> sync_arr{};
	std::unique_ptr<graphic::render_graph::frame_scheduler> frame_scheduler_;
	swap_chain_staging_image_data final_staging_image{};

	string_hash_map<std::move_only_function<void(context&, const window_instance::resize_event&) const>> eventManager{};

	std::vector<void(*)() noexcept> append_disposers{};

public:
	[[nodiscard]] context() = default;

	[[nodiscard]] explicit(false) context(const VkApplicationInfo& app_info){
		init(app_info);
	}

	explicit(false) operator context_info() const noexcept{
		return {instance, physical_device, device};
	}

	void set_staging_image(const swap_chain_staging_image_data& image_data) noexcept{
		this->final_staging_image = image_data;
	}

	[[nodiscard]] std::uint32_t output_image_count() const noexcept{
		return static_cast<std::uint32_t>(swap_chain_frames.size());
	}

	[[nodiscard]] render_output_image output_image(const std::uint32_t index) const{
		const auto& frame = swap_chain_frames.at(index);
		return {
			.handle = {frame.image, frame.image_view},
			.extent = swap_chain_extent,
			.format = swapChainImageFormat,
			.index = index,
		};
	}

	[[nodiscard]] std::optional<output_frame_token> acquire_output_frame();
	[[nodiscard]] graphic::render_graph::frame_scheduler& frames() noexcept { return *frame_scheduler_; }
	graphic::render_graph::submission_ticket submit_output_frame(output_frame_token& token, std::span<const graphic::recorded_command> commands);

	void present_output_frame(const output_frame_token& token);

	void flush(output_frame_token& token, std::span<const graphic::recorded_command> commands);

	void submit_graphics(
		VkCommandBuffer commandBuffer,
		VkFence fence = nullptr,
		VkSemaphore toWait = nullptr,
		VkSemaphore toSignal = nullptr,
		VkPipelineStageFlags2 wait_before = VK_PIPELINE_STAGE_2_NONE,
		VkPipelineStageFlags2 signal_after = VK_PIPELINE_STAGE_2_NONE
	) const{
		cmd::submit_command(device.submission(device.primary_graphics_queue()), commandBuffer, fence, toWait, wait_before, toSignal,
		                    signal_after);
	}

	void wait_on_graphic() const{
		waitOnQueue(device.submission(graphic_queue()));
	}

	void wait_on_compute() const{
		waitOnQueue(device.submission(compute_queue()));
	}

	void wait_on_device() const;
    void notify_submission_waiters() const noexcept { device.submissions().notify(); }
    void pump_submissions() const noexcept { device.submissions().pump(); }
    template<class Predicate> void wait_with_submissions(Predicate&& ready) const {
        device.submissions().wait_until(std::forward<Predicate>(ready));
    }

	[[nodiscard]] VkQueue graphic_queue() const noexcept{
		return device.primary_graphics_queue();
	}

	[[nodiscard]] VkQueue compute_queue() const noexcept{
		return device.primary_compute_queue();
	}


	[[nodiscard]] std::uint32_t graphic_family() const noexcept{
		return physical_device.queues.graphic.index;
	}

	[[nodiscard]] std::uint32_t present_family() const noexcept{
		return physical_device.queues.present.index;
	}

	[[nodiscard]] std::uint32_t compute_family() const noexcept{
		return physical_device.queues.compute.index;
	}


	[[nodiscard]] VkInstance get_instance() const noexcept{
		return instance;
	}

	[[nodiscard]] VkPhysicalDevice get_physical_device() const noexcept{
		return physical_device;
	}

	[[nodiscard]] const logical_device& get_device() const noexcept{
		return device;
	}

	[[nodiscard]] const allocator& get_allocator() const noexcept{
		return allocator_;
	}

	[[nodiscard]] allocator& get_allocator() noexcept{
		return allocator_;
	}

	[[nodiscard]] VkExtent2D get_extent() const noexcept{
		auto sz = window().get_size();
		sz.width = sz.width ? sz.width : 32;
		sz.height = sz.height ? sz.height : 32;
		return sz;
	}

	[[nodiscard]] VkExtent3D get_extent3() const noexcept{
		return {window().get_size().width, window().get_size().height, static_cast<std::uint32_t>(1)};
	}

	[[nodiscard]] VkRect2D get_screen_area() const noexcept{
		return {{}, get_extent()};
	}

	context(const context& other) = delete;
	context(context&& other) noexcept = default;
	context& operator=(const context& other) = delete;
	context& operator=(context&& other) noexcept = default;

	~context(){
		if(device){
            device.submissions().wait_idle();
			for(auto append_disposer : append_disposers){
				std::invoke(append_disposer);
			}
			swap_chain_frames.clear();
			vkDestroySwapchainKHR(device, swap_chain, nullptr);
			if(last_swap_chain) vkDestroySwapchainKHR(device, last_swap_chain, nullptr);
		}
		if(instance) vkDestroySurfaceKHR(instance, surface, nullptr);
	}

	[[nodiscard]] window_instance& window() noexcept{
		return window_;
	}

	[[nodiscard]] const window_instance& window() const noexcept{
		return window_;
	}

	void register_post_resize(const std::string_view name,
	                          std::move_only_function<void(context&, const window_instance::resize_event&) const>&&
	                          callback){
		auto [itr, suc] = eventManager.try_emplace(name, std::move(callback));
		if(suc){
			itr->second.operator()(*this, window_instance::resize_event{get_extent()});
		}
	}

	void add_dispose(std::convertible_to<void(*)() noexcept> auto fn){
		append_disposers.push_back(fn);
	}

	[[nodiscard]] allocator create_allocator(VmaAllocatorCreateFlags append_flags = 0) const{
		return vk::allocator{
				instance, physical_device, device, append_flags | VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT
			};
	}

	void record_post_command(std::span<const VkCommandBuffer> post_commands, bool no_fence_wait = false);
	void record_post_command(std::span<const vk::command_buffer> post_commands, bool no_fence_wait = false);

private:
	static void waitOnQueue(vk::queue_submission& queue){
		if(const auto rst = queue.wait_idle()){
			throw vk_error{rst, "Wait On Queue Failed"};
		}
	}

	void init(const VkApplicationInfo& app_info){
		auto exts = get_required_extensions();
		instance = vk::instance{app_info, exts};
		validationEntry = validation_entry{instance};

		window_ = window_instance{app_info.pApplicationName};
		surface = window_.create_surface(instance);

		create_device();
		frame_scheduler_ = std::make_unique<graphic::render_graph::frame_scheduler>(device.submission(graphic_queue()), graphic_family());

		for(auto& frame_data : sync_arr){
			frame_data.fetch_semaphore = semaphore{device};
		}

		allocator_ = vk::allocator{
				instance, physical_device, device,
				VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT | VMA_ALLOCATOR_CREATE_EXTERNALLY_SYNCHRONIZED_BIT
			};

		createSwapChain();
	}

	void createSwapChain(){
		const swap_chain_info swapChainSupport(physical_device, surface);
		const VkSurfaceFormatKHR surfaceFormat = swap_chain_info::choose_swap_surface_format(swapChainSupport.formats);
		swap_chain_extent = choose_swap_extent(swapChainSupport.capabilities);

		const queue_family_indices indices(physical_device, surface);
		const std::array queueFamilyIndices{indices.graphic.index, indices.present.index};

		std::uint32_t imageCount = swapChainSupport.capabilities.minImageCount + 1;
		if(swapChainSupport.capabilities.maxImageCount){
			imageCount = std::min(imageCount, swapChainSupport.capabilities.maxImageCount);
		}

		VkSwapchainCreateInfoKHR createInfo{
				.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
				.surface = surface,
				.minImageCount = imageCount,
				.imageFormat = surfaceFormat.format,
				.imageColorSpace = surfaceFormat.colorSpace,
				.imageExtent = swap_chain_extent,
				.imageArrayLayers = 1,
				.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
			};

		if(indices.graphic.index != indices.present.index){
			createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
			createInfo.queueFamilyIndexCount = 2;
			createInfo.pQueueFamilyIndices = queueFamilyIndices.data();
		} else{
			createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
			createInfo.queueFamilyIndexCount = 0;
			createInfo.pQueueFamilyIndices = nullptr;
		}

		createInfo.preTransform = swapChainSupport.capabilities.currentTransform;
		createInfo.oldSwapchain = last_swap_chain;

		//Set Window Alpha Blend Mode
		createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
		createInfo.presentMode = swap_chain_info::choose_swap_present_mode(swapChainSupport.presentModes);
		createInfo.clipped = true;

		if(auto rst = vkCreateSwapchainKHR(device, &createInfo, nullptr, swap_chain.as_data())){
			throw vk_error(rst, "Failed to create swap chain!");
		}


		if(last_swap_chain.handle){
			vkDestroySwapchainKHR(device, last_swap_chain.handle, nullptr);
			last_swap_chain.handle = nullptr;
		}

		swapChainImageFormat = surfaceFormat.format;

		createImageViews();
	}

	void createImageViews(){
		auto [images, rst] = enumerate(vkGetSwapchainImagesKHR, device.get(), swap_chain.handle);
		swap_chain_frames.clear();
		swap_chain_frames.resize(images.size());

		for(auto&& [index, imageGroup] : swap_chain_frames | std::ranges::views::enumerate){
			imageGroup.image = images[index];
			imageGroup.image_view = vk::image_view{
				device,
				VkImageViewCreateInfo{
					.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
					.image = imageGroup.image,
					.viewType = VK_IMAGE_VIEW_TYPE_2D,
					.format = swapChainImageFormat,
					.subresourceRange = {
						.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
						.baseMipLevel = 0,
						.levelCount = 1,
						.baseArrayLayer = 0,
						.layerCount = 1,
					}
				}
			};
			imageGroup.flush_semaphore = semaphore{device};
		}
	}

	[[nodiscard]] VkExtent2D choose_swap_extent(const VkSurfaceCapabilitiesKHR& capabilities) const{
		if(capabilities.currentExtent.width != std::numeric_limits<std::uint32_t>::max()){
			return capabilities.currentExtent;
		}

		auto size = window_.get_size();

		size.width = std::clamp(size.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
		size.height = std::clamp(size.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);

		return size;
	}

	void create_device();

	void recreate();
};

export
struct output_frame_token{
	render_output_image image;
	graphic::render_graph::recording_frame recording;
	VkSemaphore acquire_semaphore;
	VkSemaphore render_finished_semaphore;
	bool suboptimal{};
};
}
