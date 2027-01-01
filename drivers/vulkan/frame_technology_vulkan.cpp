/**************************************************************************/
/*  frame_technology_vulkan.cpp                                           */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

#include "frame_technology_vulkan.h"

#ifdef FRAME_TECHNOLOGY_ENABLED

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/file_access.h"
#include "core/os/os.h"
#include "core/version.h"
#include "drivers/vulkan/rendering_device_driver_vulkan.h"

#ifdef WINDOWS_ENABLED
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// After windows.h, which they need.
#include "drivers/vulkan/frame_technology_vulkan_libraries.h"

// The GPU works on at most this many frames at once. Freed resources wait that long.
static constexpr uint64_t FRAMES_TO_KEEP = 6;

// Identifies the engine to NVIDIA's libraries. Not tied to a game and nothing is sent anywhere.
[[maybe_unused]] static constexpr const char *STREAMLINE_PROJECT_ID = "5c1f1c1e-0c0b-4e39-9a53-7d2f6a4b8e10";

// Only from the folder of the game. FSR for Windows comes from AMD. For Linux it is built from our fork of AMD's source (misc/upscalers/fsr_linux.sh).
#ifdef WINDOWS_ENABLED
typedef HMODULE LibraryHandle;
static constexpr const char *FIDELITYFX_LIBRARY = "amd_fidelityfx_loader_vk.dll";
static constexpr const char *VULKAN_LIBRARY = "vulkan-1.dll";
#else
typedef void *LibraryHandle;
static constexpr const char *FIDELITYFX_LIBRARY = "libamd_fidelityfx_vk.so";
static constexpr const char *VULKAN_LIBRARY = "libvulkan.so.1";
#endif

static String _library_path(const String &p_name) {
	return OS::get_singleton()->get_executable_path().get_base_dir().path_join(p_name);
}

static LibraryHandle _load_library(const String &p_name) {
#ifdef WINDOWS_ENABLED
	const String path = _library_path(p_name).replace_char('/', '\\');
	if (GetFileAttributesW((LPCWSTR)path.utf16().get_data()) == INVALID_FILE_ATTRIBUTES) {
		return nullptr;
	}
	return LoadLibraryExW((LPCWSTR)path.utf16().get_data(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
#else
	const String path = _library_path(p_name);
	if (!FileAccess::exists(path)) {
		return nullptr;
	}
	void *library = dlopen(path.utf8().get_data(), RTLD_NOW | RTLD_LOCAL);
	if (!library) {
		ERR_PRINT(vformat("Can't load %s: %s", p_name, String::utf8(dlerror())));
	}
	return library;
#endif
}

static void _free_library(LibraryHandle p_library) {
#ifdef WINDOWS_ENABLED
	FreeLibrary(p_library);
#else
	dlclose(p_library);
#endif
}

static void *_library_function(LibraryHandle p_library, const char *p_name) {
#ifdef WINDOWS_ENABLED
	return (void *)GetProcAddress(p_library, p_name);
#else
	return dlsym(p_library, p_name);
#endif
}

// The one that the game already uses.
static LibraryHandle _vulkan_library() {
#ifdef WINDOWS_ENABLED
	return GetModuleHandleA(VULKAN_LIBRARY);
#else
	return dlopen(VULKAN_LIBRARY, RTLD_NOW | RTLD_LOCAL); // Kept until the end.
#endif
}

template <typename T>
static bool _load_function(LibraryHandle p_library, const char *p_name, T *&r_function) {
	r_function = reinterpret_cast<T *>(_library_function(p_library, p_name));
	return r_function != nullptr;
}

/********************/
/**** STREAMLINE ****/
/********************/

struct FrameTechnologyVulkan::Streamline {
	LibraryHandle library = nullptr;
	PFN_vkGetInstanceProcAddr get_instance_proc_addr = nullptr;

	PFun_slInit *init = nullptr;
	PFun_slShutdown *shutdown = nullptr;
	PFun_slIsFeatureSupported *is_feature_supported = nullptr;
	PFun_slSetFeatureLoaded *set_feature_loaded = nullptr;
	PFun_slEvaluateFeature *evaluate_feature = nullptr;
	PFun_slFreeResources *free_resources = nullptr;
	PFun_slSetTagForFrame *set_tag_for_frame = nullptr;
	PFun_slGetFeatureRequirements *get_feature_requirements = nullptr;
	PFun_slGetFeatureVersion *get_feature_version = nullptr;
	PFun_slSetConstants *set_constants = nullptr;
	PFun_slGetFeatureFunction *get_feature_function = nullptr;
	PFun_slGetNewFrameToken *get_new_frame_token = nullptr;

	PFun_slDLSSGetOptimalSettings *dlss_get_optimal_settings = nullptr;
	PFun_slDLSSSetOptions *dlss_set_options = nullptr;
	PFun_slReflexSleep *reflex_sleep = nullptr;
	PFun_slReflexSetOptions *reflex_set_options = nullptr;
	PFun_slPCLSetMarker *pcl_set_marker = nullptr;

	PFun_slDLSSGSetOptions *dlssg_set_options = nullptr;
	PFun_slDLSSGGetState *dlssg_get_state = nullptr;

	sl::FrameToken *token = nullptr; // The frame the game works on.
	sl::FrameToken *render_token = nullptr; // The frame that is being drawn.
	uint32_t token_index = 0;
	uint32_t max_generation_views = 0;
	uint32_t generation_views = 0; // Views with frame generation turned on.
	sl::DLSSGStatus generation_status = sl::DLSSGStatus::eOk;

	HashMap<uint32_t, sl::DLSSMode> dlss_modes; // For each context.

	template <typename T>
	bool feature_function(sl::Feature p_feature, const char *p_name, T *&r_function) {
		void *function = nullptr;
		if (get_feature_function(p_feature, p_name, function) != sl::Result::eOk) {
			return false;
		}
		r_function = reinterpret_cast<T *>(function);
		return function != nullptr;
	}
};

[[maybe_unused]] static void _streamline_log(sl::LogType p_type, const char *p_message) {
	const String message = String::utf8(p_message).strip_edges();
	if (p_type == sl::LogType::eError) {
		ERR_PRINT("Streamline: " + message);
	} else {
		print_verbose("Streamline: " + message);
	}
}

[[maybe_unused]] static const sl::Feature STREAMLINE_FEATURES[] = { sl::kFeatureDLSS, sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL };

void FrameTechnologyVulkan::_load_streamline() {
#ifndef WINDOWS_ENABLED
	// Streamline does not exist for Linux.
	for (FrameTechnology::Feature feature : { FrameTechnology::FEATURE_DLSS, FrameTechnology::FEATURE_DLSS_FRAME_GENERATION, FrameTechnology::FEATURE_REFLEX }) {
		info[feature] = "Only on Windows so far.";
	}
#else
	// Other GPUs keep the plain Vulkan loader.
	WCHAR system_folder[MAX_PATH];
	const UINT length = GetSystemDirectoryW(system_folder, MAX_PATH);
	if (length == 0 || length >= MAX_PATH || !FileAccess::exists(String::utf16((const char16_t *)system_folder).path_join("nvapi64.dll"))) {
		for (FrameTechnology::Feature feature : { FrameTechnology::FEATURE_DLSS, FrameTechnology::FEATURE_DLSS_FRAME_GENERATION, FrameTechnology::FEATURE_REFLEX }) {
			info[feature] = "Needs an NVIDIA GPU.";
		}
		return;
	}

	const LibraryHandle library = _load_library("sl.interposer.dll");
	if (!library) {
		for (FrameTechnology::Feature feature : { FrameTechnology::FEATURE_DLSS, FrameTechnology::FEATURE_DLSS_FRAME_GENERATION, FrameTechnology::FEATURE_REFLEX }) {
			info[feature] = "sl.interposer.dll is missing next to the executable.";
		}
		return;
	}

	sl = memnew(Streamline);
	sl->library = library;
	bool complete = _load_function(library, "slInit", sl->init);
	complete = _load_function(library, "slShutdown", sl->shutdown) && complete;
	complete = _load_function(library, "slIsFeatureSupported", sl->is_feature_supported) && complete;
	complete = _load_function(library, "slSetFeatureLoaded", sl->set_feature_loaded) && complete;
	complete = _load_function(library, "slEvaluateFeature", sl->evaluate_feature) && complete;
	complete = _load_function(library, "slFreeResources", sl->free_resources) && complete;
	complete = _load_function(library, "slSetTagForFrame", sl->set_tag_for_frame) && complete;
	complete = _load_function(library, "slGetFeatureRequirements", sl->get_feature_requirements) && complete;
	complete = _load_function(library, "slGetFeatureVersion", sl->get_feature_version) && complete;
	complete = _load_function(library, "slSetConstants", sl->set_constants) && complete;
	complete = _load_function(library, "slGetFeatureFunction", sl->get_feature_function) && complete;
	complete = _load_function(library, "slGetNewFrameToken", sl->get_new_frame_token) && complete;
	sl->get_instance_proc_addr = (PFN_vkGetInstanceProcAddr)_library_function(library, "vkGetInstanceProcAddr");
	complete = sl->get_instance_proc_addr && complete;

	sl::Result result = sl::Result::eErrorNotInitialized;
	if (complete) {
		const Char16String folder = OS::get_singleton()->get_executable_path().get_base_dir().replace_char('/', '\\').utf16();
		const wchar_t *folders[] = { (const wchar_t *)folder.get_data() };

		sl::Preferences preferences;
		preferences.pathsToPlugins = folders;
		preferences.numPathsToPlugins = 1;
		preferences.logMessageCallback = &_streamline_log;
		// Without the flags for updates over the air: nothing is downloaded.
		preferences.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eDisableDebugText | sl::PreferenceFlags::eUseFrameBasedResourceTagging;
		preferences.featuresToLoad = STREAMLINE_FEATURES;
		preferences.numFeaturesToLoad = std_size(STREAMLINE_FEATURES);
		preferences.engine = sl::EngineType::eCustom;
		preferences.engineVersion = GODOT_VERSION_NUMBER;
		preferences.projectId = STREAMLINE_PROJECT_ID;
		preferences.renderAPI = sl::RenderAPI::eVulkan;
		result = sl->init(preferences, sl::kSDKVersion);
	}
	if (result != sl::Result::eOk) {
		WARN_PRINT(vformat("Streamline could not start (error %d). DLSS, frame generation and Reflex are off.", (int)result));
		memdelete(sl);
		sl = nullptr;
		_free_library(library);
		for (FrameTechnology::Feature feature : { FrameTechnology::FEATURE_DLSS, FrameTechnology::FEATURE_DLSS_FRAME_GENERATION, FrameTechnology::FEATURE_REFLEX }) {
			info[feature] = vformat("Streamline could not start (error %d).", (int)result);
		}
	}
#endif // WINDOWS_ENABLED
}

void FrameTechnologyVulkan::_unload_streamline() {
	if (!sl) {
		return;
	}
	// The library stays loaded: the Vulkan functions in use are its own.
	sl->shutdown();
	memdelete(sl);
	sl = nullptr;
}

void FrameTechnologyVulkan::_check_streamline() {
	if (!sl) {
		return;
	}
	sl::AdapterInfo adapter;
	adapter.vkPhysicalDevice = physical_device;

	auto check = [&](sl::Feature p_feature, FrameTechnology::Feature p_as) {
		const sl::Result result = sl->is_feature_supported(p_feature, adapter);
		supported[p_as] = result == sl::Result::eOk;
		if (supported[p_as]) {
			sl::FeatureVersion version;
			if (sl->get_feature_version(p_feature, version) == sl::Result::eOk) {
				info[p_as] = vformat("%d.%d.%d", version.versionNGX.major ? version.versionNGX.major : version.versionSL.major, version.versionNGX.major ? version.versionNGX.minor : version.versionSL.minor, version.versionNGX.major ? version.versionNGX.build : version.versionSL.build);
			}
		} else {
			switch (result) {
				case sl::Result::eErrorDriverOutOfDate:
					info[p_as] = "The graphics driver is too old.";
					break;
				case sl::Result::eErrorOSOutOfDate:
					info[p_as] = "Windows is too old.";
					break;
				case sl::Result::eErrorOSDisabledHWS:
					info[p_as] = "Hardware-accelerated GPU scheduling is turned off in Windows.";
					break;
				case sl::Result::eErrorNoSupportedAdapterFound:
				case sl::Result::eErrorAdapterNotSupported:
					info[p_as] = "This GPU does not support it.";
					break;
				default:
					info[p_as] = vformat("Not available (error %d).", (int)result);
					break;
			}
		}
	};
	check(sl::kFeatureDLSS, FrameTechnology::FEATURE_DLSS);
	check(sl::kFeatureDLSS_G, FrameTechnology::FEATURE_DLSS_FRAME_GENERATION);
	check(sl::kFeatureReflex, FrameTechnology::FEATURE_REFLEX);

	if (supported[FrameTechnology::FEATURE_DLSS]) {
		supported[FrameTechnology::FEATURE_DLSS] = sl->feature_function(sl::kFeatureDLSS, "slDLSSGetOptimalSettings", sl->dlss_get_optimal_settings) && sl->feature_function(sl::kFeatureDLSS, "slDLSSSetOptions", sl->dlss_set_options);
	}
	if (supported[FrameTechnology::FEATURE_REFLEX]) {
		supported[FrameTechnology::FEATURE_REFLEX] = sl->feature_function(sl::kFeatureReflex, "slReflexSleep", sl->reflex_sleep) && sl->feature_function(sl::kFeatureReflex, "slReflexSetOptions", sl->reflex_set_options);
	}
	sl->feature_function(sl::kFeaturePCL, "slPCLSetMarker", sl->pcl_set_marker);
	if (supported[FrameTechnology::FEATURE_DLSS_FRAME_GENERATION]) {
		sl::FeatureRequirements requirements;
		if (sl->get_feature_requirements(sl::kFeatureDLSS_G, requirements) == sl::Result::eOk) {
			sl->max_generation_views = requirements.maxNumViewports;
		}
		// It does not work without Reflex.
		supported[FrameTechnology::FEATURE_DLSS_FRAME_GENERATION] = supported[FrameTechnology::FEATURE_REFLEX] && sl->pcl_set_marker && sl->feature_function(sl::kFeatureDLSS_G, "slDLSSGSetOptions", sl->dlssg_set_options) && sl->feature_function(sl::kFeatureDLSS_G, "slDLSSGGetState", sl->dlssg_get_state);
		print_verbose(vformat("DLSS frame generation: up to %d views.", sl->max_generation_views));
	}

	// Loaded but unused, frame generation still costs speed. It comes back when it is turned on.
	sl->set_feature_loaded(sl::kFeatureDLSS_G, false);
}

void FrameTechnologyVulkan::_new_frame_token() {
	if (sl) {
		sl->token_index++;
		if (sl->get_new_frame_token(sl->token, &sl->token_index) != sl::Result::eOk) {
			sl->token = nullptr;
		}
	}
}

void FrameTechnologyVulkan::_marker(uint32_t p_marker, bool p_rendering) {
	sl::FrameToken *token = sl ? (p_rendering ? sl->render_token : sl->token) : nullptr;
	if (token && sl->pcl_set_marker) {
		sl->pcl_set_marker((sl::PCLMarker)p_marker, *token);
	}
}

void FrameTechnologyVulkan::_apply_low_latency() {
	if (!supported[FrameTechnology::FEATURE_REFLEX]) {
		return;
	}
	sl::ReflexOptions options;
	if (low_latency == FrameTechnology::LOW_LATENCY_OFF && generation == FrameTechnology::FRAME_GENERATION_DLSS) {
		options.mode = sl::ReflexMode::eLowLatency; // Frame generation needs it.
	} else {
		options.mode = low_latency == FrameTechnology::LOW_LATENCY_BOOST ? sl::ReflexMode::eLowLatencyWithBoost : (low_latency == FrameTechnology::LOW_LATENCY_ON ? sl::ReflexMode::eLowLatency : sl::ReflexMode::eOff);
	}
	sl->reflex_set_options(options);
}

// Streamline multiplies from the left, so its rows are the columns here.
static sl::float4x4 _to_streamline(const Projection &p_projection) {
	sl::float4x4 matrix;
	for (int i = 0; i < 4; i++) {
		const Vector4 &column = p_projection.columns[i];
		matrix[i] = sl::float4(column.x, column.y, column.z, column.w);
	}
	return matrix;
}

static sl::float3 _to_streamline(const Vector3 &p_vector) {
	return sl::float3(p_vector.x, p_vector.y, p_vector.z);
}

static sl::Constants _streamline_constants(const FrameTechnology::CameraFrame &p_camera) {
	Projection correction;
	correction.set_depth_correction(false, true, true);
	const Projection view_to_clip = correction * p_camera.projection;
	const Projection prev_view_to_clip = correction * p_camera.prev_projection;
	const Projection clip_to_view = view_to_clip.inverse();
	const Projection clip_to_prev_clip = prev_view_to_clip * Projection(p_camera.prev_transform.affine_inverse() * p_camera.transform) * clip_to_view;

	sl::Constants constants;
	constants.cameraViewToClip = _to_streamline(view_to_clip);
	constants.clipToCameraView = _to_streamline(clip_to_view);
	constants.clipToPrevClip = _to_streamline(clip_to_prev_clip);
	constants.prevClipToClip = _to_streamline(clip_to_prev_clip.inverse());
	constants.jitterOffset = sl::float2(p_camera.jitter.x, p_camera.jitter.y);
	constants.mvecScale = sl::float2(1.0f, 1.0f);
	constants.cameraPinholeOffset = sl::float2(0.0f, 0.0f);
	constants.cameraPos = _to_streamline(p_camera.transform.origin);
	constants.cameraUp = _to_streamline(p_camera.transform.basis.get_column(1).normalized());
	constants.cameraRight = _to_streamline(p_camera.transform.basis.get_column(0).normalized());
	constants.cameraFwd = _to_streamline(-p_camera.transform.basis.get_column(2).normalized());
	constants.cameraNear = p_camera.z_near;
	constants.cameraFar = p_camera.z_far;
	constants.cameraFOV = p_camera.fovy;
	constants.cameraAspectRatio = float(p_camera.target_size.width) / float(p_camera.target_size.height);
	constants.depthInverted = sl::Boolean::eTrue;
	constants.cameraMotionIncluded = sl::Boolean::eTrue;
	constants.motionVectors3D = sl::Boolean::eFalse;
	constants.reset = p_camera.reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
	constants.orthographicProjection = p_camera.orthogonal ? sl::Boolean::eTrue : sl::Boolean::eFalse;
	return constants;
}

static sl::Resource _streamline_resource(const RenderingDeviceDriverVulkan::NativeTexture &p_texture, VkImageLayout p_layout) {
	sl::Resource resource(sl::ResourceType::eTex2d, (void *)p_texture.image, nullptr, (void *)p_texture.view, (uint32_t)p_layout);
	resource.width = p_texture.create_info.extent.width;
	resource.height = p_texture.create_info.extent.height;
	resource.nativeFormat = p_texture.view_format;
	resource.mipLevels = p_texture.create_info.mipLevels;
	resource.arrayLayers = p_texture.create_info.arrayLayers;
	resource.flags = p_texture.create_info.flags;
	resource.usage = p_texture.create_info.usage;
	return resource;
}

void FrameTechnologyVulkan::_upscale_dlss(VkCommandBuffer p_command_buffer, const FrameTechnology::UpscaleJob &p_job) {
	ERR_FAIL_COND(!supported[FrameTechnology::FEATURE_DLSS]);
	if (!sl->render_token) {
		_new_frame_token();
		sl->render_token = sl->token;
		ERR_FAIL_NULL(sl->render_token);
	}
	const FrameTechnology::CameraFrame &camera = p_job.camera;
	const sl::ViewportHandle viewport(p_job.context);

	sl::DLSSOptions options;
	options.outputWidth = camera.target_size.width;
	options.outputHeight = camera.target_size.height;
	options.colorBuffersHDR = sl::Boolean::eTrue;
	options.useAutoExposure = sl::Boolean::eTrue;
	const sl::DLSSPreset preset = (sl::DLSSPreset)dlss_preset;
	options.dlaaPreset = preset;
	options.qualityPreset = preset;
	options.balancedPreset = preset;
	options.performancePreset = preset;
	options.ultraPerformancePreset = preset;

	const sl::DLSSMode *known_mode = sl->dlss_modes.getptr(p_job.context);
	if (known_mode) {
		options.mode = *known_mode;
	} else {
		// Any render scale works. The mode with the nearest one of its own knows best how to treat it.
		if (camera.internal_size == camera.target_size) {
			options.mode = sl::DLSSMode::eDLAA;
		} else {
			sl::DLSSMode best = sl::DLSSMode::eOff;
			uint32_t best_distance = UINT32_MAX;
			for (sl::DLSSMode mode : { sl::DLSSMode::eMaxQuality, sl::DLSSMode::eBalanced, sl::DLSSMode::eMaxPerformance, sl::DLSSMode::eUltraPerformance }) {
				options.mode = mode;
				sl::DLSSOptimalSettings settings;
				if (sl->dlss_get_optimal_settings(options, settings) != sl::Result::eOk) {
					continue;
				}
				const uint32_t width = camera.internal_size.width;
				const uint32_t height = camera.internal_size.height;
				if (width < settings.renderWidthMin || height < settings.renderHeightMin || width > settings.renderWidthMax || height > settings.renderHeightMax) {
					continue;
				}
				const uint32_t distance = Math::abs((int)width - (int)settings.optimalRenderWidth);
				if (distance < best_distance) {
					best_distance = distance;
					best = mode;
				}
			}
			options.mode = best;
		}
		print_verbose(vformat("DLSS: view %d, %s to %s, mode %d.", p_job.context, camera.internal_size, camera.target_size, (int)options.mode));
		if (options.mode == sl::DLSSMode::eOff) {
			ERR_PRINT(vformat("DLSS has no mode for %s to %s.", camera.internal_size, camera.target_size));
		}
		sl->dlss_modes[p_job.context] = options.mode;
	}
	if (options.mode == sl::DLSSMode::eOff) {
		return;
	}

	sl::Result result = sl->dlss_set_options(viewport, options);
	ERR_FAIL_COND_MSG(result != sl::Result::eOk, vformat("DLSS did not accept its options (error %d).", (int)result));
	result = sl->set_constants(_streamline_constants(camera), *sl->render_token, viewport);
	ERR_FAIL_COND_MSG(result != sl::Result::eOk, vformat("DLSS did not accept the camera (error %d).", (int)result));

	sl::Resource color = _streamline_resource(driver->texture_get_native(p_job.color), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
	sl::Resource depth = _streamline_resource(driver->texture_get_native(p_job.depth), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
	sl::Resource velocity = _streamline_resource(driver->texture_get_native(p_job.velocity), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
	sl::Resource output = _streamline_resource(driver->texture_get_native(p_job.output), VK_IMAGE_LAYOUT_GENERAL);
	const sl::Extent render_extent = { 0, 0, (uint32_t)camera.internal_size.width, (uint32_t)camera.internal_size.height };
	const sl::Extent output_extent = { 0, 0, (uint32_t)camera.target_size.width, (uint32_t)camera.target_size.height };
	const sl::ResourceTag tags[] = {
		sl::ResourceTag(&color, sl::kBufferTypeScalingInputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent),
		sl::ResourceTag(&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent),
		sl::ResourceTag(&velocity, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilEvaluate, &render_extent),
		sl::ResourceTag(&output, sl::kBufferTypeScalingOutputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &output_extent),
	};
	const sl::BaseStructure *inputs[] = { &viewport, &tags[0], &tags[1], &tags[2], &tags[3] };
	result = sl->evaluate_feature(sl::kFeatureDLSS, *sl->render_token, inputs, std_size(inputs), (sl::CommandBuffer *)p_command_buffer);
	ERR_FAIL_COND_MSG(result != sl::Result::eOk, vformat("DLSS failed (error %d).", (int)result));
}

/********************/
/**** FIDELITYFX ****/
/********************/

struct FrameTechnologyVulkan::FidelityFX {
	LibraryHandle library = nullptr;
	PfnFfxCreateContext create_context = nullptr;
	PfnFfxDestroyContext destroy_context = nullptr;
	PfnFfxConfigure configure = nullptr;
	PfnFfxQuery query = nullptr;
	PfnFfxDispatch dispatch = nullptr;

	VkDeviceContext device = {};
	HashMap<uint32_t, ffxContext> upscalers;

	// Frame generation.
	ffxContext swap_chain_context = nullptr;
	VkSwapchainKHR swap_chain = VK_NULL_HANDLE;
	ffxQueryDescSwapchainReplacementFunctionsVK functions = {};
	uint64_t presents_before = 0;
	ffxContext generation_context = nullptr;
	Size2i generation_window_size;
	Size2i generation_render_size;
	VkFormat generation_scene_format = VK_FORMAT_UNDEFINED;
	bool hdr10 = false;
	float min_luminance = 0.0f;
	float max_luminance = 1000.0f;
	uint64_t frame_id = 0;
	Mutex mutex;
};

static void _fidelityfx_message(uint32_t p_type, const wchar_t *p_message) {
	const String message = String(p_message).strip_edges();
	if (p_type == FFX_API_MESSAGE_TYPE_ERROR) {
		ERR_PRINT("FidelityFX: " + message);
	} else {
		print_verbose("FidelityFX: " + message);
	}
}

void FrameTechnologyVulkan::_load_fidelityfx() {
	const LibraryHandle library = _load_library(FIDELITYFX_LIBRARY);
	if (!library) {
		info[FrameTechnology::FEATURE_FSR] = String(FIDELITYFX_LIBRARY) + " is missing next to the executable.";
		info[FrameTechnology::FEATURE_FSR_FRAME_GENERATION] = info[FrameTechnology::FEATURE_FSR];
		return;
	}
	ffx = memnew(FidelityFX);
	ffx->library = library;
	ffx->create_context = (PfnFfxCreateContext)_library_function(library, "ffxCreateContext");
	ffx->destroy_context = (PfnFfxDestroyContext)_library_function(library, "ffxDestroyContext");
	ffx->configure = (PfnFfxConfigure)_library_function(library, "ffxConfigure");
	ffx->query = (PfnFfxQuery)_library_function(library, "ffxQuery");
	ffx->dispatch = (PfnFfxDispatch)_library_function(library, "ffxDispatch");
	if (!ffx->create_context || !ffx->destroy_context || !ffx->configure || !ffx->query || !ffx->dispatch) {
		info[FrameTechnology::FEATURE_FSR] = String(FIDELITYFX_LIBRARY) + " does not fit this engine.";
		memdelete(ffx);
		ffx = nullptr;
		_free_library(library);
		return;
	}
	ffx->device.vkDevice = device;
	ffx->device.vkPhysicalDevice = physical_device;
	// FSR talks to Vulkan itself, past Streamline. The device is the same.
	const LibraryHandle vulkan = _vulkan_library();
	const PFN_vkGetDeviceProcAddr plain = vulkan ? (PFN_vkGetDeviceProcAddr)_library_function(vulkan, "vkGetDeviceProcAddr") : nullptr;
	ffx->device.vkDeviceProcAddr = plain ? plain : vkGetDeviceProcAddr;

	uint64_t ids[8] = {};
	const char *names[8] = {};
	uint64_t count = std_size(ids);
	ffxQueryDescGetVersions versions = {};
	versions.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
	versions.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
	versions.device = &ffx->device;
	versions.outputCount = &count;
	versions.versionIds = ids;
	versions.versionNames = names;
	const ffxReturnCode_t result = ffx->query(nullptr, &versions.header);
	supported[FrameTechnology::FEATURE_FSR] = result == FFX_API_RETURN_OK && count > 0;
	if (supported[FrameTechnology::FEATURE_FSR]) {
		info[FrameTechnology::FEATURE_FSR] = String::utf8(names[0]); // The best one for this GPU comes first.
	} else {
		info[FrameTechnology::FEATURE_FSR] = vformat("No version of FSR runs on this GPU (error %d).", result);
	}

	count = std_size(ids);
	versions.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
	if (extra_queues.size() < 3) {
		info[FrameTechnology::FEATURE_FSR_FRAME_GENERATION] = "This GPU has too few queues.";
	} else if (ffx->query(nullptr, &versions.header) == FFX_API_RETURN_OK && count > 0) {
		supported[FrameTechnology::FEATURE_FSR_FRAME_GENERATION] = true;
		info[FrameTechnology::FEATURE_FSR_FRAME_GENERATION] = String::utf8(names[0]);
	} else {
		info[FrameTechnology::FEATURE_FSR_FRAME_GENERATION] = "Does not run on this GPU.";
	}
}

void FrameTechnologyVulkan::_unload_fidelityfx() {
	if (!ffx) {
		return;
	}
	for (KeyValue<uint32_t, ffxContext> &upscaler : ffx->upscalers) {
		if (upscaler.value) {
			ffx->destroy_context(&upscaler.value, nullptr);
		}
	}
	_free_library(ffx->library);
	memdelete(ffx);
	ffx = nullptr;
}

static FfxApiResource _fidelityfx_resource(const RenderingDeviceDriverVulkan::NativeTexture &p_texture, uint32_t p_state) {
	return ffxApiGetResourceVK((void *)p_texture.image, ffxApiGetImageResourceDescriptionVK(p_texture.image, p_texture.create_info, 0), p_state);
}

void FrameTechnologyVulkan::_upscale_fsr(VkCommandBuffer p_command_buffer, const FrameTechnology::UpscaleJob &p_job) {
	ERR_FAIL_COND(!supported[FrameTechnology::FEATURE_FSR]);
	const FrameTechnology::CameraFrame &camera = p_job.camera;

	HashMap<uint32_t, ffxContext>::Iterator found = ffx->upscalers.find(p_job.context);
	const bool is_new = !found;
	if (is_new) {
		ffxCreateBackendVKDesc backend = {};
		backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
		backend.deviceContext = ffx->device;
		ffxCreateContextDescUpscaleVersion version = {};
		version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
		version.header.pNext = &backend.header;
		version.version = FFX_UPSCALER_VERSION;
		ffxCreateContextDescUpscale create = {};
		create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
		create.header.pNext = &version.header;
		create.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
		create.maxRenderSize = { (uint32_t)camera.internal_size.width, (uint32_t)camera.internal_size.height };
		create.maxUpscaleSize = { (uint32_t)camera.target_size.width, (uint32_t)camera.target_size.height };
		create.fpMessage = &_fidelityfx_message;
		ffxContext upscaler = nullptr;
		const ffxReturnCode_t result = ffx->create_context(&upscaler, &create.header, nullptr);
		if (result != FFX_API_RETURN_OK) {
			ERR_PRINT(vformat("FSR could not start for %s to %s (error %d).", camera.internal_size, camera.target_size, result));
			upscaler = nullptr;
		} else {
			ffxQueryGetProviderVersion provider = {};
			provider.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
			if (ffx->query(&upscaler, &provider.header) == FFX_API_RETURN_OK && provider.versionName) {
				info[FrameTechnology::FEATURE_FSR] = String::utf8(provider.versionName);
			}
			print_verbose(vformat("FSR: view %d, %s to %s, version %s.", p_job.context, camera.internal_size, camera.target_size, info[FrameTechnology::FEATURE_FSR]));
		}
		found = ffx->upscalers.insert(p_job.context, upscaler);
	}
	if (!found->value) {
		return;
	}

	ffxDispatchDescUpscale dispatch = {};
	dispatch.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
	dispatch.commandList = p_command_buffer;
	dispatch.color = _fidelityfx_resource(driver->texture_get_native(p_job.color), FFX_API_RESOURCE_STATE_COMPUTE_READ);
	dispatch.depth = _fidelityfx_resource(driver->texture_get_native(p_job.depth), FFX_API_RESOURCE_STATE_COMPUTE_READ);
	dispatch.motionVectors = _fidelityfx_resource(driver->texture_get_native(p_job.velocity), FFX_API_RESOURCE_STATE_COMPUTE_READ);
	dispatch.output = _fidelityfx_resource(driver->texture_get_native(p_job.output), FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
	dispatch.jitterOffset = { (float)camera.jitter.x, (float)camera.jitter.y };
	dispatch.motionVectorScale = { (float)camera.internal_size.width, (float)camera.internal_size.height };
	dispatch.renderSize = { (uint32_t)camera.internal_size.width, (uint32_t)camera.internal_size.height };
	dispatch.upscaleSize = { (uint32_t)camera.target_size.width, (uint32_t)camera.target_size.height };
	dispatch.enableSharpening = p_job.sharpness > 1e-6f;
	dispatch.sharpness = p_job.sharpness;
	dispatch.frameTimeDelta = camera.delta_msec;
	dispatch.preExposure = 1.0f;
	dispatch.reset = camera.reset || is_new;
	// Inverted depth: FSR wants the planes swapped as well.
	dispatch.cameraNear = camera.z_far;
	dispatch.cameraFar = camera.z_near;
	dispatch.cameraFovAngleVertical = camera.fovy;
	dispatch.viewSpaceToMetersFactor = 1.0f;
	const ffxReturnCode_t result = ffx->dispatch(&found->value, &dispatch.header);
	ERR_FAIL_COND_MSG(result != FFX_API_RETURN_OK, vformat("FSR failed (error %d).", result));
}

/**************************/
/**** FRAME GENERATION ****/
/**************************/

// Views for frame generation have numbers of their own, so a changed upscaler does not matter to them.
static sl::ViewportHandle _generation_view(uint32_t p_index) {
	return sl::ViewportHandle(0x40000000u + p_index);
}

void FrameTechnologyVulkan::_generate_dlss(VkCommandBuffer p_command_buffer, const FrameTechnology::GenerateJob &p_job) {
	if (!sl->render_token) {
		return;
	}
	// Merged, all views are one that fills the window. The motion of each camera is already in the motion vectors.
	const bool merged = needs_merged_views(p_job.views.size());
	const uint32_t view_count = merged ? 1 : p_job.views.size();

	sl::Resource scene = _streamline_resource(driver->texture_get_native(p_job.scene), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
	for (uint32_t i = 0; i < view_count; i++) {
		FrameTechnology::GenerateJob::View view = p_job.views[i];
		if (merged) {
			view.rect = Rect2i(Point2i(), p_job.window_size);
			view.depth = p_job.merged_depth;
			view.velocity = p_job.merged_velocity;
			view.camera.internal_size = p_job.merged_size;
			view.camera.target_size = p_job.window_size;
		}
		const sl::ViewportHandle handle = _generation_view(i);

		sl->set_constants(_streamline_constants(view.camera), *sl->render_token, handle);

		sl::Resource depth = _streamline_resource(driver->texture_get_native(view.depth), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		sl::Resource velocity = _streamline_resource(driver->texture_get_native(view.velocity), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		const sl::Extent render_extent = { 0, 0, (uint32_t)view.camera.internal_size.width, (uint32_t)view.camera.internal_size.height };
		const sl::Extent window_extent = { (uint32_t)view.rect.position.y, (uint32_t)view.rect.position.x, (uint32_t)view.rect.size.width, (uint32_t)view.rect.size.height };
		const sl::ResourceTag tags[] = {
			sl::ResourceTag(&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent, &render_extent),
			sl::ResourceTag(&velocity, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent, &render_extent),
			sl::ResourceTag(&scene, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent, &window_extent),
			sl::ResourceTag(nullptr, sl::kBufferTypeBackbuffer, sl::ResourceLifecycle::eValidUntilPresent, &window_extent),
		};
		sl::Result result = sl->set_tag_for_frame(*sl->render_token, handle, tags, std_size(tags), (sl::CommandBuffer *)p_command_buffer);
		if (result != sl::Result::eOk) {
			ERR_PRINT_ONCE(vformat("DLSS frame generation did not accept view %d (error %d).", i, (int)result));
		}
		if (i >= sl->generation_views) {
			sl::DLSSGOptions options;
			options.mode = sl::DLSSGMode::eOn;
			if (FrameTechnology::get_show_only_generated()) {
				options.flags = sl::DLSSGFlags::eShowOnlyInterpolatedFrame;
			}
			result = sl->dlssg_set_options(handle, options);
			if (result != sl::Result::eOk) {
				ERR_PRINT_ONCE(vformat("DLSS frame generation did not accept its options (error %d).", (int)result));
			}
		}
	}
	if (sl->generation_views > view_count) {
		_stop_dlss_generation(view_count);
	}
	sl->generation_views = view_count;
	generating = true;
}

void FrameTechnologyVulkan::_stop_dlss_generation(uint32_t p_first_view) {
	for (uint32_t i = p_first_view; i < sl->generation_views; i++) {
		const sl::ViewportHandle handle = _generation_view(i);
		sl->dlssg_set_options(handle, sl::DLSSGOptions());
		if (sl->render_token) {
			const sl::ResourceTag tags[] = {
				sl::ResourceTag(nullptr, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent, nullptr),
				sl::ResourceTag(nullptr, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent, nullptr),
				sl::ResourceTag(nullptr, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent, nullptr),
				sl::ResourceTag(nullptr, sl::kBufferTypeBackbuffer, sl::ResourceLifecycle::eValidUntilPresent, nullptr),
			};
			sl->set_tag_for_frame(*sl->render_token, handle, tags, std_size(tags), nullptr);
		}
	}
	sl->generation_views = MIN(sl->generation_views, p_first_view);
}

void FrameTechnologyVulkan::_generate_fsr(VkCommandBuffer p_command_buffer, const FrameTechnology::GenerateJob &p_job) {
	const RenderingDeviceDriverVulkan::NativeTexture scene = driver->texture_get_native(p_job.scene);
	if (ffx->generation_context && (ffx->generation_window_size != p_job.window_size || ffx->generation_render_size != p_job.merged_size || ffx->generation_scene_format != scene.create_info.format)) {
		_free_fsr_generation();
	}
	if (!ffx->generation_context) {
		ffxCreateBackendVKDesc backend = {};
		backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
		backend.deviceContext = ffx->device;
		ffxCreateContextDescFrameGenerationVersion version = {};
		version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
		version.header.pNext = &backend.header;
		version.version = FFX_FRAMEGENERATION_VERSION;
		ffxCreateContextDescFrameGenerationHudless hudless = {};
		hudless.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_HUDLESS;
		hudless.header.pNext = &version.header;
		hudless.hudlessBackBufferFormat = _fidelityfx_resource(scene, FFX_API_RESOURCE_STATE_COMPUTE_READ).description.format;
		ffxCreateContextDescFrameGeneration create = {};
		create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
		create.header.pNext = &hudless.header;
		create.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;
		create.displaySize = { (uint32_t)p_job.window_size.width, (uint32_t)p_job.window_size.height };
		create.maxRenderSize = { (uint32_t)p_job.merged_size.width, (uint32_t)p_job.merged_size.height };
		create.backBufferFormat = ffxApiGetSurfaceFormatVK(main_format);
		const ffxReturnCode_t result = ffx->create_context(&ffx->generation_context, &create.header, nullptr);
		if (result != FFX_API_RETURN_OK) {
			ERR_PRINT_ONCE(vformat("FSR frame generation could not start (error %d).", result));
			ffx->generation_context = nullptr;
			return;
		}
		ffx->generation_window_size = p_job.window_size;
		ffx->generation_render_size = p_job.merged_size;
		ffx->generation_scene_format = scene.create_info.format;
		print_verbose(vformat("FSR frame generation: %d views, depth and motion %s, window %s.", p_job.views.size(), p_job.merged_size, p_job.window_size));
	}

	MutexLock lock(ffx->mutex);
	ffx->frame_id++;
	ffx->hdr10 = main_format == VK_FORMAT_A2B10G10R10_UNORM_PACK32;
	ffx->min_luminance = FrameTechnology::get_hdr_black_output();
	ffx->max_luminance = context->surface_get_hdr_output_max_luminance(main_surface);
	ffxConfigureDescFrameGeneration configure = {};
	configure.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
	configure.swapChain = ffx->swap_chain;
	configure.frameGenerationCallback = [](ffxDispatchDescFrameGeneration *p_params, void *p_user) -> ffxReturnCode_t {
		FidelityFX *self = (FidelityFX *)p_user;
		if (self->hdr10) {
			p_params->backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_PQ;
			p_params->minMaxLuminance[0] = self->min_luminance;
			p_params->minMaxLuminance[1] = self->max_luminance;
		}
		return self->dispatch(&self->generation_context, &p_params->header);
	};
	configure.frameGenerationCallbackUserContext = ffx;
	configure.frameGenerationEnabled = true;
	configure.onlyPresentGenerated = FrameTechnology::get_show_only_generated();
	configure.HUDLessColor = _fidelityfx_resource(scene, FFX_API_RESOURCE_STATE_COMPUTE_READ);
	configure.generationRect = { 0, 0, p_job.window_size.width, p_job.window_size.height };
	configure.frameID = ffx->frame_id;
	ffxReturnCode_t result = ffx->configure(&ffx->generation_context, &configure.header);
	if (result != FFX_API_RETURN_OK) {
		ERR_PRINT_ONCE(vformat("FSR frame generation did not accept its options (error %d).", result));
		return;
	}

	// There is one camera for the whole window. In split screen that is the one of the first view.
	const FrameTechnology::CameraFrame &camera = p_job.views[0].camera;
	const Basis &basis = camera.transform.basis;
	const Vector3 up = basis.get_column(1).normalized();
	const Vector3 right = basis.get_column(0).normalized();
	const Vector3 forward = -basis.get_column(2).normalized();
	ffxDispatchDescFrameGenerationPrepareV2 prepare = {};
	prepare.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
	prepare.frameID = ffx->frame_id;
	prepare.commandList = p_command_buffer;
	prepare.renderSize = { (uint32_t)p_job.merged_size.width, (uint32_t)p_job.merged_size.height };
	prepare.jitterOffset = { (float)camera.jitter.x, (float)camera.jitter.y };
	prepare.motionVectorScale = { (float)p_job.merged_size.width, (float)p_job.merged_size.height };
	prepare.frameTimeDelta = camera.delta_msec;
	prepare.reset = !generating;
	prepare.cameraNear = camera.z_far; // Inverted depth, as for the upscaler.
	prepare.cameraFar = camera.z_near;
	prepare.cameraFovAngleVertical = camera.fovy;
	prepare.viewSpaceToMetersFactor = 1.0f;
	prepare.depth = _fidelityfx_resource(driver->texture_get_native(p_job.merged_depth), FFX_API_RESOURCE_STATE_COMPUTE_READ);
	prepare.motionVectors = _fidelityfx_resource(driver->texture_get_native(p_job.merged_velocity), FFX_API_RESOURCE_STATE_COMPUTE_READ);
	for (int i = 0; i < 3; i++) {
		prepare.cameraPosition[i] = camera.transform.origin[i];
		prepare.cameraUp[i] = up[i];
		prepare.cameraRight[i] = right[i];
		prepare.cameraForward[i] = forward[i];
	}
	result = ffx->dispatch(&ffx->generation_context, &prepare.header);
	if (result != FFX_API_RETURN_OK) {
		ERR_PRINT_ONCE(vformat("FSR frame generation failed (error %d).", result));
		return;
	}
	generating = true;
}

void FrameTechnologyVulkan::_free_fsr_generation() {
	if (!ffx || !ffx->generation_context) {
		return;
	}
	MutexLock lock(ffx->mutex);
	ffxConfigureDescFrameGeneration configure = {};
	configure.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
	configure.swapChain = ffx->swap_chain;
	configure.frameID = ++ffx->frame_id;
	ffx->configure(&ffx->generation_context, &configure.header); // Waits for the pictures that are on their way.
	vkDeviceWaitIdle(device);
	ffx->destroy_context(&ffx->generation_context, nullptr);
	ffx->generation_context = nullptr;
}

void FrameTechnologyVulkan::set_frame_generation(FrameTechnology::FrameGeneration p_mode) {
	if (p_mode == FrameTechnology::FRAME_GENERATION_DLSS && !supported[FrameTechnology::FEATURE_DLSS_FRAME_GENERATION]) {
		p_mode = FrameTechnology::FRAME_GENERATION_OFF;
	}
	if (p_mode == FrameTechnology::FRAME_GENERATION_FSR && !supported[FrameTechnology::FEATURE_FSR_FRAME_GENERATION]) {
		p_mode = FrameTechnology::FRAME_GENERATION_OFF;
	}
	if (generation == p_mode) {
		return;
	}
	generation = p_mode;
	_apply_low_latency();
	if (main_surface) {
		context->surface_set_needs_resize(main_surface, true); // It needs another swap chain.
	}
}

bool FrameTechnologyVulkan::can_generate(const Size2i &p_window_size) const {
	return generation != FrameTechnology::FRAME_GENERATION_OFF && generation_ready == generation && main_swap_chain != VK_NULL_HANDLE &&
			main_extent.width == (uint32_t)p_window_size.width && main_extent.height == (uint32_t)p_window_size.height;
}

bool FrameTechnologyVulkan::needs_merged_views(uint32_t p_view_count) const {
	return generation_ready == FrameTechnology::FRAME_GENERATION_FSR || (sl && p_view_count > MAX(sl->max_generation_views, 1u));
}

void FrameTechnologyVulkan::generate(RDD::CommandBufferID p_command_buffer, const FrameTechnology::GenerateJob &p_job) {
	const VkCommandBuffer command_buffer = driver->command_buffer_get_native(p_command_buffer);
	if (generation_ready == FrameTechnology::FRAME_GENERATION_DLSS) {
		_generate_dlss(command_buffer, p_job);
	} else if (generation_ready == FrameTechnology::FRAME_GENERATION_FSR) {
		_generate_fsr(command_buffer, p_job);
	}
}

void FrameTechnologyVulkan::generate_nothing() {
	if (!generating) {
		return;
	}
	if (sl) {
		_stop_dlss_generation(0);
	}
	if (ffx && ffx->generation_context) {
		MutexLock lock(ffx->mutex);
		ffxConfigureDescFrameGeneration configure = {};
		configure.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
		configure.swapChain = ffx->swap_chain;
		configure.frameID = ++ffx->frame_id;
		ffx->configure(&ffx->generation_context, &configure.header);
	}
	generating = false;
}

/********************/
/**** SWAP CHAIN ****/
/********************/

uint32_t FrameTechnologyVulkan::get_extra_queues(VkPhysicalDevice p_physical_device, uint32_t p_family) {
	if (!extra_queues_chosen) {
		extra_queues_chosen = true;
		if (!FileAccess::exists(_library_path(FIDELITYFX_LIBRARY))) {
			return 0;
		}
		uint32_t count = 0;
		vkGetPhysicalDeviceQueueFamilyProperties(p_physical_device, &count, nullptr);
		LocalVector<VkQueueFamilyProperties> families;
		families.resize(count);
		vkGetPhysicalDeviceQueueFamilyProperties(p_physical_device, &count, families.ptr());
#ifdef WINDOWS_ENABLED
		const PFN_vkGetPhysicalDeviceWin32PresentationSupportKHR can_present = (PFN_vkGetPhysicalDeviceWin32PresentationSupportKHR)vkGetInstanceProcAddr(volkGetLoadedInstance(), "vkGetPhysicalDeviceWin32PresentationSupportKHR");
#endif

		LocalVector<uint32_t> used;
		for (uint32_t i = 0; i < count; i++) {
			used.push_back((families[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT)) ? 1 : families[i].queueCount);
		}
		// Families without graphics first, so nothing gets in the way of the game.
		auto choose = [&](VkQueueFlags p_flags, bool p_present) {
			for (int with_graphics = 0; with_graphics < 2; with_graphics++) {
				for (uint32_t i = 0; i < count; i++) {
					const bool graphics = families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT;
					if (graphics != (with_graphics == 1) || used[i] >= families[i].queueCount || (families[i].queueFlags & p_flags) != p_flags) {
						continue;
					}
#ifdef WINDOWS_ENABLED
					if (p_present && (!can_present || !can_present(p_physical_device, i))) {
						continue;
					}
#endif // On Linux it takes the window to find out, see swap_chain_create().
					extra_queues.push_back({ i, used[i]++ });
					return true;
				}
			}
			return false;
		};
		if (!choose(VK_QUEUE_COMPUTE_BIT, false) || !choose(VK_QUEUE_COMPUTE_BIT, true) || !choose(0, false)) {
			extra_queues.clear();
		}
	}
	uint32_t result = 0;
	for (const ExtraQueue &queue : extra_queues) {
		result += queue.family == p_family ? 1 : 0;
	}
	return result;
}

static RenderingDeviceDriverVulkan *submit_driver = nullptr;
static uint32_t submit_family = 0;

VkResult FrameTechnologyVulkan::_submit_to_game_queue(uint32_t p_submit_count, const VkSubmitInfo *p_submits, VkFence p_fence) {
	return submit_driver->queue_submit_native(submit_family, p_submit_count, p_submits, p_fence);
}

void FrameTechnologyVulkan::swap_chain_releasing(VkSwapchainKHR p_swap_chain) {
	if (p_swap_chain != main_swap_chain) {
		return;
	}
	generate_nothing();
	_free_fsr_generation();
	main_swap_chain = VK_NULL_HANDLE;
}

bool FrameTechnologyVulkan::swap_chain_creating(RenderingDeviceDriverVulkan *p_driver, RenderingContextDriver::SurfaceID p_surface) {
	if (p_driver != driver) {
		return false;
	}
	if (!main_surface) {
		main_surface = p_surface; // The first window.
	}
	if (p_surface != main_surface) {
		return false;
	}
	if (generation_ready != generation) {
		if (sl && supported[FrameTechnology::FEATURE_DLSS_FRAME_GENERATION]) {
			sl->set_feature_loaded(sl::kFeatureDLSS_G, generation == FrameTechnology::FRAME_GENERATION_DLSS);
		}
		generation_ready = generation;
	}
	return true;
}

bool FrameTechnologyVulkan::swap_chain_create(uint32_t p_queue_family, const VkSwapchainCreateInfoKHR &p_create_info, VkSwapchainKHR *r_swap_chain) {
	if (generation_ready != FrameTechnology::FRAME_GENERATION_FSR) {
		return false;
	}
	submit_driver = driver;
	submit_family = p_queue_family;

	auto queue_info = [&](const ExtraQueue &p_queue) {
		VkQueueInfoFFXAPI queue = {};
		vkGetDeviceQueue(device, p_queue.family, p_queue.index, &queue.queue);
		queue.familyIndex = p_queue.family;
		return queue;
	};
	ffxCreateContextDescFrameGenerationSwapChainVersionVK version = {};
	version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_VK;
	version.version = FFX_FRAMEGENERATION_SWAPCHAIN_VK_VERSION;
	ffxCreateContextDescFrameGenerationSwapChainVK create = {};
	create.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FGSWAPCHAIN_VK;
	create.header.pNext = &version.header;
	create.physicalDevice = physical_device;
	create.device = device;
	create.swapchain = r_swap_chain;
	create.createInfo = p_create_info;
	vkGetDeviceQueue(device, p_queue_family, 0, &create.gameQueue.queue);
	create.gameQueue.familyIndex = p_queue_family;
	create.gameQueue.submitFunc = &FrameTechnologyVulkan::_submit_to_game_queue;
	create.asyncComputeQueue = queue_info(extra_queues[0]);
	create.presentQueue = queue_info(extra_queues[1]);
	create.imageAcquireQueue = queue_info(extra_queues[2]);

	*r_swap_chain = VK_NULL_HANDLE;
	VkBool32 can_present = VK_FALSE;
	vkGetPhysicalDeviceSurfaceSupportKHR(physical_device, extra_queues[1].family, p_create_info.surface, &can_present);
	ffxReturnCode_t result = FFX_API_RETURN_ERROR;
	if (can_present) {
		result = ffx->create_context(&ffx->swap_chain_context, &create.header, nullptr);
	}
	if (result == FFX_API_RETURN_OK) {
		ffx->functions = {};
		ffx->functions.header.type = FFX_API_QUERY_DESC_TYPE_FGSWAPCHAIN_FUNCTIONS_VK;
		result = ffx->query(&ffx->swap_chain_context, &ffx->functions.header);
	}
	if (result != FFX_API_RETURN_OK) {
		ERR_PRINT(vformat("FSR frame generation could not take over the window (error %d).", result));
		if (ffx->swap_chain_context) {
			ffx->destroy_context(&ffx->swap_chain_context, nullptr);
			ffx->swap_chain_context = nullptr;
		}
		*r_swap_chain = VK_NULL_HANDLE;
		supported[FrameTechnology::FEATURE_FSR_FRAME_GENERATION] = false;
		info[FrameTechnology::FEATURE_FSR_FRAME_GENERATION] = vformat("Could not take over the window (error %d).", result);
		generation = FrameTechnology::FRAME_GENERATION_OFF;
		generation_ready = generation;
		return false;
	}
	ffx->swap_chain = *r_swap_chain;
	ffx->presents_before = presented;
	return true;
}

void FrameTechnologyVulkan::swap_chain_created(VkSwapchainKHR p_swap_chain, const VkSwapchainCreateInfoKHR &p_create_info) {
	main_swap_chain = p_swap_chain;
	main_extent = p_create_info.imageExtent;
	main_format = p_create_info.imageFormat;
}

void FrameTechnologyVulkan::swap_chain_destroy() {
	ffxDispatchDescFrameGenerationSwapChainWaitForPresentsVK wait = {};
	wait.header.type = FFX_API_DISPATCH_DESC_TYPE_FGSWAPCHAIN_WAIT_FOR_PRESENTS_VK;
	ffx->dispatch(&ffx->swap_chain_context, &wait.header);
	vkDeviceWaitIdle(device);
	ffx->destroy_context(&ffx->swap_chain_context, nullptr);
	ffx->swap_chain_context = nullptr;
	ffx->functions.pOutDestroySwapchainFFXAPI(device, ffx->swap_chain, nullptr, nullptr);
	ffx->swap_chain = VK_NULL_HANDLE;
}

bool FrameTechnologyVulkan::swap_chain_is_own(VkSwapchainKHR p_swap_chain) const {
	return ffx && ffx->swap_chain != VK_NULL_HANDLE && ffx->swap_chain == p_swap_chain;
}

PFN_vkGetSwapchainImagesKHR FrameTechnologyVulkan::swap_chain_get_images_function() const {
	return ffx->functions.pOutGetSwapchainImagesKHR;
}

PFN_vkAcquireNextImageKHR FrameTechnologyVulkan::swap_chain_acquire_function() const {
	return ffx->functions.pOutAcquireNextImageKHR;
}

VkResult FrameTechnologyVulkan::swap_chain_present(VkQueue p_queue, const VkPresentInfoKHR *p_present_info) {
	MutexLock lock(ffx->mutex);
	return ffx->functions.pOutQueuePresentKHR(p_queue, p_present_info);
}

/****************/
/**** SHARED ****/
/****************/

PFN_vkGetInstanceProcAddr FrameTechnologyVulkan::get_instance_proc_addr() const {
	return sl ? sl->get_instance_proc_addr : nullptr;
}

void FrameTechnologyVulkan::device_created(RenderingDeviceDriverVulkan *p_driver, RenderingContextDriver *p_context, VkPhysicalDevice p_physical_device, VkDevice p_device) {
	if (driver) {
		return; // Only for the device that draws the windows, which is the first.
	}
	driver = p_driver;
	context = p_context;
	physical_device = p_physical_device;
	device = p_device;
	_check_streamline();
	_load_fidelityfx();
	for (int i = 0; i < FrameTechnology::FEATURE_MAX; i++) {
		static const char *names[] = { "DLSS", "DLSS frame generation", "Reflex", "FSR", "FSR frame generation" };
		print_verbose(vformat("%s: %s (%s)", names[i], supported[i] ? "yes" : "no", info[i]));
	}
	if (FrameTechnology::get_singleton()) {
		FrameTechnology::get_singleton()->set_backend(this);
	}
}

void FrameTechnologyVulkan::device_destroying(RenderingDeviceDriverVulkan *p_driver) {
	if (driver != p_driver) {
		return;
	}
	if (FrameTechnology::get_singleton()) {
		FrameTechnology::get_singleton()->set_backend(nullptr);
	}
	_free_retired(true);
	_unload_fidelityfx();
	_unload_streamline();
	for (bool &feature : supported) {
		feature = false;
	}
	driver = nullptr;
}

bool FrameTechnologyVulkan::is_supported(FrameTechnology::Feature p_feature) const {
	return supported[p_feature];
}

String FrameTechnologyVulkan::get_feature_info(FrameTechnology::Feature p_feature) const {
	return info[p_feature];
}

void FrameTechnologyVulkan::upscale(RDD::CommandBufferID p_command_buffer, const FrameTechnology::UpscaleJob &p_job) {
	const VkCommandBuffer command_buffer = driver->command_buffer_get_native(p_command_buffer);
	if (p_job.dlss) {
		_upscale_dlss(command_buffer, p_job);
	} else {
		_upscale_fsr(command_buffer, p_job);
	}
}

void FrameTechnologyVulkan::free_context(uint32_t p_context) {
	retired.push_back({ p_context, frame });
}

void FrameTechnologyVulkan::_free_retired(bool p_all) {
	for (uint32_t i = 0; i < retired.size();) {
		if (!p_all && retired[i].frame + FRAMES_TO_KEEP > frame) {
			i++;
			continue;
		}
		const uint32_t context_id = retired[i].context;
		if (sl && sl->dlss_modes.has(context_id)) {
			sl->free_resources(sl::kFeatureDLSS, sl::ViewportHandle(context_id));
			sl->dlss_modes.erase(context_id);
		}
		if (ffx) {
			HashMap<uint32_t, ffxContext>::Iterator found = ffx->upscalers.find(context_id);
			if (found) {
				if (found->value) {
					ffx->destroy_context(&found->value, nullptr);
				}
				ffx->upscalers.remove(found);
			}
		}
		retired.remove_at_unordered(i);
	}
}

void FrameTechnologyVulkan::set_dlss_preset(int p_preset) {
	dlss_preset = p_preset;
}

void FrameTechnologyVulkan::set_low_latency(FrameTechnology::LowLatency p_mode) {
	low_latency = p_mode;
	_apply_low_latency();
}

void FrameTechnologyVulkan::frame_begin() {
	_new_frame_token();
	// FSR shows its pictures from a thread of its own, which Reflex knows nothing about.
	if (sl && sl->token && supported[FrameTechnology::FEATURE_REFLEX] && generation_ready != FrameTechnology::FRAME_GENERATION_FSR) {
		sl->reflex_sleep(*sl->token);
	}
	_marker((uint32_t)sl::PCLMarker::eSimulationStart, false);
}

void FrameTechnologyVulkan::simulation_end() {
	_marker((uint32_t)sl::PCLMarker::eSimulationEnd, false);
	if (sl) {
		sl->render_token = sl->token;
	}
	_marker((uint32_t)sl::PCLMarker::eRenderSubmitStart, true);
}

void FrameTechnologyVulkan::present_begin(RenderingDeviceDriverVulkan *p_driver) {
	if (p_driver == driver) {
		_marker((uint32_t)sl::PCLMarker::eRenderSubmitEnd, true);
		_marker((uint32_t)sl::PCLMarker::ePresentStart, true);
	}
}

void FrameTechnologyVulkan::present_end(RenderingDeviceDriverVulkan *p_driver) {
	if (p_driver == driver) {
		_marker((uint32_t)sl::PCLMarker::ePresentEnd, true);
		if (ffx && ffx->swap_chain != VK_NULL_HANDLE && ffx->functions.pOutGetLastPresentCountFFXAPI) {
			presented = ffx->presents_before + ffx->functions.pOutGetLastPresentCountFFXAPI(ffx->swap_chain);
		} else if (generating && sl && sl->generation_views > 0) {
			sl::DLSSGState state;
			if (sl->dlssg_get_state(_generation_view(0), state, nullptr) == sl::Result::eOk) {
				presented += state.numFramesActuallyPresented;
				if (state.status != sl->generation_status) {
					sl->generation_status = state.status;
					if (state.status != sl::DLSSGStatus::eOk) {
						WARN_PRINT(vformat("DLSS frame generation pauses (status %d, smallest side %d pixels).", (int)state.status, state.minWidthOrHeight));
					}
				}
			}
		} else {
			presented++;
		}
		frame++;
		_free_retired(false);
	}
}

FrameTechnologyVulkan::FrameTechnologyVulkan() {
	// The editor itself does without. Games started from it are processes of their own.
	if (Engine::get_singleton()->is_editor_hint() || Engine::get_singleton()->is_project_manager_hint()) {
		for (String &text : info) {
			text = "Not used in the editor.";
		}
		return;
	}
	_load_streamline();
}

FrameTechnologyVulkan::~FrameTechnologyVulkan() {
	_unload_streamline();
}

#endif // FRAME_TECHNOLOGY_ENABLED
