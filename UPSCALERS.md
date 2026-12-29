# Godot with DLSS, FSR and frame generation

Godot 4.8 with NVIDIA Streamline and AMD FidelityFX built in, made for games with 1 to 4 split screen views. Nothing here belongs to a certain game.

- **Each viewport has its own upscaler:** `scaling_3d_mode` 6 is DLSS (DLAA at a scale of 1), 7 is the best FSR the card can run. What a computer cannot do falls back: DLSS, FSR, FSR 2.
- **Everything else is in the class `FrameTechnology`:** what is supported, frame generation, Reflex. See its class reference.
- **C# games** keep the normal Godot .NET SDK. They call `ClassDB.ClassCallStatic("FrameTechnology", ...)` and also run in the normal Godot, without these features.
- Only Windows, Vulkan and Forward+. The editor itself does not load the libraries, games started from it do.

## Frame generation with several views

The game calls `set_views` with its viewports and their parts of the window, and with empty arrays in menus.
The 3D picture of each view is kept before its 2D is drawn, so texts and HUDs stay sharp.
FSR knows one picture per window, and DLSS at the moment as well (it reports how many). Depth and motion of all views are then merged into one picture of the window.

## Building

    misc/upscalers/build.sh editor|template_release|template_debug
    misc/upscalers/libraries.sh FOLDER

Both are made for a folder with this repository in `godot`, and `sdk` with LLVM-MinGW, Streamline 2.14 and the FidelityFX SDK 2.4 next to it. They belong into `scripts` there.
The second one copies the libraries and their licences next to an executable. They are never part of this repository.

## Where it is

| Files | What |
|---|---|
| `servers/rendering/frame_technology.*` | the class, the views, merging |
| `drivers/vulkan/frame_technology_vulkan.*` | Streamline and FidelityFX |
| `renderer_viewport.cpp`, `render_forward_clustered.cpp` | where the renderer calls them |
| `rendering_*_driver_vulkan.cpp` | loading, extra queues, swap chain |
| `os_windows.cpp`, `main.cpp` | start and end of a frame for Reflex |

A new Godot version: merge its tag from `upstream` into a new branch.
