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
// 733 MHz clock 0x435148, both set at boot). Of its three calls, the two that make the floor get it scaled to one
// frame at the chosen rate, so a 1/120 s frame steps the game by 1/120 s, not 1/60. Everything that reads 0x29BB60
// (about 15 places that scale per-frame amounts by the frame time over 1/60 s) then sees the right ratio.
//
// Harness (bettou, tests/look_around.txt, the right stick held right): 8.56 degrees a frame at 30 fps, 4.29 at 60 and
// 2.13 at 120, the same turn a second. At 120 the frames took 9 ms (median; the harness draws in software).
#include <cstdint>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {

// settings.toml: frame_rate (0 30 fps as on the console, j's default; 1 60; 2 120; 3 144); frame_rate_60, the older
// on/off for 60, moves into it at start (MigrateFrameRate)
bool g_frame_rate_60 = false;
uint32_t g_frame_rate = 0;
extern const wchar_t* const kFrameRates[] = {L"30 fps (as on the Xbox)", L"60 fps", L"120 fps", L"144 fps", nullptr};
extern bool g_completion_100;  // src/game/unlocks.cpp
void ShadowMenu();             // src/game/shadow_detail.cpp
extern bool g_skip_intro;      // src/game/intro_skip.cpp
extern bool g_hud_edges;       // src/game/widescreen.cpp
extern bool g_infinite_health;  // src/game/cheats.cpp
extern uint32_t g_language;     // src/game/language.cpp

void MouseMenu();

namespace {

constexpr uint32_t kInterval = 0x434F60;  // blanks a frame the main loop waits for
constexpr uint32_t kPlayBlanks = 2;       // what play asks for
uint32_t g_asked = 0;                     // the interval the game last asked for

// frames a second in play
uint32_t Fps() {
#if !defined(_WIN32)
    if (const char* env = std::getenv("BD_FPS")) return uint32_t(std::atoi(env));  // harness: 30, 60, 120, 144
    if (std::getenv("BD_FPS60")) return 60;
#endif
    constexpr uint32_t kRates[] = {30, 60, 120, 144};
    return kRates[g_frame_rate < 4 ? g_frame_rate : 0];
}

uint32_t Blanks(uint32_t asked) { return Fps() >= 60 && asked == kPlayBlanks ? 1 : asked; }

// play above the console's blank rate
bool Fast() { return g_asked == kPlayBlanks && Fps() > 60; }

}  // namespace

// the older frame_rate_60 = true becomes frame_rate 1 (60 fps), once
void MigrateFrameRate() {
    if (g_frame_rate_60 && g_frame_rate == 0) g_frame_rate = 1;
    g_frame_rate_60 = false;
}

// the setting changed: in play, the interval follows now
void ApplyFrameRate() {
    if (g_asked == kPlayBlanks) kernel::W32(kInterval, Blanks(g_asked));
}

// the F1 menu's game sections
void GameMenu() {
#ifdef _WIN32
    if (ImGui::CollapsingHeader("Gameplay", ImGuiTreeNodeFlags_DefaultOpen)) {
        const char* rates[] = {"30 fps (as on the Xbox)", "60 fps", "120 fps", "144 fps"};
        int rate = g_frame_rate < 4 ? int(g_frame_rate) : 0;
        if (ImGui::Combo("Game frame rate", &rate, rates, 4)) {
            g_frame_rate = uint32_t(rate);
            ApplyFrameRate();
            app::Save();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("The game runs at 30 fps on the console. It times every frame, so faster rates still play "
                           "at the same speed, only smoother. 120 and 144 need a display that fast (with V-Sync on, "
                           "the display's refresh rate is the limit); menus stay at 60.");
        ImGui::PopStyleColor();
        if (ImGui::Checkbox("HUD at the screen edges", &g_hud_edges)) app::Save();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("In widescreen the health bar and gauges sit at the sides of the display, as far in as on "
                           "a 4:3 TV. Off keeps the whole HUD in the 4:3 picture in the middle. Subtitles and menus "
                           "always stay in the middle.");
        ImGui::PopStyleColor();
        if (ImGui::Checkbox("100% game completion", &g_completion_100)) app::Save();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Extras opens as after finishing the story: every gallery picture, every sound room track "
                           "and the bonus. Your saves are not changed; off shows your own progress again.");
        ImGui::PopStyleColor();
        if (ImGui::Checkbox("Skip the intro videos", &g_skip_intro)) app::Save();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("From the next start: straight to the title screen, without the Namco and Dolby logos or the "
                           "opening movie.");
        ImGui::PopStyleColor();
        const char* languages[] = {"English (US)", "English (UK)", "Deutsch", "Fran\xc3\xa7" "ais", "Espa\xc3\xb1" "ol",
                                   "Italiano"};
        int language = g_language < 6 ? int(g_language) : 0;
        if (ImGui::Combo("Language", &language, languages, 6)) {
            g_language = uint32_t(language);
            app::Save();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Subtitles and menu text, from the next start. The voices stay English, and menu titles drawn "
                           "as pictures stay English too.");
        ImGui::PopStyleColor();
    }
    if (ImGui::CollapsingHeader("Graphics", ImGuiTreeNodeFlags_DefaultOpen)) ShadowMenu();
    if (ImGui::CollapsingHeader("Cheats")) {
        if (ImGui::Checkbox("Infinite health", &g_infinite_health)) app::Save();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Hits never lower your health; it stays where it is now. Healing and the enemies work as "
                           "usual. Takes effect at once.");
        ImGui::PopStyleColor();
    }
#endif
    MouseMenu();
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
    using clock = std::chrono::steady_clock;
    static clock::time_point next{};
    auto period = std::chrono::nanoseconds(1000000000ull / std::max<uint32_t>(fps, 1));
    auto now = clock::now();
    next = next + period < now ? now : next + period;
#ifdef _WIN32
    while (clock::now() + std::chrono::milliseconds(2) < next) Sleep(1);  // 1 ms timer resolution (main.cpp)
    while (clock::now() < next) std::this_thread::yield();
#else
    std::this_thread::sleep_until(next);
#endif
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
// floor, which fast play lowers to one frame at its rate (see the top of this file)
X86_EXTERN_FUNC(__imp__sub_0018E7B0);
X86_FUNC(sub_0018E7B0) {
    uint32_t ret = kernel::R32(ctx.esp);
    __imp__sub_0018E7B0(ctx, base);
    if ((ret == 0x1153E || ret == 0x1154D) && breakdown::Fast()) {
        float blank = 0;  // seconds, 1/59.94
        uint32_t u = kernel::R32(0x434EF0);
        std::memcpy(&blank, &u, 4);
        if (blank > 0) ctx.st[ctx.top & 7] *= 1.0 / (blank * breakdown::Fps());
    }
}

X86_EXTERN_FUNC(__imp__sub_0019D180);
X86_FUNC(sub_0019D180) {
    const bool main_loop = kernel::R32(ctx.esp) == breakdown::kMainLoopReturn;
    __imp__sub_0019D180(ctx, base);
    if (!main_loop) return;
#ifdef _WIN32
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
