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
// F1 > Graphics > Ghost image off skips the call: nothing of the pass is drawn and no target is touched, the frame
// the game shows in a scene with the flag clear. The other two passes have their own switches: Glow is the light glow
// (the 256x128 target added over the frame) and Motion blur the last frame laid over the new one (gpu/d3d12.cpp).
// 0x180680 is cdecl (its caller at 0x12D82 pops the three arguments) and returns nothing the caller reads.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <cstdint>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace breakdown {
bool g_ghost_image = true;  // settings.toml ghost_image: the game's filter drawn, as on the Xbox
}  // namespace breakdown

X86_EXTERN_FUNC(__imp__sub_00180680);
X86_FUNC(sub_00180680) {
    if (breakdown::g_ghost_image) {
        __imp__sub_00180680(ctx, base);
        return;
    }
    static bool logged = false;
    if (!logged) {
        logged = true;
        LOGR("breakdown: ghost image off: the glow filter (0x180680) left out");
    }
    ctx.eax = 0;
    ctx.esp += 4;  // its ret: the return address only, the caller pops the arguments
}
