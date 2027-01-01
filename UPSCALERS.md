# Godot with DLSS, FSR and frame generation

Godot 4.8 with NVIDIA Streamline and AMD FidelityFX built in, made for games with 1 to 4 split screen views. Nothing here belongs to a certain game.

- **Each viewport has its own upscaler:** `scaling_3d_mode` 6 is DLSS (DLAA at a scale of 1), 7 is the best FSR the card can run. What a computer cannot do falls back: DLSS, FSR, FSR 2.
- **Everything else is in the class `FrameTechnology`:** what is supported, frame generation, Reflex. See its class reference.
- **C# games** keep the normal Godot .NET SDK. They call `ClassDB.ClassCallStatic("FrameTechnology", ...)` and also run in the normal Godot, without these features.
- **HDR10** has its own document: [HDR.md](HDR.md).
- Windows, and FSR 3.1 with its frame generation on Linux too. Only Vulkan and Forward+. The editor itself does not load the libraries, games started from it do.

## Frame generation with several views

The game calls `set_views` with its viewports and their parts of the window, and with empty arrays in menus.
The 3D picture of each view is kept before its 2D is drawn, so texts and HUDs stay sharp.
FSR knows one picture per window, and DLSS at the moment as well (it reports how many). Depth and motion of all views are then merged into one picture of the window.

## HDR10

HDR works with and without the upscalers and has its own document: [HDR.md](HDR.md). DLSS frame generation needs HDR10, and it gets the 3D picture in exactly the format of the window.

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

## Linux and SteamOS

FSR 3.1 and its frame generation run natively on Linux, without Proton. Still open are a test of HDR there, and DLSS and Reflex. New work happens in the branch `linux-native` and is merged into `upscalers-4.8`.

**State on 1 January 2027:** FSR 3.1 upscaling and frame generation are built from AMD's source, and the engine loads them on Linux. Both run on a Lenovo Legion Go (first generation, SteamOS), without Proton.

- The library comes from our fork of AMD's SDK, [FidelityFX-SDK-Linux](https://github.com/CyanGrave/FidelityFX-SDK-Linux), branch `linux`. What was changed there, and how to build it, is in [its README](https://github.com/CyanGrave/FidelityFX-SDK-Linux/blob/linux/Kits/FidelityFX/linux/README.md).
- `misc/upscalers/fsr_linux.sh` downloads the release that belongs to this engine into `Engine/sdk/fidelityfx_linux` and checks it. For a newer one, change the version and the checksum in that script.
- The shaders of the upscaler are identical to those in AMD's library for Windows, byte for byte. Those of frame generation were not compared.
- **Frame generation:** AMD's swap chain is written for Windows. The fork has the threads, events and time it needs. The thread that shows the pictures sleeps while it waits, instead of keeping a processor core busy. The same source ran on Windows like AMD's library: 28 and 27 fps drawn, two pictures shown for each.
- It needs three more queues, and the one that shows pictures has to be able to do that for the window (`swap_chain_create`). Mesa has enough compute queues according to its source.
- The same source as a library for Windows ran in Penguin Snowdown on a Radeon 840M as fast as AMD's (27.1 and 27.8 ms), and the picture looked as clean.
- **Why FSR 3.1 was so slow there at first:** AMD's `findMemoryTypeIndex` takes the last fitting type of memory. Mesa up to 26.1 lists types without a cache for the graphics chip last and offers them to every program, so the images of FSR ended up there. The fork skips those. AMD has a [report about it](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/issues/211), and the branch `vulkan-memory-types` of the fork is the fix for a pull request. Once AMD has it, the fork does not need its own. With that, FSR 3.1 on the Legion Go went from 30 fps to one or two below FSR 2. On Windows it does no harm (43 and 37 fps with AMD's library, one short match each).
- The game looks for `libamd_fidelityfx_vk.so` next to the executable. The license text of AMD has to come along, and like with every Godot game those of Godot (`LICENSE.txt`, `COPYRIGHT.txt`) and .NET.
- Tried by the user in Penguin Snowdown on the Legion Go: no faults. FSR 3.1 looks best, then FSR 2, then simple. Simple costs the least, then FSR 2, then FSR 3.1. At 50 % with the highest graphics it starts from 1280x800, like a Steam Deck. With TAA it averages 30 fps at 100 % and 60 fps with simple at 50 %, so the graphics chip is the limit. FSR 2 is in the middle, and FSR 3.1 one or two fps below it. With frame generation it is a steady 30 fps drawn and 60 shown, and it feels good to play.

**What is possible** (looked up in January 2027):

| | On Linux |
|---|---|
| FSR 3.1 upscaling | Yes. AMD only has libraries for Windows, but the source in the FidelityFX SDK 2.4 may be used (`docs/license.md`) and hardly needs Windows |
| FSR 3.1 frame generation | Yes, tried on a Legion Go |
| FSR 4 | Only unofficial projects |
| DLSS | Yes. Streamline does not exist for Linux, but the DLSS SDK itself has Linux libraries, so a second backend would use it directly |
| DLSS frame generation | Yes (`nvsdk_ngx_helpers_dlssg_vk.h`), but the engine has to show the frames at the right times itself |
| Reflex | Probably with `VK_NV_low_latency2` |
| HDR | Written for X11 on SteamOS and for Wayland, not tried yet, see [HDR.md](HDR.md) |

**Sources:** [DLSS SDK](https://github.com/NVIDIA/DLSS) (`lib/Linux_x86_64`), [FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK), for FSR 4 `auz466/fsr4up-vk` and `DuIslingr/ffx-vk-linux` (upscaling only), and `Aurora-Viewer/sl-ngx`, which puts the DLSS SDK behind the interface of Streamline.
The license of NVIDIA wants to be told before a commercial release. The Legion Go was not in the list of cards for FSR 4 that was found, so expect FSR 3.1 there.

**What FSR gives on Windows, to compare with:** a Radeon 840M gets version 3.1.6, not FSR 4, with frame generation. Measurements are in `plan/TESTING.md` of Penguin Snowdown.

**Steps:**

1. Done: build FSR 3.1 as a library for Linux.
2. Done: make `frame_technology_vulkan.*` independent of Windows.
3. Done: call `FrameTechnology::frame_begin()` in `OS_LinuxBSD::run`, as `os_windows.cpp` does.
4. Done: export Penguin Snowdown for Linux with this Godot (`tools/export.py --linux`). The template comes from GitHub Actions, `linux-template-mono`.
5. Done: frame generation on the Legion Go. The changes to AMD's source are in a fork of the FidelityFX SDK. DLSS and Reflex come last, because they need a computer with an NVIDIA card and Linux.

**GitHub Actions:** everything passes except macOS, which fails because the newest Vulkan SDK is installed but MoltenVK is not found. That is not caused by this fork.

## Building

    misc/upscalers/build.sh editor|template_release|template_debug
    misc/upscalers/libraries.sh FOLDER
    misc/upscalers/fsr_linux.sh

They are made for a folder, here called `Engine`, and belong into `Engine/scripts`. Nothing has to be installed:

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
| `rendering_*_driver_vulkan.cpp` | loading, extra queues, swap chain |
| `os_windows.cpp`, `main.cpp` | start and end of a frame for Reflex |

The files for HDR are in [HDR.md](HDR.md).

A new Godot version: merge its tag from `upstream` into a new branch.
