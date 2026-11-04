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
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <mutex>

#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

#if !defined(_WIN32) && __has_include("harness.h")
#include "harness.h"
#define MENU_MOUSE_TEST 1
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "app/app.h"
#endif

namespace breakdown {

void TitleShown();  // build_tag.cpp: the build number shows on the title and the main menu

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
    int16_t y[6];
    int16_t half;        // half a row's height
    int16_t x0, x1;      // the rows' extent
    uint8_t values;      // bit per row
    int16_t value_x0, value_mid;
};

constexpr Screen kMain{"main menu", 4, {179, 216, 253, 290}, 18, 0, 600, 0, 0, 0};
constexpr Screen kNewGame{"new game", 4, {179, 216, 253, 290}, 18, 0, 600, 0, 0, 0};
constexpr Screen kOptions{"options", 4, {141, 179, 216, 253}, 18, 0, 600, 0, 0, 0};
constexpr Screen kGameOptions{"game options", 5, {179, 216, 253, 290, 327}, 18, 0, 630, 0x0F, 400, 510};
constexpr Screen kController{"controller settings", 5, {140, 177, 214, 251, 324}, 18, 0, 630, 0x0F, 532, 562};
constexpr Screen kAdjust{"adjust screen", 3, {179, 216, 290}, 18, 0, 630, 0x03, 400, 510};
constexpr Screen kSound{"sound settings", 4, {179, 216, 253, 327}, 18, 0, 630, 0x07, 400, 510};
constexpr Screen kExtras{"extras", 3, {179, 216, 253}, 18, 0, 600, 0, 0, 0};
constexpr Screen kPauseMain{"pause", 6, {125, 153, 181, 209, 237, 265}, 14, 62, 578, 0, 0, 0};

// the pointer, in the game's 640x480 (window thread or harness writes, game thread reads)
std::mutex g_lock;
float g_x = -1, g_y = -1;  // -1: off the picture
uint32_t g_moves = 0;      // counts movements
int g_left = 0, g_right = 0;
std::atomic<int64_t> g_menu_seen{0};  // when a menu module last ran (steady clock ms)
int g_frame_left = 0;  // game thread: a left click taken by this frame's menu input (dropped by the next)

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
};
Drive g_drive;

int RowAt(const Screen& s, float x, float y) {
    if (x < s.x0 || x > s.x1) return -1;
    for (int r = 0; r < s.rows; r++)
        if (y >= s.y[r] - s.half && y < s.y[r] + s.half) return r;
    return -1;
}

void Stamp() { g_menu_seen = NowMs(); }

// before an idle function runs: add the mouse's step or click to the words it reads. cur: its highlighted item.
void Steer(const Screen& s, int cur, const InputBlock& in) {
    Stamp();
    Drive& d = g_drive;
    if (d.screen != &s) {  // another menu: forget the last one's aim, keep only movement from now on
        d = Drive{};
        d.screen = &s;
        std::lock_guard l(g_lock);
        d.moves = g_moves;
    }
    float x, y;
    uint32_t moves;
    {
        std::lock_guard l(g_lock);
        x = g_x, y = g_y, moves = g_moves;
    }
    int left = g_frame_left;
    g_frame_left = 0;
    int row = x >= 0 ? RowAt(s, x, y) : -1;
    if (moves != d.moves) {
        d.moves = moves;
        if (row >= 0 && row != d.target && !d.click) d.target = row, d.dir = 0;
    }
    uint32_t add_pressed = 0, add_repeat = 0;
    if (left && row >= 0) {
        bool value = (s.values >> row & 1) && x >= s.value_x0;
        d.click = value ? (x < s.value_mid ? kLeft : kRight) : kA;
        d.target = row, d.dir = 0;
    }
    if (d.target >= 0) {
        if (cur == d.target) {
            d.target = -1;
            if (d.click == kA) add_pressed |= kA;
            else add_repeat |= d.click;
            d.click = 0;
        } else {
            uint32_t dir = d.target > cur ? kDown : kUp;
            if (d.dir && dir != d.dir) {
                d.target = -1, d.click = 0;  // went past it: the game skips that item (greyed out)
            } else {
                add_repeat |= dir;
                d.dir = dir;
            }
        }
    }
    if (add_pressed) kernel::W32(in.pressed, kernel::R32(in.pressed) | add_pressed);
    if (add_repeat) kernel::W32(in.repeat, kernel::R32(in.repeat) | add_repeat);
#ifdef MENU_MOUSE_TEST
    if (add_pressed || add_repeat)
        LOGR("menu mouse: frame %llu %s item %d pointer row %d sends %X %X", (unsigned long long)harness::g_frames.load(),
             s.name, cur, row, add_pressed, add_repeat);
#endif
}

// the title screen: a left click is START, played as a pad press (the title asks which controller pressed it)
std::atomic<int64_t> g_start_until{0};
void Title() {
    Stamp();
    TitleShown();
    if (g_frame_left) g_start_until = NowMs() + 150;
    g_frame_left = 0;
}

uint8_t Byte(uint32_t va) { return *static_cast<const uint8_t*>(kernel::HostPtr(va)); }

#ifdef MENU_MOUSE_TEST
// harness: MENUPTR="frame:x,y[,L|R] ..." moves the pointer (game coordinates) and clicks at those frames
void TestPointer() {
    static const char* e = std::getenv("MENUPTR");
    if (!e) return;
    static uint64_t done = 0;
    uint64_t frame = harness::g_frames.load();
    for (const char* p = e; *p;) {
        unsigned long long f;
        float x, y;
        char c = 0;
        int n = 0;
        if (std::sscanf(p, "%llu:%f,%f%n", &f, &x, &y, &n) < 3) break;
        p += n;
        if (*p == ',') c = p[1], p += 2;
        while (*p == ' ') p++;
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
void PromptPad(int port, bool connected);  // prompt_icons.cpp

void MenuPointerPad(int port, input::Pad& pad) {
    PromptPad(port, pad.connected);  // before the keyboard marks the port connected
#ifdef MENU_MOUSE_TEST
    TestPointer();
#endif
    if (port == 0 && NowMs() < g_start_until.load()) {
        pad.connected = true;
        pad.buttons |= 0x10;
    }
}

// window thread: the pointer over the client area, mapped to the game's 640x480 as the picture is shown (centred in
// the window in its shape; in true widescreen the menus are squeezed back to 4:3 in the middle). true takes a click.
bool MenuPointerMessage(void* hwnd_, uint32_t msg, intptr_t lp) {
#ifdef _WIN32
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
    float mw = app::Get().aspect_ratio == app::kAspectWide ? ph * 4 / 3 : pw;  // the menus' width
    float mx = px + (pw - mw) / 2;
    float cx = float(short(LOWORD(lp))), cy = float(short(HIWORD(lp)));
    float gx = (cx - mx) / mw * 640, gy = (cy - py) / ph * 480;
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
    if (block != 0x3EA530 && block != 0x3EA6B0) return;
    Stamp();

    int left, right;
    {
        std::lock_guard l(g_lock);
        left = g_left, right = g_right;
        g_left = g_right = 0;
    }
    g_frame_left = left;
    if (right) {
        kernel::W32(block + 0x44, kernel::R32(block + 0x44) | kB);
        g_drive.target = -1, g_drive.click = 0;
        g_frame_left = 0;
#ifdef MENU_MOUSE_TEST
        LOGR("menu mouse: frame %llu back (B) in block %08X", (unsigned long long)harness::g_frames.load(), block);
#endif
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

// the title screen, waiting for START
X86_EXTERN_FUNC(__imp__sub_0011CC70);
X86_FUNC(sub_0011CC70) {
    Title();
    __imp__sub_0011CC70(ctx, base);
}
