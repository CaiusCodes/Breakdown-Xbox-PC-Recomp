# Planned enhancements (Phase 5)

Status: **planned, not started.** Requested by j on 2026-11-01. Original behaviour stays the default.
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
- 60 FPS research and widescreen remain separate Phase 5 items. They are not started.
