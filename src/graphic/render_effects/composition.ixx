module;
#include <vulkan/vulkan.h>

export module mo_yanxi.graphic.render_graph.composition;
import std;
export import mo_yanxi.graphic.render_graph.post_process;
import mo_yanxi.vk;

export namespace mo_yanxi::graphic::render_graph{
struct composition_settings{
	bloom_settings bloom{default_bloom_settings};
	bloom_settings blur{1.25f, 1.f, 1.f, 0.025f};
	float threshold{1.3f};
	float smoothness{0.5f};
	float max_brightness{10.f};
	float exposure{1.f};
	float contrast{1.f};
	float gamma{1.f};
	float saturation{1.f};
};

struct composition_bindings{
	VkImage ui_base;
	VkImage ui_back;
	VkImage ui_coverage;
	VkImage background;
	VkImage output;
	VkSampler sampler;
};

// External state contracts live at the composition boundary, not in effect nodes.
struct composition_ui_inputs{
	image_view base;
	image_view back;
	image_view coverage;
};

struct composition_inputs{
	composition_ui_inputs ui;
	image_view background;
	image_view output;
	sampler_ref sampler;
};

[[nodiscard]] inline composition_inputs import_composition_images(graph_builder& builder,
                                                                  VkExtent2D extent, VkFormat output_format){
	auto& graph = builder.declaration();
	constexpr image_state external_state{
			{
				VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
				VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT
			},
			VK_IMAGE_LAYOUT_GENERAL
		};
	const auto imported = [&](VkFormat format){
		return graph.view(graph.import_image({.format = format, .extent = {extent.width, extent.height, 1}},
		                                     external_state, initial_content::initialized));
	};

	return {
			.ui = {
				imported(VK_FORMAT_R16G16B16A16_SFLOAT), imported(VK_FORMAT_R8G8B8A8_UNORM),
				imported(VK_FORMAT_R16_UINT)
			},
			.background = imported(VK_FORMAT_R16G16B16A16_SFLOAT),
			.output = graph.view(graph.import_image(
				{.format = output_format, .extent = {extent.width, extent.height, 1}},
				{}, initial_content::undefined)),
			.sampler = graph.import_sampler()
		};
}

inline void export_composition_images(graph_builder& builder, const composition_inputs& inputs, image_view output){
	auto& graph = builder.declaration();
	graph.export_image(output.image, presentation());
	constexpr image_access<resource_access::write> next_frame_write{
			{{VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT}, VK_IMAGE_LAYOUT_GENERAL},
			VK_IMAGE_USAGE_TRANSFER_DST_BIT
		};
	for(const auto input : {inputs.ui.base, inputs.ui.back, inputs.ui.coverage, inputs.background}) graph.export_image(
		input.image, next_frame_write);
}

class scene_composition{
	struct instance{
		composition_inputs inputs;
		parameter_handle<highlight_settings> highlight;
		parameter_handle<bloom_settings> bloom;
		parameter_handle<bloom_settings> blur;
		parameter_handle<tonemap_settings> present;
		graph_runtime runtime;
		std::optional<composition_bindings> bindings;
	};

	vk::allocator_usage allocator_;
	pipeline_library pipelines_;
	composition_effects effects_;
	std::uint32_t frames_;
	composition_settings settings_;
	std::unique_ptr<instance> instance_;

	[[nodiscard]] std::unique_ptr<instance> build(VkExtent2D extent, VkFormat output_format){
		graph_builder builder{allocator_, pipelines_, frames_};
		const auto inputs = import_composition_images(builder, extent, output_format);

		const auto highlight = builder.add(effects_.highlight, {
			                                   .input = inputs.background
		                                   });

		const auto bloom = builder.add(effects_.bloom, {
			                               .source = {.view = highlight.resources.output, .sampler = inputs.sampler}
		                               });

		const auto blur = builder.add(effects_.blur, {
			                              .source = {.view = inputs.background, .sampler = inputs.sampler}
		                              });

		const auto merged = builder.add(effects_.merge, {
			                                .input_ui_base = inputs.ui.base,
			                                .input_ui_back = inputs.ui.back,
			                                .input_ui_back_coverage = inputs.ui.coverage,
			                                .input_background_bloom = bloom.output,
			                                .input_background = inputs.background,
			                                .input_background_blurred = {.view = blur.output, .sampler = inputs.sampler}
		                                });

		const auto present = builder.add(effects_.tonemap_present, {
			                                 .resources = {.input_hdr = merged.output},
			                                 .target = inputs.output
		                                 });

		export_composition_images(builder, inputs, present.resources.output);
		return std::unique_ptr<instance>{new instance{
				inputs, highlight.controls, bloom.controls,
				blur.controls, present.controls, std::move(builder).build()
			}};
	}

public:
	scene_composition(vk::allocator_usage allocator, std::filesystem::path shaders,
	                  std::uint32_t frames, VkExtent2D extent, VkFormat output_format)
		: allocator_(allocator), pipelines_(allocator.get_device()), effects_(allocator.get_device(), shaders),
		  frames_(frames), instance_(this->build(extent, output_format)){
	}

	[[nodiscard]] composition_settings& settings() noexcept{ return settings_; }
	void resize(VkExtent2D extent, VkFormat output_format){ instance_ = this->build(extent, output_format); }

	void bind(composition_bindings images){
		auto& resources = instance_->runtime.resources();
		const auto& inputs = instance_->inputs;
		const auto& previous = instance_->bindings;
		const auto bind_image = [&](image_ref resource, VkImage composition_bindings::* member){
			if(!previous || (*previous).*member != images.*member) resources.bind_image(resource, images.*member);
		};
		bind_image(inputs.ui.base.image, &composition_bindings::ui_base);
		bind_image(inputs.ui.back.image, &composition_bindings::ui_back);
		bind_image(inputs.ui.coverage.image, &composition_bindings::ui_coverage);
		bind_image(inputs.background.image, &composition_bindings::background);
		bind_image(inputs.output.image, &composition_bindings::output);
		if(!previous || previous->sampler != images.sampler) resources.bind_sampler(inputs.sampler, images.sampler);
		instance_->bindings = images;
	}

	void record(const recording_frame& frame, VkCommandBuffer command){
		auto& runtime = instance_->runtime;
		runtime.set(instance_->bloom, settings_.bloom);
		runtime.set(instance_->blur, settings_.blur);
		runtime.set(instance_->highlight, {settings_.threshold, settings_.smoothness, settings_.max_brightness});
		runtime.set(instance_->present, {
			            settings_.exposure, settings_.contrast, settings_.gamma, settings_.saturation
		            });

		runtime.record(frame, command);
	}
};
}
