// Breakdown's rows in the F1 settings menu (the runtime's overlay.cpp draws the window, its pages and the runtime's
// own rows; app::Row and app::Hint lay out a row and its description).
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "app/app.h"
#ifdef _WIN32
#include <imgui.h>
#endif

namespace breakdown {

extern uint32_t g_frame_rate;   // src/game/frame_rate.cpp
void ApplyFrameRate();
extern bool g_completion_100;   // src/game/unlocks.cpp
extern bool g_skip_intro;       // src/game/intro_skip.cpp
extern bool g_hud_edges;        // src/game/widescreen.cpp
extern bool g_infinite_health;  // src/game/cheats.cpp
extern uint32_t g_language;     // src/game/language.cpp
extern bool g_mouse_look;       // src/game/mouse_look.cpp
extern uint32_t g_mouse_sensitivity;
extern bool g_mouse_invert_y;
void BindingsMenu();            // src/common/keyboard_pad.cpp

#ifdef _WIN32
namespace {

bool Combo(const char* label, uint32_t& value, const char* const* names, int count, const char* hint) {
    app::Row(label);
    ImGui::PushID(label);
    int v = value < uint32_t(count) ? int(value) : 0;
    bool changed = ImGui::Combo("##v", &v, names, count);
    if (changed) value = uint32_t(v);
    ImGui::PopID();
    app::Hint(hint);
    return changed;
}

bool Check(const char* label, bool& value, const char* hint) {
    app::Row(label);
    ImGui::PushID(label);
    bool changed = ImGui::Checkbox("##v", &value);
    ImGui::PopID();
    app::Hint(hint);
    return changed;
}

}  // namespace
#endif

void GameMenu(app::MenuTab tab) {
#ifdef _WIN32
    switch (tab) {
    case app::MenuTab::Display: {
        const char* rates[] = {"30 fps (original)", "60 fps", "120 fps", "144 fps"};
        if (Combo("Game frame rate", g_frame_rate, rates, 4,
                  "The Xbox runs the game at 30 fps. It times every frame, so faster rates play at the same speed, "
                  "only smoother. 120 and 144 need a display that fast; menus stay at 60.")) {
            ApplyFrameRate();
            app::Save();
        }
        if (Check("HUD at the screen edges", g_hud_edges,
                  "In widescreen the health bar and gauges sit at the sides of the display. Off keeps the whole HUD "
                  "in the 4:3 picture in the middle."))
            app::Save();
        break;
    }
    case app::MenuTab::Game: {
        const char* languages[] = {"English (US)", "English (UK)", "Deutsch", "Fran\xc3\xa7" "ais",
                                   "Espa\xc3\xb1" "ol", "Italiano"};
        if (Combo("Language", g_language, languages, 6,
                  "Subtitles and menu text, from the next start. The voices stay English, as do menu titles drawn "
                  "as pictures."))
            app::Save();
        if (Check("Skip the intro videos", g_skip_intro,
                  "From the next start: straight to the title screen, without the logos or the opening movie."))
            app::Save();
        if (Check("100% game completion", g_completion_100,
                  "Extras opens as after finishing the story: every gallery picture, sound room track and the bonus. "
                  "Your saves are not changed."))
            app::Save();
        app::Heading("Cheats");
        if (Check("Infinite health", g_infinite_health,
                  "Hits never lower your health. Healing and the enemies work as usual. Takes effect at once."))
            app::Save();
        break;
    }
    case app::MenuTab::Controls: {
        bool changed = Check("Mouse look", g_mouse_look,
                             "The mouse turns the view through the game's right stick, finer than a pad allows. The "
                             "cursor is held while the game is in front.");
        app::Row("Mouse sensitivity");
        int sens = int(g_mouse_sensitivity);
        if (ImGui::SliderInt("##sens", &sens, 10, 400, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            g_mouse_sensitivity = uint32_t(sens);
            changed = true;
        }
        app::Hint("How far the view turns for a move of the mouse.");
        changed |= Check("Invert mouse Y", g_mouse_invert_y,
                         "Mouse forward looks down. Up and down move in the game's own steps.");
        if (changed) app::Save();
        BindingsMenu();
        break;
    }
    default:
        break;
    }
#else
    (void)tab;
#endif
}

}  // namespace breakdown
