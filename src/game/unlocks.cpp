// 100% game completion: the F1 menu's option (Game > Unlock all extras) that opens everything in Extras. The setup
// offered it too until v0.8.1.
//
// What Extras offers comes from the system data (T:\system.sav, 0x218 bytes and a signature; the first 0x34 bytes
// are copied to 0x29BB1C on load by 0x27DA0). Its dword at +8 (0x29BB24) holds the furthest area reached (low byte,
// an index into the area table at 0x2439D8: 0 opening .. 20 park3, 21 ending) and, in the next byte, one bit for
// each ending seen (0x100 after ending 0xE, 0x200 after ending 0xF; set by the credits at 0x1C8FB and 0x1C90D). The
// Extras rules (0x127710..0x127A32) turn those into counts: the gallery (romdata/extras/gallery.000..019) shows
// 2 + 2 a stage, plus 2 after the first ending, up to 20; the sound room 1 + its own steps up to 29 at the ending
// area; one more item needs the first ending. The bits at 0x29BB48 only mark items as seen (the NEW badges).
//
// With the option on, the two getters answer as if both endings were seen and the ending area reached, but only to
// those Extras rules (by their return address). Nothing is written: the game keeps recording the player's own
// progress and saving it, and switching the option off brings that back.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <cstdint>
#include <cstdlib>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace breakdown {

// settings.toml: completion_100; off by default
bool g_completion_100 = false;

namespace {

constexpr uint32_t kExtrasFrom = 0x127700, kExtrasTo = 0x127A40;  // the Extras rules' code
constexpr uint32_t kEndingArea = 21;                              // the furthest index 0x2B580 maps

bool On() {
#if !defined(BREAKDOWN_APP)
    static const bool env = std::getenv("BD_COMPLETE") != nullptr;  // harness
    return env || g_completion_100;
#else
    return g_completion_100;
#endif
}

bool FromExtras(X86Context& ctx) {
    uint32_t ret = kernel::R32(ctx.esp);
    return ret >= kExtrasFrom && ret < kExtrasTo;
}

void Note(const char* what, uint32_t real, uint32_t given) {
    static int logged = 0;
    if (logged++ < 4) LOGR("breakdown: 100%% completion: %s %u answered %u for Extras", what, real, given);
}

}  // namespace
}  // namespace breakdown

// () -> the furthest area reached, sign extended from 0x29BB24
X86_EXTERN_FUNC(__imp__sub_00020450);
X86_FUNC(sub_00020450) {
    const bool extras = breakdown::On() && breakdown::FromExtras(ctx);
    __imp__sub_00020450(ctx, base);
    if (!extras || int32_t(ctx.eax) >= int32_t(breakdown::kEndingArea)) return;
    breakdown::Note("furthest area", ctx.eax, breakdown::kEndingArea);
    ctx.eax = breakdown::kEndingArea;
}

// () -> al: the first ending seen (0x29BB24 bit 8)
X86_EXTERN_FUNC(__imp__sub_00020480);
X86_FUNC(sub_00020480) {
    const bool extras = breakdown::On() && breakdown::FromExtras(ctx);
    __imp__sub_00020480(ctx, base);
    if (!extras || ctx.eax == 1) return;
    breakdown::Note("first ending", ctx.eax, 1);
    ctx.eax = 1;
}
