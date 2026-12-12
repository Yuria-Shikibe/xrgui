module;

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

module mo_yanxi.backend.vulkan.context;
import mo_yanxi.vk.diagnostics;
import mo_yanxi.vk.queue_access;

namespace mo_yanxi::backend::vulkan{
constexpr inline std::array device_extensions{
		VK_KHR_SWAPCHAIN_EXTENSION_NAME,
		VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME,

		// VK_KHR_MAINTENANCE_5_EXTENSION_NAME,
		// VK_KHR_MAINTENANCE_4_EXTENSION_NAME,
		VK_KHR_MAINTENANCE_9_EXTENSION_NAME,
		// VK_KHR_SHADER_UNTYPED_POINTERS_EXTENSION_NAME,

		// VK_EXT_DESCRIPTOR_HEAP_EXTENSION_NAME,
		// VK_EXT_MESH_SHADER_EXTENSION_NAME,
		VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME,
	};

namespace RequiredFeatures{
constexpr VkPhysicalDeviceMeshShaderFeaturesEXT MeshShaderFeatures{
		[]{
			VkPhysicalDeviceMeshShaderFeaturesEXT features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT};

			features.meshShader = true;

			return features;
		}()
	};

constexpr VkPhysicalDeviceVulkan13Features PhysicalDeviceVulkan13Features{
		[]{
			VkPhysicalDeviceVulkan13Features features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};

			features.synchronization2 = true;
			features.dynamicRendering = true;
			features.maintenance4 = true;

			return features;
		}()
	};

constexpr VkPhysicalDeviceVulkan14Features PhysicalDeviceVulkan14Features{
		[]{
			VkPhysicalDeviceVulkan14Features features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES};


			return features;
		}()
	};

constexpr VkPhysicalDeviceShaderUntypedPointersFeaturesKHR UntypedPointer{
		[]{
			VkPhysicalDeviceShaderUntypedPointersFeaturesKHR features{
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_UNTYPED_POINTERS_FEATURES_KHR
				};

			features.shaderUntypedPointers = true;

			return features;
		}()
	};

constexpr VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR PhysicalDeviceComputeShaderDerivativesFeaturesKHR{
		[]{
			VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR features{
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR
				};

			features.computeDerivativeGroupQuads = true;
			features.computeDerivativeGroupLinear = true;

			return features;
		}()
	};

constexpr VkPhysicalDeviceVulkan12Features PhysicalDeviceVulkan12Features{
		[]{
			VkPhysicalDeviceVulkan12Features features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};

			features.bufferDeviceAddress = true;
			features.timelineSemaphore = true;
			features.separateDepthStencilLayouts = true;
			features.descriptorBindingPartiallyBound = true;
			features.runtimeDescriptorArray = true;
			features.scalarBlockLayout = true;

			return features;
		}()
	};

constexpr VkPhysicalDeviceVulkan11Features PhysicalDeviceVulkan11Features{
		[]{
			VkPhysicalDeviceVulkan11Features features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};

			features.storageBuffer16BitAccess = true;
			features.shaderDrawParameters = true;

			return features;
		}()
	};

constexpr VkPhysicalDeviceFeatures RequiredFeatures{
		[]{
			VkPhysicalDeviceFeatures features{};

			features.samplerAnisotropy = true;
			features.independentBlend = true;
			features.sampleRateShading = true;
			features.geometryShader = true;

			return features;
		}()
	};

constexpr VkPhysicalDeviceDescriptorBufferFeaturesEXT DescriptorBufferFeatures{
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT,
		.pNext = nullptr,
		.descriptorBuffer = true,
		.descriptorBufferCaptureReplay = false,
		.descriptorBufferImageLayoutIgnored = true,
		.descriptorBufferPushDescriptors = false
	};

constexpr VkPhysicalDeviceDescriptorHeapFeaturesEXT DescriptorHeapFeatures = []{
	VkPhysicalDeviceDescriptorHeapFeaturesEXT rst{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_HEAP_FEATURES_EXT};
	rst.descriptorHeap = true;
	return rst;
}();

constexpr VkPhysicalDeviceExtendedDynamicState3FeaturesEXT PhysicalDeviceExtendedDynamicState3Features = []{
	VkPhysicalDeviceExtendedDynamicState3FeaturesEXT rst{
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT
		};
	rst.extendedDynamicState3ColorBlendEnable = true;
	rst.extendedDynamicState3ColorBlendEquation = true;
	rst.extendedDynamicState3ColorWriteMask = true;
	return rst;
}();

const extension_chain extChain{
		PhysicalDeviceVulkan11Features,
		PhysicalDeviceVulkan12Features,
		PhysicalDeviceVulkan13Features,
		// PhysicalDeviceVulkan14Features,

		// UntypedPointer,

		PhysicalDeviceExtendedDynamicState3Features,

		DescriptorBufferFeatures,
		// DescriptorHeapFeatures,

		// MeshShaderFeatures,
	};
}


std::vector<const char*> get_required_extensions_glfw(){
	std::uint32_t glfwExtensionCount{};
	const char** glfwExtensions = glfwGetRequiredInstanceExtensions(&glfwExtensionCount);

	return {glfwExtensions, glfwExtensions + glfwExtensionCount};
}

std::vector<const char*> get_required_extensions(){
	auto extensions = get_required_extensions_glfw();

	bool debug_utils = enable_validation_layers;
#if MO_YANXI_GPU_DIAGNOSTICS
    std::uint32_t count{};
    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr) == VK_SUCCESS) {
        std::vector<VkExtensionProperties> available(count);
        if (vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data()) == VK_SUCCESS) {
            debug_utils |= std::ranges::any_of(available, [](const auto& extension) {
                return std::string_view{extension.extensionName} == VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
            });
        }
    }
#endif
    if (debug_utils) extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

	extensions.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);

	return extensions;
}

void context::flush(output_frame_token& token, std::span<const graphic::recorded_command> commands){
	const auto post = swap_chain_frames.at(token.image.index).post_command;
	if(!final_staging_image.image || post == VK_NULL_HANDLE)
		throw std::logic_error{"staging presentation requires a recorded output command"};
	std::vector<graphic::recorded_command> submission{commands.begin(), commands.end()};
	submission.push_back(post);
	this->submit_output_frame(token, submission);
	this->present_output_frame(token);
}

std::optional<output_frame_token> context::acquire_output_frame(){
    pump_submissions();
	auto recording = frame_scheduler_->begin_frame();
	auto& current_syncs = sync_arr[recording.slot().value];
	std::uint32_t imageIndex{};

	const VkAcquireNextImageInfoKHR acquire_info{
			.sType = VK_STRUCTURE_TYPE_ACQUIRE_NEXT_IMAGE_INFO_KHR,
			.pNext = nullptr,
			.swapchain = swap_chain,
			.timeout = std::numeric_limits<std::uint64_t>::max(),
			.semaphore = current_syncs.fetch_semaphore,
			.fence = nullptr,
			.deviceMask = 0x1
		};

	const auto result = vkAcquireNextImage2KHR(device, &acquire_info, &imageIndex);

	if(result == VK_ERROR_OUT_OF_DATE_KHR){
		frame_scheduler_->cancel(std::move(recording));
		recreate();
		return std::nullopt;
	} else if(result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR){
		frame_scheduler_->cancel(std::move(recording));
		throw vk_error(result, "failed to acquire swap chain image!");
	}

	return output_frame_token{
		.image = output_image(imageIndex),
		.recording = std::move(recording),
		.acquire_semaphore = current_syncs.fetch_semaphore,
		.render_finished_semaphore = swap_chain_frames[imageIndex].flush_semaphore,
		.suboptimal = result == VK_SUBOPTIMAL_KHR,
	};
}

graphic::render_graph::submission_ticket context::submit_output_frame(output_frame_token& token, std::span<const graphic::recorded_command> commands){
	return frame_scheduler_->submit(std::move(token.recording), commands,
		graphic::render_graph::presentation_sync{token.acquire_semaphore, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, token.render_finished_semaphore});
}

void context::present_output_frame(const output_frame_token& token){
	const VkPresentInfoKHR info{
			.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
			.pNext = nullptr,
			.waitSemaphoreCount = 1,
			.pWaitSemaphores = &token.render_finished_semaphore,
			.swapchainCount = 1,
			.pSwapchains = swap_chain.as_data(),
			.pImageIndices = &token.image.index,
			.pResults = nullptr,
		};

	const auto result = device.submission(device.present_queue()).present(info);

	if(result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR || token.suboptimal || window_.check_resized()){
		recreate();
	} else if(result != VK_SUCCESS){
		throw vk_error(result, "Failed to present swap chain image!");
	}
}

void context::wait_on_device() const{
    frame_scheduler_->wait_idle();
	if(const auto rst = device.submissions().wait_idle()){
		throw vk_error{rst, "Failed to wait on device."};
	}
}


void context::record_post_command(std::span<const vk::command_buffer> post_commands, bool no_fence_wait){
	std::vector<VkCommandBuffer> command_handles{};
	command_handles.reserve(post_commands.size());
	for(const auto& command : post_commands){
		command_handles.push_back(command);
	}
	record_post_command(command_handles, no_fence_wait);
}

void context::record_post_command(std::span<const VkCommandBuffer> post_commands, bool no_fence_wait){
	auto& image_data = final_staging_image;


	if(!no_fence_wait){
		frame_scheduler_->wait_idle();
	}

	if(!image_data.image){
		for(auto&& swap_chain_frame : swap_chain_frames){
			swap_chain_frame.post_command = VK_NULL_HANDLE;
		}
		return;
	}

	if(post_commands.size() != swap_chain_frames.size()){
		throw std::invalid_argument{"post command count must match swap chain frame count"};
	}

	cmd::barrier_batch dependency_gen{};
	constexpr VkImageSubresourceRange subresource_range{
			VK_IMAGE_ASPECT_COLOR_BIT,
			0, 1, 0, 1
		};


	for(std::size_t index = 0; index < swap_chain_frames.size(); ++index){
		auto& swap_chain_frame = swap_chain_frames[index];
		const auto bf = post_commands[index];
		if(bf == VK_NULL_HANDLE){
			throw std::invalid_argument{"post command buffer must not be null"};
		}
		swap_chain_frame.post_command = bf;

		if(const auto rst = vkResetCommandBuffer(bf, 0)){
			throw vk_error{rst, "Failed to reset post command buffer"};
		}

		cmd::begin(bf, VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT);
        {
        vk::diagnostics::recording_scope gpu_recording{[&] { return static_cast<VkDevice>(device); }, bf, [] { return "Present transfer"; }};

		{
			dependency_gen.push(
				image_data.image,
				image_data.src_stage,
				image_data.src_access,
				VK_PIPELINE_STAGE_2_TRANSFER_BIT,
				VK_ACCESS_2_TRANSFER_READ_BIT,
				image_data.src_layout,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				subresource_range,
				image_data.owner_queue_family,
				graphic_family()
			);


			dependency_gen.push(
				swap_chain_frame.image,

				VK_PIPELINE_STAGE_2_TRANSFER_BIT,
				VK_ACCESS_2_NONE,
				VK_PIPELINE_STAGE_2_TRANSFER_BIT,
				VK_ACCESS_2_TRANSFER_WRITE_BIT,
				VK_IMAGE_LAYOUT_UNDEFINED,
				VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				subresource_range
			);

			dependency_gen.apply(bf);
		}


		if(!image_data.force_blit && image_data.extent.width == get_extent().width && image_data.extent.height == get_extent().height){
			vk::diagnostics::label_scope transfer_label{bf, [] { return "Copy to swapchain"; }};
			cmd::copy_image_to_image(
				bf,
				image_data.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				swap_chain_frame.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, {
					VkImageCopy{
						.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
						.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
						.extent = get_extent3()
					}
				}
			);
		} else{
			vk::diagnostics::label_scope transfer_label{bf, [] { return "Blit to swapchain"; }};
			cmd::image_blit(
				bf,
				image_data.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				swap_chain_frame.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				VK_FILTER_LINEAR, {
					VkImageBlit{
						.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
						.srcOffsets = {
							{},
							{
								static_cast<std::int32_t>(image_data.extent.width),
								static_cast<std::int32_t>(image_data.extent.height), 1
							}
						},
						.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
						.dstOffsets = {
							{},
							{
								static_cast<std::int32_t>(swap_chain_extent.width),
								static_cast<std::int32_t>(swap_chain_extent.height), 1
							}
						}
					}
				}
			);
		}

		if(image_data.clear){
			dependency_gen.push(
				image_data.image,
				VK_PIPELINE_STAGE_2_TRANSFER_BIT,
				VK_ACCESS_2_TRANSFER_READ_BIT,
				VK_PIPELINE_STAGE_2_TRANSFER_BIT,
				VK_ACCESS_2_TRANSFER_WRITE_BIT,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				subresource_range
			);
			dependency_gen.apply(bf);

			vk::diagnostics::label_scope transfer_label{bf, [] { return "Clear staging image"; }};
			cmd::clear_color_image(
				bf,
				image_data.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				{}, {subresource_range});
		}

		{
			dependency_gen.push_post_write(
				swap_chain_frame.image,
				VK_PIPELINE_STAGE_2_TRANSFER_BIT,
				0,
				VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
				subresource_range
			);

			VkImageLayout current_staging_layout = image_data.clear
				                                       ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
				                                       : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			VkAccessFlags2 current_access = image_data.clear
				                                ? VK_ACCESS_2_TRANSFER_WRITE_BIT
				                                : VK_ACCESS_2_TRANSFER_READ_BIT;

			if(image_data.dst_layout != VK_IMAGE_LAYOUT_UNDEFINED)
				dependency_gen.push(
					image_data.image,
					VK_PIPELINE_STAGE_2_TRANSFER_BIT,
					current_access,
					image_data.dst_stage,
					image_data.dst_access,
					current_staging_layout,
					image_data.dst_layout,
					subresource_range,
					graphic_family(),
					image_data.owner_queue_family
				);
			dependency_gen.apply(bf);
		}

        }
		cmd::end(bf);
	}
}
void context::create_device() {
	auto [devices, rst] = enumerate(vkEnumeratePhysicalDevices, static_cast<VkInstance>(instance));

	if (devices.empty()) {
		throw std::runtime_error("Failed to find GPUs with Vulkan support!");
	}

	std::multimap<std::uint32_t, struct physical_device, std::greater<std::uint32_t>> candidates{};

	std::println("[Vulkan] Found {} physical device(s), starting evaluation...", devices.size());

	for (const auto& device : devices) {
		auto d = vk::physical_device{device};
		std::uint32_t score = d.rate_device();
		std::println("-> Found device: {} (Initial score: {})", d.get_name(), score);
		candidates.insert(std::make_pair(score, d));
	}

	for (const auto& [score, device] : candidates) {
		std::println("Evaluating candidate: {} (Score: {})", device.get_name(), score);

		if (score == 0) {
			std::println("  [Skip] Device score is 0, rejected.");
			continue;
		}

		if (device.valid(surface, device_extensions)) {
			physical_device = device;
			break;
		}
	}

	if (!physical_device) {
		std::println(std::cerr, "[Vulkan] Failed to find a suitable GPU");
		throw unqualified_error("Failed to find a suitable GPU!");
	} else {
		std::println("[Vulkan] Final selection: {}", physical_device.get_name());
	}

	physical_device.cache_properties(surface);

	device = logical_device{
		physical_device, physical_device.queues,
		device_extensions,
		RequiredFeatures::RequiredFeatures, RequiredFeatures::extChain
	};
}

void context::recreate(){
	(void)window_.check_resized();

	while(window_.iconified() || window_.get_size().width == 0 || window_.get_size().height == 0){
		pump_submissions();
        window_.poll_events();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}

	frame_scheduler_->wait_idle();
	wait_on_graphic();
	if(graphic_family() != present_family()){
		waitOnQueue(device.submission(device.present_queue()));
	}

	swap_chain_frames.clear();
	last_swap_chain.handle = swap_chain;

	createSwapChain();

	for(const auto& reference : eventManager | std::views::values){
		reference(*this, window_instance::resize_event(get_extent()));
	}
}
}
