/**************************************************************************/
/*  frame_technology_vulkan.h                                             */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

#pragma once

#if (defined(WINDOWS_ENABLED) || defined(LINUXBSD_ENABLED)) && defined(USE_VOLK)
#define FRAME_TECHNOLOGY_ENABLED

#include "drivers/vulkan/godot_vulkan.h"
#include "servers/rendering/frame_technology.h"
#include "servers/rendering/rendering_context_driver.h"

class RenderingDeviceDriverVulkan;

// NVIDIA Streamline (DLSS, frame generation, Reflex) and AMD FidelityFX (FSR), used directly.
// Their libraries lie next to the executable. On Linux there is only FSR, without frame generation. Whatever is missing or does not run on this GPU is reported as not supported.
class FrameTechnologyVulkan : public FrameTechnology::Backend {
	struct Streamline;
	struct FidelityFX;

	Streamline *sl = nullptr;
	FidelityFX *ffx = nullptr;

	RenderingDeviceDriverVulkan *driver = nullptr;
	RenderingContextDriver *context = nullptr;
	VkDevice device = VK_NULL_HANDLE;
	VkPhysicalDevice physical_device = VK_NULL_HANDLE;
	uint64_t frame = 0;

	FrameTechnology::FrameGeneration generation = FrameTechnology::FRAME_GENERATION_OFF; // Wanted.
	FrameTechnology::FrameGeneration generation_ready = FrameTechnology::FRAME_GENERATION_OFF; // What the swap chain was made for.
	bool generating = false;
	uint64_t presented = 0;
	RenderingContextDriver::SurfaceID main_surface = RenderingContextDriver::SurfaceID();
	VkSwapchainKHR main_swap_chain = VK_NULL_HANDLE;
	VkExtent2D main_extent = {};
	VkFormat main_format = VK_FORMAT_UNDEFINED;

	struct ExtraQueue {
		uint32_t family = 0;
		uint32_t index = 0;
	};
	LocalVector<ExtraQueue> extra_queues; // Compute, present, acquire.
#ifdef WINDOWS_ENABLED
	bool extra_queues_chosen = false;
#endif

	bool supported[FrameTechnology::FEATURE_MAX] = {};
	String info[FrameTechnology::FEATURE_MAX];

	int dlss_preset = 0;
	FrameTechnology::LowLatency low_latency = FrameTechnology::LOW_LATENCY_OFF;

	struct Retired {
		uint32_t context;
		uint64_t frame;
	};
	LocalVector<Retired> retired;

	void _load_streamline();
	void _unload_streamline();
	void _check_streamline();
	void _load_fidelityfx();
	void _unload_fidelityfx();
	void _new_frame_token();
	void _marker(uint32_t p_marker, bool p_rendering);
	void _apply_low_latency();
	void _free_retired(bool p_all);

	void _generate_dlss(VkCommandBuffer p_command_buffer, const FrameTechnology::GenerateJob &p_job);
	void _generate_fsr(VkCommandBuffer p_command_buffer, const FrameTechnology::GenerateJob &p_job);
	void _stop_dlss_generation(uint32_t p_first_view);
	void _free_fsr_generation();

	static VkResult _submit_to_game_queue(uint32_t p_submit_count, const VkSubmitInfo *p_submits, VkFence p_fence);

	void _upscale_dlss(VkCommandBuffer p_command_buffer, const FrameTechnology::UpscaleJob &p_job);
	void _upscale_fsr(VkCommandBuffer p_command_buffer, const FrameTechnology::UpscaleJob &p_job);

public:
	// Before the first Vulkan call. Streamline sits between the engine and the Vulkan loader.
	FrameTechnologyVulkan();
	virtual ~FrameTechnologyVulkan();

	// The loader function to use instead of the one of vulkan-1.dll, or null.
	PFN_vkGetInstanceProcAddr get_instance_proc_addr() const;

	void device_created(RenderingDeviceDriverVulkan *p_driver, RenderingContextDriver *p_context, VkPhysicalDevice p_physical_device, VkDevice p_device);
	void device_destroying(RenderingDeviceDriverVulkan *p_driver); // Nothing may be running on the GPU any more.

	void present_begin(RenderingDeviceDriverVulkan *p_driver);
	void present_end(RenderingDeviceDriverVulkan *p_driver);

	uint32_t get_extra_queues(VkPhysicalDevice p_physical_device, uint32_t p_family);

	// The swap chain of the main window. For FSR frame generation it is one of its own, with its own functions.
	void swap_chain_releasing(VkSwapchainKHR p_swap_chain);
	bool swap_chain_creating(RenderingDeviceDriverVulkan *p_driver, RenderingContextDriver::SurfaceID p_surface); // True for the main window.
	bool needs_immediate_present() const { return generation_ready == FrameTechnology::FRAME_GENERATION_DLSS; }
	bool swap_chain_create(uint32_t p_queue_family, const VkSwapchainCreateInfoKHR &p_create_info, VkSwapchainKHR *r_swap_chain);
	void swap_chain_created(VkSwapchainKHR p_swap_chain, const VkSwapchainCreateInfoKHR &p_create_info);
	void swap_chain_destroy();
	bool swap_chain_is_own(VkSwapchainKHR p_swap_chain) const;
	PFN_vkGetSwapchainImagesKHR swap_chain_get_images_function() const;
	PFN_vkAcquireNextImageKHR swap_chain_acquire_function() const;
	VkResult swap_chain_present(VkQueue p_queue, const VkPresentInfoKHR *p_present_info);

	virtual void set_frame_generation(FrameTechnology::FrameGeneration p_mode) override;
	virtual bool can_generate(const Size2i &p_window_size) const override;
	virtual bool needs_merged_views(uint32_t p_view_count) const override;
	virtual void generate(RDD::CommandBufferID p_command_buffer, const FrameTechnology::GenerateJob &p_job) override;
	virtual void generate_nothing() override;
	virtual uint64_t get_presented_frames() const override { return presented; }

	virtual bool is_supported(FrameTechnology::Feature p_feature) const override;
	virtual String get_feature_info(FrameTechnology::Feature p_feature) const override;
	virtual void upscale(RDD::CommandBufferID p_command_buffer, const FrameTechnology::UpscaleJob &p_job) override;
	virtual void free_context(uint32_t p_context) override;
	virtual void set_dlss_preset(int p_preset) override;
	virtual void set_low_latency(FrameTechnology::LowLatency p_mode) override;
	virtual void frame_begin() override;
	virtual void simulation_end() override;
};

#endif // (WINDOWS_ENABLED || LINUXBSD_ENABLED) && USE_VOLK
