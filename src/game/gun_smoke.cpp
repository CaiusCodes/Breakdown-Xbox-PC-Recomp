// breakdown-recomp patch (j, 2026-12-08: a player "didn't like the blur when shooting a gun"): the hero's gun smoke.
//
// Each shot of the hero's guns runs 0x1050C0(kind), the first-person firing effects (its callers: the two hand guns
// at 0xCC9C0 and 0xCD81D, the mounted gun 0x10B5F2 and the laser 0xF084D): the muzzle flash (0x1BB950 to 0x1BBCF0 by
// kind), a puff of smoke at the muzzle and, when the gun has a second point, one there too (0x1BB530, twice), and the
// gun's light (0xC7F10). 0x1BB530(at, pos) starts the game's smoke puff 0xC2050(at, x, y, z, 1.0, 24.0): a 128x128
// cloud sprite drawn large in front of the view, which greys and softens the middle of the picture for most of a
// second after every shot. That is the blur players see when shooting. It is the game's own look, not a port fault
// (cloud test, hon_under with the handgun: the cloud comes with every shot, and the frame capture of a shot has no
// extra screen pass: no motion blur draw, the glow and ghost image passes as in any frame).
//
// F1 > Graphics > Gun smoke off leaves the puff out: the muzzle flash, the light, the ejected cartridge and the bullet
// holes stay. Other smoke (explosions, fires, the HN_BOMB puffs of 0xC2050's other callers 0x1BBCDA and 0x1BBE08) is
// not touched. 0x1BB530 is cdecl (its caller at 0x1051F7 pops both arguments) and its result is not read.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <cstdint>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace breakdown {
bool g_gun_smoke = true;  // settings.toml gun_smoke: the puff drawn, as on the Xbox
}  // namespace breakdown

X86_EXTERN_FUNC(__imp__sub_001BB530);
X86_FUNC(sub_001BB530) {
    if (breakdown::g_gun_smoke) {
        __imp__sub_001BB530(ctx, base);
        return;
    }
    static bool logged = false;
    if (!logged) {
        logged = true;
        LOGR("breakdown: gun smoke off: the smoke puff of a shot (0x1BB530) left out");
    }
    ctx.eax = 0;
    ctx.esp += 4;  // its ret: the return address only, the caller pops the arguments
}
