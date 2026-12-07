// Faster play for Breakdown: 60, 120 or 144 fps at the game's normal speed.
//
// The main loop (0x18EAAF) waits until the vertical blank callback's count (0x434F90) reaches the frame interval at
// 0x434F60, then clears the count. Scripts set the interval through 0x21C50 (clamped to 1..4): 1 in menus, 2 in play,
// so play runs at 30 fps. The game's frame time is measured, not assumed: 0x11521 takes the RDTSC ticks since the
// last frame over the performance frequency, as seconds (at least one blank, at most a cap), into 0x29BD3C and, times
// the time scale, into 0x29BD38 and 0x434F68, which the simulation steps by (about 600 reads). With the interval at 1
// the game measures 1/60 s frames and steps by them.
//
// Above 60 (120 or 144 fps) the console's blank is too slow a clock, so play stops waiting for it. With an interval
// of 1 the game does not wait at the main loop but in BlockUntilVerticalBlank at the end of the frame (0x18EBEA); fast
// play sleeps out 1/fps since the last frame there instead, and in the main loop's wait when the game waits there.
// Menus keep the blank. The frame time has a floor of one blank: 0x11521 takes max(ticks, ticks a blank) * (1/60 s,
// 0x29BB60) / ticks a blank, where ticks a blank is 0x18E7B0 (the blank's length 0x434EF0, 1/59.94 s, times the
// 733 MHz clock 0x435148, both set at boot). Of its three calls, the two that make the floor get it scaled to half a
// frame at the chosen rate (one whole frame until 2026-12-07, see the hook), so a 1/120 s frame steps the game by
// 1/120 s, not 1/60. Everything that reads 0x29BB60 (about 15 places that scale per-frame amounts by the frame time
// over 1/60 s) then sees the right ratio.
//
// Harness (bettou, tests/look_around.txt, the right stick held right): 8.56 degrees a frame at 30 fps, 4.29 at 60 and
// 2.13 at 120, the same turn a second. At 120 the frames took 9 ms (median; the harness draws in software).
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <cstdint>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "core/log.h"
#include "core/precise_sleep.h"
#include "kernel/kernel.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"

#ifdef BREAKDOWN_APP
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "app/app.h"
#endif

namespace breakdown {

// settings.toml: frame_rate (0 30 fps as on the console, j's default; 1 60; 2 120; 3 144; 4 165; 5 240; 6 the
// display's own refresh rate); frame_rate_60, the older on/off for 60, moves into it at start (MigrateFrameRate)
bool g_frame_rate_60 = false;
uint32_t g_frame_rate = 0;
uint32_t g_test_fps = 0;  // a test run's "fps N": any rate, for checking (game_info.cpp)
extern const wchar_t* const kFrameRates[] = {L"30 fps (as on the Xbox)", L"60 fps", L"120 fps", L"144 fps",
                                             L"165 fps", L"240 fps", L"Display refresh rate", nullptr};
constexpr uint32_t kFrameRateCount = 7;
namespace {

constexpr uint32_t kInterval = 0x434F60;  // blanks a frame the main loop waits for
constexpr uint32_t kPlayBlanks = 2;       // what play asks for
uint32_t g_asked = 0;                     // the interval the game last asked for

// frames a second in play
uint32_t Fps() {
#if !defined(BREAKDOWN_APP)
    if (const char* env = std::getenv("BD_FPS")) return uint32_t(std::atoi(env));  // harness: 30, 60, 120, 144
    if (std::getenv("BD_FPS60")) return 60;
#endif
    if (g_test_fps) return g_test_fps;
    // breakdown-recomp patch (overnight audit, 2026-12-06): 165 and 240, and the display's own rate (measured by
    // the vertical blank thread, vblank.cpp; 60 until it is known, at most 360)
    constexpr uint32_t kRates[] = {30, 60, 120, 144, 165, 240};
    if (g_frame_rate == 6) {
#ifdef BREAKDOWN_APP
        double hz = app::DisplayHz();
        return hz >= 50 ? std::min<uint32_t>(uint32_t(hz + 0.5), 360) : 60;
#else
        return 60;
#endif
    }
    return kRates[g_frame_rate < 6 ? g_frame_rate : 0];
}

uint32_t Blanks(uint32_t asked) { return Fps() >= 60 && asked == kPlayBlanks ? 1 : asked; }

// play above the console's blank rate
bool Fast() { return g_asked == kPlayBlanks && Fps() > 60; }

}  // namespace

// the older frame_rate_60 = true becomes frame_rate 1 (60 fps), once
void MigrateFrameRate() {
    if (g_frame_rate_60 && g_frame_rate == 0) g_frame_rate = 1;
    if (g_frame_rate >= kFrameRateCount) g_frame_rate = 0;
    g_frame_rate_60 = false;
}

// the setting changed: in play, the interval follows now
void ApplyFrameRate() {
    if (g_asked == kPlayBlanks) kernel::W32(kInterval, Blanks(g_asked));
}

}  // namespace breakdown

// (blanks): the frame interval, 2 for play
X86_EXTERN_FUNC(__imp__sub_00021C50);
X86_FUNC(sub_00021C50) {
    uint32_t asked = kernel::R32(ctx.esp + 4);
    breakdown::g_asked = asked;
    kernel::W32(ctx.esp + 4, breakdown::Blanks(asked));
    static int logged = 0;
    if (logged++ < 4) LOGR("breakdown: frame interval %u blanks asked, %u set", asked, kernel::R32(ctx.esp + 4));
    __imp__sub_00021C50(ctx, base);
}

// The main loop's wait (0x18EAC4): "cmp [0x434F90], eax / jb" until the blank count reaches the interval. On the
// console a spin was free; recompiled it kept a whole core busy for the whole of play (menus wait in
// BlockUntilVerticalBlank instead). 0x19D180 is called just before it (from 0x18EAAA, return 0x18EAAF): its hook
// sleeps until the vertical blank callback has counted enough blanks, so the spin finds the count already there.
// The same test as the game's: wait when the interval is above esi or 0x434F48 holds 0x80000000.
namespace breakdown {
namespace {
constexpr uint32_t kBlankCount = 0x434F90;
constexpr uint32_t kSkipFlag = 0x434F48;
constexpr uint32_t kMainLoopReturn = 0x18EAAF;

// waits until 1/fps after the last frame's end (a late frame starts the next period from now)
void PaceFrame(uint32_t fps) {
    d3d::BlankWaitTimer timer;  // the title frame log counts this as waiting, not work
    using clock = std::chrono::steady_clock;
    static clock::time_point next{};
    auto period = std::chrono::nanoseconds(1000000000ull / std::max<uint32_t>(fps, 1));
    auto now = clock::now();
    next = next + period < now ? now : next + period;
    timing::SleepUntil(next);  // a high resolution timer, not 1 ms sleeps and a 2 ms spin (core/precise_sleep.h)
}
// The end of the frame (0x18EBEA, return 0x18EBEF): with an interval of 1 and 0x434F48 not 0x80000000, the game
// calls BlockUntilVerticalBlank where a longer interval waits at the main loop. Fast play paces there instead.
constexpr uint32_t kFrameEndReturn = 0x18EBEF;
bool FastBlankWait(uint32_t ret) {
    if (ret != kFrameEndReturn || !Fast()) return false;
    PaceFrame(Fps());
    return true;
}
[[maybe_unused]] const bool g_blank_wait_set = (d3d::g_blank_wait_hook = &FastBlankWait, true);
}  // namespace
}  // namespace breakdown

// () -> st0: ticks a blank. 0x11521 calls it three times; from 0x1153E and 0x1154D the value is the frame time's
// floor, which fast play lowers (see the top of this file)
// breakdown-recomp patch (overnight audit, 2026-12-07): to half a frame at its rate, not a whole one. Paced frames
// land a little either side of 1/fps (a late frame is followed by a shorter one, PaceFrame keeps the beat), and a
// floor of exactly one frame raised every short one to it while the long ones counted in full: the game clock ran
// ahead of the wall clock by 0.6% at 120 fps, 1.1% at 240 and 1.9% at 360 (pose_log; at 360 a third of the sampled
// frame times sat on the floor, 2.78 ms). Half a frame leaves those frames as measured, so the steps add up to the
// time that passed (0.999 at 120, 144, 240 and 360 after the change, turn and walk speeds unchanged), and still keeps
// a step from going near zero.
X86_EXTERN_FUNC(__imp__sub_0018E7B0);
X86_FUNC(sub_0018E7B0) {
    uint32_t ret = kernel::R32(ctx.esp);
    __imp__sub_0018E7B0(ctx, base);
    if ((ret == 0x1153E || ret == 0x1154D) && breakdown::Fast()) {
        float blank = 0;  // seconds, 1/59.94
        uint32_t u = kernel::R32(0x434EF0);
        std::memcpy(&blank, &u, 4);
        if (blank > 0) ctx.st[ctx.top & 7] *= 0.5 / (blank * breakdown::Fps());
    }
}

// breakdown-recomp patch (overnight audit, 2026-12-06): test option "pose_log MS" logs the hero's position and view
// every MS milliseconds of GAME time (the sum of the frame steps at 0x29BD38 the simulation moves by), with the wall
// time and frame, so runs at 30, 60, 120 and 144 fps can be compared: walking speed and turn rate a game second
// must match whatever the frame rate.
namespace breakdown {
bool PlayerPose(float pos[3], float& yaw, float& pitch);  // mouse_look.cpp
void WatchAbsFrame();                                     // mouse_look.cpp
namespace {
void PoseLog() {
    WatchAbsFrame();
#ifdef BREAKDOWN_APP
    static const double every = app::Testing() ? std::atof(app::TestOption("pose_log").c_str()) / 1000.0 : 0;
    if (every <= 0) return;
    static double game = 0, next = 0;
    static uint64_t frames = 0;
    static const auto start = std::chrono::steady_clock::now();
    float dt = 0;
    uint32_t u = kernel::R32(0x29BD38);
    std::memcpy(&dt, &u, 4);
    frames++;
    if (!(dt > 0 && dt < 1)) return;
    game += dt;
    if (game < next) return;
    next = game + every;
    float pos[3], yaw = 0, pitch = 0;
    double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (PlayerPose(pos, yaw, pitch))
        LOGR("pose: game %.3f s, wall %.3f s, frame %llu, dt %.5f, at %.3f %.3f %.3f, yaw %.3f, pitch %.3f", game, wall,
             (unsigned long long)frames, dt, pos[0], pos[1], pos[2], yaw, pitch);
    else
        LOGR("pose: game %.3f s, wall %.3f s, frame %llu, dt %.5f, no hero", game, wall, (unsigned long long)frames, dt);
#endif
}
}  // namespace
}  // namespace breakdown

X86_EXTERN_FUNC(__imp__sub_0019D180);
X86_FUNC(sub_0019D180) {
    const bool main_loop = kernel::R32(ctx.esp) == breakdown::kMainLoopReturn;
    __imp__sub_0019D180(ctx, base);
    if (!main_loop) return;
    breakdown::PoseLog();
#ifdef BREAKDOWN_APP
    app::SetTitleFps(breakdown::Fast() ? breakdown::Fps() : 0);  // the F1 frame-rate limit (60 by default) must not hold it
#endif
    uint32_t interval = kernel::R32(breakdown::kInterval);
    if (!(interval > ctx.esi || kernel::R32(breakdown::kSkipFlag) == 0x80000000u)) return;
    if (breakdown::Fast()) {  // sleep out the frame, then let the game's check of the blank count pass
        breakdown::PaceFrame(breakdown::Fps());
        if (kernel::R32(breakdown::kBlankCount) < interval) kernel::W32(breakdown::kBlankCount, interval);
        return;
    }
    // read the blanks done before the count: a callback that lands in between ends the wait at once
    for (int guard = 0; guard < 16; guard++) {
        uint64_t seen = d3d::BlanksDone();
        if (kernel::R32(breakdown::kBlankCount) >= kernel::R32(breakdown::kInterval)) return;
        if (!d3d::WaitBlankDone(seen, 50)) return;  // no blank thread, or no blank for 50 ms: the game's spin decides
    }
}
