# HDR10

Godot 4.8 can show HDR, but only as 16 bit scRGB, which DLSS frame generation refuses. This fork uses HDR10 (10 bit, Rec. 2020, PQ) instead, with and without frame generation. scRGB is only left as a fallback.

- **Switching it on:** `Window.hdr_output_requested`, as in the normal Godot. HDR has to be on in Windows. Every `SubViewport` also needs `use_hdr_2d`, and SDR should have it off, because it changes how transparent 2D is mixed.
- **Vulkan on Windows:** the normal Godot has no HDR there, because some computers with integrated graphics have problems with it. This fork allows it on dedicated graphics cards and on integrated ones of AMD (tested with a Radeon 840M and Windows 11). Other integrated ones, such as Intel, and laptops with both kinds are not tested.
- **Screens of laptops:** Windows brightens HDR on them along with everything else, and its nits are worth more the brighter they are set. A panel with 617 nits has 361 of them at 60 % brightness and 123 at 100 %. The engine compares that with what the panel says about itself (EDID) and translates paper white, peak and black of the main window. They are real nits at full brightness, or always with `FrameTechnology.set_hdr_absolute_nits`. Measured on one laptop with Windows 11. The whole story: [Why PC HDR looks washed out or blown out](HDR_LAPTOPS.md).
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

## Still open: laptops

The translation of nits works on one laptop, a Radeon 840M with Windows 11. At 100 % brightness the brightest spots arrive with 118 to 123 of 123 nits. Lower brightness and the switch for absolute nits were only judged by eye, and looked right.

1. **Other laptops:** full brightness is taken to be where a white picture of the panel is 80 nits for Windows. True on that laptop, not known for others.
2. **Windows 10 and separate monitors:** nothing should be translated there. Not tested with this code.

The opposite was seen in tests too: an HDR picture that looks washed out.

Windows does not always tell the engine at once that the brightness was changed (`_winrt_adv_color_info_cb`). Seen on that laptop, where it was not a problem. If a picture ever stays blown out or dark, the engine has to ask every second or so. `--verbose` prints a line `HDR screen: ...` each time it is told.

## Still open: HDR on Linux

**State on 1 January 2027:** games can set paper white and peak with Wayland, and X11 has HDR10 where the compositor offers it, as on SteamOS. Neither has run yet; the X11 part passes a Linux compiler, the Wayland part was not compiled. The rest is from the code of Godot 4.8 and the description of the Wayland protocol `color-management-v1`, in January 2027.

**How the normal Godot does it there:** only with Wayland, not with X11. The system dictates paper white and peak, and Godot takes both (`DisplayServerWayland::_window_update_hdr_state`). A game can set its own instead. What is announced to the system stays as it is, so a nit should stay a nit. Its output is linear sRGB, which has to fit to the HDR10 of this fork.

**Do nits depend on the brightness there too?** Not known. Blown out pictures as on Windows are less likely, because a game cannot send more than the system reports. The same comparison would be possible:

| What it needs | Windows | Linux |
|---|---|---|
| Peak for the system | DXGI or WinRT | `target_luminance`, Godot reads it |
| White picture for the system | DXGI or WinRT | `target_max_fall`, optional. Godot gets it and ignores it |
| White of SDR | `DISPLAYCONFIG_SDR_WHITE_LEVEL` | `reference_lum` of `luminances`, Godot reads it |
| What the panel says about itself (EDID) | registry | should be in `/sys/class/drm/*/edid`, Godot does not read it |
| Brightness of a built-in screen | not used | should be in `/sys/class/backlight/`, Godot does not read it |
| Notice of changes | `AdvancedColorInfoChanged` | `preferred_changed`, Godot listens to it |

**Found while reading the code:** nits in the protocol are tied to the white that a program announces, and the system has to line that up with its own. So the problem of the laptops should not come up in the same way. HDR10 is only needed there together with frame generation. The two have not been tried together on Linux yet.
Fixed: `WaylandThread::window_set_color_profile` tested the wrong bit for `set_luminances`.

**Godot starts with X11, not with Wayland**, unless the project setting `display/display_server/driver.linuxbsd` is `wayland`. So the normal Godot has no HDR on Linux by default.

**SteamOS in game mode:** its compositor gamescope has a Vulkan layer that offers HDR10 (`VK_COLOR_SPACE_HDR10_ST2084_EXT`) to windows of X11 when HDR is on, and by default it takes no Wayland programs. This fork has that format already, and now `DisplayServerX11` uses it if it is offered. ([Overview of the layer](https://deepwiki.com/ValveSoftware/gamescope/4.1-vulkan-wsi-layer), not tried.)

**Steps:**

1. Try X11 in the game mode of SteamOS with an HDR monitor. X11 does not report the values of the screen, so without values of the game it is 203 and 1000 nits.
2. Read the values on a device with an HDR screen, at two levels of brightness: `--verbose` prints a line `HDR screen: ...` with Wayland. Only then decide if anything has to be translated. The built-in screen of the first Legion Go probably has no HDR, so it takes another device or a monitor.
3. Send HDR10 with Wayland too, once there is frame generation.

## Where it is

| Files | What |
|---|---|
| `platform/windows/display_server_windows.cpp` | finds out if the monitor shows HDR, on Windows 10 too, and what its nits are worth |
| `rendering_*_driver_vulkan.cpp` | the HDR10 format of the window |
| `shaders/hdr10_inc.glsl`, `blit.glsl`, `effects/frame_scene.glsl` | HDR10 for the window and for frame generation |
| `servers/rendering/frame_technology.*` | black, the look of 3D, absolute nits |

How to build it, and everything about the upscalers: [UPSCALERS.md](UPSCALERS.md).
