/**************************************************************************/
/*  library.cpp                                                           */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

// What AMD's source needs around it to become a library: the list of effects, and the few functions of Vulkan
// that it calls directly. They come from the loader that the game already uses, so nothing has to be linked.

#include "api/internal/ffx_provider.h"
#include "upscalers/fsr3/include/ffx_provider_fsr3upscale.h"

#include <vulkan/vulkan.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

static ffxProvider *const *_providers() {
	static ffxProvider *const providers[] = { &ffxProvider_FSR3Upscale::GetInstance() };
	return providers;
}

ffxProvider *GetProvider(ffxStructType_t p_type, uint64_t p_override, void *p_device, std::optional<ffxProviderExternal> &r_external) {
	return GetProvider(p_type, p_override, p_device, r_external, std::span<ffxProvider *const>(_providers(), 1));
}

uint64_t GetProviderVersions(ffxStructType_t p_type, void *p_device, uint64_t p_capacity, uint64_t *r_ids, const char **r_names, std::optional<ffxProviderExternal> &r_external) {
	return GetProviderVersions(p_type, p_device, p_capacity, r_ids, r_names, r_external, std::span<ffxProvider *const>(_providers(), 1));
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

// The game runs with Vulkan, so the loader is there and has all of these since version 1.1.
#define VULKAN_FORWARD(m_result, m_name, m_parameters, m_arguments) \
	extern "C" VKAPI_ATTR m_result VKAPI_CALL m_name m_parameters { \
		static const PFN_##m_name function = (PFN_##m_name)_vulkan_function(#m_name); \
		return function m_arguments; \
	}

VULKAN_FORWARD(VkResult, vkAllocateMemory, (VkDevice p_device, const VkMemoryAllocateInfo *p_info, const VkAllocationCallbacks *p_allocator, VkDeviceMemory *r_memory), (p_device, p_info, p_allocator, r_memory))
VULKAN_FORWARD(VkResult, vkCreateBuffer, (VkDevice p_device, const VkBufferCreateInfo *p_info, const VkAllocationCallbacks *p_allocator, VkBuffer *r_buffer), (p_device, p_info, p_allocator, r_buffer))
VULKAN_FORWARD(VkResult, vkCreateImage, (VkDevice p_device, const VkImageCreateInfo *p_info, const VkAllocationCallbacks *p_allocator, VkImage *r_image), (p_device, p_info, p_allocator, r_image))
VULKAN_FORWARD(void, vkDestroyBuffer, (VkDevice p_device, VkBuffer p_buffer, const VkAllocationCallbacks *p_allocator), (p_device, p_buffer, p_allocator))
VULKAN_FORWARD(void, vkDestroyImage, (VkDevice p_device, VkImage p_image, const VkAllocationCallbacks *p_allocator), (p_device, p_image, p_allocator))
VULKAN_FORWARD(VkResult, vkEnumerateDeviceExtensionProperties, (VkPhysicalDevice p_device, const char *p_layer, uint32_t *r_count, VkExtensionProperties *r_properties), (p_device, p_layer, r_count, r_properties))
VULKAN_FORWARD(void, vkGetBufferMemoryRequirements, (VkDevice p_device, VkBuffer p_buffer, VkMemoryRequirements *r_requirements), (p_device, p_buffer, r_requirements))
VULKAN_FORWARD(PFN_vkVoidFunction, vkGetDeviceProcAddr, (VkDevice p_device, const char *p_name), (p_device, p_name))
VULKAN_FORWARD(void, vkGetImageMemoryRequirements, (VkDevice p_device, VkImage p_image, VkMemoryRequirements *r_requirements), (p_device, p_image, r_requirements))
VULKAN_FORWARD(void, vkGetPhysicalDeviceFeatures2, (VkPhysicalDevice p_device, VkPhysicalDeviceFeatures2 *r_features), (p_device, r_features))
VULKAN_FORWARD(void, vkGetPhysicalDeviceMemoryProperties, (VkPhysicalDevice p_device, VkPhysicalDeviceMemoryProperties *r_properties), (p_device, r_properties))
VULKAN_FORWARD(void, vkGetPhysicalDeviceProperties, (VkPhysicalDevice p_device, VkPhysicalDeviceProperties *r_properties), (p_device, r_properties))
VULKAN_FORWARD(void, vkGetPhysicalDeviceProperties2, (VkPhysicalDevice p_device, VkPhysicalDeviceProperties2 *r_properties), (p_device, r_properties))
