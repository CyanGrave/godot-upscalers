/**************************************************************************/
/*  library.cpp                                                           */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

// What AMD's source needs around it to become a library: the list of effects, and the few functions of Vulkan
// that it calls directly. They come from the loader that the game already uses, so nothing has to be linked.

#include "api/internal/ffx_provider.h"
#include "framegeneration/fsr3/include/ffx_provider_fsr3framegeneration.h"
#include "framegeneration/fsr3/include/ffx_provider_fsr3framegenerationswapchain.h"
#include "upscalers/fsr3/include/ffx_provider_fsr3upscale.h"

#include <vulkan/vulkan.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

static std::span<ffxProvider *const> _providers() {
	static ffxProvider *const providers[] = {
		&ffxProvider_FSR3Upscale::GetInstance(),
		&ffxProvider_Fsr3FrameGeneration::GetInstance(),
		&ffxProvider_Fsr3FrameGenerationSwapChain::GetInstance(),
	};
	return providers;
}

ffxProvider *GetProvider(ffxStructType_t p_type, uint64_t p_override, void *p_device, std::optional<ffxProviderExternal> &r_external) {
	return GetProvider(p_type, p_override, p_device, r_external, _providers());
}

uint64_t GetProviderVersions(ffxStructType_t p_type, void *p_device, uint64_t p_capacity, uint64_t *r_ids, const char **r_names, std::optional<ffxProviderExternal> &r_external) {
	return GetProviderVersions(p_type, p_device, p_capacity, r_ids, r_names, r_external, _providers());
}

static PFN_vkVoidFunction _vulkan_function(const char *p_name) {
#ifdef _WIN32
	static const HMODULE loader = LoadLibraryW(L"vulkan-1.dll");
	return loader ? (PFN_vkVoidFunction)(void *)GetProcAddress(loader, p_name) : nullptr;
#else
	static void *const loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	return loader ? (PFN_vkVoidFunction)dlsym(loader, p_name) : nullptr;
#endif
}

// The game runs with Vulkan, so the loader is there and has all of these since version 1.2.
#define VULKAN_FORWARD(m_result, m_name, m_parameters, m_arguments) \
	extern "C" VKAPI_ATTR m_result VKAPI_CALL m_name m_parameters { \
		static const PFN_##m_name function = (PFN_##m_name)_vulkan_function(#m_name); \
		return function m_arguments; \
	}

#include "vulkan_functions.inc" // By vulkan.py.
