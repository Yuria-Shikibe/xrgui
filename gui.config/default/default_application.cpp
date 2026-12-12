module;

#include <vulkan/vulkan.h>

module mo_yanxi.gui.cfg.default_application;

import std;

import mo_yanxi.vk;
import mo_yanxi.vk.cmd;

import mo_yanxi.backend.glfw.window;
import mo_yanxi.backend.communicator;
import mo_yanxi.backend.application_timer;
import mo_yanxi.backend.vulkan.context;
import mo_yanxi.backend.vulkan.renderer;
import mo_yanxi.backend.miniaudio.audio;

import mo_yanxi.graphic.g2d;
import mo_yanxi.graphic.image_atlas;
import mo_yanxi.audio;

import mo_yanxi.gui.global;
import mo_yanxi.gui.assets.manager;
import mo_yanxi.gui.image_regions;
import mo_yanxi.gui.fx.instruction_extension;
import mo_yanxi.gui.cfg.builtin.assets;
import mo_yanxi.gui.cfg.builtin.constants;
import mo_yanxi.gui.cfg.builtin.font_styles;
import mo_yanxi.gui.cfg.builtin.log_channels;
import mo_yanxi.gui.cfg.builtin.main_loop;
import mo_yanxi.gui.cfg.builtin.scene;
import mo_yanxi.gui.cfg.builtin.lifecycle;
import mo_yanxi.gui.cfg.audio_assets;
import mo_yanxi.gui.cfg.render_context;

import mo_yanxi.font;
import mo_yanxi.font.manager;
import mo_yanxi.typesetting.rich_text;

import mo_yanxi.platform;
import mo_yanxi.log;

namespace mo_yanxi::gui::cfg{
namespace{

constexpr std::string_view default_scene_name{"xrgui.default_application"};

struct default_application_payload{
};

using default_application_loop = builtin::main_loop<default_application_payload>;

void configure_runtime_working_directory(const std::filesystem::path& executable_path){
	if(executable_path.empty()){
		return;
	}

	const auto executable_dir = std::filesystem::absolute(executable_path).parent_path();
	if(!executable_dir.empty()){
		std::filesystem::current_path(executable_dir);
	}
}

VkApplicationInfo make_application_info(const default_application_config& config){
	VkApplicationInfo app_info{
		.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
		.pApplicationName = config.app_name.c_str(),
		.applicationVersion = VK_MAKE_API_VERSION(1, 0, 0, 0),
		.pEngineName = "No Engine",
		.engineVersion = VK_MAKE_API_VERSION(1, 0, 0, 0),
		.apiVersion = VK_API_VERSION_1_3,
	};

	if(std::uint32_t supported_version = 0; vkEnumerateInstanceVersion(&supported_version) == VK_SUCCESS){
		app_info.apiVersion = supported_version >= VK_API_VERSION_1_3
			                      ? VK_API_VERSION_1_3
			                      : VK_API_VERSION_1_0;
	}

	return app_info;
}

void set_default_scene_pass_config(builtin::example_scene& scene){
	scene.pass_config = {
		{
			gui::fx::scene_render_pass_config::value_type{
				.begin_config = {
					.draw_targets = 0b1,
				},
				.end_config = std::nullopt
			},
			gui::fx::scene_render_pass_config::value_type{
				.begin_config = {
					.draw_targets = 0b10,
				},
				.end_config = std::nullopt
			}
		},
		gui::fx::blit_pipeline_config{}
	};
}

}

struct default_application::state{
	default_application& app;

	builtin::teardown_stack teardown{};
	std::optional<builtin::platform_runtime> platform{};
	std::optional<render_context> gui_render_context{};
	std::optional<audio::audio_system> audio_system{};
	std::optional<audio::audio_resource_manager> audio_resources{};
	default_ui_sound_assets default_audio_assets{};
	std::vector<audio::audio_event> pending_audio_events{};
	std::optional<vk::command_pool> post_command_pool{};
	std::vector<vk::command_buffer> post_commands{};
	std::optional<default_application_loop> loop{};

	gui::scene* scene_ptr{};

	bool scene_created{};
	bool shutdown_done{};

	explicit state(default_application& app)
		: app(app){
	}

	~state(){
		shutdown();
	}

	void ensure_post_commands(backend::vulkan::context& context){
		if(!post_command_pool){
			throw std::logic_error{"default_application post command pool is not initialized"};
		}

		const auto frame_count = context.output_image_count();
		if(post_commands.size() == frame_count){
			return;
		}

		post_commands.clear();
		post_commands.reserve(frame_count);
		for(std::uint32_t frame_slot = 0; frame_slot < frame_count; ++frame_slot){
			post_commands.push_back(post_command_pool->obtain());
		}
	}

	void record_context_post_commands(backend::vulkan::context& context){
		ensure_post_commands(context);
		context.record_post_command(std::span<const vk::command_buffer>{post_commands});
	}

	void initialize(){
		log::info({"Lifecycle"}, "default_application initialization started");
		builtin::configure_gui_log_channels();
		configure_runtime_working_directory(app.config_.executable_path);

		platform.emplace();
		teardown.push("platform_runtime", [this]{ platform.reset(); });

		log::debug({"Lifecycle"}, "Initializing audio system");
		audio_system.emplace(backend::miniaudio::make_audio_driver(app.config_.audio_device));
		audio_resources.emplace(*audio_system);
		teardown.push("audio_system", [this]{
			audio_resources.reset();
			audio_system.reset();
		});

		vk::enable_validation_layers = app.config_.enable_validation_layers;
		if(platform::environment_flag_enabled("NSIGHT")){
			vk::enable_validation_layers = false;
		}

		log::debug({"Lifecycle"}, "Initializing render context");
		auto app_info = make_application_info(app.config_);
		gui_render_context.emplace(render_context_config{
			.app_info = app_info
		});
		auto& ctx = gui_render_context->context();
		teardown.push("gui_render_context", [this]{
			if(gui_render_context){
				gui_render_context->wait_on_device();
			}
			post_commands.clear();
			post_command_pool.reset();
			gui_render_context.reset();
		});

		log::debug({"Lifecycle"}, "Creating post command pool");
		post_command_pool.emplace(
			ctx.get_device(),
			ctx.graphic_family(),
			VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT);

		log::debug({"Lifecycle"}, "Creating main loop");
		auto renderer_create_bundle = gui_render_context->make_renderer_create_info();
		backend::vulkan::renderer renderer{std::move(renderer_create_bundle.create_info)};

		loop.emplace(std::move(renderer), ctx, default_application_loop::functions{
			.init_fn = [this](default_application_loop& loop){
				return initialize_scene(loop);
			},
			.main_loop_fn = [this](default_application_loop& loop){
				run_gui_frame(loop);
			},
			.exit_fn = [this](const default_application_loop&){
				clear_scene();
			}
		});
		teardown.push("main_loop", [this]{
			if(loop){
				loop->join();
				gui_render_context->image_atlas().request_stop();
				gui_render_context->wait_on_device();
				loop->get_renderer().batch_host.clear();
			}
			loop.reset();
		});

		ctx.register_post_resize("xrgui.default_application", [this](
			backend::vulkan::context& context,
			const window_instance::resize_event& event){
			loop->resize({event.size.width, event.size.height});
			context.set_staging_image({
				.image = loop->get_renderer().get_base().image,
				.extent = event.size,
				.clear = false,
				.force_blit = true,
				.owner_queue_family = context.graphic_family(),
				.src_stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
				.src_access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
				.dst_stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
				.dst_access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
				.src_layout = VK_IMAGE_LAYOUT_GENERAL,
				.dst_layout = VK_IMAGE_LAYOUT_GENERAL
			});
			record_context_post_commands(context);
		});

		log::info({"Lifecycle"}, "default_application initialization completed");
	}

	int run(){
		initialize();

		backend::application_timer timer{backend::application_timer<double>::get_default()};

		loop->wait_term_and_reset();
		auto& ctx = gui_render_context->context();
		while(!ctx.window().should_close()){
			ctx.window().poll_events();
			loop->get_scene().consume_output(gui::output_channel::window_thread);

			timer.fetch_time();
			gui::global::event_queue.push_frame_split(timer.global_delta());

			pump_audio_events();
			auto output = ctx.acquire_output_frame();
			if(!output) continue;
			loop->get_renderer().prepare_frame(output->recording);
			loop->permit_burst();
			loop->get_scene().consume_output(gui::output_channel::window_thread);

			loop->wait_term();
			loop->get_scene().consume_output(gui::output_channel::window_thread);

			const auto command = loop->get_renderer().get_valid_cmd_buf();
			ctx.flush(*output, {&command, 1});
			loop->reset_term();
		}

		shutdown();
		return 0;
	}

	builtin::main_loop_init_return_t initialize_scene(default_application_loop& loop){
		auto& ui_root = gui::global::manager;
		auto ui_audio_channel = audio_system->register_channel(audio::channel_id_from_role(audio::channel_role::ui));
		auto& resources = ui_root.add_scene_resources(default_scene_name, ui_audio_channel);
		auto style_pal_prov = builtin::make_styles(resources);
		default_audio_assets = load_default_ui_sound_assets(*audio_resources);
		install_default_ui_sound_assets(resources.sound_manager, default_audio_assets);

		const auto scene_add_rst = ui_root.add_scene<builtin::example_scene, gui::loose_group>(
			default_scene_name,
			resources,
			true,
			loop.get_renderer().create_frontend());

		auto& scene = scene_add_rst.scene;
		auto& root = scene_add_rst.root_group;
		scene_ptr = &scene;
		scene_created = true;

		style_pal_prov.add_to_scene(scene);
		scene.enable_forked_scene_tasks(true);
		scene.reset_output_channels(gui::output_channel::count);
		builtin::set_cursors(scene);
		set_default_scene_pass_config(scene);

		scene.resources().set_native_communicator<backend::glfw::communicator>(
			gui_render_context->context().window().get_handle(),
			scene.output_queue(gui::output_channel::window_thread));
		scene.get_communicator()->set_native_cursor_visibility(!app.config_.hide_native_cursor);

		root.set_style();
		app.build_gui(scene, root);

		return {&scene};
	}

	void run_gui_frame(default_application_loop& loop){
		auto& current_focus = loop.get_scene();
		const auto delta = gui::global::consume_current_input(current_focus, [this](input_handle::input_event_variant event){
			app.on_unhandled_input(event);
		});

		app.before_frame(std::chrono::duration<float>{static_cast<float>(delta.count())});

		current_focus.layout();

		auto& renderer = loop.get_renderer();
		auto& frontend = current_focus.renderer();

		renderer.batch_host.begin_rendering();
		renderer.batch_host.get_data_group_non_vertex_info().push_default(gui::fx::ui_state(
			frontend.get_region().extent(),
			static_cast<float>(current_focus.get_current_time() / 60.)));
		renderer.batch_host.get_data_group_non_vertex_info().push_default(gui::fx::slide_line_config{});

		frontend.init_timeline_variable();
		frontend.update_state(frontend.get_full_screen_scissor());
		frontend.update_state(frontend.get_full_screen_viewport());
		frontend.update_state(gui::fx::pipeline_config{.pipeline_index = builtin::gpip::idx::def});
		frontend.update_state(gui::fx::push_constant{builtin::gpip::default_draw_constants{}});
		frontend.update_state(gui::fx::blend::pma::standard);
		frontend.update_state(gui::fx::make_blend_write_mask(true), 0);

		current_focus.draw();

		renderer.batch_host.end_rendering();
		renderer.upload();
		renderer.create_command();

		app.after_frame();
	}

	void pump_audio_events(){
		if(!audio_system){
			return;
		}

		audio_system->poll_events_into(pending_audio_events);
		if(audio_resources){
			audio_resources->consume_audio_events(pending_audio_events);
			audio_resources->maintain();
		}
		if(pending_audio_events.empty()){
			return;
		}

		for(const auto& event : pending_audio_events){
			if(event.type == audio::audio_event_type::backend_error){
				log::warn({"Audio"}, "audio backend error");
			}
		}
		pending_audio_events.clear();
	}

	void clear_scene() noexcept{
		if(!scene_created){
			return;
		}

		log::debug({"Lifecycle"}, "Clearing scene");
		auto& ui_root = gui::global::manager;
		ui_root.erase_scene(default_scene_name);
		ui_root.erase_resource(default_scene_name);
		scene_ptr = nullptr;
		scene_created = false;
	}

	void shutdown() noexcept{
		if(shutdown_done){
			return;
		}
		shutdown_done = true;

		log::info({"Lifecycle"}, "default_application shutdown started");
		clear_scene();
		teardown.run_all();
		log::info({"Lifecycle"}, "default_application shutdown completed");
	}

	backend::vulkan::context& context(){
		if(!gui_render_context){
			throw std::logic_error{"default_application context is not initialized"};
		}
		return gui_render_context->context();
	}

	backend::vulkan::renderer& renderer(){
		if(!loop){
			throw std::logic_error{"default_application renderer is not initialized"};
		}
		return loop->get_renderer();
	}

	graphic::image_atlas& image_atlas(){
		if(!gui_render_context){
			throw std::logic_error{"default_application image atlas is not initialized"};
		}
		return gui_render_context->image_atlas();
	}

	gui::scene& scene(){
		if(scene_ptr == nullptr){
			throw std::logic_error{"default_application scene is not initialized"};
		}
		return *scene_ptr;
	}

	audio::audio_system& audio(){
		if(!audio_system){
			throw std::logic_error{"default_application audio system is not initialized"};
		}
		return *audio_system;
	}
};

default_application::default_application(default_application_config config)
	: config_(std::move(config)){
}

default_application::~default_application() = default;

int default_application::run(){
	if(state_){
		throw std::logic_error{"default_application::run called while the application is already running"};
	}

	state_ = std::make_unique<state>(*this);
	try{
		const int result = state_->run();
		state_.reset();
		return result;
	} catch(...){
		state_.reset();
		throw;
	}
}

backend::vulkan::context& default_application::context(){
	if(!state_){
		throw std::logic_error{"default_application is not running"};
	}
	return state_->context();
}

backend::vulkan::renderer& default_application::renderer(){
	if(!state_){
		throw std::logic_error{"default_application is not running"};
	}
	return state_->renderer();
}

graphic::image_atlas& default_application::image_atlas(){
	if(!state_){
		throw std::logic_error{"default_application is not running"};
	}
	return state_->image_atlas();
}

gui::scene& default_application::scene(){
	if(!state_){
		throw std::logic_error{"default_application is not running"};
	}
	return state_->scene();
}

audio::audio_system& default_application::audio(){
	if(!state_){
		throw std::logic_error{"default_application is not running"};
	}
	return state_->audio();
}

}
