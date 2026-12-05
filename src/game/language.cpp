// Game language: the setup's and the F1 menu's choice of the game's text language.
//
// The game asks 0x1FE80 for its language (about 450 calls): an index into the names at 0x241700 (0 English, 1
// Japanese, 2 Deutsch, 3 Francais, 4 Espanol, 5 Italiano, 6 British) kept in the low nibble of the system config's
// +8 ([[0x29F6D8]+0x58]+8). Each call first refreshes it through 0x1FDE0 from the build's region (0x979E0, which
// this US build hard codes to 1): region 0 (Japan) takes Japanese, region 2 (Europe) maps the dashboard language
// (XGetLanguage 0x1A8058) to German, French, Spanish, Italian or British, and region 1 (America) is English. At
// boot 0x26790 loads the language's text pack from the table at 0x2434D8 (common/usa.pak, ger.pak, fra.pak,
// esp.pak, ita.pak, bri.pak; the US disc carries all six); the menus use the _USA layouts for every language but
// Japanese, whose layouts and text are not on this disc. With a language chosen, 0x1FDE0 sets that index instead.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <cstdint>
#include <cstdlib>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace breakdown {

// settings.toml: language, an index of kLanguages; 0 English (US) as on this disc
uint32_t g_language = 0;

namespace {

constexpr uint32_t kSystem = 0x29F6D8;  // the system task; its config at +0x58, the language in +8 bits 0..3

// the choices: the game's index for each (Japanese is left out: not on the US disc)
constexpr uint32_t kGameIndex[] = {0, 6, 2, 3, 4, 5};

// the game's index, taken once at boot: the text pack is loaded then, so a change waits for the next start
uint32_t Chosen() {
    static const uint32_t index = [] {
#if !defined(BREAKDOWN_APP)
        if (const char* env = std::getenv("BD_LANG")) return uint32_t(std::atoi(env));  // harness: the game's index
#endif
        return g_language < sizeof kGameIndex / sizeof *kGameIndex ? kGameIndex[g_language] : 0u;
    }();
    return index;
}

}  // namespace
}  // namespace breakdown

// (0) -> al 1 once the config's language is set from the region
X86_EXTERN_FUNC(__imp__sub_0001FDE0);
X86_FUNC(sub_0001FDE0) {
    __imp__sub_0001FDE0(ctx, base);
    uint32_t want = breakdown::Chosen();
    uint32_t sys = kernel::R32(breakdown::kSystem);
    if (!want || !sys) return;
    uint32_t config = kernel::R32(sys + 0x58);
    uint32_t v = kernel::R32(config + 8);
    if ((v & 0xF) == want) return;
    kernel::W32(config + 8, (v & ~0xFu) | want);
    static int logged = 0;
    if (logged++ < 2) LOGR("breakdown: language %u set (the region gave %u)", want, v & 0xF);
    ctx.eax = (ctx.eax & ~0xFFu) | 1;
}
