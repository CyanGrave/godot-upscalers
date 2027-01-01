#!/usr/bin/env bash
# Builds FSR 3.1 from AMD's source, for Linux and, to test the same code there, for Windows.
#
#   build.sh linux|windows
#
# Works in the folder "Engine" that UPSCALERS.md describes. Nothing of AMD's source is changed in place.
set -e

target=$1
here=$(cd "$(dirname "$0")" && pwd -W 2> /dev/null || pwd)
engine=${ENGINE:-C:/Users/$USERNAME/Documents/Engine}
sdk=$engine/sdk/fidelityfx/Kits/FidelityFX
work=$engine/cache/fsr
shaders=$engine/cache/fsr_shaders
python=$engine/sdk/venv/Scripts/python.exe
vulkan=$here/../../../thirdparty/vulkan/include

if [ ! -f "$shaders/ffx_fsr3upscaler_debug_view_pass_wave64_16bit_permutations.h" ] || [ ! -f "$shaders/ffx_frameinterpolation_pass_permutations.h" ]; then
	"$python" "$here/shaders.py" "$engine/sdk/dxc/bin/x64/dxc.exe" "$sdk" "$shaders" upscaler framegeneration
fi

mkdir -p "$work/$target"
for folder in api backend upscalers framegeneration; do
	cp -ru "$sdk/$folder" "$work/"
done
grep -q provider_external "$work/api/internal/ffx_provider.h" ||
	sed -i 's/^struct InternalContextHeader/#include <provider_external.h>\n\n&/' "$work/api/internal/ffx_provider.h"
# Letters of wchar_t have four bytes on Linux, so names take more room.
sed -i -E "s/(define FFX_SDK_DEFAULT_CONTEXT_SIZE +).*/\1(1024 * 256)/" "$work/api/internal/ffx_internal_types.h"
# Messages for the game, on Linux too.
sed -i "s/defined(_GAMING_XBOX) || defined(_WINDOWS)/1/" "$work/api/internal/ffx_message.cpp"

# AMD's code takes the last fitting type of memory. Mesa lists those without a cache for the graphics chip last, which are slow.
grep -q DEVICE_UNCACHED "$work/backend/vk/ffx_vk.cpp" ||
	sed -i 's/^\( *\)bestCandidate = i;/\1if (memProperties.memoryTypes[i].propertyFlags \& (VK_MEMORY_PROPERTY_DEVICE_COHERENT_BIT_AMD | VK_MEMORY_PROPERTY_DEVICE_UNCACHED_BIT_AMD | VK_MEMORY_PROPERTY_PROTECTED_BIT))\n\1    continue;\n\n&/' "$work/backend/vk/ffx_vk.cpp"
grep -q DEVICE_UNCACHED "$work/backend/vk/ffx_vk.cpp"
# What only Windows understands in the files of frame generation. linux/Windows.h has the rest.
swap_chain=$work/framegeneration/fsr3/vk
sed -i -E '/#include/ s/\\/\//g' "$swap_chain"/*.h "$swap_chain"/*.cpp
sed -i '/#include <synchapi.h>/d' "$swap_chain/FrameInterpolationSwapchainVK_Helpers.h"
sed -i "s/static_cast<FfxWaitCallbackFunc>/reinterpret_cast<FfxWaitCallbackFunc>/" "$swap_chain/FrameInterpolationSwapchainVK.cpp"
grep -q sleep_until "$swap_chain/FrameInterpolationSwapchainVK_Helpers.cpp" ||
	sed -i 's/^    int64_t currentCount = 0;/#ifndef _WIN32\n    sleep_until_shortly_before(targetCount);\n#endif\n&/' "$swap_chain/FrameInterpolationSwapchainVK_Helpers.cpp"

flags=(-std=c++20 -O2 -fms-extensions -w -include "$here/compat.h")
flags+=(-DFFX_BACKEND_VK -DFFX_UPSCALER -DFFX_FRAMEGENERATION -DFFX_BUILD_AS_DLL -I "$here" -I "$work" -I "$shaders" -I "$vulkan")
if [ "$target" = linux ]; then
	# The C library of SteamOS and everything since 2018. The one of C++ is built in.
	flags+=(-I "$here/linux")
	compiler=("$engine/sdk/zig/zig.exe" c++ -target x86_64-linux-gnu.2.28 -fPIC)
	link=(-shared -Wl,-z,defs "-Wl,--version-script=$here/linux.map" -Wl,-soname,libamd_fidelityfx_vk.so -ldl -s -o "$work/linux/libamd_fidelityfx_vk.so")
else
	compiler=("$engine/sdk/llvm-mingw/bin/clang++.exe")
	flags+=(-D_WINDOWS)
	link=(-shared -static -s -o "$work/windows/amd_fidelityfx_source_vk.dll")
fi

files=("$here/library.cpp")
for file in api/internal/ffx_{api,assert,message,object_management,query_fallback} backend/vk/ffx_{backends_vk,vk} \
	upscalers/fsr3/internal/ffx_{provider_fsr3upscale,fsr3upscaler,fsr3upscaler_shaderblobs} \
	framegeneration/fsr3/internal/ffx_{provider_fsr3framegeneration,frameinterpolation,frameinterpolation_shaderblobs,opticalflow,opticalflow_shaderblobs} \
	framegeneration/fsr3/vk/{ffx_provider_framegenerationswapchain_vk,FrameInterpolationSwapchainVK{,_Helpers,_UiComposition,_DebugPacing}}; do
	files+=("$work/$file.cpp")
done
"$python" "$here/vulkan.py" "$vulkan/vulkan/vulkan_core.h" "$work/vulkan_functions.inc" "$swap_chain"/*.h "${files[@]:1}"
objects=()
processes=()
for file in "${files[@]}"; do
	object=$work/$target/$(basename "$file" .cpp).o
	objects+=("$object")
	"${compiler[@]}" "${flags[@]}" -c "$file" -o "$object" &
	processes+=($!)
done
for process in "${processes[@]}"; do
	wait "$process"
done
"${compiler[@]}" "${objects[@]}" "${link[@]}"
ls -l "$work/$target"/*.so "$work/$target"/*.dll 2> /dev/null || true
