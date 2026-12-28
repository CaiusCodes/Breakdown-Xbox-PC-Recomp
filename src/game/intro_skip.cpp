// Skip the intro videos: the setup's and the F1 menu's option that starts the game at the title screen.
//
// At boot the start task (0x26630, its step in +0x38) plays romdata/movie/namcologo.xmv, the warning screen on some
// languages (0x1FE80), dolby.xmv, then the title task plays the opening movie (opening_b, or opening_b51 and the
// others of the table at 0x2435B8 for 5.1 sound) before the title. Each goes through 0x11B30 (name, flags, -1), which
// starts the movie and returns 1, or 0 while another still plays; the tasks then wait until 0x11660 says none plays.
// With the option on, those names answer 1 without starting anything, so each task moves straight on. The opening
// movie is skipped only the first time it would play after starting the game; later (the title screen's idle
// replay) it plays as usual.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace breakdown {

void SpeedrunMovie(const char* name);  // speedrun_timer.cpp
bool LevelSelectChosen();               // level_select.cpp

// settings.toml: skip_intro; off by default
bool g_skip_intro = false;
// a level select start's credits were not played: the title task's next look at the movie's frame (0x11680) is told
// it is past the first frames, so it goes on to load the area
bool g_credits_not_played = false;

namespace {

bool On() {
#if !defined(BREAKDOWN_APP)
    static const bool env = std::getenv("BD_SKIP_INTRO") != nullptr;  // harness
    return env || g_skip_intro;
#else
    return g_skip_intro;
#endif
}

// the movie's name, as the tasks pass it (no folder or extension)
bool Logo(const char* n) { return !std::strcmp(n, "namcologo") || !std::strcmp(n, "dolby") || !std::strcmp(n, "warning"); }
bool Opening(const char* n) { return !std::strncmp(n, "opening_b", 9); }

}  // namespace
}  // namespace breakdown

// (name, flags, -1) -> al 1 once the movie has started
X86_EXTERN_FUNC(__imp__sub_00011B30);
X86_FUNC(sub_00011B30) {
    static bool opening_done = false;
    uint32_t name_va = kernel::R32(ctx.esp + 4);
    const char* name = name_va ? static_cast<const char*>(kernel::HostPtr(name_va)) : "";
    bool opening = breakdown::Opening(name);
    bool skip = breakdown::On() && (breakdown::Logo(name) || (opening && !opening_done));
    if (opening) opening_done = true;
    // breakdown-recomp patch (bug hunt 2026-12-28): a level select start goes straight to its area: New Game's
    // credits are not played (the speedrun timer still starts, as when they play)
    if (!std::strncmp(name, "opening_credit", 14) && breakdown::LevelSelectChosen()) {
        LOGR("breakdown: level select: %s not played", name);
        breakdown::g_credits_not_played = true;
        breakdown::SpeedrunMovie(name);
        kernel::Return(ctx, 1, 0);
        return;
    }
    if (skip) {
        LOGR("breakdown: skip intro: %s not played", name);
        kernel::Return(ctx, 1, 0);
        return;
    }
    __imp__sub_00011B30(ctx, base);
    // which movie played when, for logs and tests (park2's opening plays kyojin_miira over the running scene)
    if ((ctx.eax & 0xFF) == 1) {
        LOGR("breakdown: movie %s", name);
        breakdown::SpeedrunMovie(name);  // speedrun_timer.cpp: New Game's credits start a run
    }
}

// () -> eax the playing movie's frame, or -1 with none. New Game (the title task's state 0x13, 0x1C5B3) waits for the
// credits to pass frame 5 before it loads the area while they play; with them not played (above) it would wait for
// ever on a black screen, so that one look answers 6.
X86_EXTERN_FUNC(__imp__sub_00011680);
X86_FUNC(sub_00011680) {
    __imp__sub_00011680(ctx, base);
    if (breakdown::g_credits_not_played && int32_t(ctx.eax) < 0) {
        breakdown::g_credits_not_played = false;
        ctx.eax = 6;
    }
}
