/**************************************************************************/
/*  frame_technology.cpp                                                  */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

#include "frame_technology.h"

#include "servers/rendering/renderer_rd/shaders/effects/frame_scene.glsl.gen.h"
#include "servers/rendering/renderer_rd/shaders/effects/frame_views.glsl.gen.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/storage_rd/texture_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"
#include "servers/rendering/rendering_context_driver.h"
#include "servers/rendering/rendering_device.h"

FrameTechnology *FrameTechnology::singleton = nullptr;

struct FrameTechnology::Merger {
	struct PushConstant {
		int32_t position[2];
		int32_t size[2];
		int32_t view_size[2];
		float velocity_scale[2];
	};

	FrameViewsShaderRD shader;
	RID version;
	RID pipeline;

	Merger() {
		Vector<String> modes;
		modes.push_back("");
		shader.initialize(modes);
		version = shader.version_create();
		pipeline = RD::get_singleton()->compute_pipeline_create(shader.version_get_shader(version, 0));
	}

	~Merger() {
		shader.version_free(version);
	}
};

struct FrameTechnology::SceneEncoder {
	struct PushConstant {
		int32_t position[2];
		int32_t size[2];
		float paper_white_nits;
		float max_value;
		float black_nits;
		uint32_t source_is_srgb;
	};

	FrameSceneShaderRD shader;
	RID version;
	RID pipeline;

	SceneEncoder() {
		Vector<String> modes;
		modes.push_back("");
		shader.initialize(modes);
		version = shader.version_create();
		pipeline = RD::get_singleton()->compute_pipeline_create(shader.version_get_shader(version, 0));
	}

	~SceneEncoder() {
		shader.version_free(version);
	}
};

void FrameTechnology::_bind_methods() {
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("is_supported", "feature"), &FrameTechnology::is_supported);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_feature_info", "feature"), &FrameTechnology::get_feature_info);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_dlss_preset", "preset"), &FrameTechnology::set_dlss_preset);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_dlss_preset"), &FrameTechnology::get_dlss_preset);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_low_latency", "mode"), &FrameTechnology::set_low_latency);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_low_latency"), &FrameTechnology::get_low_latency);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_frame_generation", "mode"), &FrameTechnology::set_frame_generation);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_frame_generation"), &FrameTechnology::get_frame_generation);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_show_only_generated", "enabled"), &FrameTechnology::set_show_only_generated);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_show_only_generated"), &FrameTechnology::get_show_only_generated);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_views", "viewports", "parts"), &FrameTechnology::set_views);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_hdr_black_luminance", "nits"), &FrameTechnology::set_hdr_black_luminance);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_hdr_black_luminance"), &FrameTechnology::get_hdr_black_luminance);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_hdr_absolute_nits", "enabled"), &FrameTechnology::set_hdr_absolute_nits);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_hdr_absolute_nits"), &FrameTechnology::get_hdr_absolute_nits);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("is_hdr_scaled_by_brightness"), &FrameTechnology::is_hdr_scaled_by_brightness);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_hdr_built_in_peak"), &FrameTechnology::get_hdr_built_in_peak);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_hdr_scene_brightness", "factor"), &FrameTechnology::set_hdr_scene_brightness);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_hdr_scene_brightness"), &FrameTechnology::get_hdr_scene_brightness);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_hdr_scene_contrast", "exponent"), &FrameTechnology::set_hdr_scene_contrast);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_hdr_scene_contrast"), &FrameTechnology::get_hdr_scene_contrast);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("set_hdr_scene_saturation", "factor"), &FrameTechnology::set_hdr_scene_saturation);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_hdr_scene_saturation"), &FrameTechnology::get_hdr_scene_saturation);
	ClassDB::bind_static_method("FrameTechnology", D_METHOD("get_presented_frames"), &FrameTechnology::get_presented_frames);

	BIND_ENUM_CONSTANT(FEATURE_DLSS);
	BIND_ENUM_CONSTANT(FEATURE_DLSS_FRAME_GENERATION);
	BIND_ENUM_CONSTANT(FEATURE_REFLEX);
	BIND_ENUM_CONSTANT(FEATURE_FSR);
	BIND_ENUM_CONSTANT(FEATURE_FSR_FRAME_GENERATION);
	BIND_ENUM_CONSTANT(FEATURE_MAX);

	BIND_ENUM_CONSTANT(FRAME_GENERATION_OFF);
	BIND_ENUM_CONSTANT(FRAME_GENERATION_DLSS);
	BIND_ENUM_CONSTANT(FRAME_GENERATION_FSR);

	BIND_ENUM_CONSTANT(LOW_LATENCY_OFF);
	BIND_ENUM_CONSTANT(LOW_LATENCY_ON);
	BIND_ENUM_CONSTANT(LOW_LATENCY_BOOST);
}

void FrameTechnology::set_backend(Backend *p_backend) {
	backend = p_backend;
	if (backend) {
		backend->set_dlss_preset(dlss_preset);
		backend->set_low_latency(low_latency);
		backend->set_frame_generation(frame_generation);
	}
}

void FrameTechnology::set_hdr_absolute_nits(bool p_enabled) {
	if (!singleton || singleton->hdr_absolute_nits == p_enabled) {
		return;
	}
	singleton->hdr_absolute_nits = p_enabled;
	if (singleton->hdr_changed) {
		singleton->hdr_changed();
	}
}

void FrameTechnology::set_hdr_screen(const HdrScreen &p_screen) {
	if (singleton) {
		singleton->hdr_screen = p_screen;
	}
}

float FrameTechnology::get_hdr_nit_scale() {
	if (!singleton) {
		return 1.0f;
	}
	const HdrScreen &screen = singleton->hdr_screen;
	// Never more than the screen can show.
	return singleton->hdr_absolute_nits ? screen.nit : MIN(screen.nit, screen.nit_at_full_brightness);
}

void FrameTechnology::set_hdr_changed_callback(void (*p_callback)()) {
	if (singleton) {
		singleton->hdr_changed = p_callback;
	}
}

bool FrameTechnology::is_supported(Feature p_feature) {
	ERR_FAIL_INDEX_V(p_feature, FEATURE_MAX, false);
	return singleton && singleton->backend && singleton->backend->is_supported(p_feature);
}

String FrameTechnology::get_feature_info(Feature p_feature) {
	ERR_FAIL_INDEX_V(p_feature, FEATURE_MAX, String());
	return singleton && singleton->backend ? singleton->backend->get_feature_info(p_feature) : String("Needs the Vulkan driver on Windows or Linux.");
}

void FrameTechnology::set_dlss_preset(int p_preset) {
	singleton->dlss_preset = p_preset;
	if (singleton->backend) {
		singleton->backend->set_dlss_preset(p_preset);
	}
}

void FrameTechnology::set_low_latency(LowLatency p_mode) {
	singleton->low_latency = p_mode;
	if (singleton->backend) {
		singleton->backend->set_low_latency(p_mode);
	}
}

void FrameTechnology::free_context(uint32_t p_context) {
	if (backend && p_context) {
		backend->free_context(p_context);
	}
}

void FrameTechnology::_upscale_callback(RenderingDeviceDriver *p_driver, RDD::CommandBufferID p_command_buffer, void *p_userdata) {
	UpscaleJob *job = (UpscaleJob *)p_userdata;
	if (singleton && singleton->backend) {
		singleton->backend->upscale(p_command_buffer, *job);
	}
	memdelete(job);
}

void FrameTechnology::upscale(const UpscaleParams &p_params) {
	ERR_FAIL_NULL(backend);
	if (frame_generation != FRAME_GENERATION_OFF) {
		upscaled.push_back(p_params);
	}
	RenderingDevice *rd = RD::get_singleton();

	UpscaleJob *job = memnew(UpscaleJob);
	job->context = p_params.context;
	job->dlss = p_params.dlss;
	job->sharpness = p_params.sharpness;
	job->color = rd->texture_get_driver_id(p_params.color);
	job->depth = rd->texture_get_driver_id(p_params.depth);
	job->velocity = rd->texture_get_driver_id(p_params.velocity);
	job->output = rd->texture_get_driver_id(p_params.output);
	job->camera = p_params.camera;

	LocalVector<RD::CallbackResource> resources;
	auto use = [&](RID p_rid, RD::CallbackResourceUsage p_usage) {
		RD::CallbackResource resource;
		resource.rid = p_rid;
		resource.type = RD::CALLBACK_RESOURCE_TYPE_TEXTURE;
		resource.usage = p_usage;
		resources.push_back(resource);
	};
	use(p_params.color, RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE);
	use(p_params.depth, RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE);
	use(p_params.velocity, RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE);
	if (p_params.reactive.is_valid()) {
		job->reactive = rd->texture_get_driver_id(p_params.reactive);
	}
	use(p_params.output, RD::CALLBACK_RESOURCE_USAGE_STORAGE_IMAGE_READ_WRITE);

	Error err = rd->driver_callback_add(&FrameTechnology::_upscale_callback, job, resources);
	if (err != OK) {
		memdelete(job);
	}
}

void FrameTechnology::set_frame_generation(FrameGeneration p_mode) {
	if (p_mode == singleton->frame_generation) {
		return;
	}
	singleton->frame_generation = p_mode;
	if (singleton->backend) {
		singleton->backend->set_frame_generation(p_mode);
	}
}

void FrameTechnology::set_views(const TypedArray<RID> &p_viewports, const TypedArray<Rect2> &p_parts) {
	ERR_FAIL_COND(p_viewports.size() != p_parts.size());
	ERR_FAIL_COND(p_viewports.size() > MAX_VIEWS);
	MutexLock lock(singleton->views_mutex);
	singleton->views.clear();
	for (int i = 0; i < p_viewports.size(); i++) {
		singleton->views.push_back({ p_viewports[i], p_parts[i] });
	}
}

uint64_t FrameTechnology::get_presented_frames() {
	return singleton && singleton->backend ? singleton->backend->get_presented_frames() : 0;
}

void FrameTechnology::view_drawn(RID p_viewport, RID p_render_target, const Size2i &p_window_size) {
	if (!backend || frame_generation == FRAME_GENERATION_OFF || upscaled.is_empty() || !backend->can_generate(p_window_size)) {
		return;
	}
	const UpscaleParams *params = nullptr;
	for (const UpscaleParams &candidate : upscaled) {
		if (candidate.render_target == p_render_target) {
			params = &candidate;
		}
	}
	if (!params) {
		return;
	}
	Rect2 part;
	{
		MutexLock lock(views_mutex);
		for (const View &view : views) {
			if (view.viewport == p_viewport) {
				part = view.part;
			}
		}
	}
	if (!part.has_area()) {
		return;
	}

	RenderingDevice *rd = RD::get_singleton();
	const RID picture = RendererRD::TextureStorage::get_singleton()->render_target_get_rd_texture(p_render_target);
	ERR_FAIL_COND(picture.is_null());
	const RD::TextureFormat format = rd->texture_get_format(picture);
	// It has to look exactly like the window, so in HDR10 it cannot simply be copied.
	const bool hdr10 = rd->screen_get_color_space(DisplayServerEnums::MAIN_WINDOW_ID) == RD::COLOR_SPACE_REC2020_PQ;
	const RD::DataFormat wanted_format = hdr10 ? RD::DATA_FORMAT_A2B10G10R10_UNORM_PACK32 : format.format;

	if (scene_texture.is_null() || scene_size != p_window_size || scene_format != (int)wanted_format) {
		if (scene_texture.is_valid()) {
			rd->free_rid(scene_texture);
		}
		RD::TextureFormat scene;
		scene.format = wanted_format;
		scene.width = p_window_size.width;
		scene.height = p_window_size.height;
		scene.usage_bits = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT | (hdr10 ? RD::TEXTURE_USAGE_STORAGE_BIT : 0);
		scene_texture = rd->texture_create(scene, RD::TextureView());
		rd->set_resource_name(scene_texture, "Window without 2D");
		scene_size = p_window_size;
		scene_format = wanted_format;
		rd->texture_clear(scene_texture, Color(0, 0, 0, 1), 0, 1, 0, 1);
	}

	Drawn view;
	view.viewport = p_viewport;
	view.params = *params;
	view.rect.position = (part.position * Size2(p_window_size)).round();
	view.rect.size = Size2i(format.width, format.height);
	view.rect = view.rect.intersection(Rect2i(Point2i(), p_window_size));
	if (!view.rect.has_area()) {
		return;
	}
	if (hdr10) {
		if (!scene_encoder) {
			scene_encoder = memnew(SceneEncoder);
		}
		const RenderingContextDriver *context = rd->get_context_driver();
		const SceneEncoder::PushConstant push_constant = {
			{ view.rect.position.x, view.rect.position.y },
			{ view.rect.size.x, view.rect.size.y },
			context->window_get_hdr_output_reference_luminance(DisplayServerEnums::MAIN_WINDOW_ID),
			context->window_get_output_max_linear_value(DisplayServerEnums::MAIN_WINDOW_ID),
			get_hdr_black_output(),
			RendererRD::TextureStorage::get_singleton()->render_target_is_using_hdr(p_render_target) ? 0u : 1u,
		};
		const RID shader = scene_encoder->shader.version_get_shader(scene_encoder->version, 0);
		const RID sampler = RendererRD::MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
		UniformSetCacheRD *uniform_sets = UniformSetCacheRD::get_singleton();
		RD::ComputeListID compute_list = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(compute_list, scene_encoder->pipeline);
		rd->compute_list_bind_uniform_set(compute_list, uniform_sets->get_cache(shader, 0, RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ sampler, picture }))), 0);
		rd->compute_list_bind_uniform_set(compute_list, uniform_sets->get_cache(shader, 1, RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 0, scene_texture)), 1);
		rd->compute_list_set_push_constant(compute_list, &push_constant, sizeof(push_constant));
		rd->compute_list_dispatch_threads(compute_list, view.rect.size.x, view.rect.size.y, 1);
		rd->compute_list_end();
	} else {
		rd->texture_copy(picture, scene_texture, Vector3(), Vector3(view.rect.position.x, view.rect.position.y, 0), Vector3(view.rect.size.x, view.rect.size.y, 1), 0, 0, 0, 0);
	}
	drawn.push_back(view);
}

void FrameTechnology::_merge_views(const Size2i &p_window_size) {
	RenderingDevice *rd = RD::get_singleton();
	const CameraFrame &first = drawn[0].params.camera;
	const Size2i size = (Size2(p_window_size) * Size2(first.internal_size) / Size2(first.target_size)).round().max(Size2(1, 1));
	if (merged_depth.is_null() || merged_size != size) {
		if (merged_depth.is_valid()) {
			rd->free_rid(merged_depth);
			rd->free_rid(merged_velocity);
		}
		RD::TextureFormat format;
		format.width = size.width;
		format.height = size.height;
		format.usage_bits = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;
		format.format = RD::DATA_FORMAT_R32_SFLOAT;
		merged_depth = rd->texture_create(format, RD::TextureView());
		format.format = RD::DATA_FORMAT_R16G16_SFLOAT;
		merged_velocity = rd->texture_create(format, RD::TextureView());
		rd->texture_clear(merged_depth, Color(0, 0, 0, 0), 0, 1, 0, 1);
		rd->texture_clear(merged_velocity, Color(0, 0, 0, 0), 0, 1, 0, 1);
		merged_size = size;
	}
	if (!merger) {
		merger = memnew(Merger);
	}

	const RID shader = merger->shader.version_get_shader(merger->version, 0);
	const RID sampler = RendererRD::MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	UniformSetCacheRD *uniform_sets = UniformSetCacheRD::get_singleton();

	RD::ComputeListID compute_list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(compute_list, merger->pipeline);
	const RID window_set = uniform_sets->get_cache(shader, 1, RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 0, merged_depth), RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 1, merged_velocity));
	for (const Drawn &view : drawn) {
		const Vector2 to_merged = Vector2(size) / Vector2(p_window_size);
		const Point2i begin = (Vector2(view.rect.position) * to_merged).round();
		const Point2i end = (Vector2(view.rect.get_end()) * to_merged).round();
		const Size2i view_size = view.params.camera.internal_size;
		Merger::PushConstant push_constant = {
			{ begin.x, begin.y },
			{ end.x - begin.x, end.y - begin.y },
			{ view_size.x, view_size.y },
			{ float(view.rect.size.x) / float(p_window_size.x), float(view.rect.size.y) / float(p_window_size.y) },
		};
		const RID view_set = uniform_sets->get_cache(shader, 0,
				RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ sampler, view.params.depth })),
				RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ sampler, view.params.velocity })));
		rd->compute_list_bind_uniform_set(compute_list, view_set, 0);
		rd->compute_list_bind_uniform_set(compute_list, window_set, 1);
		rd->compute_list_set_push_constant(compute_list, &push_constant, sizeof(push_constant));
		rd->compute_list_dispatch_threads(compute_list, end.x - begin.x, end.y - begin.y, 1);
	}
	rd->compute_list_end();
}

void FrameTechnology::_generate_callback(RenderingDeviceDriver *p_driver, RDD::CommandBufferID p_command_buffer, void *p_userdata) {
	GenerateJob *job = (GenerateJob *)p_userdata;
	if (singleton && singleton->backend) {
		singleton->backend->generate(p_command_buffer, *job);
	}
	memdelete(job);
}

void FrameTechnology::frame_drawn(const Size2i &p_window_size) {
	uint32_t view_count;
	{
		MutexLock lock(views_mutex);
		view_count = views.size();
	}
	upscaled.clear();
	if (!backend) {
		drawn.clear();
		return;
	}
	if (view_count == 0 || drawn.size() != view_count || frame_generation == FRAME_GENERATION_OFF || !backend->can_generate(p_window_size)) {
		drawn.clear();
		backend->generate_nothing();
		return;
	}

	RenderingDevice *rd = RD::get_singleton();
	GenerateJob *job = memnew(GenerateJob);
	LocalVector<RD::CallbackResource> resources;
	auto use = [&](RID p_rid) {
		RD::CallbackResource resource;
		resource.rid = p_rid;
		resource.type = RD::CALLBACK_RESOURCE_TYPE_TEXTURE;
		resource.usage = RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE;
		resources.push_back(resource);
		return rd->texture_get_driver_id(p_rid);
	};
	job->window_size = p_window_size;
	job->scene = use(scene_texture);
	if (backend->needs_merged_views(view_count)) {
		_merge_views(p_window_size);
		job->merged_size = merged_size;
		job->merged_depth = use(merged_depth);
		job->merged_velocity = use(merged_velocity);
	}
	{
		// In the order of the game, so every view keeps its number.
		MutexLock lock(views_mutex);
		for (const View &wanted : views) {
			for (const Drawn &view : drawn) {
				if (view.viewport == wanted.viewport) {
					job->views.push_back({ view.rect, use(view.params.depth), use(view.params.velocity), view.params.camera });
				}
			}
		}
	}
	drawn.clear();
	if (rd->driver_callback_add(&FrameTechnology::_generate_callback, job, resources) != OK) {
		memdelete(job);
	}
}

void FrameTechnology::free_resources() {
	RenderingDevice *rd = RD::get_singleton();
	for (RID *texture : { &scene_texture, &merged_depth, &merged_velocity }) {
		if (texture->is_valid()) {
			rd->free_rid(*texture);
			*texture = RID();
		}
	}
	if (merger) {
		memdelete(merger);
		merger = nullptr;
	}
	if (scene_encoder) {
		memdelete(scene_encoder);
		scene_encoder = nullptr;
	}
}

void FrameTechnology::frame_begin() {
	if (backend) {
		backend->frame_begin();
	}
}

void FrameTechnology::simulation_end() {
	if (backend) {
		backend->simulation_end();
	}
}

FrameTechnology::FrameTechnology() {
	singleton = this;
}

FrameTechnology::~FrameTechnology() {
	singleton = nullptr;
}
