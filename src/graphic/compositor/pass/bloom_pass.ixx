module;

#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.compositor.bloom;

import std;
export import mo_yanxi.graphic.compositor.sub_pass;
import mo_yanxi.shaders.xrgui;
import mo_yanxi.shader_builder.types;
import mo_yanxi.vk;
import mo_yanxi.math.vector2;

namespace mo_yanxi::graphic::compositor{
[[nodiscard]] constexpr std::uint32_t reverse_after(std::uint32_t value, std::uint32_t ceil) noexcept{
	if(value < ceil) return value;
	return (ceil * 2 - value - 1);
}

[[nodiscard]] constexpr std::uint32_t get_real_mip_level(std::uint32_t expected, math::u32size2 extent) noexcept{
	const auto rec = vk::get_recommended_mip_level(extent.x, extent.y);
	const auto minor_dim = std::min(extent.x, extent.y);
	const auto extent_max = minor_dim > 0
		? static_cast<std::uint32_t>(std::bit_width(minor_dim) - 1)
		: 0u;
	return std::min({expected, rec, extent_max});
}

namespace bloom_shader = shaders::xrgui::post_process_bloom;
using bloom_uniform_block = shader_builder::parameter_block<bloom_shader::bindings::param::element_layout>;
using bloom_defines = shader_builder::parameter_block<bloom_shader::bindings::defines::element_layout>;
template<class Binding>
inline constexpr binding_info bloom_binding{Binding::info.binding, Binding::info.set};

export
struct bloom_pass final : sub_pass_stage{
	using sub_pass_stage::sub_pass_stage;

	void set_scale(const float scale){
		const auto field = current_param.view().scale();
		if(field.get() != scale){
			field.set(scale);
			write_current_param_to_all_frames();
		}
	}

	void set_mix_factor(const float factor){
		const auto field = current_param.view().mix_factor();
		if(field.get() != factor){
			field.set(factor);
			write_current_param_to_all_frames();
		}
	}

	void set_strength(const float strengthSrc = 1.f, const float strengthDst = 1.f){
		const auto source = current_param.view().strength_src();
		const auto destination = current_param.view().strength_dst();
		if(source.get() != strengthSrc || destination.get() != strengthDst){
			source.set(strengthSrc);
			destination.set(strengthDst);
			write_current_param_to_all_frames();
		}
	}

	void set_strength_src(const float strengthSrc = 1.f){
		const auto field = current_param.view().strength_src();
		if(field.get() != strengthSrc){
			field.set(strengthSrc);
			write_current_param_to_all_frames();
		}
	}

	void set_strength_dst(const float strengthDst = 1.f){
		const auto field = current_param.view().strength_dst();
		if(field.get() != strengthDst){
			field.set(strengthDst);
			write_current_param_to_all_frames();
		}
	}

	void set_max_mip_level(std::uint32_t max_level){
		max_mip_level_ = max_level;
	}

private:
	bloom_uniform_block current_param = [] {
		bloom_uniform_block value;
		const auto fields = value.view();
		fields.scale().set(1.f);
		fields.strength_src().set(1.f);
		fields.strength_dst().set(1.f);
		fields.mix_factor().set(0.5f);
		return value;
	}();

	std::uint32_t max_mip_level_{7};

	void write_current_param_to_all_frames(){
		if(!uniform_buffer_){
			return;
		}

		vk::buffer_mapper mapper{uniform_buffer_};
		for(std::uint32_t frame_slot = 0; frame_slot < this->frame_count_; ++frame_slot){
			mapper.load_range(current_param.bytes(), this->uniform_frame_stride_ * frame_slot);
		}
	}

	struct mip_info{
		std::uint32_t total_mip_level;
		std::uint32_t target_scale;
	};

	[[nodiscard]] mip_info resolve_mip_info(const math::u32size2 extent) const{
		const int raw_scale = get_target_scale();
		if(raw_scale < 0){
			throw std::invalid_argument("Bloom target scale cannot be less than 0");
		}

		const auto total_mip_level = std::min(max_mip_level_, get_real_mipmap_level(extent));
		if(total_mip_level == 0){
			throw std::runtime_error("Bloom mip level resolved to zero");
		}

		const auto target_scale = std::min(static_cast<std::uint32_t>(raw_scale),
			total_mip_level > 0 ? total_mip_level - 1 : 0u);
		return {total_mip_level, target_scale};
	}

	[[nodiscard]] std::uint32_t get_required_mipmap_level() const noexcept{
		return sockets().at_out<image_requirement>(0).mip_level;
	}

	[[nodiscard]] std::uint32_t get_real_mipmap_level(const math::u32size2 extent) const noexcept{
		return get_real_mip_level(get_required_mipmap_level(), extent);
	}

	void prepare(const vk::allocator_usage& alloc,
		const pass_data& pass,
		const math::u32size2 extent,
		const std::uint32_t frame_count) override{
		sub_pass_stage::prepare(alloc, pass, extent, frame_count);
		if(samplers_.contains(bloom_binding<bloom_shader::bindings::input_image>)){
			const auto sampler = get_sampler_at(bloom_binding<bloom_shader::bindings::input_image>);
			samplers_.try_emplace(bloom_binding<bloom_shader::bindings::down_mipmap_sample>, sampler);
			samplers_.try_emplace(bloom_binding<bloom_shader::bindings::up_mipmap_sample>, sampler);
		}
		vk::buffer_mapper mapper{uniform_buffer_};
		for(std::uint32_t frame_slot = 0; frame_slot < this->frame_count_; ++frame_slot){
			mapper.load_range(current_param.bytes(), this->uniform_frame_stride_ * frame_slot);
		}
	}
	[[nodiscard]] std::vector<sub_pass_setup> build_sub_passes(const pass_data& pass,
		const math::u32size2 extent) const override{
		(void)pass;

		const auto [total_mip_level, target_scale] = resolve_mip_info(extent);
		const std::uint32_t total_passes = total_mip_level * 2 - target_scale;

		std::vector<sub_pass_setup> setups;
		setups.reserve(total_passes);
		for(std::uint32_t i = 0; i < total_passes; ++i){
			sub_pass_setup setup{};
			auto layer_info = get_current_defines(i, extent, total_mip_level);
			const auto fields = layer_info.view();
			const math::u32size2 layer_extent{fields.current_layer_extent().at(0).get(),
				fields.current_layer_extent().at(1).get()};
			if (layer_extent.x == 0 || layer_extent.y == 0) {
				throw std::runtime_error(std::format(
					"Bloom sub-pass {} has zero extent (extent={}x{}, mip={}/{})",
					i, extent.x, extent.y, fields.mip_index().get(), total_mip_level));
			}
			setup.push_constants.resize_and_overwrite(
				layer_info.bytes().size(),
				[&layer_info](std::byte* data, std::size_t, std::size_t requested_size) noexcept{
					std::memcpy(data, layer_info.bytes().data(), requested_size);
					return requested_size;
				});

			constexpr auto unit_size = bloom_shader::entry_points::main::workgroup_size;
			setup.dispatch.fixed_group_count = VkExtent3D{
				.width = static_cast<std::uint32_t>((layer_extent.x + unit_size[0] - 1) / unit_size[0]),
				.height = static_cast<std::uint32_t>((layer_extent.y + unit_size[1] - 1) / unit_size[1]),
				.depth = 1,
			};

			setup.bindings.push_back({.binding = bloom_binding<bloom_shader::bindings::down_mipmap_sample>, .view = {
				.base_mip_level = 0,
				.level_count = 0,
				.base_array_layer = 0,
				.layer_count = 1,
				.image_layout = VK_IMAGE_LAYOUT_GENERAL,
			}});

			setup.bindings.push_back({.binding = bloom_binding<bloom_shader::bindings::up_mipmap_sample>, .view = {
				.base_mip_level = 0,
				.level_count = 0,
				.base_array_layer = 0,
				.layer_count = 1,
				.image_layout = VK_IMAGE_LAYOUT_GENERAL,
			}});

			setup.bindings.push_back(sub_pass_binding_view{
				.binding = bloom_binding<bloom_shader::bindings::target>,
				.resource_slot = i < total_mip_level ? slot_pair{1, no_slot} : slot_pair{no_slot, 0},
				.view = {
				.base_mip_level = i < total_mip_level ? i : reverse_after(i, total_mip_level) - target_scale,
				.level_count = 1,
				.base_array_layer = 0,
				.layer_count = 1,
				.image_layout = VK_IMAGE_LAYOUT_GENERAL,
			}});

			setups.push_back(std::move(setup));
		}

		return setups;
	}
	[[nodiscard]] std::vector<sub_pass_baked_sync> bake_sub_pass_sync(const pass_data& pass,
		const math::u32size2 extent,
		std::span<const sub_pass_runtime_setup> prepared_sub_passes,
		const std::uint32_t frame_slot) const override{
		const auto [total_mip_level, target_scale] = resolve_mip_info(extent);
		std::vector<sub_pass_baked_sync> baked(prepared_sub_passes.size() > 1 ? prepared_sub_passes.size() - 1 : 0);

		const auto down_sample_image = std::get<image_entity>(pass.get_used_resources(frame_slot).get_in(1).resource);
		const auto up_sample_image = std::get<image_entity>(pass.get_used_resources(frame_slot).get_out(0).resource);

		for(std::uint32_t i = 0; i + 1 < prepared_sub_passes.size(); ++i){
			auto& sync = baked[i];
			VkImage image = VK_NULL_HANDLE;
			std::uint32_t mip_level = 0;

			if(i + 1 <= total_mip_level){
				image = down_sample_image.handle.image;
				mip_level = reverse_after(i, total_mip_level);
			} else{
				image = down_sample_image.handle.image;
				mip_level = reverse_after(i + 1, total_mip_level) + 1;
			}

			sync.image_barriers.push_back({
				.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
				.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
				.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
				.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
				.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
				.oldLayout = VK_IMAGE_LAYOUT_GENERAL,
				.newLayout = VK_IMAGE_LAYOUT_GENERAL,
				.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
				.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
				.image = image,
				.subresourceRange = {
					.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
					.baseMipLevel = mip_level,
					.levelCount = 1,
					.baseArrayLayer = 0,
					.layerCount = 1,
				}
			});

			if(i >= total_mip_level && i + 1 > total_mip_level){
				sync.image_barriers.push_back({
					.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
					.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
					.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
					.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
					.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
					.oldLayout = VK_IMAGE_LAYOUT_GENERAL,
					.newLayout = VK_IMAGE_LAYOUT_GENERAL,
					.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
					.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
					.image = up_sample_image.handle.image,
					.subresourceRange = {
						.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
						.baseMipLevel = reverse_after(i, total_mip_level) - target_scale,
						.levelCount = 1,
						.baseArrayLayer = 0,
						.layerCount = 1,
					}
				});
			}

			if(i + 1 == prepared_sub_passes.size() - 1 && i + 1 >= total_mip_level){
				sync.image_barriers.push_back({
					.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
					.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
					.srcAccessMask = VK_ACCESS_2_NONE,
					.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
					.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
					.oldLayout = VK_IMAGE_LAYOUT_GENERAL,
					.newLayout = VK_IMAGE_LAYOUT_GENERAL,
					.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
					.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
					.image = up_sample_image.handle.image,
					.subresourceRange = {
						.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
						.baseMipLevel = reverse_after(i + 1, total_mip_level) - target_scale,
						.levelCount = 1,
						.baseArrayLayer = 0,
						.layerCount = 1,
					}
				});
			}
		}

		return baked;
	}

private:
	bloom_defines get_current_defines(unsigned layerIndex, const math::u32size2 extent,
		const std::uint32_t total_mip_level) const noexcept{
		const auto layer_extent = [&] -> math::u32size2{
			if(layerIndex < total_mip_level){
				return {extent.x >> (layerIndex + 1), extent.y >> (layerIndex + 1)};
			} else{
				return {extent.x >> reverse_after(layerIndex, total_mip_level), extent.y >> reverse_after(layerIndex, total_mip_level)};
			}
		}();
		bloom_defines value;
		const auto fields = value.view();
		fields.current_layer_extent().at(0).set(layer_extent.x);
		fields.current_layer_extent().at(1).set(layer_extent.y);
		fields.mip_index().set(reverse_after(layerIndex, total_mip_level));
		fields.up_scaling().set(static_cast<std::uint32_t>(layerIndex >= total_mip_level));
		fields.total_layer().set(total_mip_level);
		fields.target_scale().set(static_cast<std::uint32_t>(std::max(0, get_target_scale())));
		return value;
	}

	[[nodiscard]] int get_target_scale() const {
		const auto& req = meta().sockets.at_out<image_requirement>(0);
		return std::get<int>(req.extent.extent);
	}
};

struct bloom_meta_config{
	int target_scale = 0;

	VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
	VkImageLayout target_layout = VK_IMAGE_LAYOUT_UNDEFINED;


	VkImageLayout get_target_layout() const noexcept{
		return target_layout != VK_IMAGE_LAYOUT_UNDEFINED ? target_layout : VK_IMAGE_LAYOUT_GENERAL;
	}
};

export
	[[nodiscard]] post_process_meta get_bloom_default_meta(
		shader_definition&& shader_info,
		bloom_meta_config config){
		post_process_meta meta{
				std::move(shader_info),
				{
					{bloom_binding<bloom_shader::bindings::input_image>, {0, no_slot}},
					{bloom_binding<bloom_shader::bindings::down_mipmap_sample>, {1, no_slot}},
					{bloom_binding<bloom_shader::bindings::up_mipmap_sample>, {no_slot, 0}},
					{bloom_binding<bloom_shader::bindings::target>, {no_slot, 0}},
				}
			};

	meta.set_format_at_in(1, config.format);
	meta.set_format_at_out(0, config.format);

	{
		auto& req = meta.sockets.at_out<image_requirement>(0);

		req.override_initial_layout = VK_IMAGE_LAYOUT_GENERAL;
		req.override_output_layout = config.get_target_layout();
		req.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
		req.mip_level = 6 - config.target_scale;
		req.extent.extent = config.target_scale;
	}

	{
		auto& req = meta.sockets.at_in<image_requirement>(1);

		req.override_initial_layout = req.override_output_layout = VK_IMAGE_LAYOUT_GENERAL;
		req.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
		req.mip_level = 6;
		req.extent.extent = 1;
	}

	return meta;
}

}
