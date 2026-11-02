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
#include "xdk/hle.h"

#ifdef _WIN32
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {

// settings.toml: frame_rate_60
bool g_frame_rate_60 = true;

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
        if (ImGui::Checkbox("60 fps", &g_frame_rate_60)) {
            ApplyFrameRate();
            app::Save();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("The game runs at 30 fps on the console. It times every frame, so at 60 fps it still plays "
                           "at the same speed.");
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
