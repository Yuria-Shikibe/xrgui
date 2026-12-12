module;

#include <vulkan/vulkan.h>
#ifndef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
#include <spirv_reflect.h>
#endif

export module mo_yanxi.graphic.shader_reflect;
import std;
export import mo_yanxi.graphic.shader_definition;

#ifdef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
import <spirv_reflect.h>;
#endif

namespace mo_yanxi::graphic{
constexpr VkFormat convert_image_format_to_vk_format(SpvImageFormat imageFormat) noexcept{
	switch(imageFormat){
	case SpvImageFormatUnknown : return VK_FORMAT_UNDEFINED;
	case SpvImageFormatRgba8 : return VK_FORMAT_R8G8B8A8_UNORM;
	case SpvImageFormatRgba8Snorm : return VK_FORMAT_R8G8B8A8_SNORM;
	case SpvImageFormatRgba8ui : return VK_FORMAT_R8G8B8A8_UINT;
	case SpvImageFormatRgba8i : return VK_FORMAT_R8G8B8A8_SINT;
	case SpvImageFormatR32ui : return VK_FORMAT_R32_UINT;
	case SpvImageFormatR32i : return VK_FORMAT_R32_SINT;
	case SpvImageFormatRgba16 : return VK_FORMAT_R16G16B16A16_UNORM;
	case SpvImageFormatRgba16Snorm : return VK_FORMAT_R16G16B16A16_SNORM;
	case SpvImageFormatRgba16ui : return VK_FORMAT_R16G16B16A16_UINT;
	case SpvImageFormatRgba16i : return VK_FORMAT_R16G16B16A16_SINT;
	case SpvImageFormatRgba16f : return VK_FORMAT_R16G16B16A16_SFLOAT;
	case SpvImageFormatR32f : return VK_FORMAT_R32_SFLOAT;
	case SpvImageFormatRgba32ui : return VK_FORMAT_R32G32B32A32_UINT;
	case SpvImageFormatRgba32i : return VK_FORMAT_R32G32B32A32_SINT;
	case SpvImageFormatRgba32f : return VK_FORMAT_R32G32B32A32_SFLOAT;
	case SpvImageFormatR8 : return VK_FORMAT_R8_UNORM;
	case SpvImageFormatR8Snorm : return VK_FORMAT_R8_SNORM;
	case SpvImageFormatR8ui : return VK_FORMAT_R8_UINT;
	case SpvImageFormatR8i : return VK_FORMAT_R8_SINT;
	case SpvImageFormatRg8 : return VK_FORMAT_R8G8_UNORM;
	case SpvImageFormatRg8Snorm : return VK_FORMAT_R8G8_SNORM;
	case SpvImageFormatRg8ui : return VK_FORMAT_R8G8_UINT;
	case SpvImageFormatRg8i : return VK_FORMAT_R8G8_SINT;
	case SpvImageFormatR16 : return VK_FORMAT_R16_UNORM;
	case SpvImageFormatR16Snorm : return VK_FORMAT_R16_SNORM;
	case SpvImageFormatR16ui : return VK_FORMAT_R16_UINT;
	case SpvImageFormatR16i : return VK_FORMAT_R16_SINT;
	case SpvImageFormatR16f : return VK_FORMAT_R16_SFLOAT;
	case SpvImageFormatRg16 : return VK_FORMAT_R16G16_UNORM;
	case SpvImageFormatRg16Snorm : return VK_FORMAT_R16G16_SNORM;
	case SpvImageFormatRg16ui : return VK_FORMAT_R16G16_UINT;
	case SpvImageFormatRg16i : return VK_FORMAT_R16G16_SINT;
	case SpvImageFormatRg16f : return VK_FORMAT_R16G16_SFLOAT;
	case SpvImageFormatR64ui : return VK_FORMAT_R64_UINT;
	case SpvImageFormatR64i : return VK_FORMAT_R64_SINT;
	default : return VK_FORMAT_UNDEFINED;
	}
}


// A value snapshot: no pointers into SPIRV-Reflect or the input bytecode.
export class shader_reflection{
	std::vector<shader_entry_schema> entries_;

public:
	explicit shader_reflection(vk::spirv_view code){
		const auto words = code.words();
		spv_reflect::ShaderModule module{words.size_bytes(), words.data(), SPV_REFLECT_MODULE_FLAG_NO_COPY};
		if(module.GetResult() != SPV_REFLECT_RESULT_SUCCESS) throw std::runtime_error("shader reflection failed");
		const auto& raw = module.GetShaderModule();
		for(const auto& ep : std::span{raw.entry_points, raw.entry_point_count}){
			shader_entry_schema entry{ep.name, static_cast<VkShaderStageFlagBits>(ep.shader_stage), {}};
			if(entry.stage == VK_SHADER_STAGE_COMPUTE_BIT){
				entry.schema.workgroup_size = {ep.local_size.x, ep.local_size.y, ep.local_size.z};
				if(std::ranges::any_of(entry.schema.workgroup_size, [](auto n){
					return n == 0 || n == std::numeric_limits<std::uint32_t>::max();
				}))
					throw std::invalid_argument("specialized or unresolved workgroup sizes are unsupported");
			}
			// Preserve the existing module-wide binding semantics.
			for(const auto& binding : std::span{raw.descriptor_bindings, raw.descriptor_binding_count}){
				resource_kind kind;
				switch(binding.descriptor_type){
				case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER : kind = resource_kind::sampler;
					break;
				case SPV_REFLECT_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : kind = resource_kind::combined_image_sampler;
					break;
				case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE : kind = resource_kind::sampled_image;
					break;
				case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE : kind = resource_kind::storage_image;
					break;
				case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER : kind = resource_kind::uniform_buffer;
					break;
				case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER : kind = resource_kind::storage_buffer;
					break;
				default : throw std::invalid_argument("unsupported reflected descriptor kind");
				}
				auto access = resource_access::read;
				if(kind == resource_kind::storage_buffer || kind == resource_kind::storage_image){
					const auto flags = binding.decoration_flags | binding.block.decoration_flags;
					const bool no_read = flags & SPV_REFLECT_DECORATION_NON_READABLE;
					const bool no_write = flags & SPV_REFLECT_DECORATION_NON_WRITABLE;
					if(no_read && no_write) throw std::invalid_argument("contradictory shader resource access");
					access = no_write
						         ? resource_access::read
						         : no_read
						         ? resource_access::write
						         : resource_access::read_write;
				}
				auto dimension = image_dimension::none;
				if(kind == resource_kind::sampled_image || kind == resource_kind::combined_image_sampler || kind ==
					resource_kind::storage_image){
					switch(binding.image.dim){
					case SpvDim1D : dimension = image_dimension::d1;
						break;
					case SpvDim2D : dimension = image_dimension::d2;
						break;
					case SpvDim3D : dimension = image_dimension::d3;
						break;
					case SpvDimCube : dimension = image_dimension::cube;
						break;
					default : throw std::invalid_argument("unsupported shader image dimension");
					}
				}
				entry.schema.bindings.push_back({
						{
							kind, access, dimension, binding.image.arrayed != 0, binding.image.ms != 0,
							binding.set, binding.binding, binding.count ? binding.count : std::dynamic_extent
						},
						binding.block.size, 0, static_cast<VkShaderStageFlags>(entry.stage),
						convert_image_format_to_vk_format(binding.image.image_format)
					});
			}
			if(raw.push_constant_block_count > 1) throw std::invalid_argument(
				"multiple push constant blocks are unsupported");
			for(const auto& block : std::span{raw.push_constant_blocks, raw.push_constant_block_count}){
				if(block.offset != 0) throw std::invalid_argument("nonzero push constant offsets are unsupported");
				entry.schema.bindings.push_back({
						{
							resource_kind::push_constant, resource_access::read,
							image_dimension::none, false, false, 0, 0, 1
						},
						block.size, 0, static_cast<VkShaderStageFlags>(entry.stage)
					});
			}
			entries_.push_back(std::move(entry));
		}
	}

	[[nodiscard]] std::span<const shader_entry_schema> entries() const & noexcept{ return entries_; }
	std::span<const shader_entry_schema> entries() const && = delete;

	[[nodiscard]] const shader_entry_schema& entry(VkShaderStageFlagBits stage, std::string_view name) const &{
		const auto found = std::ranges::find_if(entries_, [&](const auto& e){
			return e.name == name && e.stage == stage;
		});
		if(found == entries_.end()) throw std::invalid_argument("shader entry point or stage not found");
		return *found;
	}

	const shader_entry_schema& entry(VkShaderStageFlagBits, std::string_view) const && = delete;
};

// Preparation object for selecting multiple entries of one reflected module.
export class reflected_shader{
	std::vector<shader_definition> entries_;

public:
	reflected_shader(VkDevice device, vk::spirv_view code, std::string name = {}){
		const shader_reflection reflection{code};
		entries_ = shader_definition::from_schemas(device, code, reflection.entries(), std::move(name));
	}

	[[nodiscard]] shader_definition entry(VkShaderStageFlagBits stage, std::string_view name = "main",
	                                      vk::specialization_constants constants = {}) const{
		const auto found = std::ranges::find_if(entries_, [&](decltype(entries_)::const_reference e){
			return e.stage().stage() == stage && e.stage().entry() == name;
		});
		if(found == entries_.end()) throw std::invalid_argument("shader entry point or stage not found");
		return found->with_specializations(std::move(constants));
	}
};

export [[nodiscard]] reflected_shader load_reflected_shader(VkDevice device, const std::filesystem::path& path){
	const auto code = vk::read_spirv(path);
	return reflected_shader{device, code, path.stem().string()};
}

export struct push_constant_merge_context{
private:
	std::vector<VkPushConstantRange> ranges_;

public:
	void append(shader_schema_view schema){
		for(const auto& binding : schema.bindings){
			if(binding.info.kind != resource_kind::push_constant) continue;
			if(!binding.element_size || binding.element_size % 4 || binding.element_size > std::numeric_limits<
				std::uint32_t>::max()) throw std::invalid_argument("invalid push constant size");
			const auto size = static_cast<std::uint32_t>(binding.element_size);
			auto found = std::ranges::find(ranges_, size, &VkPushConstantRange::size);
			if(found == ranges_.end()) ranges_.push_back({binding.stages, 0, size});
			else found->stageFlags |= binding.stages;
		}
	}

	[[nodiscard]] std::span<const VkPushConstantRange> get_result() const & noexcept{ return ranges_; }
	[[nodiscard]] std::vector<VkPushConstantRange> get_result() && noexcept{ return std::move(ranges_); }
	void clear() noexcept{ ranges_.clear(); }
};
}
