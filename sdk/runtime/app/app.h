#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace input {
struct Pad;
}
namespace gameimport {
struct Profile;
}

// the host side: window, settings
namespace app {

enum class DisplayMode : uint32_t { Fullscreen, Borderless, Windowed };
inline constexpr uint32_t kFpsCapRefresh = 1;  // fps_cap: the monitor's refresh rate
// breakdown-recomp patch: aspect_ratio values
inline constexpr uint32_t kAspect43 = 0, kAspectWide = 1, kAspect169 = 2, kAspectFill = 3;
// breakdown-recomp patch (j, 2026-12-07): 21:9 and 32:9, fixed shapes as 16:9 is (after the older values, so a saved
// setting keeps its meaning)
inline constexpr uint32_t kAspect219 = 4, kAspect329 = 5, kAspectLast = kAspect329;
// the fixed wide shapes' width over height (16:9, 21:9, 32:9), 0 for the others
float FixedAspect(uint32_t aspect_ratio);

struct Settings {
    DisplayMode display_mode = DisplayMode::Borderless;
    uint32_t width = 0, height = 0;  // 0 is the desktop mode
    uint32_t render_percent = 100;   // of the output height
    uint32_t fps_cap = 60;           // 0 unlimited, kFpsCapRefresh the monitor's refresh rate
    bool vsync = true;
    uint32_t aniso = 0;              // 0 as the game asks
    bool custom_textures = true;     // images in textures\replacement\ beside the exe replace the game's
    // breakdown-recomp patch (j, 2026-12-10): the texture pack in use, a folder in textures\replacement\; empty: all
    // of it (F1 > Textures)
    std::string texture_pack;
    bool dump_textures = false;      // each texture once into textures\dumps\ beside the exe
    uint32_t texture_dump_format = 0;  // 0 PNG, 1 DDS
    std::string join_ip;                   // co-op: a host past the LAN the system link search also asks
    // breakdown-recomp patch: PC settings shared by every title
    float render_scale = 1;          // 0: render_percent of the output height; N: N times the title's own height
                                     // (1, 1.5, 2, 3 in the menu; the file may hold any up to kMaxRenderScale)
    uint32_t perf_overlay = 0;       // 0 off, 1 FPS counter, 2 FPS counter and frame timing diagnostics
    bool diagnostics_log = false;    // a frame timing summary in the log every 10 seconds
    uint32_t vblank_sync = 0;        // 0: the console's blank follows the display's where it can (vblank.cpp); 1: timer
    uint32_t anti_aliasing = 0;      // on the finished frame: 0 off, 1 FXAA, 2 SMAA (render scale above the display
                                     // supersamples)
    uint32_t refresh_hz = 0;         // Fullscreen mode's refresh rate, 0 the desktop's (60 or 120 Hz shows 60 fps evenly)
    uint32_t aspect_ratio = kAspect43;    // the picture: kAspect43, kAspectWide (a wider view in the display's shape,
                                          // WideView), kAspect169, kAspect219, kAspect329 (the same at that shape) or
                                          // kAspectFill (the 4:3 picture stretched; the fixed shapes and Fill also
                                          // tell the title it is on a widescreen TV)
    uint32_t sharpen = 0;            // RCAS on the finished frame, 0 off .. 20 the most
    // breakdown-recomp patch (advanced graphics, 2026-12-20): how a frame drawn smaller than the window is stretched to
    // it: 0 bilinear (as before), 1 FSR 1's edge-adaptive upscale (EASU)
    uint32_t upscaling = 0;
    uint32_t texture_detail = 0;     // mip LOD bias toward sharper levels, in tenths: 0 as the game .. 15
    uint32_t msaa = 0;               // breakdown-recomp patch: multisampling of the frame's draws: 0 off, 2, 4 or 8
    uint32_t ai_textures = 0;        // breakdown-recomp patch: the game's textures AI upscaled: 0 off, 2 or 4 times
};
inline constexpr float kMaxRenderScale = 4;
// breakdown-recomp patch: the PC settings menu (overlay.cpp) is open: the title gets no pad input
bool MenuOpen();
void OpenMenuPage(int page);  // breakdown-recomp patch: a test run's "menu" option: open on that page, -1 closes
// breakdown-recomp patch: the settings menu's pages; GameInfo::menu adds its rows to each
// breakdown-recomp patch: Speedrun (j, 2026-12-09), Textures (j, 2026-12-10), Camera (j, 2026-12-27: the menu's seven page
// layout). The values after Camera are no pages: parts of the Display page that the game's rows fill (Display itself is
// its Frame rate part, DisplayPicture the rows after Aspect ratio).
enum class MenuTab { Display, Graphics, Game, Controls, Speedrun, Textures, Camera, DisplayPicture };
// the menu's rows, for GameInfo::menu: each page is a table of a name and its control. Row starts a row and leaves the
// next item at the control column's width (give it a hidden label, "##..."); Hint after the control is its
// description, shown at the menu's foot while the row is under the mouse or selected with a pad or keys; Heading
// starts a group; Rows ends the table for a page's own layout and Rows(true) starts it again.
void Row(const char* label);
void Hint(const char* text);
// breakdown-recomp patch (remappable controls): while a binding waits for its key or button, the menu takes nothing
// from the keys or controllers itself (no moving, no B closing it, no LB/RB page change)
void CaptureMenuInput(bool on);
void Heading(const char* text);
void Rows(bool on);
// a slider filling the control column with its value written beside it, not under the handle; true when it changed
bool Slider(const char* id, uint32_t& value, int lo, int hi, const char* format);
// an on/off switch in place of a tick box; true when it was flipped
bool Toggle(const char* id, bool& value);
// breakdown-recomp patch: the console's vertical blank on the display's own (vblank.cpp); false: use the timer
bool WaitDisplayVBlank();
double DisplayHz();   // measured, else the display mode's rate (0 when unknown)
int VBlankEvery();    // display blanks per console blank, 0 on the timer

Settings& Get();
void Load();
void Save();
void LogSettings();  // every setting, as the settings file has them
void LogSystem();    // the machine and the settings, at a run's start
// breakdown-recomp patch: running under Wine (Proton on Linux and the Steam Deck)
bool OnWine();
void ApplyDisplay();  // any thread
void ToggleFullscreen();  // breakdown-recomp patch: Alt+Enter / F11, window <-> full screen (settings.cpp)
struct Mode {
    uint32_t width, height;
};
Mode Desktop();
Mode Output();
float RenderScale(uint32_t guest_height);
// breakdown-recomp patch: the console reports a widescreen TV (aspect_ratio 16:9, 21:9 or 32:9, or with Stretch the
// display's shape when it is 3:2 or wider), else a 4:3 one
bool Widescreen();
// breakdown-recomp patch: the shape the frame is shown in, width over height; 0 fills the window
float PictureAspect();
// breakdown-recomp patch (j's v0.8.2 play test): a panel in the picture's top right corner this frame (the speedrun
// timer), its right edge and its bottom in display pixels: the FPS counter goes under it
void ReserveTopRight(float right, float bottom);
// breakdown-recomp patch: true widescreen for a title that only draws 4:3 (aspect_ratio kAspectWide): how many times
// wider than 4:3 the display is, 1 when off. The title's camera is widened by that much (its hooks), the frame is
// shown in the display's shape and flat draws (HUD, menus) are squeezed back to 4:3 (gpu/widescreen.h).
float WideView();
// breakdown-recomp patch: the share of the frame's height left off at the top and at the bottom each (GameInfo::
// frame_crop), 0 normally. The rest of the frame fills the picture's height, and WideView narrows to match.
float FrameCrop();

std::filesystem::path ExeDir();
// breakdown-recomp patch: where things go. A release with a resources folder beside the exe keeps everything under
// it (portable layout); otherwise the development layout: settings, logs, hdd and the game DLL beside the exe and the
// game in an assets folder found upwards.
struct Folders {
    bool portable = false;
    std::filesystem::path game;      // resources\game (portable); empty: search for assets
    std::filesystem::path settings;  // folder of the settings file
    std::filesystem::path saves;     // the console hard disk (T:, U:, Z:)
    std::filesystem::path logs;
    std::filesystem::path runtime;   // the game DLL and the compiler folder
    std::filesystem::path textures;  // replacements and dumps
};
const Folders& Paths();
// breakdown-recomp patch: where saves go by default (resources\saves), and the setup's choice of another folder (empty
// for the default); false when the folder cannot be made
std::filesystem::path DefaultSaves();
bool SetSavesLocation(const std::filesystem::path& dir);
struct GameFiles;
// first-run setup (setup.cpp), an installer window: imports the game into Paths().game, finds it (FindGame) into game
// unless have_game, builds the game code, applies the extras the player ticked; false when the player quit
// ready: imported and built, opened again by the player (Shift held at start, or --setup) to change the extras
bool RunSetup(const gameimport::Profile& profile, GameFiles& game, bool have_game, bool ready = false);
// the game in assets (game_files.cpp): its folder and this executable's xbe, from the extracted files or a disc
// image (.iso), which it mounts as D:; false after telling the player what is missing
struct GameFiles {
    std::filesystem::path dir;
    std::vector<uint8_t> xbe;
};
bool FindGame(GameFiles& game);
std::string Sha1(const std::vector<uint8_t>& data);  // lower case hex
// the recompiled code, <exe>.dll, built from the game in assets when missing or out of date (game_code.cpp) and
// loaded; false after telling the player why the game cannot start, or when they chose not to start it yet
bool PrepareGameCode(const GameFiles& game);
// breakdown-recomp patch: the installer's build of the game code (game_code.cpp, shown by setup.cpp)
bool GameCodeStale(const GameFiles& game);  // a DLL to build or rebuild
// starts the build on its own thread; msg is posted to hwnd with wp 1 (built) or 0 (failed or cancelled). Returns
// what stops it from starting, for the player; empty when it started (or there was nothing to build)
std::wstring StartGameCodeBuild(const GameFiles& game, void* hwnd, uint32_t msg);
// breakdown-recomp patch: the build on the calling thread with no window or questions (--prepare, Windows); report gets
// the share done (0 to 1) and the stage about every half second. Empty when built or current, else why it failed
std::wstring BuildGameCodeQuietly(const GameFiles& game, const std::function<void(float, const std::wstring&)>& report);
void CancelGameCodeBuild();
bool GameCodeBuildCancelled();
void JoinGameCodeBuild();
struct GameCodeStatus {
    std::wstring stage, time_left;
    float fraction = 0;
    bool ready = false;
};
GameCodeStatus GameCodeProgress();
std::wstring GameCodeFailure();  // what failed, with the end of logs\compile.log
uint64_t CompilerFolderBytes();
void DeleteCompilerFolder();
int Instance();  // --instance N on the command line, 0 without: a second copy on this PC for system link tests
void* Window();  // HWND
// boot splash: GameInfo::splash .bmp or .png beside the exe, up before the game window
bool OpenSplash();        // window thread, at launch; false without one, and the game window opens at once
void SplashFirstFrame();  // the game's first Swap: waits out the splash's minimum, then opens the game window
void CloseSplash();       // window thread
void OpenGameWindow(bool apply = true);  // any thread but the window thread's; returns once the window is up
// relaunched: the previous instance keeps its window up until this one has shown its first frames (handover.cpp)
bool StartHandover();   // window thread, at launch; true: the game window starts hidden
bool HandingOver();
void FinishHandover();  // any thread but the window thread's: opens the game window, lets the old instance go

// held around ImGui: the window thread's messages and the renderer's frame
std::recursive_mutex& UiLock();

// breakdown-recomp patch: the background test mode, --test <file> (test_mode.cpp): the game runs unattended in a
// corner window that never takes the focus, pad 1 plays the file's presses, no sound, default settings never saved,
// its own hard disk; pictures and a result go to TestOut()
bool Testing();
const std::filesystem::path& TestOut();
std::string TestOption(const char* key);  // the file's "key value" lines; empty when not given
void TestStart();                         // window thread, once the window is up
void TestEnd(const char* ended);          // writes the result, once
uint64_t TestFrames();                    // frames presented so far
void TestFrame(uint64_t frame);           // render thread, each present: closes the window at the quit frame
bool TestShotDue(uint64_t frame, std::filesystem::path& file);  // a picture of this frame, into file
// breakdown-recomp patch: "screen F[,F...]": a picture of the whole window at frame F, the F1 menu included
bool TestScreenDue(uint64_t frame, std::filesystem::path& file);
void TestPad(int port, input::Pad& pad);  // the file's presses on pad 1, nothing on the others
void SaveTestPicture(std::filesystem::path file, std::vector<uint8_t> bgra, uint32_t w, uint32_t h);
// breakdown-recomp patch: a title's photo mode (Breakdown's src/game/photo_mode.cpp): the next frame as the window shows
// it, in the display's shape and size, without the overlay (FPS counter, menus, the photo mode's own help), as a PNG
void RequestScreenPicture(std::filesystem::path file);
bool ScreenPictureDue(std::filesystem::path& file);  // the renderer: true once, for the frame that takes it

// what the game repo defines once
struct Option {  // a setting in the settings file, flag or value
    const char* key;
    bool* flag;
    uint32_t* value;
};
struct GameInfo {
    const wchar_t* title;        // window and splash
    const wchar_t* short_title;  // message boxes
    const wchar_t* name;         // window classes, crash dumps, handover event
    const char* log;             // log prefix
    const char* settings;        // settings file beside the exe
    const wchar_t* splash;       // .bmp or .png beside the exe
    const wchar_t* missing;      // message when neither the game files nor a disc image are found
    std::vector<std::pair<const char*, const char*>> images;  // xbe file name, executable name
    std::vector<Option> options;
    // the settings file's toml::table, for what options cannot hold
    void (*load)(const void* table);
    void (*save)(void* table);
    void (*init)();                // after the settings load, before the window and boot
    void (*loaded)();              // image in memory, before its entry runs
    void (*window)(void* hwnd);    // the game window is up, before boot
    // window thread, each message after ImGui's; true returns result instead of the host's handling
    bool (*message)(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);
    void (*ui)(double fps);        // each frame inside the ImGui frame, UiLock held
    // breakdown-recomp patch: the game's own rows on each page of the F1 settings menu (ImGui, inside the page's
    // table, see Row): after the runtime's, on Display after Aspect ratio; app::Save() keeps what changed
    void (*menu)(MenuTab tab) = nullptr;
    void (*pad)(int port, input::Pad& pad);  // a polled pad before the game gets it
    void (*rumble)(int port, uint16_t& left, uint16_t& right);
    // breakdown-recomp patch: what the setup screen accepts (core/game_import.h); null: no setup screen
    const gameimport::Profile* profile = nullptr;
    // breakdown-recomp patch: the installer's optional extras beyond its own (fullscreen, shortcut, compiler), each a
    // settings flag ticked or not; and the controls summary on its last page
    struct Extra {
        const wchar_t* label;
        const wchar_t* detail;
        bool* flag;
        bool half = false;  // shares its row with the next extra (a short detail that fits half the width)
        // a choice instead of a tick: its names (null ended), and the setting that keeps the chosen index
        const wchar_t* const* choices = nullptr;
        uint32_t* value = nullptr;
    };
    std::vector<Extra> extras = {};
    const wchar_t* controls = nullptr;
    const wchar_t* platform_line = nullptr;  // under the installer's buttons, e.g. the title ID
    const wchar_t* version = nullptr;        // breakdown-recomp patch: the installer's header, e.g. v0.4
    // breakdown-recomp patch: how much of the frame's height is left off at the top and at the bottom each (a title
    // that draws a shorter picture between black lines, the rest filling the screen); null or 0 shows it all
    float (*frame_crop)() = nullptr;
    // breakdown-recomp patch: the F1 menu's Report a problem opens issues_url; Check for updates reads the latest release
    // of the GitHub repository update_repo ("owner/name"). Null leaves either out.
    const char* issues_url = nullptr;
    const char* update_repo = nullptr;
    // breakdown-recomp patch: F8's bug mark asks the game for lines on its state (area, position, recent input)
    std::vector<std::string> (*bug_state)() = nullptr;
};
extern const GameInfo kGame;

// sleeps out the rest of the frame for the fps cap
void Pace();
// breakdown-recomp patch: a title that paces itself faster than the fps cap (Breakdown's 120 and 144 fps play) lifts the
// cap to its own rate while it does; 0 when it does not
void SetTitleFps(uint32_t fps);

}  // namespace app
