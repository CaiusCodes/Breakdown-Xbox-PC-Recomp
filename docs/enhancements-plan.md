# Planned enhancements (Phase 5)

Status (2026-11-03): **partly done.** Requested by j on 2026-11-01. Original behaviour stays the default. Done:
render scale 1x/2x/3x, FXAA, true widescreen (progress.md), 60, 120 and 144 fps play (progress.md 29, 34, 58),
Sharpening (RCAS after anti-aliasing), Texture sharpness (mip bias) and SMAA in F1 > Rendering. Not started: FSR,
MSAA, sharper shadows and glows (below).
Work starts after gameplay runs correctly with a controller. Every option should apply **without a restart**
where the renderer allows it; any that cannot will say so in the menu.

## In-game options menu (ImGui overlay, `GameInfo::ui`)

| Option | Values | SDK today (f7b13fd) | Work needed |
|---|---|---|---|
| Output resolution / display mode | any mode, fullscreen / borderless / windowed | `width`, `height`, `display_mode` in settings.toml, `ApplyDisplay()` callable from any thread | menu entries; check live switch on D3D12 |
| Render scale | 1x, 2x, 3x (of 640x480) | `render_percent` of output height, applied per render target (`RenderScale`) | map 1x/2x/3x onto it; verify live resize of guest render targets (Breakdown's 640x448 afterimage pass samples the other swap buffer: must scale consistently) |
| FSR | off / FSR 1 (EASU+RCAS) at a quality level | none | upscale pass after the guest frame, before present; sharpness slider |
| Anti-aliasing | off, MSAA 2x/4x/8x, possibly SMAA | SMAA done (sdk/third_party/smaa, built in); MSAA none | MSAA targets plus resolve before any guest texture read of a render target (afterimage pass, 256x128 glow targets); SMAA as post option. Review BLACK's implementation first |
| Keyboard and mouse rebinding | per action, plus mouse sensitivity, invert Y | none | see input-plan.md |

Already in the SDK: `fps_cap`, `vsync`, `aniso`, texture replacement and dumping.

## Notes

- Breakdown renders 2D at 640x448 inside a 640x480 target and samples render targets as textures (afterimage, glow). Scaling, MSAA and FSR must keep those samples aligned.
- 60 fps and widescreen are done. The F1 frame-rate limit's 120 and 144 are only caps.
- Higher frame rates (j, 2026-11-03: "is 120fps an option as well?"): done as the game frame rate's 120 and 144 fps
  (src/game/frame_rate.cpp, progress.md 58). Play paces itself at the end of the frame instead of waiting for the
  emulated blank, and the frame time's floor of one blank is lowered to one frame. Menus stay at 60. Still to check
  on Windows: effects and cutscenes counted per frame, if any, which 60 fps did not show (progress.md 34).
- Sharper shadows: tried and dropped twice (edfdf70, reverted; again 2026-12-15 as a Shadow quality setting; progress.md 60). Every target already follows the render scale, and 2x or 4x more on the 512x512 shadow maps made no visible difference: the game's shadows have soft edges by design and the maps already resolve finer than the screen.
- Smoother glows: the glow filter works at 256x128 (progress.md 56); a larger glow buffer needs its depth copy and
  composite scaled with it.
- Sharpening: done, RCAS at the frame's own size after anti-aliasing (`D3D12Backend::Sharpen`).
