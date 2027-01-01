/**************************************************************************/
/*  frame_technology_vulkan_libraries.h                                   */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

#pragma once

// The headers of NVIDIA and AMD cause warnings, which are errors in the builds of GitHub Actions.
// As system headers they do not, and our own code keeps all warnings.
#if defined(__GNUC__) || defined(__clang__) // clang-cl is only the second.
#pragma GCC system_header
#endif

#ifndef _WIN32
// Only Microsoft has this. The functions are loaded by name anyway.
#define __declspec(m_attribute)
#endif

#include <thirdparty/fidelityfx/api/include/ffx_api.h>
#include <thirdparty/fidelityfx/api/include/vk/ffx_api_vk.h>
#include <thirdparty/fidelityfx/framegeneration/include/ffx_framegeneration.h>
#include <thirdparty/fidelityfx/framegeneration/include/vk/ffx_api_framegeneration_vk.h>
#include <thirdparty/fidelityfx/upscalers/include/ffx_upscale.h>

#ifndef _WIN32
#undef __declspec
#endif

#include <thirdparty/streamline/include/sl.h>
#include <thirdparty/streamline/include/sl_consts.h>
#include <thirdparty/streamline/include/sl_dlss.h>
#include <thirdparty/streamline/include/sl_dlss_g.h>
#include <thirdparty/streamline/include/sl_pcl.h>
#include <thirdparty/streamline/include/sl_reflex.h>
