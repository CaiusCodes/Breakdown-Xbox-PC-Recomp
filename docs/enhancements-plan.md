# Planned enhancements (Phase 5)

Status (2026-11-03): **partly done.** Requested by j on 2026-11-01. Original behaviour stays the default. Done:
render scale 1x/2x/3x, FXAA, true widescreen (progress.md), 60 fps play (progress.md 29, 34). Not started: FSR, MSAA,
higher frame rates, sharper shadows and glows (below).
Work starts after gameplay runs correctly with a controller. Every option should apply **without a restart**
where the renderer allows it; any that cannot will say so in the menu.

## In-game options menu (ImGui overlay, `GameInfo::ui`)

| Option | Values | SDK today (f7b13fd) | Work needed |
|---|---|---|---|
| Output resolution / display mode | any mode, fullscreen / borderless / windowed | `width`, `height`, `display_mode` in settings.toml, `ApplyDisplay()` callable from any thread | menu entries; check live switch on D3D12 |
| Render scale | 1x, 2x, 3x (of 640x480) | `render_percent` of output height, applied per render target (`RenderScale`) | map 1x/2x/3x onto it; verify live resize of guest render targets (Breakdown's 640x448 afterimage pass samples the other swap buffer: must scale consistently) |
| FSR | off / FSR 1 (EASU+RCAS) at a quality level | none | upscale pass after the guest frame, before present; sharpness slider |
| Anti-aliasing | off, MSAA 2x/4x/8x, possibly SMAA | none in core (BLACK's game repo adds MSAA/SMAA) | MSAA targets plus resolve before any guest texture read of a render target (afterimage pass, 256x128 glow targets); SMAA as post option. Review BLACK's implementation first |
| Keyboard and mouse rebinding | per action, plus mouse sensitivity, invert Y | none | see input-plan.md |

Already in the SDK: `fps_cap`, `vsync`, `aniso`, texture replacement and dumping.

## Notes

- Breakdown renders 2D at 640x448 inside a 640x480 target and samples render targets as textures (afterimage, glow). Scaling, MSAA and FSR must keep those samples aligned.
- 60 fps and widescreen are done. The F1 frame-rate limit's 120 and 144 are only caps: the game waits for the
  emulated 60 Hz vertical blank (1 blank a frame at 60 fps), so it never draws more than 60 frames a second.
- Higher frame rates (j, 2026-11-03: "is 120fps an option as well?"): the game steps its simulation by RDTSC frame time
  (progress.md 29), so a faster emulated blank in play (120 Hz, or the display's rate) should keep game speed. Check
  anything counted per frame or per blank (menus, effects, cutscene waits) as progress.md 34 did for 60 fps.
- Sharper shadows: the game's shadow maps are 512x512 render targets; render them at a multiple.
- Smoother glows: the glow filter works at 256x128 (progress.md 56); a larger glow buffer needs its depth copy and
  composite scaled with it.
- Sharpening (with FSR's RCAS, or after FXAA).
