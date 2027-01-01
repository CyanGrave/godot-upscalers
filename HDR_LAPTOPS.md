# Why PC HDR looks washed out or blown out (and why laptops break engine defaults)

If you have ever toggled HDR on a PC game, watched it turn into either a blown-out white mess or a flat, gray image, and immediately turned it back off, you are not alone. Usually, people blame bad monitor firmware, Windows' SDR brightness slider, or lazy game studios. Those are all real problems, but while building HDR10 support into a custom Godot 4.8 fork, I ran into a much weirder root cause on Windows 11 laptops that breaks HDR in both directions.

## The symptom

On a desktop machine (Windows 10, dedicated GPU), our game's HDR10 output looked right using standard defaults: 320 nits paper white, 1000 nits peak, 640 nits for 2D/HUD. On a laptop with a built-in OLED panel (AMD Radeon 840M, Windows 11), the exact same build completely blew out bright areas like snow into flat white. Lowering the screen brightness slider magically brought the detail back.

At first glance, it looked like a classic integrated GPU bug. That may be one reason why Godot currently disables Vulkan HDR on Windows for integrated GPUs: its code only says that some of these setups do not work correctly. Except here the driver wasn't broken, and our HDR10 output was fine.

## The cause: Windows changes what a "nit" is

On this laptop's built-in OLED display, Windows 11 does not report real, physical nits to the application. Instead, what Windows calls a "nit" scales dynamically with the screen brightness slider:

| Measurement | Peak luminance | Full white |
|---|---|---|
| What the panel says about itself (EDID) | 617 nits | 400 nits |
| Windows at 60% brightness | 361 nits | 235 nits |
| Windows at 100% brightness | 123 nits | 80 nits |

Both peak and full-white values always shift by the exact same factor. That means it isn't a wrong reading or a dim screen. It is a different unit. At 100% brightness, one real nit is only 0.2 "Windows nits."

**Why?** I found no official explanation, so this is our best one: the brightness slider brightens HDR along with everything else. The brighter it is set, the brighter each "Windows nit" gets, and the fewer of them fit on the panel. At 100% brightness, the 400 real nits of full white are just 80 "Windows nits," exactly the standard SDR white. The game sent 1000 nits to a screen that told the API it could only accept 123, so everything clipped hard to white.

## Why this hurts external monitors too

A nit is supposed to be a fixed physical unit (cd/m²). When an OS quietly turns it into a relative unit on laptops, developers get burned depending on what machine they test on:

- **If you tune** your HDR defaults and tonemapping **on an external monitor** (real nits), the game looks blown out on a laptop.
- **If you tune them on a laptop** (relative "Windows nits"), the game ends up with tiny luminance values that look flat, muted, and washed out on a real external HDR monitor or TV.

I have seen both in my tests: the blown-out image and the washed-out one.

## The fix

Instead of blindly trusting DXGI's reported luminance values, the engine now compares what Windows reports against what the panel says about itself in its EDID:

1. **Detect the unit shift:** Check if both peak and full-white values reported by Windows are shifted by the same factor relative to the EDID. If they are, translate paper white, peak, and black luminance into Windows' unit. If they aren't (for example, with a custom calibration profile), change nothing.
2. **Fit defaults to the panel:** Rather than forcing 1000 nits onto a 617-nit panel, the game queries `FrameTechnology.get_hdr_built_in_peak` and scales the standard values (320 / 1000 / 640) proportionally to the panel's actual limit (197 / 617 / 395 here).
3. **Absolute vs. relative nits:** We added a `FrameTechnology.set_hdr_absolute_nits` toggle. When off (default), the values are real nits at full brightness, and the whole picture dims with the screen. When on, they stay real nits at any brightness, as far as the panel can manage.

At 100% brightness on the test laptop, the brightest spots now reach Windows at 118–123 of its 123 nits. That was measured in the picture Windows receives, not with a light meter. By eye, the image looks right again, with all the detail in the snow.

## What is still unknown

To keep this honest, here is what hasn't been verified yet:

- **Other laptops:** We have only measured this behavior on one Windows 11 laptop with a Radeon 840M and an OLED panel. The assumption that full brightness equals 80 "Windows nits" for full white holds there, but may differ on other panels (especially IPS/Mini-LED panels or displays with inaccurate EDIDs).
- **Windows 10 and external monitors:** Neither should trigger the unit translation, though this hasn't been formally re-tested yet.
- **Callback reliability:** Windows doesn't always fire its notification (`_winrt_adv_color_info_cb` in the engine) immediately when the user moves the brightness slider. I have seen that hiccup myself, and it wasn't a problem in practice. If it ever becomes one, the engine would have to poll.
