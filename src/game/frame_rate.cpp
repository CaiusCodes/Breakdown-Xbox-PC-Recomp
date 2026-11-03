// 60 fps play for Breakdown.
//
// The main loop (0x18EAAF) waits until the vertical blank callback's count (0x434F90) reaches the frame interval at
// 0x434F60, then clears the count. Scripts set the interval through 0x21C50 (clamped to 1..4): 1 in menus, 2 in play,
// so play runs at 30 fps. The game's frame time is measured, not assumed: 0x11521 takes the RDTSC ticks since the
// last frame over the performance frequency, as seconds (at least one blank, at most a cap), into 0x29BD3C and, times
// the time scale, into 0x29BD38 and 0x434F68, which the simulation steps by (about 600 reads). With the interval at 1
// the game measures 1/60 s frames and steps by them. Harness: holding the right stick turned 4.22 degrees a frame at
// 30 fps and 2.11 at 60, the same 60 degrees in the same half second.
#include <cstdint>
#include <cstdlib>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"

#ifdef _WIN32
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {

// settings.toml: frame_rate_60; off by default, 30 fps as on the console (j's choice)
bool g_frame_rate_60 = false;
extern bool g_completion_100;  // src/game/unlocks.cpp
extern bool g_skip_intro;      // src/game/intro_skip.cpp
extern bool g_hud_edges;       // src/game/widescreen.cpp
extern bool g_infinite_health;  // src/game/cheats.cpp
extern uint32_t g_language;     // src/game/language.cpp

void MouseMenu();

namespace {

constexpr uint32_t kInterval = 0x434F60;  // blanks a frame the main loop waits for
constexpr uint32_t kPlayBlanks = 2;       // what play asks for
uint32_t g_asked = 0;                     // the interval the game last asked for

bool Want60() {
#if !defined(_WIN32)
    static const bool env = std::getenv("BD_FPS60") != nullptr;  // harness
    return env;
#else
    return g_frame_rate_60;
#endif
}

uint32_t Blanks(uint32_t asked) { return Want60() && asked == kPlayBlanks ? 1 : asked; }

}  // namespace

// the setting changed: in play, the interval follows now
void ApplyFrameRate() {
    if (g_asked == kPlayBlanks) kernel::W32(kInterval, Blanks(g_asked));
}

// the F1 menu's game sections
void GameMenu() {
#ifdef _WIN32
    if (ImGui::CollapsingHeader("Gameplay", ImGuiTreeNodeFlags_DefaultOpen)) {
        const char* rates[] = {"30 fps (as on the Xbox)", "60 fps"};
        int rate = g_frame_rate_60 ? 1 : 0;
        if (ImGui::Combo("Game frame rate", &rate, rates, 2)) {
            g_frame_rate_60 = rate == 1;
            ApplyFrameRate();
            app::Save();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("The game runs at 30 fps on the console. It times every frame, so at 60 fps it still plays "
                           "at the same speed, only smoother.");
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
}  // namespace
}  // namespace breakdown

X86_EXTERN_FUNC(__imp__sub_0019D180);
X86_FUNC(sub_0019D180) {
    const bool main_loop = kernel::R32(ctx.esp) == breakdown::kMainLoopReturn;
    __imp__sub_0019D180(ctx, base);
    if (!main_loop) return;
    uint32_t interval = kernel::R32(breakdown::kInterval);
    if (!(interval > ctx.esi || kernel::R32(breakdown::kSkipFlag) == 0x80000000u)) return;
    // read the blanks done before the count: a callback that lands in between ends the wait at once
    for (int guard = 0; guard < 16; guard++) {
        uint64_t seen = d3d::BlanksDone();
        if (kernel::R32(breakdown::kBlankCount) >= kernel::R32(breakdown::kInterval)) return;
        if (!d3d::WaitBlankDone(seen, 50)) return;  // no blank thread, or no blank for 50 ms: the game's spin decides
    }
}
