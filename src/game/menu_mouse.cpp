// The mouse in the game's own menus: pointing at an item highlights it, a left click selects it (or steps a value
// left or right when it lands on the value), a right click goes back, and a click on the title screen starts.
//
// How the menus work (harness, 2026-11-03). Each menu module keeps a state machine of functions that return the next
// state; the menu waiting for input is one such "idle" function, called once a frame. Before the states run, the
// module's input reader (0x113610) fills a 0x50-byte block: +0x40 held, +0x44 pressed, +0x48 released, +0x4C pressed
// or auto-repeating, as one word of bits (1 up, 2 down, 4 left, 8 right, 0x10 START, 0x20 BACK, 0x100 A, 0x200 B,
// the left stick folded into the d-pad bits). The idle functions read the absolute words: the title and front end
// (main menu, New Game, Options and its pages, Extras; object 0x117760 runs) read block 0x3EA530, the pause menu
// block 0x3EA6B0. Each idle function keeps its highlighted item in a byte and steps it by one for each up or down
// (skipping items it greys out, such as LOAD GAME without saves).
//
// So each idle function below is hooked: before it runs, the mouse's wish is added to the words it is about to read,
// one step a frame, until the highlighted item is the one under the pointer; the game moves its highlight, plays its
// sound and animation, and a click is the game's own A, B or left/right. Nothing is changed when the mouse is still,
// so the keyboard and a pad work as before. Item positions are the game's own layout on its 640x480 screen, measured
// from harness frames (rows 37 lines apart in the front end, 28 in the pause menu).
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>

#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

#if !defined(_WIN32) && __has_include("harness.h")
#include "harness.h"
#define MENU_MOUSE_TEST 1
#endif

#ifdef BREAKDOWN_APP
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "app/app.h"
#endif

namespace breakdown {

void TitleShown();  // build_tag.cpp: the build number shows on the title and the main menu
void PromptPad(int port, bool connected);  // prompt_icons.cpp

namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kStart = 0x10, kA = 0x100, kB = 0x200;

struct InputBlock {
    uint32_t pressed, repeat;  // +0x44, +0x4C
};
constexpr InputBlock kFrontEnd{0x3EA574, 0x3EA57C}, kPause{0x3EA6F4, 0x3EA6FC};

// one menu: its rows' centres on the 640x480 screen, the band a row answers to, and the rows that hold a value
// stepped with left and right (a click left of value_mid steps left)
struct Screen {
    const char* name;
    int rows;
    int16_t y[10];
    int16_t half;        // half a row's height
    int16_t x0, x1;      // the rows' extent
    uint8_t values;      // bit per row
    int16_t value_x0, value_mid;
    // breakdown-recomp patch: items side by side (the front end's LOAD GAME slots): y holds their centres across, half
    // their half width, x0 and x1 the band they share down; LEFT and RIGHT step between them
    bool across = false;
    // breakdown-recomp patch (j's v0.8.2 play test: no mouse in Extras' GALLERY and MUSIC PLAYER). A grid: cols items to
    // a row, y the rows' centres, cx the columns' with half_x their half width; item = row * cols + column, UP and DOWN
    // step a row, LEFT and RIGHT a column
    uint8_t cols = 0;
    int16_t cx[8] = {};
    int16_t half_x = 0;
    // steps go in the pressed word (lists that read it), not the repeat word; a click is A in both (the music player's
    // previous and next read A there); the pointer alone moves nothing and a click only picks the item (no A)
    bool steps_pressed = false, a_both = false, click_picks = false;
};

constexpr Screen kMain{"main menu", 4, {179, 216, 253, 290}, 18, 0, 600, 0, 0, 0};
constexpr Screen kNewGame{"new game", 4, {179, 216, 253, 290}, 18, 0, 600, 0, 0, 0};
constexpr Screen kOptions{"options", 4, {141, 179, 216, 253}, 18, 0, 600, 0, 0, 0};
// value columns measured from Windows pictures (2026-11-08): the left arrow, ON, OFF and the right arrow at about x 390,
// 434, 492 and 536; turn speed's minus, 1 to 5 and plus from 421 to 541
constexpr Screen kGameOptions{"game options", 5, {179, 216, 253, 290, 327}, 18, 0, 630, 0x0F, 372, 466};
constexpr Screen kController{"controller settings", 5, {140, 177, 214, 251, 324}, 18, 0, 630, 0x0F, 532, 562};
constexpr Screen kAdjust{"adjust screen", 3, {179, 216, 290}, 18, 0, 630, 0x03, 400, 510};
constexpr Screen kSound{"sound settings", 4, {179, 216, 253, 327}, 18, 0, 630, 0x07, 400, 510};
constexpr Screen kExtras{"extras", 3, {179, 216, 253}, 18, 0, 600, 0, 0, 0};
constexpr Screen kPauseMain{"pause", 6, {125, 153, 181, 209, 237, 265}, 14, 62, 578, 0, 0, 0};
// the pause module's own pages (Windows pictures, 2026-11-08): its OPTIONS list and the four pages under it
constexpr Screen kPauseOptions{"pause options", 4, {158, 188, 216, 244}, 14, 62, 578, 0, 0, 0};
constexpr Screen kPauseGame{"pause game options", 5, {194, 226, 258, 292, 324}, 16, 62, 578, 0x0F, 360, 463};
constexpr Screen kPauseController{"pause controller settings", 5, {166, 206, 248, 286, 346}, 18, 380, 590, 0x0F, 505, 540};
constexpr Screen kPauseAdjust{"pause adjust screen", 3, {192, 226, 326}, 16, 62, 578, 0x03, 360, 467};
constexpr Screen kPauseSound{"pause sound settings", 4, {192, 226, 260, 326}, 16, 62, 578, 0x07, 360, 468};
// the pause menu's SAVE GAME list (five of its slots show), RESTART's YES / NO and QUIT GAME's two choices (Windows
// pictures, 2026-11-11)
constexpr Screen kPauseSave{"pause save game", 5, {177, 225, 273, 321, 369}, 24, 88, 578, 0, 0, 0};
constexpr Screen kPauseRestart{"pause restart", 2, {269, 297}, 14, 62, 578, 0, 0, 0};
constexpr Screen kPauseQuit{"pause quit game", 2, {269, 296}, 14, 62, 578, 0, 0, 0};
constexpr Screen kPauseQuitConfirm{"pause quit without saving", 2, {269, 296}, 14, 62, 578, 0, 0, 0};
// the Game Over screen's RETRY and QUIT GAME (Windows pictures, 2026-11-12)
constexpr Screen kGameOver{"game over", 2, {328, 355}, 13, 66, 574, 0, 0, 0};
// the INVENTORY list: seven rows 28 apart (Windows pictures with every item given, 2026-11-13)
constexpr Screen kPauseInventory{"pause inventory", 7, {196, 224, 252, 280, 308, 336, 364}, 14, 86, 402, 0, 0, 0};
constexpr Screen kPauseSkills{"pause skills", 0, {}, 0, 0, 0, 0, 0, 0};
// breakdown-recomp patch (j: no mouse on LOAD GAME, 2026-11-16): the front end's save slots, four side by side 120
// apart from x 136 (y 137 to 212), and its "Load BREAKDOWN data?" YES and NO (Windows pictures, 2026-11-14)
constexpr Screen kLoadSlots{"load game", 4, {136, 256, 376, 496}, 56, 132, 216, 0, 0, 0, true};
constexpr Screen kLoadConfirm{"load confirm", 2, {251, 289}, 18, 360, 490, 0, 0, 0};

// a spot that is a button of its own when clicked (an arrow, a tab): the game's 640x480, the bits it sends
struct Zone {
    int16_t x0, y0, x1, y1;
    uint32_t button;
};
// INVENTORY & SKILLS: the arrows either side of the tabs, and the tab not showing
constexpr Zone kInventoryZones[] = {{56, 138, 86, 160, kLeft}, {554, 138, 584, 160, kRight}, {322, 138, 554, 160, kRight}};
constexpr Zone kSkillsZones[] = {{56, 138, 86, 160, kLeft}, {554, 138, 584, 160, kRight}, {86, 138, 318, 160, kLeft}};
// LOAD GAME: the arrows either side of the slots
constexpr Zone kLoadZones[] = {{556, 166, 590, 196, kRight}, {50, 166, 84, 196, kLeft}};
// SAVE GAME: the list's scroll arrows
constexpr Zone kSaveZones[] = {{64, 150, 86, 176, kUp}, {64, 368, 86, 394, kDown}};

// the pointer, in the game's 640x480 (window thread or harness writes, game thread reads)
std::mutex g_lock;
float g_x = -1, g_y = -1;  // -1: off the picture
uint32_t g_moves = 0;      // counts movements
int g_left = 0, g_right = 0;
std::atomic<int64_t> g_menu_seen{0};  // when a menu module last ran (steady clock ms)
int g_frame_left = 0;  // game thread: a left click taken by this frame's menu input (dropped by the next)
int64_t g_frame_left_ms = 0;  // when it was taken

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

// a menu's own progress toward the pointer
struct Drive {
    const Screen* screen = nullptr;
    uint32_t moves = 0;
    int target = -1;     // row to reach, -1 none
    uint32_t dir = 0;    // the last step sent toward it
    uint32_t click = 0;  // sent once the target is reached
    uint32_t skip = 0;   // rows the game steps over (greyed out, as LOAD GAME without saves): never aimed at again
    int sent_from = -1;  // the item a step was sent from; the next waits until the game has moved off it
    int waited = 0;      // frames waited for that
    int start = -1;      // the item highlighted when the target was set
    // breakdown-recomp patch (j, 2026-12-12: "I can have my mouse on the hexagon below music and it'll just flicker
    // highlighted options gallery and music constantly without me even moving my mouse"): steps sent toward the
    // target, and where the pointer was when it last chose one (it chooses again only once moved kMoveSlop from there)
    int steps = 0;
    int prev = -1;  // the item the last step was sent from
    float ax = -1, ay = -1;
};
Drive g_drive;

// inset: the item's area less that much on every side (hovering wants the pointer well inside an item, so one resting on
// the line between two never swaps them; a click takes the whole area)
int RowAt(const Screen& s, float x, float y, float inset = 0) {
    if (s.cols) {
        for (int r = 0; r < s.rows; r++)
            if (y >= s.y[r] - s.half + inset && y < s.y[r] + s.half - inset)
                for (int c = 0; c < s.cols; c++)
                    if (x >= s.cx[c] - s.half_x + inset && x < s.cx[c] + s.half_x - inset) return r * s.cols + c;
        return -1;
    }
    if (s.across) std::swap(x, y);
    if (x < s.x0 || x > s.x1) return -1;
    for (int r = 0; r < s.rows; r++)
        if (y >= s.y[r] - s.half + inset && y < s.y[r] + s.half - inset) return r;
    return -1;
}
constexpr float kMoveSlop = 3, kHoverInset = 3;  // the game's 640x480 pixels

void TestPointer();
// a menu runs: the pointer counts; a test run feeds its pointer here (its pad bypasses the keyboard's, which calls it
// otherwise) and, with prompt_icons 1, has the keyboard icons drawn
void Stamp() {
    g_menu_seen = NowMs();
#if defined(BREAKDOWN_APP) && !defined(MENU_MOUSE_TEST)
    if (app::Testing()) {
        TestPointer();
        PromptPad(0, false);
    }
#endif
}

// test runs log each step and click the mouse sends
bool TestLog() {
#ifdef MENU_MOUSE_TEST
    return true;
#elif defined(_WIN32)
    return app::Testing();
#else
    return false;
#endif
}
uint64_t TestFrameNow() {
#ifdef MENU_MOUSE_TEST
    return harness::g_frames.load();
#elif defined(_WIN32)
    return app::TestFrames();
#else
    return 0;
#endif
}

// before an idle function runs: add the mouse's step or click to the words it reads. cur: its highlighted item.
void Steer(const Screen& s, int cur, const InputBlock& in, const Zone* zones = nullptr, size_t n_zones = 0) {
    Stamp();
    Drive& d = g_drive;
    if (d.screen != &s) {  // another menu: forget the last one's aim, keep only movement from now on
        d = Drive{};
        d.screen = &s;
        std::lock_guard l(g_lock);
        d.moves = g_moves;
        d.ax = g_x, d.ay = g_y;
    }
    float x, y;
    uint32_t moves;
    {
        std::lock_guard l(g_lock);
        x = g_x, y = g_y, moves = g_moves;
    }
    // breakdown-recomp patch: a click no menu took within a quarter second is dropped: one made while no menu was
    // waiting (the title's fade into the main menu) chose the item under the pointer when the main menu came up (j)
    int left = NowMs() - g_frame_left_ms < 250 ? g_frame_left : 0;
    g_frame_left = 0;
    int row = x >= 0 ? RowAt(s, x, y) : -1;
    if (row >= 0 && (d.skip >> row & 1)) row = -1;  // a greyed item under the pointer: nothing to do
    if (moves != d.moves) {
        d.moves = moves;
        // only a real movement chooses (a few pixels from where it last did), and only with the pointer well inside
        // an item: the space between items and the lines between them change nothing
        if (std::fabs(x - d.ax) >= kMoveSlop || std::fabs(y - d.ay) >= kMoveSlop || (x < 0) != (d.ax < 0)) {
            d.ax = x, d.ay = y;
            int inside = x >= 0 ? RowAt(s, x, y, kHoverInset) : -1;
            if (inside >= 0 && (d.skip >> inside & 1)) inside = -1;
            if (inside >= 0 && inside != cur && inside != d.target && !d.click && !s.click_picks)
                d.target = inside, d.dir = 0, d.start = cur, d.steps = 0;
        }
    }
    // one step at a time: after a step the game gets a few frames to move its highlight before the next, so the
    // highlight never runs past the pointer and back
    bool waiting = false;
    if (d.sent_from >= 0) {
        if (cur == d.sent_from && ++d.waited < 6) waiting = true;
        else d.sent_from = -1, d.waited = 0;
    }
    uint32_t add_pressed = 0, add_repeat = 0;
    // breakdown-recomp patch: a click on an arrow or a tab is that button (j: the pause pages' arrows)
    for (size_t z = 0; left && z < n_zones; z++)
        if (x >= zones[z].x0 && x < zones[z].x1 && y >= zones[z].y0 && y < zones[z].y1) {
            add_repeat |= zones[z].button;
            left = 0;
            d.target = -1, d.click = 0;
        }
    if (left && row >= 0) {
        bool value = (s.values >> row & 1) && x >= s.value_x0;
        d.click = value ? (x < s.value_mid ? kLeft : kRight) : s.click_picks ? 0 : kA;
        d.target = row, d.dir = 0, d.start = cur, d.steps = 0;
    }
    if (d.target >= 0 && !waiting) {
        if (cur == d.target) {
            d.target = -1;
            if (d.click == kA) add_pressed |= kA;
            else add_repeat |= d.click;
            if (d.click == kA && s.a_both) add_repeat |= kA;
            d.click = 0;
        } else {
            uint32_t dir = d.target > cur ? (s.across ? kRight : kDown) : (s.across ? kLeft : kUp);
            if (s.cols) {  // a grid: the row first, then the column
                int tr = d.target / s.cols, cr = cur / s.cols;
                dir = tr != cr ? (tr > cr ? kDown : kUp) : (d.target > cur ? kRight : kLeft);
            }
            // the last step went the other way round (the highlight wrapped past the end: the target is an item the
            // game steps over, as Extras' empty third slot), or more steps than the menu has items: never reached
            bool wrapped = d.dir && d.sent_from < 0 && cur != d.prev &&
                           ((d.dir == kDown || d.dir == kRight) ? cur < d.prev : cur > d.prev);
            int most = s.cols ? s.rows * s.cols : std::max(s.rows, 1);
            if ((d.dir && dir != d.dir && !s.cols) || wrapped || d.steps >= most + 1) {
                // went past it: the game skips that item (greyed out); it is left alone from now on
                // the highlight goes back to where it was, so it never rests on an item the pointer is not on
                d.skip |= 1u << d.target;
                d.target = d.start >= 0 && d.start != cur && !(d.skip >> d.start & 1) ? d.start : -1;
                d.dir = 0, d.click = 0, d.start = -1, d.steps = 0;
            } else {
                (s.steps_pressed ? add_pressed : add_repeat) |= dir;
                d.dir = dir;
                d.sent_from = cur, d.waited = 0, d.prev = cur, d.steps++;
            }
        }
    }
    if (add_pressed) kernel::W32(in.pressed, kernel::R32(in.pressed) | add_pressed);
    if (add_repeat) kernel::W32(in.repeat, kernel::R32(in.repeat) | add_repeat);
#if defined(MENU_MOUSE_TEST) || defined(BREAKDOWN_APP)
    if ((add_pressed || add_repeat) && TestLog())
        LOGR("menu mouse: frame %llu %s item %d pointer row %d sends %X %X", (unsigned long long)TestFrameNow(),
             s.name, cur, row, add_pressed, add_repeat);
#endif
}

// the title screen: a left click is START, played as a pad press (the title asks which controller pressed it)
std::atomic<int64_t> g_start_until{0};
std::atomic<int64_t> g_title_ms{-1000000};  // the title's idle function last ran (game thread)
void Title() {
    Stamp();
    TitleShown();
    // breakdown-recomp patch (j, 2026-12-12: "the title screen sometimes skips straight into the game title menu a
    // bit fast before press any key or press start comes up ... Like it preregisters mouse clicks"). The front end's
    // input reader runs from the title's fade-in, before the title waits for START, and a click it took there was
    // kept until the title's first frame, which played it as START. A click counts only once the title waits: the
    // ones from before are dropped, and a click is START only while fresh.
    bool first = NowMs() - g_title_ms.load() > 500;
#if defined(MENU_MOUSE_TEST) || defined(BREAKDOWN_APP)
    if (first && TestLog())
        LOGR("menu mouse: frame %llu the title waits for START%s", (unsigned long long)TestFrameNow(),
             g_frame_left ? " (a click from before dropped)" : "");
#endif
    if (first) {
        std::lock_guard l(g_lock);
        g_left = 0;
        g_frame_left = 0;
    }
    g_title_ms = NowMs();
    if (g_frame_left && NowMs() - g_frame_left_ms < 250) g_start_until = NowMs() + 150;
    g_frame_left = 0;
}

uint8_t Byte(uint32_t va) { return *static_cast<const uint8_t*>(kernel::HostPtr(va)); }

#if defined(MENU_MOUSE_TEST) || defined(BREAKDOWN_APP)
#define MENU_POINTER_TEST 1
// harness: MENUPTR="frame:x,y[,L|R] ..." moves the pointer (game coordinates) and clicks at those frames; a Windows
// test run takes the same from its option menuptr (docs/testing.md)
uint64_t TestFrame() {
#ifdef MENU_MOUSE_TEST
    return harness::g_frames.load();
#else
    return app::TestFrames();
#endif
}
void TestPointer() {
#ifdef MENU_MOUSE_TEST
    static const char* e = std::getenv("MENUPTR");
#else
    static const std::string option = app::Testing() ? app::TestOption("menuptr") : std::string();
    static const char* e = option.empty() ? nullptr : option.c_str();
#endif
    if (!e) return;
    static uint64_t done = 0;
    uint64_t frame = TestFrame();
    for (const char* p = e; *p;) {
        unsigned long long f;
        float x, y;
        char c = 0;
        int n = 0;
        if (std::sscanf(p, "%llu:%f,%f%n", &f, &x, &y, &n) < 3) break;
        p += n;
        if (*p == ',') c = p[1], p += 2;
        while (*p == ' ' || *p == ';') p++;
        if (f <= done || f > frame) continue;
        done = f;
        std::lock_guard l(g_lock);
        if (x != g_x || y != g_y) g_moves++;
        g_x = x, g_y = y;
        if (c == 'L') g_left++;
        if (c == 'R') g_right++;
        LOGR("menu mouse: frame %llu pointer %.0f,%.0f %c", (unsigned long long)frame, x, y, c ? c : ' ');
    }
}
#endif

}  // namespace

// a front end or pause menu ran in the last quarter second: the mouse is a pointer, not the camera
bool MenuPointer() { return NowMs() - g_menu_seen.load() < 250; }

// pad 1 (keyboard_pad.cpp): the title's START

void MenuPointerPad(int port, input::Pad& pad) {
    PromptPad(port, pad.connected);  // before the keyboard marks the port connected
#ifdef MENU_MOUSE_TEST
    TestPointer();
#endif
    // breakdown-recomp patch: START is held only while the title still waits for it. Held on for its full 150 ms it
    // reached the main menu that comes up next, which took it as a choice of the item under the pointer (j: clicking
    // past the title opened whatever menu item was hovered)
    // j, 2026-11-17: at 60 fps 40 ms was two frames of the main menu with START still held, and one click still
    // went through the title and into the menu; the title's idle runs every frame (16.7 ms at 60), so 20 ms is gone
    if (port == 0 && NowMs() < g_start_until.load() && NowMs() - g_title_ms.load() > 20) g_start_until = 0;
    if (port == 0 && NowMs() < g_start_until.load()) {
        pad.connected = true;
        pad.buttons |= 0x10;
    }
}

// window thread: the pointer over the client area, mapped to the game's 640x480 as the picture is shown (centred in
// the window in its shape; in true widescreen the menus are squeezed back to 4:3 in the middle). true takes a click.
bool MenuPointerMessage(void* hwnd_, uint32_t msg, intptr_t lp) {
#ifdef BREAKDOWN_APP
    if (msg != WM_MOUSEMOVE && msg != WM_LBUTTONDOWN && msg != WM_RBUTTONDOWN) return false;
    if (!MenuPointer() || app::MenuOpen() || app::Testing()) return false;
    HWND hwnd = static_cast<HWND>(hwnd_);
    RECT r;
    GetClientRect(hwnd, &r);
    float w = float(r.right), h = float(r.bottom);
    if (w < 1 || h < 1) return false;
    float aspect = app::PictureAspect();
    float pw = aspect > 0 ? std::min(w, h * aspect) : w, ph = aspect > 0 ? pw / aspect : h;
    float px = (w - pw) / 2, py = (h - ph) / 2;
    // with the black bars hidden the shown part of the frame fills the picture: the whole 480 lines are taller
    float crop = app::FrameCrop(), fh = ph / (1 - 2 * crop), fy = py - crop * fh;
    // the menus' width: squeezed back to 4:3 in true widescreen (Fit screen, and 16:9, 21:9 and 32:9, which widen the
    // view too: app::WideView), the whole picture otherwise
    uint32_t ar = app::Get().aspect_ratio;
    float mw = ar == app::kAspectWide || app::FixedAspect(ar) > 0 ? fh * 4 / 3 : pw;
    float mx = px + (pw - mw) / 2;
    float cx = float(short(LOWORD(lp))), cy = float(short(HIWORD(lp)));
    float gx = (cx - mx) / mw * 640, gy = (cy - fy) / fh * 480;
    bool inside = gx >= 0 && gx < 640 && gy >= 0 && gy < 480;
    std::lock_guard l(g_lock);
    if (msg == WM_MOUSEMOVE) {
        float nx = inside ? gx : -1, ny = inside ? gy : -1;
        if (nx != g_x || ny != g_y) g_moves++;
        g_x = nx, g_y = ny;
        return false;
    }
    g_x = inside ? gx : -1, g_y = inside ? gy : -1;
    g_moves++;
    if (msg == WM_LBUTTONDOWN) g_left++;
    else g_right++;
    return true;
#else
    (void)hwnd_, (void)msg, (void)lp;
    return false;
#endif
}

}  // namespace breakdown

using namespace breakdown;

// a menu module's input reader (block): the front end's (0x3EA530, title and menus) and the pause module's
// (0x3EA6B0) mean the mouse points. A right click is B on any of their screens; a left click is kept for this
// frame's idle function, if it is one of the menus below, and dropped otherwise.
X86_EXTERN_FUNC(__imp__sub_00113610);
X86_FUNC(sub_00113610) {
    uint32_t block = kernel::R32(ctx.esp + 4);
    __imp__sub_00113610(ctx, base);
    // breakdown-recomp patch (j's v0.8.2 play test): Extras' MUSIC PLAYER (0x3EB948) and GALLERY (0x3EB9B0) too
    const uint32_t bit = block == 0x3EA530 ? 1u : block == 0x3EA6B0 ? 2u : block == 0x3EB948 ? 4u : block == 0x3EB9B0 ? 8u : 0u;
    if (!bit) return;
    Stamp();

    int left, right;
    {
        std::lock_guard l(g_lock);
        left = g_left, right = g_right;
        g_left = g_right = 0;
    }
    // both readers can run in one frame (the front end's block is read during the pause menu too): a click is kept
    // until a menu's idle function takes it, not overwritten by the other reader's empty one (2026-11-08: clicks in
    // the pause menu and the options were lost that way)
    if (left) g_frame_left = left, g_frame_left_ms = NowMs();
    // B goes into each block once, whichever menu is reading
    static uint32_t b_pending = 0;  // bit 0 front end, bit 1 pause, bit 2 music player, bit 3 gallery
    static int64_t b_until = 0;
    if (right) {
        b_pending = 15, b_until = NowMs() + 100;
        g_drive.target = -1, g_drive.click = 0;
        g_frame_left = 0;
        if (TestLog())
            LOGR("menu mouse: frame %llu back (B)", (unsigned long long)TestFrameNow());
    }
    if ((b_pending & bit) && NowMs() < b_until) {
        kernel::W32(block + 0x44, kernel::R32(block + 0x44) | kB);
        b_pending &= ~bit;
    }
}

#define MENU_IDLE(addr, screen, cursor, block)              \
    X86_EXTERN_FUNC(__imp__sub_##addr);                     \
    X86_FUNC(sub_##addr) {                                  \
        Steer(screen, int(int8_t(Byte(cursor))), block);    \
        __imp__sub_##addr(ctx, base);                       \
    }

// the main menu also shows the build number (build_tag.cpp)
X86_EXTERN_FUNC(__imp__sub_0011C4C0);
X86_FUNC(sub_0011C4C0) {
    TitleShown();
#if defined(MENU_MOUSE_TEST) || defined(BREAKDOWN_APP)
    static int64_t main_ms = -1000000;
    if (NowMs() - main_ms > 500 && TestLog())
        LOGR("menu mouse: frame %llu the main menu is up", (unsigned long long)TestFrameNow());
    main_ms = NowMs();
#endif
    Steer(kMain, int(int8_t(Byte(0x3EA594))), kFrontEnd);
    __imp__sub_0011C4C0(ctx, base);
}
MENU_IDLE(00119BA0, kNewGame, 0x3EA595, kFrontEnd)
MENU_IDLE(0011C140, kOptions, 0x3EA597, kFrontEnd)
MENU_IDLE(0011AD70, kGameOptions, 0x3EA598, kFrontEnd)
MENU_IDLE(00119F30, kController, 0x3EA59B, kFrontEnd)
MENU_IDLE(0011A700, kAdjust, 0x3EA59A, kFrontEnd)
MENU_IDLE(0011A450, kSound, 0x3EA599, kFrontEnd)
MENU_IDLE(0011A960, kExtras, 0x3EA59C, kFrontEnd)

// the pause menu: (object), its item at +0x70
X86_EXTERN_FUNC(__imp__sub_00127090);
X86_FUNC(sub_00127090) {
    uint32_t obj = kernel::R32(ctx.esp + 4);
    Steer(kPauseMain, int(int8_t(Byte(obj + 0x70))), kPause);
    __imp__sub_00127090(ctx, base);
}

// the pause module's OPTIONS list and its pages: (object), the item of each in a byte of its own
#define PAUSE_IDLE(addr, screen, field)                                              X86_EXTERN_FUNC(__imp__sub_##addr);                                              X86_FUNC(sub_##addr) {                                                               uint32_t obj = kernel::R32(ctx.esp + 4);                                         Steer(screen, int(int8_t(Byte(obj + field))), kPause);                           __imp__sub_##addr(ctx, base);                                                }
PAUSE_IDLE(001262C0, kPauseOptions, 0x75)
PAUSE_IDLE(001244C0, kPauseGame, 0x76)
PAUSE_IDLE(00124AE0, kPauseController, 0x77)
PAUSE_IDLE(00124720, kPauseAdjust, 0x78)
PAUSE_IDLE(001248E0, kPauseSound, 0x79)

// the title screen, waiting for START
X86_EXTERN_FUNC(__imp__sub_0011CC70);
X86_FUNC(sub_0011CC70) {
    Title();
    __imp__sub_0011CC70(ctx, base);
}

// breakdown-recomp patch (j: no mouse in the save menu, the quit menu, inventory & skills; 2026-11-11). The pause
// module's other pages, found by their reads of its input words and a test run that opened each:
// SAVE GAME 0x126C80 (slot in +0x74, 0..9, slots that cannot be used are stepped over; five rows show and the list
// scrolls only to keep the slot in view, so the top row is followed here from the slot it starts on, 0),
// RESTART 0x1229C0 (+0x7A) and QUIT GAME 0x126100 (+0x7B), whose byte is 1 on the upper choice (UP sets 1, DOWN 0),
// INVENTORY 0x1242E0 and SKILLS 0x122780 (the tab in +0x71, RIGHT and LEFT switch it; their lists are not
// pointed at yet).
X86_EXTERN_FUNC(__imp__sub_00126C80);
X86_FUNC(sub_00126C80) {
    uint32_t obj = kernel::R32(ctx.esp + 4);
    static uint32_t last_obj = 0;
    static int top = 0;
    int slot = int(int8_t(Byte(obj + 0x74)));
    if (g_drive.screen != &kPauseSave || obj != last_obj) top = 0;
    last_obj = obj;
    if (slot < top) top = slot;
    if (slot > top + kPauseSave.rows - 1) top = slot - (kPauseSave.rows - 1);
    Steer(kPauseSave, slot - top, kPause, kSaveZones, std::size(kSaveZones));
    __imp__sub_00126C80(ctx, base);
}
// breakdown-recomp patch: LOAD GAME (j, 2026-11-16). The slot list's idle function 0x11AC30 keeps the slot in 0x3EA596
// (0..9; LEFT and RIGHT step it from the repeat word, A or START loads, B goes back) and shows four slots, scrolling
// only to keep the slot in view, so the first one showing is followed here from the slot it starts on, as for SAVE GAME.
// Its "Load BREAKDOWN data?" question 0x1196C0: (object), bit 1 of +0x94 set while NO is highlighted (UP clears it, DOWN
// sets it).
X86_EXTERN_FUNC(__imp__sub_0011AC30);
X86_FUNC(sub_0011AC30) {
    static int first = 0;
    int slot = int(int8_t(Byte(0x3EA596)));
    if (g_drive.screen != &kLoadSlots) first = 0;
    if (slot < first) first = slot;
    if (slot > first + kLoadSlots.rows - 1) first = slot - (kLoadSlots.rows - 1);
    Steer(kLoadSlots, slot - first, kFrontEnd, kLoadZones, std::size(kLoadZones));
    __imp__sub_0011AC30(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_001196C0);
X86_FUNC(sub_001196C0) {
    uint32_t obj = kernel::R32(ctx.esp + 4);
    Steer(kLoadConfirm, kernel::R32(obj + 0x94) & 2 ? 1 : 0, kFrontEnd);
    __imp__sub_001196C0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_001229C0);
X86_FUNC(sub_001229C0) {
    uint32_t obj = kernel::R32(ctx.esp + 4);
    Steer(kPauseRestart, Byte(obj + 0x7A) ? 0 : 1, kPause);
    __imp__sub_001229C0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00126100);
X86_FUNC(sub_00126100) {
    uint32_t obj = kernel::R32(ctx.esp + 4);
    Steer(kPauseQuit, Byte(obj + 0x7B) ? 0 : 1, kPause);
    __imp__sub_00126100(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_001242E0);
X86_FUNC(sub_001242E0) {
    // breakdown-recomp patch: its list (item in +0x72, 0xFF with none; empty rows are stepped over)
    int8_t item = int8_t(Byte(kernel::R32(ctx.esp + 4) + 0x72));
    Steer(kPauseInventory, item, kPause, kInventoryZones, std::size(kInventoryZones));
    __imp__sub_001242E0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00122780);
X86_FUNC(sub_00122780) {
    Steer(kPauseSkills, -1, kPause, kSkillsZones, std::size(kSkillsZones));
    __imp__sub_00122780(ctx, base);
}

// breakdown-recomp patch (j, 2026-11-12: no mouse on the Game Over screen, nor in QUIT GAME's "Quit without saving.
// Is this okay?"). The second confirmation is the pause page 0x123BC0, its choice in +0x7C (1 YES, 0 NO), hooked as
// RESTART. The Game Over menu is an object of its own (+0x1C 0x217670 "MT_GAMEOVER", update 0x1139D0) that keeps its
// own input block at +0x64 (pressed at +0xA8, repeat at +0xB0), filled by 0x112C40 or 0x112A80 at the start of its
// update; in its waiting state (+0x34 == 4) up or down toggles RETRY / QUIT GAME (+0x4C, 0 or 1) and A takes it
// (found by diffing memory before and after a DOWN in a test that died). The fillers are hooked: after they fill the
// Game Over object's block, the mouse's step or click is added to it.
X86_EXTERN_FUNC(__imp__sub_00123BC0);
X86_FUNC(sub_00123BC0) {
    uint32_t obj = kernel::R32(ctx.esp + 4);
    Steer(kPauseQuitConfirm, Byte(obj + 0x7C) ? 0 : 1, kPause);
    __imp__sub_00123BC0(ctx, base);
}
namespace {
void GameOverInput(uint32_t block) {
    uint32_t obj = block - 0x64;
    if (block < 0x10000 || kernel::R32(obj + 0x1C) != 0x217670 || kernel::R32(obj + 0x34) != 4) return;
    {  // its clicks: the menus' input reader (0x113610) may not run here
        std::lock_guard l(g_lock);
        if (g_left) g_frame_left = g_left, g_frame_left_ms = NowMs();
        g_left = g_right = 0;
    }
    Steer(kGameOver, int(kernel::R32(obj + 0x4C)), InputBlock{block + 0x44, block + 0x4C});
}
}  // namespace
X86_EXTERN_FUNC(__imp__sub_00112C40);
X86_FUNC(sub_00112C40) {
    uint32_t block = kernel::R32(ctx.esp + 4);
    __imp__sub_00112C40(ctx, base);
    GameOverInput(block);
}
X86_EXTERN_FUNC(__imp__sub_00112A80);
X86_FUNC(sub_00112A80) {
    uint32_t block = kernel::R32(ctx.esp + 4);
    __imp__sub_00112A80(ctx, base);
    GameOverInput(block);
}

// breakdown-recomp patch (j's v0.8.2 play test: "In the gallery I can't use my mouse to select items ... I want to be
// able to select gallery items by hovering my mouse over them and clicking"). Extras' GALLERY and MUSIC PLAYER are
// objects of their own, each with its own input block filled by the menus' reader (0x113610): the gallery's 0x3EB9B0
// (filled from 0x134C70), the music player's 0x3EB948 (from 0x133B60).
// GALLERY 0x1352E0 (object): the picture in +0x78, 0..19 in rows of five; the repeat word's UP and DOWN step a row
// (five), LEFT and RIGHT one, with wrapping; A or START opens it (a locked one buzzes), B goes back. Its 20 frames on
// the 640x480 screen, 100 apart from x 121 and 80 apart from y 120 (Windows pictures, 2026-12-11). The open picture's
// own idle (0x1351A0) takes B as well: a right click closes it.
// MUSIC PLAYER 0x134240 (object): which control has the focus in +0x88, 0 the volume knob, 1 stop, 2 play, 3 previous,
// 4 next (its jump table 0x134460); LEFT and RIGHT (repeat word) step it, wrapping; A (pressed) stops or plays, A
// (repeat) steps to the previous or next track. The track in +0xBC (0..28; 0x134010 / 0x134070 step it, playing it
// when music plays), stepped by UP and DOWN in the pressed word while the focus is not on the knob; nine of the tracks
// show, 18 lines apart from y 111, the list scrolling to keep the track in view. The knob's volume (+0xA4, 0..10)
// follows UP and DOWN held (0x3EB988, read by 0x1337B0) while it has the focus; its arrows are at 130,309 and 130,412.
namespace {
constexpr InputBlock kGalleryIn{0x3EB9F4, 0x3EB9FC}, kMusicIn{0x3EB98C, 0x3EB994};
constexpr uint32_t kMusicHeld = 0x3EB988;
constexpr Screen kGallery{"gallery", 4, {120, 200, 280, 360}, 40, 0, 0, 0, 0, 0, false, 5, {121, 221, 321, 421, 521}, 50};
// the knob, stop, play, previous and next across, from y 335 to 395
constexpr Screen kMusicControls{"music player", 5, {130, 213, 291, 369, 425}, 28, 335, 395, 0, 0, 0, true, 0, {}, 0, false, true};
constexpr Screen kMusicTracks{"music player tracks", 9, {111, 129, 147, 165, 183, 201, 219, 237, 255}, 9, 175, 490, 0, 0, 0,
                              false, 0, {}, 0, true, false, true};
constexpr Zone kVolumeZones[] = {{116, 298, 144, 321, kUp}, {116, 400, 144, 426, kDown}};
}  // namespace
X86_EXTERN_FUNC(__imp__sub_001352E0);
X86_FUNC(sub_001352E0) {
    uint32_t obj = kernel::R32(ctx.esp + 4);
    Steer(kGallery, int(kernel::R32(obj + 0x78)), kGalleryIn);
    __imp__sub_001352E0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00134240);
X86_FUNC(sub_00134240) {
    uint32_t obj = kernel::R32(ctx.esp + 4);
    int focus = int(kernel::R32(obj + 0x88)), track = int(kernel::R32(obj + 0xBC));
    static uint32_t last_obj = 0;
    static int top = 0;      // the first track showing, followed from the first, 0
    static int volume = 0;   // a click on the knob's arrows waiting for the knob's focus: 1 up, -1 down
    if (obj != last_obj) top = 0, volume = 0;
    last_obj = obj;
    if (track < top) top = track;
    if (track > top + kMusicTracks.rows - 1) top = track - (kMusicTracks.rows - 1);
    float x, y;
    {
        std::lock_guard l(g_lock);
        x = g_x, y = g_y;
    }
    // a click on the volume arrows: the knob takes the focus, then one step of the volume
    bool left_now = g_frame_left && NowMs() - g_frame_left_ms < 250;
    for (const Zone& z : kVolumeZones)
        if (left_now && x >= z.x0 && x < z.x1 && y >= z.y0 && y < z.y1) {
            volume = z.button == kUp ? 1 : -1;
            g_frame_left = 0;
            g_drive = Drive{};
            g_drive.screen = &kMusicControls;
            {
                std::lock_guard l(g_lock);
                g_drive.moves = g_moves;
            }
            if (focus != 0) g_drive.target = 0, g_drive.start = focus;
        }
    if (volume && focus == 0 && g_drive.target < 0) {
        kernel::W32(kMusicHeld, kernel::R32(kMusicHeld) | (volume > 0 ? kUp : kDown));
        if (TestLog()) LOGR("menu mouse: frame %llu music player volume %s", (unsigned long long)TestFrameNow(), volume > 0 ? "up" : "down");
        volume = 0;
    }
    // the track list answers clicks (the tracks are stepped with the focus off the knob: it moves to stop first)
    bool on_tracks = x >= kMusicTracks.x0 && x <= kMusicTracks.x1 && y >= kMusicTracks.y[0] - kMusicTracks.half &&
                     y < kMusicTracks.y[kMusicTracks.rows - 1] + kMusicTracks.half;
    if (on_tracks && !volume) {
        if (focus == 0 && left_now) kernel::W32(kMusicIn.repeat, kernel::R32(kMusicIn.repeat) | kRight);
        if (focus != 0) Steer(kMusicTracks, track - top, kMusicIn);
        else Stamp();
    } else {
        Steer(kMusicControls, focus, kMusicIn);
    }
    __imp__sub_00134240(ctx, base);
}
