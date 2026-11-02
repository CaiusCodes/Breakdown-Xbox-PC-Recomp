// Mouse look for Breakdown (docs/input-plan.md).
//
// The game turns the view in its scripts, from a right stick value the controller code (0x53CA0) stores per player
// as a whole number: obj+0x10 right X, obj+0x14 right Y, about -255..255, after cutting it to multiples of 32. The
// scripts read it through natives that scale it by 1/220. Measured in the harness (yaw and pitch per 30 fps frame):
// (all per frame at 30 fps; the game scales them by its measured frame time, so at 60 fps they halve: FrameScale)
// - yaw is continuous in the stored value: nothing up to 72, a ramp to 96, then 0.06 degrees per unit up to a cap of
//   8.56 degrees at 220. Only the controller code's cut to multiples of 32 makes stick turning coarse.
// - pitch moves in fixed steps (1.17, 1.98, 3.17, 4.77, 6.37, 8.35, 10.37 degrees) whatever the value in a band;
//   a positive value tilts the view down.
// - the first frame of a turn moves about 68% of the steady rate; there is no momentum after release.
// - turning left (negative) is 86.6% as fast as right after the first frame (a fixed share at every value).
// There is no angle in memory to set: the camera is rebuilt each frame from matrices the scripts rotate. So the mouse
// writes the value after the cut, solving the measured response for the angle the mouse asks for, and carries what
// the game could not turn this frame (the cap, the pitch steps) into the next. A real pad's right stick wins.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

#if !defined(_WIN32) && __has_include("harness.h")
#include <cstdio>
#include "harness.h"
#define MOUSE_TEST_AID 1
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {

void OnWheel(int delta);  // src/common/keyboard_pad.cpp: the wheel as d-pad presses

// settings.toml: mouse_look, mouse_sensitivity (percent; 100 = 0.04 degrees per count), mouse_invert_y
bool g_mouse_look = true;
uint32_t g_mouse_sensitivity = 100;
bool g_mouse_invert_y = false;

namespace {

std::atomic<int32_t> g_dx{0}, g_dy{0};  // raw counts the game has not taken yet

// yaw per frame (degrees) at a stored value, steady state
struct Point { float v, deg; };
constexpr Point kYaw[] = {{72, 0},      {80, 0.115f}, {88, 0.435f}, {96, 1.12f},  {104, 1.60f},
                          {112, 2.09f}, {120, 2.56f}, {128, 3.04f}, {144, 4.00f}, {160, 4.97f},
                          {176, 5.92f}, {192, 6.89f}, {208, 7.84f}, {220, 8.56f}};
constexpr float kFirstFrame = 0.68f;  // share of the steady rate on the first frame of a turn
constexpr float kLeftRate = 0.866f;   // a negative value (left) turns at this share of the table, after the first frame
constexpr float kRightRate = 1.04f;   // and a positive one at this (harness: 30 degrees asked turned 31.2 with 1.0)
// pitch steps: the value written for each, and its degrees per frame
constexpr Point kPitch[] = {{0, 0},         {100, 1.17f},  {120, 1.98f}, {150, 3.17f},
                            {170, 4.77f},   {200, 6.37f},  {215, 8.35f}, {240, 10.37f}};
constexpr float kMaxPending = 90;  // degrees the mouse may run ahead of the view

// the value that turns by deg this frame (deg >= 0), and what it turns by
int YawValue(float deg, float scale, float& turned) {
    turned = 0;
    if (deg <= kYaw[1].deg * scale * 0.5f) return 0;
    for (size_t i = 1; i < std::size(kYaw); i++) {
        float lo = kYaw[i - 1].deg * scale, hi = kYaw[i].deg * scale;
        if (deg <= hi) {
            float t = (deg - lo) / (hi - lo);
            int v = int(std::lround(kYaw[i - 1].v + t * (kYaw[i].v - kYaw[i - 1].v)));
            turned = lo + (float(v) - kYaw[i - 1].v) / (kYaw[i].v - kYaw[i - 1].v) * (hi - lo);
            return v;
        }
    }
    turned = kYaw[std::size(kYaw) - 1].deg * scale;
    return int(kYaw[std::size(kYaw) - 1].v);
}

int PitchValue(float deg, float frame, float& turned) {
    size_t best = 0;
    for (size_t i = 1; i < std::size(kPitch); i++)
        if (std::fabs(kPitch[i].deg * frame - deg) < std::fabs(kPitch[best].deg * frame - deg)) best = i;
    turned = kPitch[best].deg * frame;
    return int(kPitch[best].v);
}

// this frame's length over a 30 fps frame: the game steps its turns by the frame time it measured (0x29BD3C, seconds),
// and the tables above were measured at 30 fps (frame_rate.cpp)
float FrameScale() {
    uint32_t u = kernel::R32(0x29BD3C);
    float dt;
    std::memcpy(&dt, &u, 4);
    if (!(dt > 0)) return 1;
    return std::clamp(dt * 30.0f, 0.25f, 2.0f);
}

void Apply(uint32_t obj) {
    int16_t player = int16_t(kernel::R32(obj + 2) & 0xFFFF);
    if (player != 0) return;
    int32_t dx = g_dx.exchange(0), dy = g_dy.exchange(0);
#ifdef MOUSE_TEST_AID
    // harness test aid: MOUSE_TEST=dx,dy,from,to feeds those counts each frame from frame from to before frame to
    // (no window or mouse in the harness) and logs the view's yaw and pitch from frame from
    static const char* test = std::getenv("MOUSE_TEST");
    static int test_args[4] = {};
    static bool parsed = test && std::sscanf(test, "%d,%d,%d,%d", &test_args[0], &test_args[1], &test_args[2], &test_args[3]) == 4;
    long frame = long(harness::g_frames.load());
    if (parsed && frame >= test_args[2]) {
        if (frame < test_args[3]) {
            dx = test_args[0];
            dy = test_args[1];
        }
        auto f = [](uint32_t a) { uint32_t u = kernel::R32(a); float x; std::memcpy(&x, &u, 4); return x; };
        LOGR("mouse test: frame %ld dx %d yaw %.3f pitch %.3f", frame, dx, std::atan2(f(0x29BC50), f(0x29BC58)) * 57.29578f,
             std::asin(std::clamp(f(0x29BC54), -1.0f, 1.0f)) * 57.29578f);
    }
#endif
    static float pend_yaw = 0, pend_pitch = 0;
    static bool turning = false;
    if (!g_mouse_look) {
        pend_yaw = pend_pitch = 0;
        return;
    }
    float k = 0.04f * float(g_mouse_sensitivity) / 100.0f, fscale = FrameScale();
    pend_yaw = std::clamp(pend_yaw + float(dx) * k, -kMaxPending, kMaxPending);
    // pend_pitch > 0 looks down: a positive stored value tilts the view down (the key/pad up stores a negative one)
    pend_pitch = std::clamp(pend_pitch + float(dy) * k * (g_mouse_invert_y ? -1.0f : 1.0f), -kMaxPending, kMaxPending);

    // the pad's own right stick wins; the mouse's backlog is dropped
    if (kernel::R32(obj + 0x10) != 0) {
        pend_yaw = 0;
        turning = false;
    } else {
        float turned;
        int v = YawValue(std::fabs(pend_yaw), fscale * (turning ? (pend_yaw < 0 ? kLeftRate : kRightRate) : kFirstFrame), turned);
        turning = v != 0;
        if (v) {
            kernel::W32(obj + 0x10, uint32_t(pend_yaw > 0 ? v : -v));
            pend_yaw -= pend_yaw > 0 ? turned : -turned;
        }
    }
    if (kernel::R32(obj + 0x14) != 0) {
        pend_pitch = 0;
    } else {
        float turned;
        int v = PitchValue(std::fabs(pend_pitch), fscale, turned);
        if (v) {
            kernel::W32(obj + 0x14, uint32_t(pend_pitch > 0 ? v : -v));
            pend_pitch -= pend_pitch > 0 ? turned : -turned;
        }
    }
}

#ifdef _WIN32
bool g_captured = false;

void Capture(HWND hwnd) {
    if (g_captured) return;
    RECT r;
    GetClientRect(hwnd, &r);
    MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&r), 2);
    ClipCursor(&r);
    while (ShowCursor(FALSE) >= 0) {
    }
    g_captured = true;
}

void Release() {
    if (!g_captured) return;
    ClipCursor(nullptr);
    while (ShowCursor(TRUE) < 0) {
    }
    g_captured = false;
    g_dx = 0;
    g_dy = 0;
}
#endif

}  // namespace

// the game window is up: raw mouse input to it
void MouseWindow(void* hwnd) {
#ifdef _WIN32
    RAWINPUTDEVICE dev{0x01, 0x02, 0, static_cast<HWND>(hwnd)};  // generic desktop, mouse
    if (!RegisterRawInputDevices(&dev, 1, sizeof(dev))) LOGR("mouse: raw input not available (%lu)", GetLastError());
#else
    (void)hwnd;
#endif
}

// window thread: raw mouse counts while the window has the cursor; the cursor is held in the window while mouse look
// is on, the window is in front and the F1 menu is closed
bool MouseMessage(void* hwnd_, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result) {
#ifdef _WIN32
    HWND hwnd = static_cast<HWND>(hwnd_);
    (void)result;
    switch (msg) {
        case WM_INPUT: {
            bool want = g_mouse_look && !app::MenuOpen() && GetForegroundWindow() == hwnd && !IsIconic(hwnd);
            if (!want) {
                Release();
                break;
            }
            RAWINPUT in;
            UINT size = sizeof(in);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &in, &size, sizeof(RAWINPUTHEADER)) == UINT(-1))
                break;
            if (in.header.dwType != RIM_TYPEMOUSE || (in.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) break;
            if (!g_captured) {
                Capture(hwnd);  // the first movement takes the cursor; that one is not a turn
                break;
            }
            g_dx += in.data.mouse.lLastX;
            g_dy += in.data.mouse.lLastY;
            break;
        }
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) Release();
            break;
        case WM_KEYDOWN:
            if (wp == VK_F1) Release();  // the settings menu opens: the cursor is the menu's
            break;
        case WM_MOUSEWHEEL:
            OnWheel(GET_WHEEL_DELTA_WPARAM(wp));  // d-pad presses (keyboard_pad.cpp); ImGui has had it already
            break;
        case WM_KILLFOCUS:
        case WM_DESTROY:
            Release();
            break;
        case WM_SIZE:
        case WM_MOVE:
            if (g_captured) {
                Release();
                Capture(hwnd);
            }
            break;
    }
#else
    (void)hwnd_, (void)msg, (void)wp, (void)lp, (void)result;
#endif
    return false;
}

void BindingsMenu();  // src/common/keyboard_pad.cpp

// the F1 menu's Controls section
void MouseMenu() {
#ifdef _WIN32
    if (!ImGui::CollapsingHeader("Controls", ImGuiTreeNodeFlags_DefaultOpen)) return;
    bool changed = ImGui::Checkbox("Mouse look", &g_mouse_look);
    int sens = int(g_mouse_sensitivity);
    if (ImGui::SliderInt("Mouse sensitivity", &sens, 10, 400, "%d%%")) {
        g_mouse_sensitivity = uint32_t(sens);
        changed = true;
    }
    changed |= ImGui::Checkbox("Invert mouse Y", &g_mouse_invert_y);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("The mouse turns the view through the game's right stick, finer than a pad allows. Up and down "
                       "move in the game's own steps. The cursor is held while the game is in front.");
    ImGui::PopStyleColor();
    if (changed) app::Save();
    BindingsMenu();
#endif
}

}  // namespace breakdown

// the controller code: stores the right stick in obj (esi) after its cut; the mouse writes after it
X86_EXTERN_FUNC(__imp__sub_00053CA0);
X86_FUNC(sub_00053CA0) {
    uint32_t obj = ctx.esi;
    __imp__sub_00053CA0(ctx, base);
    breakdown::Apply(obj);
}
