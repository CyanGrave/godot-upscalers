/**************************************************************************/
/*  frame_technology.h                                                    */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

#pragma once

#include "core/math/projection.h"
#include "core/object/class_db.h"
#include "core/object/object.h"
#include "core/os/mutex.h"
#include "core/templates/local_vector.h"
#include "core/variant/typed_array.h"
#include "servers/rendering/rendering_device_driver.h"

// DLSS, FSR, frame generation and Reflex behind one interface.
// The part here knows the renderer, the backend knows the graphics API and the vendor libraries.
// Every viewport has its own upscaler, so split screen needs nothing special.
class FrameTechnology : public Object {
	GDCLASS(FrameTechnology, Object);

public:
	enum Feature {
		FEATURE_DLSS,
		FEATURE_DLSS_FRAME_GENERATION,
		FEATURE_REFLEX,
		FEATURE_FSR,
		FEATURE_FSR_FRAME_GENERATION,
		FEATURE_MAX,
	};

	enum FrameGeneration {
		FRAME_GENERATION_OFF,
		FRAME_GENERATION_DLSS,
		FRAME_GENERATION_FSR,
	};

	enum LowLatency {
		LOW_LATENCY_OFF,
		LOW_LATENCY_ON,
		LOW_LATENCY_BOOST,
	};

	enum { MAX_VIEWS = 4 };

	// Everything about the camera of one viewport in one frame.
	struct CameraFrame {
		Size2i internal_size;
		Size2i target_size;
		Vector2 jitter; // In pixels of the internal size.
		float z_near = 0.0f;
		float z_far = 0.0f;
		float fovy = 0.0f; // Radians.
		float delta_msec = 0.0f;
		bool orthogonal = false;
		bool reset = false;
		Projection projection;
		Projection prev_projection;
		Transform3D transform;
		Transform3D prev_transform;
	};

	struct UpscaleParams {
		uint32_t context = 0;
		bool dlss = false;
		float sharpness = 0.0f;
		RID render_target;
		RID color;
		RID depth;
		RID velocity;
		RID reactive;
		RID output;
		CameraFrame camera;
	};

	struct UpscaleJob {
		uint32_t context = 0;
		bool dlss = false;
		float sharpness = 0.0f;
		RDD::TextureID color;
		RDD::TextureID depth;
		RDD::TextureID velocity;
		RDD::TextureID reactive;
		RDD::TextureID output;
		CameraFrame camera;
	};

	// One frame for frame generation: the views and where they are in the window.
	struct GenerateJob {
		struct View {
			Rect2i rect; // Pixels of the window.
			RDD::TextureID depth;
			RDD::TextureID velocity;
			CameraFrame camera;
		};
		LocalVector<View> views;
		Size2i window_size;
		RDD::TextureID scene; // The window without 2D.
		// All views together, only for libraries that know a single picture.
		Size2i merged_size;
		RDD::TextureID merged_depth;
		RDD::TextureID merged_velocity;
	};

	// What the screen of the main window can show. Windows brightens HDR on built-in screens along with everything else,
	// and its nits are worth more the brighter the screen is set.
	struct HdrScreen {
		float built_in_peak = 0.0f; // Real nits. 0 for other screens, or if it is not known.
		float nit = 1.0f; // What the system calls one real nit at the moment.
		float nit_at_full_brightness = 1.0f;
		bool scaled = false; // The system was seen to do that.
	};

	class Backend {
	public:
		virtual ~Backend() {}

		virtual bool is_supported(Feature p_feature) const = 0;
		virtual String get_feature_info(Feature p_feature) const = 0;

		virtual void upscale(RDD::CommandBufferID p_command_buffer, const UpscaleJob &p_job) = 0;
		virtual void free_context(uint32_t p_context) = 0;

		virtual void set_dlss_preset(int p_preset) = 0;
		virtual void set_low_latency(LowLatency p_mode) = 0;

		virtual void set_frame_generation(FrameGeneration p_mode) = 0;
		// True once the window is ready for pictures of this size.
		virtual bool can_generate(const Size2i &p_window_size) const = 0;
		virtual bool needs_merged_views(uint32_t p_view_count) const = 0;
		virtual void generate(RDD::CommandBufferID p_command_buffer, const GenerateJob &p_job) = 0;
		virtual void generate_nothing() = 0; // This frame is shown without generated ones.
		virtual uint64_t get_presented_frames() const = 0;

		// Start of a frame, before input is read.
		virtual void frame_begin() = 0;
		virtual void simulation_end() = 0;
	};

private:
	static FrameTechnology *singleton;

	Backend *backend = nullptr;
	uint32_t next_context = 1;
	int dlss_preset = 0;
	LowLatency low_latency = LOW_LATENCY_OFF;
	FrameGeneration frame_generation = FRAME_GENERATION_OFF;
	bool show_only_generated = false;
	float hdr_black_luminance = 0.0f;
	bool hdr_absolute_nits = false;
	HdrScreen hdr_screen;
	void (*hdr_changed)() = nullptr;
	// With the same values as in SDR, HDR looks muted. These were tuned by eye in Penguin Snowdown.
	float hdr_scene_brightness = 3.2f;
	float hdr_scene_contrast = 1.2f;
	float hdr_scene_saturation = 1.3f;

	struct View {
		RID viewport;
		Rect2 part; // Of the window, 0 to 1.
	};
	Mutex views_mutex;
	LocalVector<View> views;

	// What the renderer has delivered in the current frame.
	struct Drawn {
		RID viewport;
		Rect2i rect;
		UpscaleParams params;
	};
	LocalVector<UpscaleParams> upscaled;
	LocalVector<Drawn> drawn;

	RID scene_texture;
	Size2i scene_size;
	int scene_format = 0;
	RID merged_depth;
	RID merged_velocity;
	Size2i merged_size;
	struct Merger;
	Merger *merger = nullptr;
	struct SceneEncoder;
	SceneEncoder *scene_encoder = nullptr;

	void _merge_views(const Size2i &p_window_size);
	static void _generate_callback(RenderingDeviceDriver *p_driver, RDD::CommandBufferID p_command_buffer, void *p_userdata);

	static void _upscale_callback(RenderingDeviceDriver *p_driver, RDD::CommandBufferID p_command_buffer, void *p_userdata);

protected:
	static void _bind_methods();

public:
	static FrameTechnology *get_singleton() { return singleton; }

	void set_backend(Backend *p_backend);

	// For games. Static, because C# only finds classes it was built with:
	// ClassDB.ClassCallStatic("FrameTechnology", "is_supported", 0) works with an unchanged Godot .NET SDK.
	static bool is_supported(Feature p_feature);
	static String get_feature_info(Feature p_feature);

	static void set_dlss_preset(int p_preset);
	static int get_dlss_preset() { return singleton->dlss_preset; }
	static void set_low_latency(LowLatency p_mode);
	static LowLatency get_low_latency() { return singleton->low_latency; }

	// Shows calculated pictures between the rendered ones. Only while all views use DLSS or the latest FSR.
	static void set_frame_generation(FrameGeneration p_mode);
	static FrameGeneration get_frame_generation() { return singleton->frame_generation; }
	// For checking their quality. Set it before frame generation starts.
	static void set_show_only_generated(bool p_enabled) { singleton->show_only_generated = p_enabled; }
	static bool get_show_only_generated() { return singleton->show_only_generated; }
	// Which viewports are on the screen, and which part of the window (0 to 1) each of them fills. Up to four.
	// No views, for example in menus: no generated pictures.
	static void set_views(const TypedArray<RID> &p_viewports, const TypedArray<Rect2> &p_parts);
	// Nits of the darkest value in HDR10. Paper white and peak are in DisplayServer.
	static void set_hdr_black_luminance(float p_nits) { singleton->hdr_black_luminance = CLAMP(p_nits, 0.0f, 10.0f); }
	static void set_hdr_scene_brightness(float p_factor) { singleton->hdr_scene_brightness = CLAMP(p_factor, 1.0f, 10.0f); }
	static float get_hdr_scene_brightness() { return singleton ? singleton->hdr_scene_brightness : 1.0f; }
	// With little room above paper white, the whole factor would only make everything equally bright.
	static float get_hdr_scene_lift(float p_peak_to_white) { return CLAMP(1.15f * p_peak_to_white, 1.0f, get_hdr_scene_brightness()); }
	static void set_hdr_scene_contrast(float p_exponent) { singleton->hdr_scene_contrast = CLAMP(p_exponent, 0.5f, 2.0f); }
	static float get_hdr_scene_contrast() { return singleton ? singleton->hdr_scene_contrast : 1.0f; }
	static void set_hdr_scene_saturation(float p_factor) { singleton->hdr_scene_saturation = CLAMP(p_factor, 0.0f, 2.0f); }
	static float get_hdr_scene_saturation() { return singleton ? singleton->hdr_scene_saturation : 1.0f; }
	static float get_hdr_black_luminance() { return singleton ? singleton->hdr_black_luminance : 0.0f; }
	// Real nits at any brightness of the screen, instead of only at full brightness.
	static void set_hdr_absolute_nits(bool p_enabled);
	static bool get_hdr_absolute_nits() { return singleton && singleton->hdr_absolute_nits; }
	static bool is_hdr_scaled_by_brightness() { return singleton && singleton->hdr_screen.scaled; }
	static float get_hdr_built_in_peak() { return singleton ? singleton->hdr_screen.built_in_peak : 0.0f; }
	// All pictures shown so far, generated ones included.
	static uint64_t get_presented_frames();

	// For the display server, which calls the first one and is told when the second one changes.
	static void set_hdr_screen(const HdrScreen &p_screen);
	static float get_hdr_nit_scale();
	static void set_hdr_changed_callback(void (*p_callback)());

	// For the renderer.
	static float get_hdr_black_output() { return get_hdr_black_luminance() * get_hdr_nit_scale(); }
	void view_drawn(RID p_viewport, RID p_render_target, const Size2i &p_window_size); // Its 3D is finished, 2D is still missing.
	void frame_drawn(const Size2i &p_window_size); // Everything is finished, next is the screen.
	void free_resources();
	uint32_t create_context() { return next_context++; }
	void free_context(uint32_t p_context);
	void upscale(const UpscaleParams &p_params);

	// For the main loop.
	void frame_begin();
	void simulation_end();

	FrameTechnology();
	~FrameTechnology();
};

VARIANT_ENUM_CAST(FrameTechnology::Feature);
VARIANT_ENUM_CAST(FrameTechnology::FrameGeneration);
VARIANT_ENUM_CAST(FrameTechnology::LowLatency);
