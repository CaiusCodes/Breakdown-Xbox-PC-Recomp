// Breakdown's rows in the F1 settings menu (the runtime's overlay.cpp draws the window, its pages and the runtime's
// own rows; app::Row and app::Hint lay out a row and its description).
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "app/app.h"
#include "core/diag.h"
#include "core/log.h"
#include <filesystem>
#include "gpu/widescreen.h"
#ifdef BREAKDOWN_APP
#include <imgui.h>
#endif

namespace breakdown {

extern uint32_t g_frame_rate;   // src/game/frame_rate.cpp
void ApplyFrameRate();
extern bool g_completion_100;   // src/game/unlocks.cpp
extern bool g_skip_intro;       // src/game/intro_skip.cpp
extern bool g_hud_edges;        // src/game/widescreen.cpp
extern bool g_hide_black_bars;  // src/game/widescreen.cpp
extern bool g_ghost_image;      // src/game/ghost_image.cpp
extern bool g_gun_smoke;        // src/game/gun_smoke.cpp
extern uint32_t g_field_of_view;  // src/game/widescreen.cpp
extern uint32_t g_head_bob;       // src/game/camera_comfort.cpp
extern uint32_t g_combat_camera;
extern uint32_t g_interaction_camera;
extern uint32_t g_camera_shake;
extern uint32_t g_lock_on_turn;
extern bool g_centre_dot;
extern bool g_fov_close_ups;  // src/game/widescreen.cpp
extern bool g_infinite_health;  // src/game/cheats.cpp
extern bool g_no_clip;          // src/game/cheats.cpp
extern bool g_all_key_items;    // src/game/cheats.cpp
extern bool g_unlimited_ammo;   // src/game/cheats.cpp
extern bool g_infinite_energy;  // src/game/cheats.cpp
extern uint32_t g_language;     // src/game/language.cpp
extern bool g_mouse_look;       // src/game/mouse_look.cpp
extern uint32_t g_mouse_sensitivity;
extern bool g_mouse_invert_y;
extern bool g_crouch_keeps_view;
extern bool g_matching_punches;  // src/common/keyboard_pad.cpp
extern bool g_modern_combat;     // src/game/modern_combat.cpp
extern uint32_t g_aim_assist;
extern bool g_lock_hold;
extern bool g_crosshair;
extern bool g_iron_sights;  // iron_sights.cpp
void BindingsMenu();            // src/common/keyboard_pad.cpp
extern std::string g_start_area;  // src/game/level_select.cpp
extern std::string g_start_spot;
extern std::string g_start_checkpoint;  // src/game/checkpoint_select.cpp
std::vector<std::pair<std::string, std::string>> KeptCheckpoints();
void SpeedrunPage();  // src/game/speedrun_timer.cpp: F1 > Speedrun

#ifdef BREAKDOWN_APP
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
    bool changed = app::Toggle("##v", value);
    ImGui::PopID();
    app::Hint(hint);
    return changed;
}

// a shortcut's keys in muted text, as a row a controller can select too, so its description shows (j, 2026-12-27)
void Shortcut(const char* label, const char* keys, const char* hint) {
    app::Row(label);
    ImGui::PushID(label);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
    ImGui::AlignTextToFramePadding();
    ImGui::Selectable(keys, false, ImGuiSelectableFlags_None, ImVec2(0, ImGui::GetFrameHeight()));
    ImGui::PopStyleColor(3);
    ImGui::PopID();
    app::Hint(hint);
}

}  // namespace
#endif

void GameMenu(app::MenuTab tab) {
#ifdef BREAKDOWN_APP
    // breakdown-recomp patch (j, 2026-12-27: "make the F1 menu easier to navigate"): seven pages, each in headed
    // groups: Display (Screen, Frame rate, Picture), Graphics (Image quality, Effects), Textures, Camera (View,
    // Comfort), Gameplay (General, Combat, Level select, Cheats), Controls (Mouse, Prompts, Bindings, Shortcuts and
    // bug reports), Speedrun
    switch (tab) {
    case app::MenuTab::Display: {  // its Frame rate group (the runtime's Screen rows come first)
        const char* rates[] = {"30 fps (original)", "60 fps", "120 fps", "144 fps", "165 fps", "240 fps",
                               "Display refresh rate"};
        if (Combo("Frame rate", g_frame_rate, rates, 7,
                  "The game runs at its normal speed at any of these, only smoother. Above 60 needs a display that "
                  "fast (Display refresh rate follows yours, up to 360). Menus stay at 60.")) {
            ApplyFrameRate();
            app::Save();
        }
        break;
    }
    case app::MenuTab::DisplayPicture: {  // after the runtime's Aspect ratio
        // breakdown-recomp patch (j, 2026-11-26): the game's black lines above and below its picture
        uint32_t bars = g_hide_black_bars ? 1 : 0;
        const char* bar_modes[] = {"Shown (original)", "Hidden"};
        if (Combo("Black bars", bars, bar_modes, 2,
                  "The thin black bars the game draws above and below its picture. Hidden: the picture fills the "
                  "screen's height; with a wide aspect ratio the view is a little less wide, so nothing is stretched.")) {
            g_hide_black_bars = bars == 1;
            LOGR("settings menu: black bars %s", g_hide_black_bars ? "hidden" : "shown");
            app::Save();
        }
        uint32_t hud = g_hud_edges ? 0 : 1;
        const char* places[] = {"Screen edges", "Centered (4:3)"};
        if (Combo("HUD position", hud, places, 2,
                  "With a wide aspect ratio: the health bar and gauges at the screen's edges, or in the 4:3 middle as "
                  "on the Xbox.")) {
            g_hud_edges = hud == 0;
            app::Save();
        }
        // breakdown-recomp patch (overnight audit, 2026-12-06): j's wishlist; on Display since 2026-12-27
        app::Row("Brightness");
        if (app::Slider("##bright", gpu::wide::g_brightness, 50, 200, "%d%%")) app::Save();
        app::Hint("Lifts or lowers the darker parts of the picture without washing out the brightest: 100% is the "
                  "original. The game itself is dark in places, as on the Xbox.");
        break;
    }
    case app::MenuTab::Graphics: {
        app::Heading("Effects");
        // breakdown-recomp patch (j, 2026-11-16: does the game blur?): the game's glow (bloom), which softens bright
        // edges; on the Graphics page with the other picture settings (j, 2026-11-17: "did we have a bloom off
        // setting?")
        if (Check("Glow (bloom)", gpu::wide::g_glow,
                  "The game's bloom: bright lights and edges bleed softly into what is around them, as on the Xbox. "
                  "Off for a sharper picture."))
            app::Save();
        // breakdown-recomp patch (j, 2026-11-17: flips look smeared): the game's motion blur, the last frame laid
        // over the new one while flipping, falling and the like
        if (gpu::wide::g_glow) {  // breakdown-recomp patch (overnight audit): how strong, j's wishlist
            app::Row("Glow strength");
            if (app::Slider("##glowk", gpu::wide::g_glow_strength, 10, 200, "%d%%")) app::Save();
            app::Hint("How much light the glow adds: 100% is the game's own.");
            // breakdown-recomp patch (j, 2026-12-07: "smoother glows"): the glow buffers as fine as the picture
            if (Check("Smooth glow", gpu::wide::g_smooth_glow,
                      "Draws the glow as finely as the rest of the picture, so halos are smooth instead of blocky. "
                      "Off is the Xbox's coarser glow."))
                app::Save();
        }
        // breakdown-recomp patch (j, 2026-12-07: a double image with motion blur and glow off): the game's glow filter
        if (Check("Ghost image", g_ghost_image,
                  "The game's soft second copy of the picture: bright edges get a faint, slightly offset double in "
                  "many scenes, as on the Xbox. Off for a sharper picture."))
            app::Save();
        if (Check("Motion blur", gpu::wide::g_motion_blur,
                  "The game's motion blur: during flips, falls and fast moves the last frame shows through the new "
                  "one, as on the Xbox. Off for a clear picture all the time, also through the screen blur and zoom "
                  "blur when Derrick is drugged."))
            app::Save();
        // breakdown-recomp patch (j, 2026-12-08: a player didn't like "the blur when shooting a gun")
        if (Check("Gun smoke", g_gun_smoke,
                  "The puff of smoke each of your shots leaves in front of the view, which blurs the middle of the "
                  "picture for a moment, as on the Xbox. Off for a clear view while shooting; the muzzle flash stays."))
            app::Save();
        break;
    }
    // breakdown-recomp patch (j, 2026-12-27): the view and the camera comfort rows on a page of their own
    case app::MenuTab::Camera: {
        app::Heading("View");
        // breakdown-recomp patch (overnight audit, 2026-12-06): field of view, j's wishlist
        {
            uint32_t fov = g_field_of_view < 65 ? 65 : g_field_of_view;
            app::Row("Field of view");
            if (app::Slider("##fov", fov, 65, 110, fov == 65 ? "65 (original)" : "%d")) {
                g_field_of_view = fov <= 65 ? 0 : fov;
                app::Save();
            }
            app::Hint("How wide the view is, in play and in cutscenes, in degrees across a 4:3 picture (wider "
                      "screens see more at the sides on top). 65 is the original.");
        }
        // breakdown-recomp patch (j, 2026-12-20): punches keep the wider view; close-ups (eating, the phone, using
        // things) go back to the game's 65 unless this is off (widescreen.cpp FovFactor)
        if (g_field_of_view > 65 &&
            Check("Game's view in close-ups", g_fov_close_ups,
                  "With a wider field of view: eating, drinking, the phone and other close-ups of Derrick's hands go "
                  "back to the game's own 65 degrees, so his arms look right. Off keeps your field of view there too. "
                  "Punches and kicks always keep your field of view."))
            app::Save();
        if (Check("Keep view when crouching", g_crouch_keeps_view,
                  "Crouching and standing up leave the view where you were looking. Off: the original's 20 degree "
                  "tilt down while crouched."))
            app::Save();
        // breakdown-recomp patch (j, 2026-12-16: camera comfort and motion sickness): steadier views, each at the
        // game's own unless changed (src/game/camera_comfort.cpp)
        app::Heading("Comfort");
        {
            app::Row("Head bob");
            if (app::Slider("##bob", g_head_bob, 0, 100, g_head_bob >= 100 ? "100%% (original)" : "%d%%")) app::Save();
            app::Hint("How much the view bobs with each step when walking and running: 100% is the original, 0% "
                      "keeps it steady.");
        }
        const char* steadiness[] = {"Original", "Reduced", "Off"};
        // j, 2026-12-20: Combat camera and Interaction camera taken out of the menu (broken in play); both stay at
        // Original whatever settings.toml says (camera_comfort.cpp)
        if (Combo("Camera shake", g_camera_shake, steadiness, 3,
                  "How much the view shakes when Derrick fires a gun or is shot at. Reduced: half. Off: none. "
                  "Original combat's shots go where they always did, Modern's to the crosshair; cutscenes keep "
                  "their own camera."))
            app::Save();
        if (Check("Centre dot", g_centre_dot,
                  "A small dot in the middle of the screen while you play: a fixed point for your eyes, which can "
                  "ease motion sickness. Hidden in menus, cutscenes and photo mode, and while Modern combat's "
                  "crosshair shows."))
            app::Save();
        // a test run's "menu_scroll F" (as on the Speedrun page): the page scrolled to its foot, for a picture
        if (app::Testing()) {
            static const uint64_t scroll_at = std::strtoull(app::TestOption("menu_scroll").c_str(), nullptr, 10);
            if (scroll_at && app::TestFrames() >= scroll_at) ImGui::SetScrollHereY(1.0f);
        }
        break;
    }
    case app::MenuTab::Game: {
        app::Heading("General");
        const char* languages[] = {"English (US)", "English (UK)", "Deutsch", "Fran\xc3\xa7" "ais",
                                   "Espa\xc3\xb1" "ol", "Italiano"};
        if (Combo("Language", g_language, languages, 6,
                  "Subtitles and menu text, from the next start. Voices stay English."))
            app::Save();
        if (Check("Skip intro", g_skip_intro, "From the next start: straight to the title screen, no logos or "
                                               "opening movie."))
            app::Save();
        if (Check("Unlock all extras", g_completion_100,
                  "Every gallery picture, sound room track and the bonus movie, as after finishing the story. Your "
                  "saves are not changed."))
            app::Save();
        // j, 2026-12-27: how fights play, from the Controls page
        app::Heading("Combat");
        bool changed = false;
        // breakdown-recomp patch (j, 2026-12-15: "an optional Modern Combat mode while retaining the original
        // combat experience"): src/game/modern_combat.cpp
        {
            static const char* const modes[] = {"Original", "Modern"};
            uint32_t mode = g_modern_combat ? 1 : 0;
            if (Combo("Combat style", mode, modes, 2,
                      "Modern: guns fire at the crosshair without locking on, lock-on takes the enemy nearest the "
                      "centre of the screen, and while locked a flick of the mouse or right stick moves to the next "
                      "enemy. Original: as on the Xbox.")) {
                g_modern_combat = mode == 1;
                changed = true;
            }
            if (g_modern_combat) {
                app::Row("Aim assist");
                changed |= app::Slider("##assist", g_aim_assist, 0, 100, "%d%%");
                app::Hint("How close to an enemy a shot must be aimed to go to that enemy. 0: shots go exactly where "
                          "the crosshair is.");
                static const char* const lock_modes[] = {"Toggle", "Hold"};
                uint32_t lock = g_lock_hold ? 1 : 0;
                if (Combo("Lock-on button", lock, lock_modes, 2,
                          "Toggle: press to lock on, press again to let go. Hold: locked while the button is held.")) {
                    g_lock_hold = lock == 1;
                    changed = true;
                }
                changed |= Check("Crosshair", g_crosshair,
                                 "Shown with a gun in hand. Its gap is the gun's spread, and it turns red over an "
                                 "enemy. It takes the place of the centre dot (Camera page) while shown.");
                // breakdown-recomp patch (j, 2026-12-28: iron sights as an option of Modern combat): iron_sights.cpp
                changed |= Check("Iron sights", g_iron_sights,
                                 "With a gun in hand, holding aim (LT, right click) raises the gun to your eye and "
                                 "zooms in, instead of locking on.");
            }
        }
        if (changed) app::Save();
        const char* turns[] = {"Original", "Smooth"};
        if (Combo("Lock-on camera", g_lock_on_turn, turns, 2,
                  "How the view swings onto an enemy when you lock on or switch targets. Smooth: it starts and stops "
                  "gently instead of snapping, about a tenth of a second slower."))
            app::Save();
        if (Check("Punch with the matching hand", g_matching_punches,
                  "With no weapon in hand, Attack 1 and Attack 2 trade places, so left click throws the left "
                  "fist and right click the right. Weapons keep their own buttons."))
            app::Save();
        {
            // the areas in story order (the game's table at 0x2439D8); New Game then starts at the chosen one's
            // entrance (src/game/level_select.cpp). Not saved: every start begins with the normal story.
            static const char* const areas[] = {"Off (the story from the start)", "opening", "hon_under", "bettou",
                                                "hon_hon", "plant", "labo1", "labo2", "shaft", "kyodo1", "gesui",
                                                "tunnel2", "park", "hill", "silo", "future", "future2", "park2",
                                                "hill2", "silo2", "axis", "park3", "ending"};
            constexpr int kCount = int(sizeof(areas) / sizeof(areas[0]));
            static char labels[kCount][48];
            static const char* items[kCount];
            if (!items[0])
                for (int i = 0; i < kCount; i++) {
                    if (i == 0) std::snprintf(labels[i], sizeof(labels[i]), "%s", areas[i]);
                    else std::snprintf(labels[i], sizeof(labels[i]), "%02d  %s", i, areas[i]);
                    items[i] = labels[i];
                }
            uint32_t chosen = 0;
            for (int i = 1; i < kCount; i++)
                if (g_start_area == areas[i]) chosen = uint32_t(i);
            app::Heading("Level select");  // j, 2026-12-27: its own heading, out of Bug reports and testing
            if (Combo("Area", chosen, items, kCount,
                      "For testing: New Game starts in this area, in story order, at its entrance. Quit to the title "
                      "and choose New Game. The story state is a new game's, so an area can look emptier than when "
                      "you reach it by playing. Off again at the next start.")) {
                g_start_area = chosen ? areas[chosen] : "";
                g_start_spot.clear();
                if (chosen) g_start_checkpoint.clear();
                LOGR("settings menu: level select %s", chosen ? areas[chosen] : "off");
            }
            // breakdown-recomp patch (j, 2026-12-27): the checkpoints this player has reached, in story order
            // (src/game/checkpoint_select.cpp); New Game resumes at the chosen one with its story, weapons and items
            static std::vector<std::pair<std::string, std::string>> kept;
            static double listed = -10;
            if (ImGui::GetTime() - listed > 2) {  // re-read the folder now and then: new checkpoints appear in play
                kept = KeptCheckpoints();
                listed = ImGui::GetTime();
            }
            std::vector<std::string> cp_labels{"Off"};
            uint32_t at = 0;
            for (size_t i = 0; i < kept.size(); i++) {
                char line[64];
                std::snprintf(line, sizeof(line), "%03zu  %s", i + 1, kept[i].second.c_str());
                cp_labels.push_back(line);
                if (kept[i].first == g_start_checkpoint) at = uint32_t(i + 1);
            }
            std::vector<const char*> cp_names;
            for (const std::string& s : cp_labels) cp_names.push_back(s.c_str());
            if (Combo("Checkpoint select", at, cp_names.data(), int(cp_names.size()),
                      kept.empty()
                          ? "New Game starts at a checkpoint you have already reached, with the story, weapons and "
                            "items you had there. None reached yet: each checkpoint you pass from now on is added."
                          : "New Game starts at this checkpoint with the story, weapons and items you had when you "
                            "last reached it. Quit to the title and choose New Game. Every checkpoint you pass is "
                            "added. Off again at the next start.")) {
                g_start_checkpoint = at ? kept[at - 1].first : "";
                if (at) g_start_area.clear(), g_start_spot.clear();
                LOGR("settings menu: checkpoint select %s", at ? g_start_checkpoint.c_str() : "off");
            }
        }
        // j, 2026-11-22: Cheats above Bug reports and testing; 2026-12-27: those that stay off at the next start last
        // (ammo and energy are saved since the issue #7 follow-up)
        app::Heading("Cheats");
        if (Check("Infinite health", g_infinite_health, "Hits never lower your health. Takes effect at once."))
            app::Save();
        // breakdown-recomp patch: weapons never run out; saved like Infinite health (issue #7 follow-up: off after
        // the update's restart read as broken)
        if (Check("Unlimited ammo", g_unlimited_ammo, "Your weapons' magazines and spare rounds stay full.")) {
            LOGR("settings menu: unlimited ammo %s", g_unlimited_ammo ? "on" : "off");
            app::Save();
        }
        // breakdown-recomp patch (j, 2026-11-26): the arm energy bar never runs down; saved like Infinite health
        if (Check("Infinite energy", g_infinite_energy,
                  "The energy bar under the health bar stays full, for the energy ball, jumps and other powers.")) {
            LOGR("settings menu: infinite energy %s", g_infinite_energy ? "on" : "off");
            app::Save();
        }
        // breakdown-recomp patch: no-clip, for looking around levels; not saved
        if (Check("Walk through walls", g_no_clip,
                  "No clipping: walk through walls and doors. Space rises, C sinks, Shift is faster; you never fall "
                  "while it is on (floors going up still lift you). Off again at the next start."))
            LOGR("settings menu: no clipping %s", g_no_clip ? "on" : "off");
        // breakdown-recomp patch: every key item (keycards and the like) and every weapon; not saved
        if (Check("All items and weapons", g_all_key_items,
                  "For testing: every keycard and key item, so locked doors open, and every weapon, loaded. Off "
                  "again at the next start; what was given stays. Before the weapons training it can leave that "
                  "training's prompts on screen."))
            LOGR("settings menu: all items and weapons %s", g_all_key_items ? "on" : "off");
        break;
    }
    case app::MenuTab::Controls: {
        app::Heading("Mouse");
        bool changed = Check("Mouse look", g_mouse_look,
                             "Turn the view with the mouse. The cursor is held in the window while you play.");
        ImGui::BeginDisabled(!g_mouse_look);  // j, 2026-12-27: only with mouse look
        app::Row("Sensitivity");
        changed |= app::Slider("##sens", g_mouse_sensitivity, 10, 400, "%d%%");
        app::Hint("How far the view turns for a move of the mouse.");
        changed |= Check("Invert Y", g_mouse_invert_y, "Mouse forward looks down.");
        ImGui::EndDisabled();
        if (changed) app::Save();
        BindingsMenu();  // Prompts and Bindings
        // j, 2026-12-27: the menu's and photo mode's buttons and the other shortcuts at the page's foot, not its top
        app::Heading("Shortcuts and bug reports");
        // breakdown-recomp patch (j, 2026-12-04): a Steam Deck has no F1, so say where the pad opens this menu
        Shortcut("Open this menu", "F1, or View + Menu",
                 "On a controller or Steam Deck: hold View (Back, two squares) and press Menu (Start, three lines). "
                 "The game does not see either press.");
        // breakdown-recomp patch (j, 2026-12-08): photo mode (src/game/photo_mode.cpp) has no option, so say how
        // to open it
        Shortcut("Photo mode", "P, or View + X",
                 "In play (controller: hold View, press X): pauses, hides the HUD and frees the camera. F and G "
                 "(d-pad left and right) pose Derrick; Enter, a click or A saves a picture to Pictures\\Breakdown; "
                 "Esc or B goes back.");
        Shortcut("FPS counter", "F2",
                 "Steps the FPS counter in the top left corner: off, on, then detailed (as Display > FPS counter).");
        Shortcut("Full screen", "Alt + Enter, or F11", "Switches between a window and full screen.");
        Shortcut("Bug mark", "F8",
                 "Marks a bug: saves a screenshot and what you were doing in the logs folder's bugs, for a bug "
                 "report.");
        // breakdown-recomp patch (j, 2026-11-17): what "Breakdown with detailed captures.bat" did, as a setting;
        // its description says what to do once it is on (j: "turning it on doesn't say press F8")
        if (Check("Detailed bug captures", diag::g_detailed,
                  diag::g_detailed
                      ? "On: press F8 wherever something looks wrong. Each press saves that moment's picture in "
                        "full detail (about 100 MB) with the bug mark, in the logs folder's captures. Turn it off "
                        "again when you are done."
                      : "Off: F8 saves a bug mark (a screenshot and what you were doing). On: F8 also saves that "
                        "moment's picture in full detail (about 100 MB), so a strange-looking spot can be traced.")) {
            std::error_code ec;
            if (diag::g_detailed) std::filesystem::create_directories(diag::g_detailed_dir, ec);
            LOGR("settings menu: detailed captures %s", diag::g_detailed ? "on" : "off");
            app::Save();
        }
        break;
    }
    // breakdown-recomp patch (j, 2026-12-09: "a gui or tab for this"): the speedrun timer and its times
    case app::MenuTab::Speedrun:
        SpeedrunPage();
        break;
    default:
        break;
    }
#else
    (void)tab;
#endif
}

}  // namespace breakdown
