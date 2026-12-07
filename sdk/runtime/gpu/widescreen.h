// breakdown-recomp patch: true widescreen (Hor+) for a title that only draws 4:3. The title's hooks widen its camera
// by app::WideView and the frame is shown that much wider than 4:3, so its 3D needs nothing more here. Flat vertices
// (w exactly 1: screen space, orthographic, or a vertex program's 2D pass; Breakdown draws its HUD, text and menus
// with programs that way) would come out stretched, so each renderer moves them back toward the middle of the target
// by Factor. Left alone: vertices on the target's left or right edge (fades, cutscene bars, full screen passes span
// it; a movie's frame, YUY2 or UYVY, is squeezed edges too, so it keeps its 4:3 shape between bars), draws that read
// a render target (screen effects must stay over what they read), targets that are not 4:3 (shadow maps,
// reflections, effect buffers).
#pragma once

#include <cstdint>

namespace gpu::wide {

// breakdown-recomp patch: Breakdown's glow pass drawn (a game setting, F1 > Display > Glow; d3d12.cpp Draw)
inline bool g_glow = true;
// breakdown-recomp patch: Breakdown's motion blur (flips, falls): the last frame laid over the new one half see-through
// (a game setting, F1 > Graphics > Motion blur; d3d12.cpp Draw)
inline bool g_motion_blur = true;
// breakdown-recomp patch (overnight audit, 2026-12-06; j's wishlist): F1 > Graphics > Brightness, a gamma curve on the
// finished frame after the title's own gamma ramp, percent (100 unchanged, 50 darker .. 200 brighter shadows); and
// Glow strength, percent of the glow pass's light added to the frame (100 as the game)
inline uint32_t g_brightness = 100;
inline uint32_t g_glow_strength = 100;
// breakdown-recomp patch (j, 2026-12-07: "smoother glows"): Breakdown's glow buffers (256x128, its bloom and the light
// glows' depth) drawn 2.5 times finer, as fine as the frame, so the halos are smooth instead of blocky (d3d12.cpp
// CreateTargetResource); off keeps the console's 256x128 at the render scale
inline bool g_smooth_glow = false;

// once a frame, from the renderer's thread: app::WideView()
void SetView(float view);
float View();

// a draw into a gw x gh target: what its flat vertices' distance from the middle is scaled by; 1 for none
float Factor(uint32_t gw, uint32_t gh, bool reads_target);

// a texture format (D3DFORMAT) a movie's frames come in: its draw is squeezed edges and all; an opaque full width one
// blacks out the target outside its 4:3 box first (d3d12.cpp Draw), as a movie played over a running scene covers it
inline bool MovieFormat(uint32_t format) { return format == 0x24 || format == 0x25; }  // YUY2, UYVY

// HUD at the screen edges: a title hook moves a flat draw kAnchorShift frame widths left or right of the frame to
// have it kept against that edge of a wider display instead of in the middle (k 1, at 4:3: only moved back). No real
// flat vertex is 16 frame widths out, so the shift cannot be mistaken; the shaders decode it the same way.
inline constexpr float kAnchorShift = 32;
inline bool AnchoredLeft(float x, float width) { return x < -0.5f * kAnchorShift * width; }
inline bool AnchoredRight(float x, float width) { return x > (0.5f * kAnchorShift + 1) * width; }

// one vertex: x in target pixels, w its clip w, width the target's
inline float SqueezeX(float x, float w, float width, float k, bool edges) {
    if (w == 1.0f && AnchoredLeft(x, width)) return (x + kAnchorShift * width) * k;
    if (w == 1.0f && AnchoredRight(x, width)) return width - (width - (x - kAnchorShift * width)) * k;
    if (k == 1.0f || w != 1.0f || (!edges && (x <= 0.5f || x >= width - 0.5f))) return x;
    return 0.5f * width + (x - 0.5f * width) * k;
}

}  // namespace gpu::wide
