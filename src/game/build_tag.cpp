// The build number on the title screen: small spaced capitals in the bottom right corner of the game's picture, in the
// icon's red and faint, so a screenshot or bug report says which build it came from.
//
// It shows while the title waits for START (0x11CC70) or the main menu waits for a choice (0x11C4C0), the two idle
// functions menu_mouse.cpp hooks: they run once a frame on those screens only, not while a movie plays (the intro,
// the title's idle replay), a game loads or another menu is up. Each run stamps the time; the tag is drawn while the
// last stamp is under a quarter second old, which also covers the few frames a screen change animates between them.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

#include "core/log.h"

#ifdef BREAKDOWN_APP
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {

namespace {

std::atomic<int64_t> g_title_seen{-1000000};  // steady clock ms the title or main menu last ran (game thread)

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

// game thread (menu_mouse.cpp): the title or the main menu ran this frame
void SpeedrunTitle();  // speedrun_timer.cpp: a run still going at the title was given up
void TitleShown() {
    g_title_seen.store(NowMs(), std::memory_order_relaxed);
    SpeedrunTitle();
}

#ifdef BREAKDOWN_APP
// GameInfo::ui, each frame inside the ImGui frame
void DrawPromptCaps();  // prompt_icons.cpp
void DrawPhotoMode();   // photo_mode.cpp

void DrawSpeedrunTimer();  // speedrun_timer.cpp
void DrawCentreDot();      // camera_comfort.cpp: F1 > Display > Centre dot
bool DrawModernCombat();   // modern_combat.cpp: the crosshair, true when drawn (then it stands in for the centre dot)

void DrawBuildTag(double) {
    if (!DrawModernCombat()) DrawCentreDot();
    DrawSpeedrunTimer();
    DrawPhotoMode();
    DrawPromptCaps();  // breakdown-recomp patch (GitHub issue #4): on Linux too, now the icons are drawn without GDI
    static bool shown = false;
    bool show = NowMs() - g_title_seen.load(std::memory_order_relaxed) < 250 && !app::MenuOpen() &&
                app::kGame.version && *app::kGame.version;
    if (show != shown) {
        shown = show;
        LOGR("breakdown: build tag %s", show ? "shown" : "hidden");
    }
    if (!show) return;

    std::string text = "BUILD  ";
    for (const wchar_t* p = app::kGame.version; *p; p++)
        text += *p >= L'a' && *p <= L'z' ? char(*p - L'a' + 'A') : *p < 0x80 ? char(*p) : '?';

    // the picture as it is shown: centred in the window in its shape (0 fills the window)
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x, h = io.DisplaySize.y, aspect = app::PictureAspect();
    float pw = aspect > 0 ? std::min(w, h * aspect) : w, ph = aspect > 0 ? pw / aspect : h;
    float right = (w + pw) / 2, bottom = (h + ph) / 2;

    ImFont* font = ImGui::GetFont();
    float size = std::max(11.0f, std::round(ph * 0.019f)), gap = size * 0.16f, margin = ph * 0.03f;
    float width = 0;
    for (const char* c = text.c_str(); *c; c++) width += font->CalcTextSizeA(size, 1e9f, 0, c, c + 1).x + gap;
    width -= gap;
    // j, 2026-11-17: in the bottom left corner
    float left = (w - pw) / 2;
    (void)right;
    (void)width;
    float x = std::floor(left + margin), y = std::floor(bottom - margin - size);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImU32 col = IM_COL32(196, 30, 38, 150);  // the F1 menu's red (overlay.cpp), faint
    for (const char* c = text.c_str(); *c; c++) {
        dl->AddText(font, size, ImVec2(x, y), col, c, c + 1);
        x += font->CalcTextSizeA(size, 1e9f, 0, c, c + 1).x + gap;
    }
}
#else
void DrawBuildTag(double) {}  // the Linux harness has no ImGui frame
#endif

}  // namespace breakdown
