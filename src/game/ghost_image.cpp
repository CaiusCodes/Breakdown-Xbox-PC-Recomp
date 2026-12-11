// breakdown-recomp patch (j, 2026-12-07: "a double image" with Motion blur and Glow off): the game's glow filter, the
// ghost image.
//
// At the end of each frame the glow manager (its task at [0x29CC20], draw callback 0x12A00) calls
// 0x180680(texture, s0, s1) while the scene's filter flag ([manager + 0xA10]) is 1 and one of the scene's two filter
// strengths is above 0. It scales the frame's 640x448 window into the manager's 256x256 square, then redraws the
// frame through a combiner that soft-lights it with the square's luminance and screens that luminance over it. The
// square is 2.5 times smaller than the frame, so its bright shapes come back soft and a little off the sharp ones: a
// faint second copy of every bright edge. It is the game's own look (also in Xbox One backward-compatibility
// captures), found and named by apexJCL's Breakdown recomp ("Remove the ghost image"), which skips the same call.
//
// F1 > Graphics > Ghost image off keeps the pass, with the square read in its place (below). The other two passes
// have their own switches: Glow is the light glow
// (the 256x128 target added over the frame) and Motion blur the last frame laid over the new one (gpu/d3d12.cpp).
// 0x180680 is cdecl (its caller at 0x12D82 pops the three arguments) and returns nothing the caller reads.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <bit>
#include <cstdint>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace breakdown {
bool g_ghost_image = true;  // settings.toml ghost_image: the game's filter drawn, as on the Xbox
}  // namespace breakdown

// breakdown-recomp patch (j's v0.8.2 play test: "The remove ghosting does something weird.. like the whole screen
// gets darker a little ... game doesn't look as good"). Leaving the pass out also took away what it does to the tone:
// its soft light and screen brighten the whole frame (hon_under, the same frame: mean 80 with it, 70 without). The
// second copy is the square's light off its place: matching the difference the pass makes against the plain frame's
// blurred light puts it 1.1 pixels right and 1.3 down of the shapes it comes from (640x480). So Ghost image off keeps
// the pass and reads the square that much further on (a sweep of the shift, 2026-12-11: 0.22 and 0.27 of its texels
// bring both to 0): the same tone and the same soft glow, on the shapes it belongs to, with no copy beside them.
// The square's quad is set up by 0x1804D0(u0, v0, u1, v1) from the pass's 0x180540 (cdecl, floats, 256 texels
// between u0 and u1).
namespace {
bool g_aligning = false;
constexpr float kShiftU = 0.22f, kShiftV = 0.27f;  // the square's texels
}  // namespace

X86_EXTERN_FUNC(__imp__sub_001804D0);
X86_FUNC(sub_001804D0) {
    if (g_aligning) {
        auto f = [&](uint32_t off) { return std::bit_cast<float>(kernel::R32(ctx.esp + off)); };
        auto put = [&](uint32_t off, float v) { kernel::W32(ctx.esp + off, std::bit_cast<uint32_t>(v)); };
        float u0 = f(4), v0 = f(8), u1 = f(12), v1 = f(16);
        float du = (u1 - u0) / 256 * kShiftU, dv = (v1 - v0) / 256 * kShiftV;
        put(4, u0 + du), put(8, v0 + dv), put(12, u1 + du), put(16, v1 + dv);
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOGR("breakdown: ghost image off: the glow filter's square read from %.3f,%.3f-%.3f,%.3f moved %.3f,%.3f", u0, v0,
                 u1, v1, du, dv);
        }
    }
    __imp__sub_001804D0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00180680);
X86_FUNC(sub_00180680) {
    g_aligning = !breakdown::g_ghost_image;
    __imp__sub_00180680(ctx, base);
    g_aligning = false;
}
