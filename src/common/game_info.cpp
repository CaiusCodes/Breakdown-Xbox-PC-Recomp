#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <cstdlib>
#include <string>
#include <vector>

#include "app/app.h"
#if __has_include("breakdown_version.h")
#include "breakdown_version.h"  // CMake writes it (src/common/version.h.in)
#else
#define BREAKDOWN_VERSION L""  // the Linux harness (sdk/harness/build.sh) builds without CMake
#endif
#include "core/diag.h"
#include "core/game_import.h"
#include "core/input.h"
#include "gpu/widescreen.h"

namespace breakdown {
void KeyboardPad(int port, input::Pad& pad);
void LoadBindings(const void* table);
void SaveBindings(void* table);
void MouseWindow(void* hwnd);
bool MouseMessage(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);
void GameMenu(app::MenuTab tab);
void DrawBuildTag(double fps);
extern bool g_frame_rate_60;
extern uint32_t g_frame_rate;
extern uint32_t g_test_fps;
extern const wchar_t* const kFrameRates[];
void MigrateFrameRate();
extern bool g_mouse_look;
extern uint32_t g_mouse_sensitivity;
extern bool g_mouse_invert_y;
extern bool g_crouch_keeps_view;
extern bool g_completion_100;
extern bool g_skip_intro;
extern bool g_speedrun_timer;      // src/game/speedrun_timer.cpp
extern uint32_t g_speedrun_timing;
extern uint32_t g_speedrun_size;
extern uint32_t g_speedrun_split_rows;
extern uint32_t g_speedrun_split_times;
extern uint32_t g_speedrun_compare;
extern bool g_hud_edges;
extern bool g_hide_black_bars;
extern bool g_ghost_image;  // src/game/ghost_image.cpp
extern bool g_gun_smoke;    // src/game/gun_smoke.cpp
extern uint32_t g_field_of_view;
extern uint32_t g_head_bob;            // src/game/camera_comfort.cpp
extern uint32_t g_combat_camera;
extern uint32_t g_interaction_camera;
extern uint32_t g_camera_shake;
extern uint32_t g_lock_on_turn;
extern bool g_centre_dot;
extern bool g_fov_close_ups;  // src/game/widescreen.cpp
extern bool g_matching_punches;
extern bool g_modern_combat;  // src/game/modern_combat.cpp
extern uint32_t g_aim_assist;
extern bool g_lock_hold;
extern bool g_crosshair;
extern bool g_iron_sights;  // src/game/iron_sights.cpp (test)
extern uint32_t g_button_prompts;    // src/common/keyboard_pad.cpp
extern uint32_t g_controller_icons;
float FrameCrop();
extern bool g_infinite_health;
extern bool g_unlimited_ammo;   // src/game/cheats.cpp
extern bool g_infinite_energy;  // src/game/cheats.cpp
extern uint32_t g_language;
extern std::string g_start_area;
extern std::string g_start_spot;
extern std::string g_start_checkpoint;
std::vector<std::string> BugState();  // src/game/bug_state.cpp
void LoadPromptIcons();               // src/game/prompt_icons.cpp: Kenney's icon fonts for the overlay
void ModernCombatTestInit();          // src/game/modern_combat.cpp
}

namespace {

// a background test run (--test <file>, sdk/runtime/app/test_mode.cpp) sets the game's options from its file: area
// and spot (src/game/level_select.cpp), skip_intro (on unless 0), infinite_health, completion_100 (off unless 1),
// frame_rate (0 30 fps unless 1 60, 2 120 or 3 144)
void TestInit() {
    breakdown::MigrateFrameRate();
    diag::g_detailed_dir = app::Paths().logs / "captures";
    if (diag::g_detailed) {
        std::error_code ec;
        std::filesystem::create_directories(diag::g_detailed_dir, ec);
    }
#ifdef BREAKDOWN_APP
    breakdown::LoadPromptIcons();  // breakdown-recomp patch (GitHub issue #4): before the overlay's fonts load
    if (!app::Testing()) return;
    breakdown::g_skip_intro = app::TestOption("skip_intro") != "0";
    breakdown::g_infinite_health = app::TestOption("infinite_health") == "1";
    breakdown::g_completion_100 = app::TestOption("completion_100") == "1";
    breakdown::g_speedrun_timer = app::TestOption("speedrun_timer") == "1";  // breakdown-recomp patch
    breakdown::g_speedrun_timing = app::TestOption("speedrun_timing") == "1" ? 1 : 0;
    for (auto [key, value] : {std::pair{"speedrun_size", &breakdown::g_speedrun_size},
                              {"speedrun_split_rows", &breakdown::g_speedrun_split_rows},
                              {"speedrun_split_times", &breakdown::g_speedrun_split_times},
                              {"speedrun_compare", &breakdown::g_speedrun_compare}})
        if (std::string v = app::TestOption(key); !v.empty()) *value = uint32_t(std::strtoul(v.c_str(), nullptr, 10));
    breakdown::g_start_area = app::TestOption("area");
    breakdown::g_start_spot = app::TestOption("spot");
    breakdown::g_start_checkpoint = app::TestOption("checkpoint");  // checkpoint_select.cpp: a kept checkpoint
    gpu::wide::g_glow = app::TestOption("glow") != "0";
    gpu::wide::g_motion_blur = app::TestOption("motion_blur") != "0";
    breakdown::g_ghost_image = app::TestOption("ghost_image") != "0";  // breakdown-recomp patch
    breakdown::g_gun_smoke = app::TestOption("gun_smoke") != "0";      // breakdown-recomp patch
    breakdown::ModernCombatTestInit();                                 // breakdown-recomp patch
    diag::g_detailed = app::TestOption("detailed_captures") == "1";
    // breakdown-recomp patch (overnight audit): the new picture settings, to compare them in test runs
    if (std::string v = app::TestOption("field_of_view"); !v.empty()) breakdown::g_field_of_view = uint32_t(std::atoi(v.c_str()));
    if (std::string v = app::TestOption("brightness"); !v.empty()) gpu::wide::g_brightness = uint32_t(std::atoi(v.c_str()));
    if (std::string v = app::TestOption("glow_strength"); !v.empty()) gpu::wide::g_glow_strength = uint32_t(std::atoi(v.c_str()));
    // breakdown-recomp patch (camera comfort): its settings, to compare them in test runs
    if (std::string v = app::TestOption("head_bob"); !v.empty()) breakdown::g_head_bob = uint32_t(std::atoi(v.c_str()));
    if (std::string v = app::TestOption("combat_camera"); !v.empty()) breakdown::g_combat_camera = uint32_t(std::atoi(v.c_str()));
    if (std::string v = app::TestOption("interaction_camera"); !v.empty())
        breakdown::g_interaction_camera = uint32_t(std::atoi(v.c_str()));
    if (std::string v = app::TestOption("camera_shake"); !v.empty()) breakdown::g_camera_shake = uint32_t(std::atoi(v.c_str()));
    if (std::string v = app::TestOption("lock_on_turn"); !v.empty()) breakdown::g_lock_on_turn = uint32_t(std::atoi(v.c_str()));
    if (std::string v = app::TestOption("centre_dot"); !v.empty()) breakdown::g_centre_dot = v == "1";
    if (std::string v = app::TestOption("fov_close_ups"); !v.empty()) breakdown::g_fov_close_ups = v == "1";
    if (diag::g_detailed) {
        diag::g_detailed_dir = app::TestOption("out").empty() ? diag::g_detailed_dir
                                                               : std::filesystem::path(app::TestOption("out")) / "captures";
        std::error_code ec;
        std::filesystem::create_directories(diag::g_detailed_dir, ec);
    }
    std::string rate = app::TestOption("frame_rate");
    breakdown::g_frame_rate = rate.size() == 1 && rate[0] >= '0' && rate[0] <= '6' ? uint32_t(rate[0] - '0') : 0;
    // "fps N": play at any rate above 60 (or 60), for checking the game's timing at rates the menu does not offer
    if (uint32_t n = uint32_t(std::atoi(app::TestOption("fps").c_str())); n >= 60 && n <= 1000) {
        breakdown::g_test_fps = n;
        if (!breakdown::g_frame_rate) breakdown::g_frame_rate = 1;
    }
#endif
}

// the game languages on the US disc, in the order of the language setting (src/game/language.cpp)
const wchar_t* const kLanguages[] = {L"English (US)",  L"English (UK)", L"Deutsch", L"Fran\u00e7ais",
                                     L"Espa\u00f1ol", L"Italiano",     nullptr};

// the setup screen's check of the player's copy: Breakdown (USA), the release this build was recompiled from
const gameimport::Profile kProfile = [] {
    gameimport::Profile p;
    p.name = "Breakdown";
    p.title_id = 0x4E4D0009;  // "NM" 0009
    p.xbe_sha1 = {"58ad8f363f20962e7f672c99d3826b33a4958b23"};
    // the same release with a patched header (region-free or HDD-ready packs, re-signed or debug-keyed copies)
    p.xbe_code_sha1 = {"23f7997a5f5dcedc0c83b89109e705ce422c6c5e",
                       // a mod-pack copy (j's friend, 2026-11-08): region free, any media, title "Breakdown", and the
                       // one code byte at 0x1AD5D6 jnl -> jmp, which skips the media check's failure path in the XAPI
                       // start-up (0x1AD39E succeeds here anyway); whole file 28c53bd859f37f636ca2cb128685789fee7e7d2d
                       "7b66c7c5712ab2accde329255d0b2a069f6b25ba"};
    // Check my Breakdown copy (Breakdown.exe --check-copy): the blocks a copy changed from this release
    p.xbe_size = 2715648;
    p.xbe_blocks =
#include "xbe_blocks.inc"
        ;
    p.required = {"default.xbe",           "stream/bgm.sth",         "stream/bgm.stw",
                  "stream/voice.sth",      "stream/voice.stw",       "stream/se.sth",
                  "stream/se.stw",         "romdata/common/base.pak", "romdata/common/title.pak",
                  "romdata/common/usa.pak", "romdata/common/d2d.bin", "romdata/common/dsstdfx.bin",
                  "romdata/movie/dolby.xmv", "romdata/area/vsn"};  // vsn: a 92-byte file, not an area
    // every area the game loads (23 folders on the disc)
    for (const char* a : {"axis", "bettou", "ending", "extra_back", "future", "future2", "gesui", "hill", "hill2",
                          "hon_hon", "hon_under", "kyodo1", "labo1", "labo2", "opening", "park", "park2", "park3",
                          "plant", "shaft", "silo", "silo2", "tunnel2"})
        p.required_dirs.push_back(std::string("romdata/area/") + a);
    p.required_dirs.push_back("romdata/extras");
    return p;
}();

}  // namespace

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Breakdown",                // window and splash
    .short_title = L"Breakdown",              // message boxes
    .name = L"Breakdown",                    // window classes, crash dumps, handover event
    .log = "breakdown",                       // log file prefix
    .settings = "settings.toml",          // settings file beside the exe
    .splash = L"splash",                  // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", "Breakdown"}},  // breakdown-recomp: exe/DLL name; each recompiled xbe and its exe, for title launches
    .options = {{"frame_rate_60", &breakdown::g_frame_rate_60, nullptr},  // game settings kept in the settings file
                {"frame_rate", nullptr, &breakdown::g_frame_rate},  // 0 30 fps, 1 60, 2 120, 3 144, 4 165, 5 240, 6 display (src/game/frame_rate.cpp)
                {"mouse_look", &breakdown::g_mouse_look, nullptr},
                {"mouse_sensitivity", nullptr, &breakdown::g_mouse_sensitivity},  // percent, 100 = 0.04 degrees a count
                {"mouse_invert_y", &breakdown::g_mouse_invert_y, nullptr},
                {"crouch_keeps_view", &breakdown::g_crouch_keeps_view, nullptr},  // src/game/mouse_look.cpp
                {"hud_edges", &breakdown::g_hud_edges, nullptr},
                {"hide_black_bars", &breakdown::g_hide_black_bars, nullptr},  // F1 > Display > Black bars
                {"matching_punches", &breakdown::g_matching_punches, nullptr},  // F1 > Controls (keyboard_pad.cpp)
                // F1 > Controls > Combat: Modern (free aim, crosshair, centre-first lock-on; modern_combat.cpp)
                {"modern_combat", &breakdown::g_modern_combat, nullptr},
                {"aim_assist", nullptr, &breakdown::g_aim_assist},  // percent, Modern only
                {"lock_on_hold", &breakdown::g_lock_hold, nullptr},  // Modern: locked while the button is held
                {"crosshair", &breakdown::g_crosshair, nullptr},  // Modern: the crosshair with a gun in hand
                {"iron_sights", &breakdown::g_iron_sights, nullptr},  // Modern: the aim holds the sights up (test)
                // F1 > Controls > Button prompts: 0 the device last used, 1 keyboard and mouse, 2 controller
                {"button_prompts", nullptr, &breakdown::g_button_prompts},
                // F1 > Controls > Controller icons: 0 the controller's kind, 1 original Xbox, 2 Xbox, 3 PlayStation, 4 Nintendo
                {"controller_icons", nullptr, &breakdown::g_controller_icons},
                {"glow", &gpu::wide::g_glow, nullptr},  // the glow pass (gpu/widescreen.h; F1 > Display > Glow)
                {"motion_blur", &gpu::wide::g_motion_blur, nullptr},  // F1 > Graphics > Motion blur (d3d12.cpp)
                {"ghost_image", &breakdown::g_ghost_image, nullptr},  // F1 > Graphics > Ghost image (ghost_image.cpp)
                {"gun_smoke", &breakdown::g_gun_smoke, nullptr},  // F1 > Graphics > Gun smoke (gun_smoke.cpp)
                {"glow_strength", nullptr, &gpu::wide::g_glow_strength},  // percent, F1 > Graphics (d3d12.cpp)
                {"smooth_glow", &gpu::wide::g_smooth_glow, nullptr},  // F1 > Graphics > Smooth glow (d3d12.cpp)
                {"brightness", nullptr, &gpu::wide::g_brightness},  // percent, F1 > Graphics (d3d12.cpp gamma lookup)
                {"field_of_view", nullptr, &breakdown::g_field_of_view},  // degrees at 4:3, 0 the game's (widescreen.cpp)
                {"fov_close_ups", &breakdown::g_fov_close_ups, nullptr},  // close-ups at 65 (F1 > Display, widescreen.cpp)
                // F1 > Display > Camera comfort (camera_comfort.cpp): head bob percent (100 the game's); combat camera,
                // camera shake 0 Original, 1 Reduced, 2 Off; lock-on turn 0 Original, 1 Smooth (combat_camera and
                // interaction_camera dropped 2026-12-20, j: broken; test options only)
                {"head_bob", nullptr, &breakdown::g_head_bob},
                {"camera_shake", nullptr, &breakdown::g_camera_shake},
                {"lock_on_turn", nullptr, &breakdown::g_lock_on_turn},
                {"centre_dot", &breakdown::g_centre_dot, nullptr},
                {"detailed_captures", &diag::g_detailed, nullptr},  // F8 saves the frame's draws (core/diag.h; F1 > Game)
                {"completion_100", &breakdown::g_completion_100, nullptr},  // Extras all open (src/game/unlocks.cpp)
                {"skip_intro", &breakdown::g_skip_intro, nullptr},  // start at the title (src/game/intro_skip.cpp)
                {"infinite_health", &breakdown::g_infinite_health, nullptr},  // cheat (src/game/cheats.cpp)
                // breakdown-recomp patch (issue #7 follow-up, Karakan666 2026-12-21: "inf. ammo and inf. energy stopped
                // working after the update"): kept like Infinite health, so a restart (the updater's too) keeps them
                {"unlimited_ammo", &breakdown::g_unlimited_ammo, nullptr},
                {"infinite_energy", &breakdown::g_infinite_energy, nullptr},
                {"speedrun_timer", &breakdown::g_speedrun_timer, nullptr},  // F1 > Speedrun (speedrun_timer.cpp)
                {"speedrun_timing", nullptr, &breakdown::g_speedrun_timing},  // 0 without loads, 1 real time
                {"speedrun_size", nullptr, &breakdown::g_speedrun_size},  // 0 small, 1 medium, 2 large
                {"speedrun_split_rows", nullptr, &breakdown::g_speedrun_split_rows},  // areas listed, 0 none
                {"speedrun_split_times", nullptr, &breakdown::g_speedrun_split_times},  // 0 from the start, 1 alone
                {"speedrun_compare", nullptr, &breakdown::g_speedrun_compare},  // 0 PB, 1 best areas, 2 nothing
                {"language", nullptr, &breakdown::g_language}},  // text language, 0 English (src/game/language.cpp)
    .load = breakdown::LoadBindings,      // [bindings] keys and mouse buttons, [controller] its buttons (keyboard_pad.cpp)
    .save = breakdown::SaveBindings,      // writes them back
    .init = TestInit,                     // after the settings load, before the window and boot
    .loaded = nullptr,                    // image in memory, before its entry point runs
    .window = breakdown::MouseWindow,     // the game window is up: raw mouse input (src/game/mouse_look.cpp)
    .message = breakdown::MouseMessage,   // window messages first; true takes one
    .ui = breakdown::DrawBuildTag,        // ImGui each frame: the build number on the title (src/game/build_tag.cpp)
    .menu = breakdown::GameMenu,          // the F1 menu's game rows (src/game/settings_menu.cpp)
    .pad = breakdown::KeyboardPad,        // keyboard and mouse buttons as pad 1, rebindable (src/common/keyboard_pad.cpp)
    .rumble = nullptr,                    // changes a rumble before it is set
    .profile = &kProfile,                 // breakdown-recomp: the setup screen's check (portable releases)
    // breakdown-recomp: the installer's own extras, then its controls summary (the default bindings)
    // j, 2026-11-09: frame rate, mouse look (on by default), infinite health and deleting the compiler are left to the
    // F1 menu; the setup keeps these, and where saves go
    // j, 2026-12-07: 100% game completion is left to the F1 menu too (Game > Unlock all extras)
    // one line of detail each: the setup's rows are one line apart
    .extras = {{L"Skip the intro videos", L"Straight to the title screen.", &breakdown::g_skip_intro, true},
               {L"Language", L"Subtitles and menu text.", nullptr, false, kLanguages,
                &breakdown::g_language}},
    .controls = L"Mouse look \u00b7 WASD move \u00b7 Left and right click attack \u00b7 Space jump \u00b7 "
                L"Shift guard \u00b7 C crouch \u00b7 E access \u00b7 Q change weapon \u00b7 G grenade \u00b7 "
                L"Middle click lock-on \u00b7 Esc pause",
    .platform_line = L"Original Xbox \u00b7 Title ID 4E4D0009",
    .version = BREAKDOWN_VERSION[0] ? BREAKDOWN_VERSION : nullptr,  // the installer's header
    .frame_crop = breakdown::FrameCrop,   // F1 > Display > Black bars: the 16 black lines left off (src/game/widescreen.cpp)
    .issues_url = "https://github.com/CaiusCodes/breakdown-xbox-pc-recomp/issues",  // F1 > Report a problem
    .update_repo = "CaiusCodes/breakdown-xbox-pc-recomp",  // F1 > Check for updates: its latest release's Windows zip
    .bug_state = breakdown::BugState,     // F8's bug mark: area, position, recent input (src/game/bug_state.cpp)
};
