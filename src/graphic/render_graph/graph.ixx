module;
#include <vulkan/vulkan.h>

#if !defined(XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE) || defined(__RESHARPER__)
#include "plf_hive.h"
#endif

export module mo_yanxi.graphic.render_graph;
import std;
import mo_yanxi.pred_optional;

#ifdef XRGUI_FUCK_MSVC_INCLUDE_CPP_HEADER_IN_MODULE
import <plf_hive.h>;
#endif

export import mo_yanxi.graphic.resource_types;
export import mo_yanxi.referenced_ptr;

export namespace mo_yanxi::graphic::render_graph{
class graph;
class pass_builder;
class compiled_graph;


class graph_identity {
	struct token : mo_yanxi::referenced_object {};
	mo_yanxi::referenced_ptr<token> token_;
	friend graph;
	explicit graph_identity(std::in_place_t) : token_(std::in_place) {}
public:
	graph_identity() = default;
	[[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(token_); }
	bool operator==(const graph_identity&) const = default;
};

using optional_graph_index = mo_yanxi::sentinel_optional<std::uint32_t, std::numeric_limits<std::uint32_t>::max()>;

enum class pass_kind{ graphics, compute, transfer, native };

enum class resource_lifetime{ transient, persistent, external };

enum class initial_content{ undefined, initialized };

struct frame_slot{
	std::uint32_t value;
	constexpr bool operator==(const frame_slot&) const = default;
};

struct swapchain_image_index{
	std::uint32_t value;
	constexpr bool operator==(const swapchain_image_index&) const = default;
};

struct resource_key{
	graph_identity graph;
	std::uint32_t index{};
	std::uint32_t version{};
	std::uint32_t generation{};
	bool operator==(const resource_key&) const = default;
};

// Immutable external sampler state has identity but no content versions or barriers.
class sampler_ref {
    friend graph;

    graph_identity owner_;
    std::uint32_t index_{};

    sampler_ref(graph_identity owner, std::uint32_t index) : owner_(std::move(owner)), index_(index) {}
public:
    sampler_ref() = default;
    [[nodiscard]] const graph_identity& owner() const noexcept { return owner_; }
    [[nodiscard]] std::uint32_t index() const noexcept { return index_; }
    [[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(owner_); }
    bool operator==(const sampler_ref&) const = default;
};

class image_ref{
	friend graph;
	friend pass_builder;
	resource_key key_;

	explicit image_ref(resource_key key) noexcept : key_(key){
	}

public:
	image_ref() = default;
	[[nodiscard]] resource_key key() const noexcept{ return key_; }
	[[nodiscard]] explicit operator bool() const noexcept{ return static_cast<bool>(key_.graph); }
	bool operator==(const image_ref&) const = default;
};

template <class T>
class buffer_ref{
	friend graph;
	friend pass_builder;
	resource_key key_;

	explicit buffer_ref(resource_key key) noexcept : key_(key){
	}

public:
	buffer_ref() = default;
	using element_type = T;
	[[nodiscard]] resource_key key() const noexcept{ return key_; }
	[[nodiscard]] explicit operator bool() const noexcept{ return static_cast<bool>(key_.graph); }
	bool operator==(const buffer_ref&) const = default;
};

struct image_range{
	VkImageAspectFlags aspects{VK_IMAGE_ASPECT_COLOR_BIT};
	std::uint32_t first_mip{};
	std::uint32_t mip_count{1};
	std::uint32_t first_layer{};
	std::uint32_t layer_count{1};

	constexpr bool operator==(const image_range&) const = default;

	//TODO use implicit operator VkImageSubresourceRange() instead
	[[nodiscard]] VkImageSubresourceRange vulkan() const noexcept{
		return {
				.aspectMask = aspects,
			.baseMipLevel = first_mip,
			.levelCount = mip_count,
				.baseArrayLayer = first_layer,
				.layerCount = layer_count
			};
	}
};

struct buffer_range{
	VkDeviceSize offset;
	VkDeviceSize size;
	constexpr bool operator==(const buffer_range&) const = default;
};

struct image_view{
	image_ref image;
	image_range range;
	[[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(image); }
};

template <class T>
struct buffer_view{
	buffer_ref<T> buffer;
	buffer_range range;
};

struct image_desc{
	//TODO use VK_FORMAT_UNDEFINED as default
	VkFormat format{VK_FORMAT_R16G16B16A16_SFLOAT};
	VkExtent3D extent{.width = 1, .height = 1, .depth = 1};
	std::uint32_t mip_levels{1};
	std::uint32_t array_layers{1};
	VkSampleCountFlagBits samples{VK_SAMPLE_COUNT_1_BIT};
	VkImageType type{VK_IMAGE_TYPE_2D};
	VkImageAspectFlags aspects{VK_IMAGE_ASPECT_COLOR_BIT};
	VkImageCreateFlags flags{};

	[[nodiscard]] image_range full_range() const noexcept{
		return {
				.aspects = aspects, .first_mip = 0, .mip_count = mip_levels, .first_layer = 0,
				.layer_count = array_layers
			};
	}
};

struct buffer_desc{
	VkDeviceSize size;
	VkDeviceSize element_stride;
};

struct access_state{
	VkPipelineStageFlags2 stages{};
	VkAccessFlags2 access{};
	constexpr bool operator==(const access_state&) const = default;
};

struct image_state{
	access_state scope{};
	VkImageLayout layout{VK_IMAGE_LAYOUT_UNDEFINED};
	constexpr bool operator==(const image_state&) const = default;
};

template <resource_access Access>
struct image_access{
	static constexpr resource_access mode = Access;
	image_state state;
	VkImageUsageFlags usage;
};

template <resource_access Access>
struct buffer_access{
	static constexpr resource_access mode = Access;
	access_state state;
	VkBufferUsageFlags usage;
};

[[nodiscard]] constexpr auto sampled(VkPipelineStageFlags2 stages) noexcept{
	return image_access<resource_access::read>{
			.state = {
				.scope = {.stages = stages, .access = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
				.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
			},
			.usage = VK_IMAGE_USAGE_SAMPLED_BIT
		};
}

[[nodiscard]] constexpr auto presentation() noexcept{
	return image_access<resource_access::read>{
			.state = {.scope = {}, .layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR}, .usage = 0
		};
}

[[nodiscard]] constexpr auto storage_image_read(VkPipelineStageFlags2 stages) noexcept{
	return image_access<resource_access::read>{
			.state = {
				.scope = {.stages = stages, .access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT},
				.layout = VK_IMAGE_LAYOUT_GENERAL
			},
			.usage = VK_IMAGE_USAGE_STORAGE_BIT
		};
}

[[nodiscard]] constexpr auto storage_image_write(VkPipelineStageFlags2 stages) noexcept{
	return image_access<resource_access::write>{
			.state = {
				.scope = {.stages = stages, .access = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
				.layout = VK_IMAGE_LAYOUT_GENERAL
			},
			.usage = VK_IMAGE_USAGE_STORAGE_BIT
		};
}

[[nodiscard]] constexpr auto storage_image_read_write(VkPipelineStageFlags2 stages) noexcept{
	return image_access<resource_access::read_write>{
			.state = {
				.scope = {
					.stages = stages,
					.access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT
				},
				.layout = VK_IMAGE_LAYOUT_GENERAL
			},
			.usage = VK_IMAGE_USAGE_STORAGE_BIT
		};
}

[[nodiscard]] constexpr auto color_write() noexcept{
	return image_access<resource_access::write>{
			.state = {
				.scope = {
					.stages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
					.access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
				},
				.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
			},
			.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
		};
}

[[nodiscard]] constexpr auto color_read_write() noexcept{
	return image_access<resource_access::read_write>{
			.state = {
				.scope = {
					.stages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
					.access = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
				},
				.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
			},
			.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
		};
}

[[nodiscard]] constexpr auto depth_write() noexcept{
	return image_access<resource_access::write>{
			.state = {
				.scope = {
					.stages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
					VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
					.access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
				},
				.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
			},
			.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
		};
}

[[nodiscard]] constexpr auto depth_read_write() noexcept{
	return image_access<resource_access::read_write>{
			.state = {
				.scope = {
					.stages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
					VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
					.access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
					VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
				},
				.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
			},
			.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
		};
}

[[nodiscard]] constexpr auto transfer_image_read() noexcept{
	return image_access<resource_access::read>{
			.state = {
				.scope = {
					.stages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
					.access = VK_ACCESS_2_TRANSFER_READ_BIT
				},
				.layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
			},
			.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT
		};
}

[[nodiscard]] constexpr auto transfer_image_write() noexcept{
	return image_access<resource_access::write>{
			.state = {
				.scope = {
					.stages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
					.access = VK_ACCESS_2_TRANSFER_WRITE_BIT
				},
				.layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
			},
			.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT
		};
}

[[nodiscard]] constexpr auto storage_buffer_read(VkPipelineStageFlags2 stages) noexcept{
	return buffer_access<resource_access::read>{
			.state = {.stages = stages, .access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT},
			.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
		};
}

[[nodiscard]] constexpr auto storage_buffer_write(VkPipelineStageFlags2 stages) noexcept{
	return buffer_access<resource_access::write>{
			.state = {.stages = stages, .access = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
			.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
		};
}

[[nodiscard]] constexpr auto storage_buffer_read_write(VkPipelineStageFlags2 stages) noexcept{
	return buffer_access<resource_access::read_write>{
			.state = {
				.stages = stages,
				.access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT
			},
			.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
		};
}

[[nodiscard]] constexpr auto uniform_read(VkPipelineStageFlags2 stages) noexcept{
	return buffer_access<resource_access::read>{
			.state = {.stages = stages, .access = VK_ACCESS_2_UNIFORM_READ_BIT},
			.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT
		};
}

//TODO use constexpr global variable instead of functions
[[nodiscard]] constexpr auto indirect_read() noexcept{
	return buffer_access<resource_access::read>{
			.state = {
				.stages = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
				.access = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT
			},
			.usage = VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT
		};
}

//TODO use constexpr global variable instead of functions
[[nodiscard]] constexpr auto vertex_read() noexcept{
	return buffer_access<resource_access::read>{
			.state = {
				.stages = VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT,
				.access = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT
			},
			.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
		};
}

//TODO use constexpr global variable instead of functions
[[nodiscard]] constexpr auto index_read() noexcept{
	return buffer_access<resource_access::read>{
			.state = {
				.stages = VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT,
				.access = VK_ACCESS_2_INDEX_READ_BIT
			},
			.usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT
		};
}

//TODO use constexpr global variable instead of functions
[[nodiscard]] constexpr auto transfer_buffer_read() noexcept{
	return buffer_access<resource_access::read>{
			.state = {
				.stages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
				.access = VK_ACCESS_2_TRANSFER_READ_BIT
			},
			.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT
		};
}

//TODO use constexpr global variable instead of functions
[[nodiscard]] constexpr auto transfer_buffer_write() noexcept{
	return buffer_access<resource_access::write>{
			.state = {
				.stages = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
				.access = VK_ACCESS_2_TRANSFER_WRITE_BIT
			},
			.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT
		};
}

[[nodiscard]] constexpr bool reads(resource_access value) noexcept{
	return (value & resource_access::read) != resource_access::none;
}

[[nodiscard]] constexpr bool writes(resource_access value) noexcept{
	return (value & resource_access::write) != resource_access::none;
}

[[nodiscard]] constexpr bool overlaps(buffer_range a, buffer_range b) noexcept{
	return a.offset < b.offset + b.size && b.offset < a.offset + a.size;
}

[[nodiscard]] constexpr bool overlaps(image_range a, image_range b) noexcept{
	return (a.aspects & b.aspects) != 0 &&
		a.first_mip < b.first_mip + b.mip_count && b.first_mip < a.first_mip + a.mip_count &&
		a.first_layer < b.first_layer + b.layer_count && b.first_layer < a.first_layer + a.layer_count;
}
}

export namespace mo_yanxi::graphic::render_graph{
class graph_error : public std::runtime_error{
public:
	using std::runtime_error::runtime_error;
};

class pass_ref{
	friend graph;
	friend pass_builder;
	graph_identity graph_;
	std::uint32_t index_{};
	std::uint32_t generation_{};

	pass_ref(graph_identity graph, std::uint32_t index, std::uint32_t generation) noexcept : graph_(std::move(graph)), index_(index), generation_(generation){
	}

public:
	pass_ref() = default;
	[[nodiscard]] std::uint32_t index() const noexcept{ return index_; }
	[[nodiscard]] const graph_identity& owner() const noexcept{ return graph_; }
	[[nodiscard]] std::uint32_t generation() const noexcept{ return generation_; }
	[[nodiscard]] explicit operator bool() const noexcept{ return static_cast<bool>(graph_); }
	bool operator==(const pass_ref&) const = default;
};

struct resource_description{
	std::variant<image_desc, buffer_desc> description{};
	resource_lifetime lifetime{};
	initial_content content{};
	image_state initial_state{};
};

namespace graph_detail {
struct resource_version {
	std::uint32_t predecessor{};
	pass_ref producer{};
	bool valid{true};
};
struct image_export {
	image_state state{};
	optional_graph_index version{};
	VkImageUsageFlags usage{};
};
struct image_export_present {
	[[nodiscard]] constexpr bool operator()(const image_export& value) const noexcept {
		return value.version.has_value();
	}
};
struct empty_image_export {
	[[nodiscard]] constexpr image_export operator()() const noexcept { return {}; }
};
using optional_image_export = mo_yanxi::pred_optional<image_export, image_export_present, empty_image_export>;
struct compiled_access;
class resource_record : resource_description {
	friend mo_yanxi::graphic::render_graph::graph;
	friend mo_yanxi::graphic::render_graph::compiled_graph;
	friend compiled_access;
	optional_image_export export_{};
	VkImageUsageFlags image_usage{};
	VkBufferUsageFlags buffer_usage{};
	std::uint32_t latest_version{};
	std::vector<resource_version> versions{resource_version{}};
public:
	explicit resource_record(resource_description description) : resource_description(std::move(description)) {}
};
}

struct resource_use{
	resource_key resource;
	std::variant<image_range, buffer_range> range;
	resource_access access;
	image_state state;
	VkImageUsageFlags image_usage{};
	VkBufferUsageFlags buffer_usage{};
};

struct pass_record{
	std::string name;
	pass_kind kind;
	std::vector<resource_use> uses;
	std::vector<pass_ref> predecessors;
};

struct image_barrier{
	std::uint32_t resource;
	image_range range;

	image_state before;
	image_state after;
};

struct buffer_barrier{
	std::uint32_t resource;
	buffer_range range;

	access_state before;
	access_state after;
};

struct barrier_batch{
	//TODO support execution barrier?
	std::vector<image_barrier> images;
	std::vector<buffer_barrier> buffers;
};

class resource_interval{
	optional_graph_index first_pass_{};
	optional_graph_index last_pass_{};
public:
	[[nodiscard]] explicit operator bool() const noexcept { return first_pass_.has_value(); }
	[[nodiscard]] std::uint32_t first_pass() const noexcept { return *first_pass_; }
	[[nodiscard]] std::uint32_t last_pass() const noexcept { return *last_pass_; }
	void include(std::uint32_t pass) noexcept {
		if (!*this) first_pass_ = pass;
		last_pass_ = pass;
	}
};

class compiled_graph : public mo_yanxi::referenced_object{
	friend graph;
	friend graph_detail::compiled_access;

	graph_identity identity_{};
	std::uint32_t sampler_count_{};
	std::vector<resource_description> descriptions_{};
	std::vector<graph_detail::resource_record> resources_{};
	std::vector<resource_key> resource_keys_{};
	std::vector<pass_ref> pass_keys_{};
	std::unordered_map<std::uint32_t, std::uint32_t> resource_indices_;
	std::unordered_map<std::uint32_t, std::uint32_t> pass_indices_;
	std::vector<pass_record> passes_{};
	std::vector<std::uint32_t> order_{};
	std::vector<barrier_batch> barriers_{};
	barrier_batch epilogue_{};
	std::vector<resource_interval> lifetimes_{};
	compiled_graph() = default;

public:
	[[nodiscard]] const graph_identity& identity() const noexcept{ return identity_; }
	[[nodiscard]] std::uint32_t resolve(resource_key key) const;
	[[nodiscard]] std::uint32_t resolve(pass_ref pass) const;
	[[nodiscard]] std::uint32_t sampler_count() const noexcept { return sampler_count_; }
	void validate(sampler_ref sampler) const {
		if (sampler.owner() != identity_ || sampler.index() >= sampler_count_)
			throw graph_error{"sampler reference does not belong to this compiled graph"};
	}
	[[nodiscard]] std::span<const resource_description> resources() const noexcept{ return descriptions_; }
	[[nodiscard]] std::span<const pass_record> passes() const noexcept{ return passes_; }
	[[nodiscard]] std::span<const std::uint32_t> order() const noexcept{ return order_; }
	[[nodiscard]] std::span<const barrier_batch> barriers() const noexcept{ return barriers_; }
	[[nodiscard]] const barrier_batch& epilogue() const noexcept{ return epilogue_; }
	[[nodiscard]] std::span<const resource_interval> lifetimes() const noexcept{ return lifetimes_; }
	[[nodiscard]] bool same_structure(const compiled_graph& other) const noexcept;
};

namespace graph_detail {
// Internal allocation/compiler data, deliberately separate from the public descriptions.
struct compiled_access {
	struct allocation_requirements {
		VkImageUsageFlags image_usage;
		VkBufferUsageFlags buffer_usage;
		bool exported;
	};
	static allocation_requirements allocation(const compiled_graph& graph, std::uint32_t index) noexcept {
		const auto& entry = graph.resources_[index];
		return {entry.image_usage, entry.buffer_usage, entry.export_.has_value()};
	}
};
}

class graph{
	friend pass_builder;
	using resource_record = graph_detail::resource_record;
	// RDG objects and their reference counts belong to the render thread.
	const graph_identity identity_{std::in_place};
	std::uint32_t sampler_count_{};
	plf::hive<resource_record> resources_;

	struct resource_slot{
		resource_record* record{};
		std::uint32_t generation{};
	};

	struct pass_slot{
		// A vacant reusable slot must not construct a string and two vectors.
		std::optional<pass_record> record{};
		std::uint32_t generation{};
	};

	std::vector<resource_slot> resource_slots_{};
	std::vector<pass_slot> passes_{};
	[[nodiscard]] pass_record& pass(pass_ref ref);
	[[nodiscard]] const pass_record& pass(pass_ref ref) const;
	void refresh_versions();

	[[nodiscard]] resource_record& resource(resource_key key);
	[[nodiscard]] const resource_record& resource(resource_key key) const;
	[[nodiscard]] resource_key add_resource(resource_description description);
	[[nodiscard]] resource_record& allocation(resource_key key);
	[[nodiscard]] const resource_record& allocation(resource_key key) const;
	void remove_resource(resource_key key);
	void declare_image_export(image_ref image, image_state state, VkImageUsageFlags usage);
	void declare_use(pass_ref pass, resource_use use, VkImageUsageFlags image_usage, VkBufferUsageFlags buffer_usage);
	[[nodiscard]] resource_key declare_write(pass_ref pass, resource_use use,
	                                         VkImageUsageFlags image_usage, VkBufferUsageFlags buffer_usage);

public:
	graph() = default;

	//TODO allow copy?
	graph(const graph&) = delete;
	graph& operator=(const graph&) = delete;

	[[nodiscard]] const graph_identity& identity() const noexcept{ return identity_; }
	[[nodiscard]] bool contains(pass_ref ref) const noexcept;
	void validate(pass_ref ref) const { (void)this->pass(ref); }
	[[nodiscard]] sampler_ref import_sampler() {
		if (sampler_count_ == std::numeric_limits<std::uint32_t>::max())
			throw graph_error{"too many sampler resources"};
		return {identity_, sampler_count_++};
	}
	void validate(sampler_ref sampler) const {
		if (sampler.owner() != identity_ || sampler.index() >= sampler_count_)
			throw graph_error{"sampler reference does not belong to this graph"};
	}

	[[nodiscard]] image_ref create_image(
		image_desc description,
		resource_lifetime lifetime = resource_lifetime::transient);

	[[nodiscard]] image_ref import_image(
		image_desc description,
		image_state initial_state, initial_content content);

	template <class T = std::byte>
		requires (std::is_trivially_copyable_v<T>)
	[[nodiscard]] buffer_ref<T> create_buffer(
		std::size_t count,
		resource_lifetime lifetime = resource_lifetime::transient){

		if(count == 0 || count > std::numeric_limits<VkDeviceSize>::max() / sizeof(T)) throw graph_error{
				"buffer element count must describe a nonempty representable allocation"
			};

		if(lifetime == resource_lifetime::external) throw graph_error{
				"imported buffers require an explicit initial state"
			};

		return buffer_ref<T>{
				this->add_resource({
						.description = buffer_desc{.size = count * sizeof(T), .element_stride = sizeof(T)},
						.lifetime = lifetime, .content = initial_content::undefined, .initial_state = {}
					})
			};
	}

	template <class T = std::byte>
		requires (std::is_trivially_copyable_v<T>)
	[[nodiscard]] buffer_ref<T> import_buffer(
		std::size_t count,
		access_state initial_state,
		initial_content content){
		if (count == 0 || count > std::numeric_limits<VkDeviceSize>::max() / sizeof(T))
			throw graph_error{"buffer element count must describe a nonempty representable allocation"};

		return buffer_ref<T>{this->add_resource({
			.description = buffer_desc{count * sizeof(T), sizeof(T)}, .lifetime = resource_lifetime::external,
			.content = content, .initial_state = {.scope = initial_state}})};
	}

	// References returned here remain valid until this resource is removed or the graph is destroyed.
	[[nodiscard]] const resource_description& describe(image_ref image) const{
		return this->resource(image.key());
	}

	template <class T>
	[[nodiscard]] const resource_description& describe(buffer_ref<T> buffer) const{
		return this->resource(buffer.key());
	}

	// Removal rejects resources already used by a pass or exported. All versions identify the same allocation.
	void remove_image(image_ref image){ this->remove_resource(image.key()); }

	template <class T>
	void remove_buffer(buffer_ref<T> buffer){ this->remove_resource(buffer.key()); }

	[[nodiscard]] image_view view(image_ref image) const;
	[[nodiscard]] image_view view(image_ref image, image_range range) const;

	template <class T>
	[[nodiscard]] buffer_view<T> view(buffer_ref<T> buffer) const{
		const auto& desc = std::get<buffer_desc>(this->resource(buffer.key()).description);
		return {buffer, {0, desc.size}};
	}

	template <class T>
	[[nodiscard]] buffer_view<T> view(buffer_ref<T> buffer, std::size_t first, std::size_t count) const{
		const auto& desc = std::get<buffer_desc>(this->resource(buffer.key()).description);
		if(count == 0 || first > desc.size / sizeof(T) || count > desc.size / sizeof(T) - first) throw graph_error{
				"buffer view lies outside its allocation"
			};
		return {buffer, {first * sizeof(T), count * sizeof(T)}};
	}

	[[nodiscard]] pass_builder add_graphics(std::string name);
	[[nodiscard]] pass_builder add_compute(std::string name);
	[[nodiscard]] pass_builder add_transfer(std::string name);
	[[nodiscard]] pass_builder add_native_pass(std::string name);
	[[nodiscard]] pass_builder add_pass(std::string name, pass_kind kind);
	// Keeps dependent declarations for compile-time diagnostics; never retargets old handles.
	void remove_pass(pass_ref pass);
	// Allocation identity is enough here: an invalidated exported version must be removable.
	void unexport_image(image_ref image) { allocation(image.key()).export_.reset(); }
	template<class T>
	void unexport_buffer(buffer_ref<T> buffer) { allocation(buffer.key()).export_.reset(); }

	template <resource_access Access>
	void export_image(image_ref image, image_access<Access> access){
		this->declare_image_export(image, access.state, access.usage);
	}

	template <class T>
	void export_buffer(buffer_ref<T> buffer, access_state final_state){
		resource_record& entry = this->resource(buffer.key());
		if(entry.latest_version != buffer.key().version) throw graph_error{
				"only the final buffer version can leave a graph"
			};
		entry.export_ = graph_detail::image_export{.state = {.scope = final_state, .layout = VK_IMAGE_LAYOUT_UNDEFINED},
			.version = buffer.key().version};
	}

	[[nodiscard]] compiled_graph compile() const;
};

class pass_builder{
	friend graph;
	graph& graph_;
	pass_ref pass_;

	pass_builder(graph& graph, pass_ref pass) noexcept : graph_(graph), pass_(pass){
	}

public:
	[[nodiscard]] pass_ref id() const noexcept{ return pass_; }
	void after(pass_ref predecessor);

	void read(image_view view, image_access<resource_access::read> access){
		graph_.declare_use(pass_, {
			                   .resource = view.image.key(), .range = view.range, .access = resource_access::read,
			                   .state = access.state
		                   }, access.usage, 0);
	}

	void read(image_ref image, image_access<resource_access::read> access){ this->read(graph_.view(image), access); }

	[[nodiscard]] image_ref write(image_view view, image_access<resource_access::write> access){
		return image_ref{
				graph_.declare_write(pass_, {
					                     .resource = view.image.key(), .range = view.range,
					                     .access = resource_access::write, .state = access.state
				                     }, access.usage, 0)
			};
	}

	[[nodiscard]] image_ref write(image_ref image, image_access<resource_access::write> access){
		return this->write(graph_.view(image), access);
	}

	[[nodiscard]] image_ref read_write(image_view view, image_access<resource_access::read_write> access){
		return image_ref{
				graph_.declare_write(pass_, {
					                     .resource = view.image.key(), .range = view.range,
					                     .access = resource_access::read_write, .state = access.state
				                     }, access.usage, 0)
			};
	}

	[[nodiscard]] image_ref read_write(image_ref image, image_access<resource_access::read_write> access){
		return this->read_write(graph_.view(image), access);
	}

	template <class T>
	void read(buffer_view<T> view, buffer_access<resource_access::read> access){
		graph_.declare_use(pass_, {
			                   .resource = view.buffer.key(), .range = view.range, .access = resource_access::read,
			                   .state = {.scope = access.state, .layout = VK_IMAGE_LAYOUT_UNDEFINED}
		                   }, 0, access.usage);
	}

	template <class T>
	void read(buffer_ref<T> buffer, buffer_access<resource_access::read> access){
		this->read(graph_.view(buffer), access);
	}

	template <class T>
	[[nodiscard]] buffer_ref<T> write(buffer_view<T> view, buffer_access<resource_access::write> access){
		return buffer_ref<T>{
				graph_.declare_write(pass_, {
					                     .resource = view.buffer.key(), .range = view.range,
					                     .access = resource_access::write,
					                     .state = {.scope = access.state, .layout = VK_IMAGE_LAYOUT_UNDEFINED}
				                     }, 0, access.usage)
			};
	}

	template <class T>
	[[nodiscard]] buffer_ref<T> write(buffer_ref<T> buffer, buffer_access<resource_access::write> access){
		return this->write(graph_.view(buffer), access);
	}

	template <class T>
	[[nodiscard]] buffer_ref<T> read_write(buffer_view<T> view, buffer_access<resource_access::read_write> access){
		return buffer_ref<T>{
				graph_.declare_write(pass_, {
					                     .resource = view.buffer.key(), .range = view.range,
					                     .access = resource_access::read_write,
					                     .state = {.scope = access.state, .layout = VK_IMAGE_LAYOUT_UNDEFINED}
				                     }, 0, access.usage)
			};
	}

	template <class T>
	[[nodiscard]] buffer_ref<T> read_write(buffer_ref<T> buffer, buffer_access<resource_access::read_write> access){
		return this->read_write(graph_.view(buffer), access);
	}
};
}
