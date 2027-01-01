# Godot with DLSS, FSR, frame generation and HDR10

Godot 4.8 with NVIDIA Streamline and AMD FidelityFX built in, made for games with 1 to 4 split screen views. Nothing here belongs to a certain game.

- **Each viewport has its own upscaler:** `scaling_3d_mode` 6 is DLSS (DLAA at a scale of 1), 7 is the best FSR the card can run. What a computer cannot do falls back: DLSS, FSR, FSR 2.
- **Everything else is in the class `FrameTechnology`:** what is supported, frame generation, Reflex. See its class reference.
- **C# games** keep the normal Godot .NET SDK. They call `ClassDB.ClassCallStatic("FrameTechnology", ...)` and also run in the normal Godot, without these features.
- Only Windows, Vulkan and Forward+. The editor itself does not load the libraries, games started from it do.

## Frame generation with several views

The game calls `set_views` with its viewports and their parts of the window, and with empty arrays in menus.
The 3D picture of each view is kept before its 2D is drawn, so texts and HUDs stay sharp.
FSR knows one picture per window, and DLSS at the moment as well (it reports how many). Depth and motion of all views are then merged into one picture of the window.

## HDR10

Godot 4.8 can show HDR, but only as 16 bit scRGB, which DLSS frame generation refuses. This fork uses HDR10 (10 bit, Rec. 2020, PQ) instead, with and without frame generation. scRGB is only left as a fallback.

- **Switching it on:** `Window.hdr_output_requested`, as in the normal Godot. HDR has to be on in Windows. Every `SubViewport` also needs `use_hdr_2d`, and SDR should have it off, because it changes how transparent 2D is mixed.
- **Vulkan on Windows:** the normal Godot has no HDR there, because some computers with integrated graphics have problems with it. This fork allows it on dedicated graphics cards and on integrated ones of AMD (tested with a Radeon 840M and Windows 11). Other integrated ones, such as Intel, and laptops with both kinds are not tested.
- **Screens of laptops:** Windows brightens HDR on them along with everything else, and its nits are worth more the brighter they are set. A panel with 617 nits has 361 of them at 60 % brightness and 123 at 100 %. The engine compares that with what the panel says about itself (EDID) and translates paper white, peak and black of the main window. They are real nits at full brightness, or always with `FrameTechnology.set_hdr_absolute_nits`. Measured on one laptop with Windows 11.
- **Standard values for laptops:** `FrameTechnology.get_hdr_built_in_peak` tells what a built-in screen can show. Penguin Snowdown shrinks 320 and 1000 in proportion to it (`Hdr.Dim`).
- **Windows 10:** the normal Godot only finds out about HDR there with Direct3D 12. This fork asks DXGI itself, so it also works with Vulkan.
- **Paper white and peak** in nits: `DisplayServer.window_set_hdr_output_reference_luminance` and `window_set_hdr_output_max_luminance`. The defaults are 320 and 1000, -1 takes the values of Windows.
- **Black** in nits: `FrameTechnology.set_hdr_black_luminance`, for screens that swallow the darkest shades.
- **Brightness of 3D:** `FrameTechnology.set_hdr_scene_brightness`, a factor on top of the SDR look. Only the brightest shades bend towards the peak, 2D stays at paper white. `set_hdr_scene_contrast` and `set_hdr_scene_saturation` go with it. Strong colors may leave the SDR range (Rec. 709). Forward+ only.
- **Defaults:** tuned by eye in Penguin Snowdown, a bright and colorful game. HDR looked muted with the values of SDR. A dark or realistic game may want less.

  | What | Default | Neutral |
  |---|---|---|
  | Paper white, peak | 320, 1000 nits | -1 (Windows) |
  | `set_hdr_scene_brightness` | 3.2, less if the peak is below about 3 times paper white | 1 |
  | `set_hdr_scene_contrast` | 1.2 | 1 |
  | `set_hdr_scene_saturation` | 1.3 | 1 |

- **2D needs the game's help:** white in 2D is paper white, which looks gray in front of the brighter 3D. Brighten it with `modulate`, in HDR only. Good values were 640 nits for HUD and menus, with a slider of their own, and the brightness of the scene for comic words and the crosshair.
- **Test pictures for a calibration** need the whole range: set black to 0 and the maximum to 10000 while they are shown. A 2D color of `nits / paper white` (linear) leaves the screen with that many nits.
- **Filmic tonemapper:** in the normal Godot it ends at paper white. Here it looks the same as in SDR, and only highlights rise up to the peak. ACES still ends at paper white.
- Frame generation gets the 3D picture in exactly the format of the window. Both use `shaders/hdr10_inc.glsl`, so they cannot differ.

## Effects after the upscaler

`CompositorEffect` has one more place: `EFFECT_CALLBACK_TYPE_POST_UPSCALE` (5), after DLSS, FSR or TAA and before glow and tonemapping. NVIDIA and AMD want motion blur there, because the upscalers need a sharp picture that fits to its motion vectors.

- The picture is `color_upscaled` in `render_buffers`, at full size. Without a temporal upscaler it is the normal color texture. Depth and motion vectors keep the smaller size.
- C# with the normal SDK does not know the name: use `(EffectCallbackTypeEnum)5`, after asking `ClassDB` whether the constant exists.
- NVIDIA asks for half the motion blur while frame generation is on.
- **Motion vectors with FSR 2:** Godot only stores those of moving objects and marks all other pixels with (-1, -1). An effect that takes them for real motion smears the whole picture, even with a still camera. Work them out from depth and camera first, as `fill` in `motion_blur.glsl` of Penguin Snowdown does. DLSS and the latest FSR get complete ones.

## Still open: multi frame generation

Only one frame is generated for each rendered one (2x). DLSS can do more on RTX 50 cards, also dynamically. Not built in and not tested: the RTX 4090 used so far reports a maximum of 1.
Details are in chapters 6.2 and 6.3 of `ProgrammingGuideDLSS_G.md` in the Streamline SDK. What it needs:

1. **Ask what the card can do:** `DLSSGState::numFramesToGenerateMax` (1 is 2x, 3 is 4x) and `bIsDynamicMFGSupported`. The backend reads this state once per frame already, for `get_presented_frames`.
   The menu needs the answer before frame generation runs, so check whether the state is already right by then.
2. **New static methods in `FrameTechnology`**, for example `get_max_generated_frames` and `set_generated_frames`, with their class reference.
3. **Pass it on** in `frame_technology_vulkan.cpp`, where `DLSSGOptions` is filled: `numFramesToGenerate`, never above the maximum.
   Dynamic is `DLSSGMode::eDynamic` with `dynamicTargetFrameRate`, and it ignores `numFramesToGenerate`.
4. **In the game:** offer 2x, 3x, 4x instead of on and off, and divide the frame rate limit by that number. Penguin Snowdown always halves it (`Settings.ApplySpeed`).
5. **Check with several views:** more generated frames show mistakes for longer, and merged views have not been tried with it. `set_show_only_generated` helps to judge them.

## Still open: HDR on laptops

The translation of nits (see HDR10) is measured at 100 % brightness of one laptop: a Radeon 840M with Windows 11, where the brightest spots arrive with 118 to 123 of 123 nits.

1. **Brightness changes while a game runs:** not tested. The engine relies on Windows to tell about them (`_winrt_adv_color_info_cb`). If the picture is suddenly blown out or stays dark, Windows does not, and it has to ask every second or so.
   `--verbose` prints a line `HDR screen: ...` each time it is told.
2. **Below 100 %:** `FrameTechnology.set_hdr_absolute_nits` off has to make the picture darker, on has to keep its brightness, both without flat white snow.
3. **Full brightness** is taken to be where a white picture of the panel is 80 nits for Windows. True on that laptop, not known for others.
4. **Windows 10 and separate monitors:** nothing should be translated there. Not tested with this code.

## Still open: Linux and SteamOS

All of this only exists on Windows. The goal is a native Linux version, without Proton, for SteamOS and Linux in general. The work happens in the branch `linux-native`. So far it has the fixes for GitHub Actions and the HDR of integrated AMD graphics, but nothing for Linux yet.

**First find out if it is worth it:** Penguin Snowdown has FSR 2 in every Godot now. Compare 100 %, simple at 65 % and FSR 2 at 65 % on a Lenovo Legion Go (first generation, SteamOS). If the dips below 60 fps stay, the processor is the limit and a better upscaler does not help.

**What is possible** (looked up in January 2027):

| | On Linux |
|---|---|
| FSR 3.1 upscaling | Yes. AMD only has libraries for Windows, but the source in the FidelityFX SDK 2.4 may be used (`docs/license.md`) and hardly needs Windows |
| FSR 3.1 frame generation | Yes, with more work: its swap chain (`FrameInterpolationSwapchainVK.cpp`) uses threads, events and timers of Windows |
| FSR 4 | Only unofficial projects |
| DLSS | Yes. Streamline does not exist for Linux, but the DLSS SDK itself has Linux libraries, so a second backend would use it directly |
| DLSS frame generation | Yes (`nvsdk_ngx_helpers_dlssg_vk.h`), but the engine has to show the frames at the right times itself |
| Reflex | Probably with `VK_NV_low_latency2` |
| HDR | Only with Wayland. Its code in Godot announces linear sRGB, which has to fit to HDR10 |

**Sources:** [DLSS SDK](https://github.com/NVIDIA/DLSS) (`lib/Linux_x86_64`), [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK), for FSR 4 `auz466/fsr4up-vk` and `DuIslingr/ffx-vk-linux` (upscaling only), and `Aurora-Viewer/sl-ngx`, which puts the DLSS SDK behind the interface of Streamline.
The license of NVIDIA wants to be told before a commercial release. The Legion Go was not in the list of cards for FSR 4 that was found, so expect FSR 3.1 there.

**What FSR gives on Windows, to compare with:** a Radeon 840M gets version 3.1.6, not FSR 4, with frame generation. Measurements are in `plan/TESTING.md` of Penguin Snowdown.

**Steps:**

1. Build FSR 3.1 as a library for Linux. Its shaders are HLSL, so they need a step from DXC to SPIR-V that also makes the headers `*_permutations.h`.
2. Make `frame_technology_vulkan.*` independent of Windows: `windows.h`, `LoadLibrary`, the names of the libraries, `vkGetPhysicalDeviceWin32PresentationSupportKHR`, `nvapi64.dll`. `FRAME_TECHNOLOGY_ENABLED` is tied to Windows in the header.
3. Call `FrameTechnology::frame_begin()` in `OS_LinuxBSD::run`, as `os_windows.cpp` does.
4. Export Penguin Snowdown for Linux with this Godot instead of the normal one (`tools/export.py --linux`). GitHub Actions already build the Linux templates.
5. Then frame generation. DLSS and Reflex come last, because they need a computer with an NVIDIA card and Linux.

**When all of it is tested:** merge `linux-native` into `upscalers-4.8`, which has none of it yet, not even the fixes for GitHub Actions.

**GitHub Actions:** the fix for Windows with GCC (`frame_technology_vulkan_libraries.h`) was not confirmed yet when this was written, so look at the newest run. macOS fails because the newest Vulkan SDK is installed but MoltenVK is not found. That is not caused by this fork.

## Building

    misc/upscalers/build.sh editor|template_release|template_debug
    misc/upscalers/libraries.sh FOLDER

Both are made for a folder, here called `Engine`, and belong into `Engine/scripts`. Nothing has to be installed:

| In `Engine` | What |
|---|---|
| `godot` | this repository, or a link to it (`New-Item -ItemType Junction`). The path must not have spaces |
| `sdk/llvm-mingw` | [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw/releases), `ucrt-x86_64` |
| `sdk/venv` | a Python environment with `scons` |
| `sdk/streamline` | [Streamline](https://github.com/NVIDIA-RTX/Streamline/releases) 2.14.16, the same version as the headers in `thirdparty/streamline` |
| `sdk/fidelityfx` | [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) 2.4, of which only `Kits/FidelityFX/signedbin` and `docs` are needed |

1. `build.sh editor`, then `build.sh template_release`. More options of SCons can follow: `scu_build=yes scu_limit=8 -j8` is quick and fits into 16 GB of memory (about 8 minutes for the editor on a Ryzen AI 5 340).
2. `libraries.sh` copies the libraries and their licenses next to the editor. They are never part of this repository.
   If a change does not arrive in the program: SCons skips the linking when a changed file compiles to the same size, because LLVM archives only store the sizes here. Delete the `.exe` in `bin` and build again with `--cache-disable`.
3. The C# part, in `Engine/godot`:

       bin/godot.windows.editor.x86_64.llvm.mono.console.exe --headless --generate-mono-glue modules/mono/glue
       python modules/mono/build_scripts/build_assemblies.py --godot-output-dir=./bin --godot-platform=windows

**GitHub Actions** build every platform after each push, but first check the style of the changed files. That includes American spelling, also in this file.

## Where it is

| Files | What |
|---|---|
| `servers/rendering/frame_technology.*` | the class, the views, merging |
| `drivers/vulkan/frame_technology_vulkan.*` | Streamline and FidelityFX |
| `renderer_viewport.cpp`, `render_forward_clustered.cpp` | where the renderer calls them |
| `rendering_*_driver_vulkan.cpp` | loading, extra queues, swap chain, HDR10 format |
| `platform/windows/display_server_windows.cpp` | finds out if the monitor shows HDR, on Windows 10 too, and what its nits are worth |
| `shaders/hdr10_inc.glsl`, `blit.glsl`, `effects/frame_scene.glsl` | HDR10 for the window and for frame generation |
| `os_windows.cpp`, `main.cpp` | start and end of a frame for Reflex |

A new Godot version: merge its tag from `upstream` into a new branch.
