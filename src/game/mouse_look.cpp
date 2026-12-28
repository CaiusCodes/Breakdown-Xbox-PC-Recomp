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
// The tables only hold in some states: lying on the bed in the first room any value turns at least about 1.5 degrees
// a frame (1.9 for pitch), and the view only goes so far. So the backlog is kept against what the camera really
// turned (its forward vector, 0x29BC50), not what the tables promise: below the game's smallest step the mouse waits
// until it has asked half a step, then turns one; a turn past what was asked is paid off by further movement that
// way, never turned back; and 133 ms after the mouse stops, a leftover under half a step is dropped.
// Walking, pitch is set exactly instead (DirectPitch below): the mouse still writes the smallest stick value so the
// scripts decide whether the view may move that way, and the view controller's step is replaced by the angle asked.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <bit>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

#if !defined(_WIN32) && __has_include("harness.h")
#include <cstdio>
#include <signal.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>
#include "harness.h"
#define MOUSE_TEST_AID 1
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(XBE_NATIVE_LINUX)
#include <windows.h>  // breakdown-recomp patch (native Linux build): the runtime's Win32 stand-ins on SDL3
#include "platform/linux/linux_host.h"
#endif
#include "app/app.h"

namespace breakdown {

void OnWheel(int delta);  // src/common/keyboard_pad.cpp: the wheel as d-pad presses
bool MenuPointer();       // src/game/menu_mouse.cpp: the mouse points in the game's menus
bool MenuPointerMessage(void* hwnd, uint32_t msg, intptr_t lp);
bool PhotoMode();         // src/game/photo_mode.cpp: photo mode is on
bool ModernCombatMouse(int32_t dx, int32_t dy);  // src/game/modern_combat.cpp: true takes the counts

// settings.toml: mouse_look, mouse_sensitivity (percent; 100 = 0.04 degrees per count), mouse_invert_y
bool g_mouse_look = true;
uint32_t g_mouse_sensitivity = 100;
float IronSightsZoom();  // iron_sights.cpp (test): the mouse slowed by the zoom while aimed
int32_t IronSightsStick(int32_t v);  // and the pad's right stick
bool g_mouse_invert_y = false;
bool g_crouch_keeps_view = true;  // settings.toml crouch_keeps_view: no 20 degree tilt when crouching (F1 > Controls)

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
constexpr float kIdleFrames = 4;   // 30 fps frames (133 ms) without movement after which a leftover is dropped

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
    return std::clamp(dt * 30.0f, 0.1f, 2.0f);  // breakdown-recomp patch (overnight audit): 0.25 cut 144 fps (0.21) short; 0.1 down to 300 fps
}

float Wrap(float deg) { return std::remainder(deg, 360.0f); }

// the view's yaw and pitch (degrees) as the last frame drew it, from the camera's rows (0x29BC30 right, 0x29BC50
// forward); false when they are not directions (no 3D view yet). Yaw comes from the right row, which stays level, so
// it holds looking straight up or down, where the forward row's x and z vanish.
bool ViewAngles(float& yaw, float& pitch) {
    auto f = [](uint32_t a) { uint32_t u = kernel::R32(a); float x; std::memcpy(&x, &u, 4); return x; };
    float rx = f(0x29BC30), ry = f(0x29BC34), rz = f(0x29BC38);
    float x = f(0x29BC50), y = f(0x29BC54), z = f(0x29BC58);
    float len = x * x + y * y + z * z, rlen = rx * rx + ry * ry + rz * rz;
    if (!std::isfinite(len) || !std::isfinite(rlen) || std::fabs(len - 1) > 0.1f || std::fabs(rlen - 1) > 0.1f) return false;
    yaw = std::atan2(-rz, rx) * 57.29578f;
    pitch = std::asin(std::clamp(y, -1.0f, 1.0f)) * 57.29578f;
    return true;
}

// One axis of mouse look. The game's response to a stored value depends on what the player is doing (lying on the
// bed in the first room the view turns at least 1.5 degrees a frame and only so far; elsewhere it follows the
// tables), so what the view really turned is taken off what the mouse asked, not what the tables promise: a slow
// mouse then turns in the game's smallest steps at the speed it moves, instead of the smallest step every frame.
struct Axis {
    float pending = 0;    // degrees asked and not yet turned (mouse right or down positive)
    float debt = 0;       // degrees the game turned past what was asked, paid off by further movement that way
    float predicted = 0;  // what last frame's written value should turn, signed; 0 when nothing was written
    float smallest = 0;   // the smallest turn a written value has made lately: the game will not turn less
    int stuck = 0;        // frames in a row a written value turned nothing: the view is at its limit
    float idle = 0;       // 30 fps frames since the mouse last moved this way
    bool turning = false;
    // the mouse stopped: a leftover below the game's smallest step is dropped rather than turned later by itself,
    // and an overshoot is forgiven, so the next movement starts from what the player sees
    void Tick(bool moved, float frame) {
        idle = moved ? 0 : idle + frame;
        if (idle >= kIdleFrames && !Due()) pending = debt = 0;
    }
    void Ask(float deg) {
        if (debt && deg && (deg > 0) != (debt > 0)) {
            // more movement the way the view overshot: it pays the overshoot off first
            float left = debt + deg;
            if ((left > 0) == (debt > 0)) {
                debt = left;
                return;
            }
            debt = 0;
            deg = left;
        } else if (deg) {
            debt = 0;  // the other way: start afresh
        }
        pending = std::clamp(pending + deg, -kMaxPending, kMaxPending);
    }
    // the view turned by deg since last frame; cap: the most a frame can turn (0: deg is the prediction, unchecked)
    void Turned(float deg, float cap) {
        smallest *= 0.995f;  // forget a coarse response slowly, in case the game turns finer again
        if (!predicted) return;
        float credit = predicted;
        if (cap > 0 && std::fabs(deg) <= cap * 1.5f) {
            // only movement the way it was asked counts; the camera can also move by itself
            credit = (deg > 0) == (predicted > 0) ? deg : 0;
            if (std::fabs(credit) < 0.01f) {
                if (++stuck >= 2) pending = 0;
            } else {
                stuck = 0;
                if (std::fabs(credit) > std::fabs(predicted) * 1.25f && std::fabs(credit) > smallest)
                    smallest = std::fabs(credit);
            }
        }
        float before = pending;
        pending -= credit;
        if ((pending > 0) != (before > 0) || !before) {
            // turned past what was asked: no turning back, the next movement this way pays it off
            debt += pending;
            pending = 0;
        }
        predicted = 0;
    }
    // turn this frame: the backlog is at least half the smallest step the game is making
    bool Due() const { return pending && std::fabs(pending) >= smallest * 0.5f; }
    // below the game's smallest step, the smallest value: it turns that step whatever is asked
    bool Coarse() const { return std::fabs(pending) < smallest; }
    void Wrote(int v, float turned) {
        turning = v != 0;
        predicted = v ? (pending > 0 ? turned : -turned) : 0;
    }
};

// Direct pitch. Walking, the view's pitch is a whole-number angle (65536 a turn) in the player's view controller,
// player + 0x3A0 (+0x14), which 0x5C610 moves each frame by a velocity the scripts accelerate from the stick: 1.17
// degree steps at the smallest stick value. While that controller is in its walking mode (+0x0C == 0), the mouse
// still writes the smallest stick value the way it moves, so the scripts decide whether the view may turn that way
// (walking they do not let it look up past level), and when they accelerate it, the hook below replaces their step
// with the exact angle asked. Elsewhere (on the bed, mode 3) the stick model above does all of it.
struct DirectPitch {
    uint32_t frames = 0;   // Apply calls, one a frame for player 1
    uint32_t seen = 0;     // the last frame the player's controller was walking
    uint32_t asked = 0;    // the frame the mouse wrote a probe value
    int dir = 0;           // its sign: + down
    float pending = 0;     // degrees asked and not yet turned
    float yaw = 0;         // direct yaw: degrees asked (mouse right positive), turned at the next step
    uint32_t held = 0;     // the last frame the direct yaw was held back (a ladder, the bar): the stick model turns
    // breakdown-recomp patch (j, 2026-11-17/20: free mouse speed on the bar, on ladders and in cutscenes): head turns
    float head = 0;          // on a ladder or the bar: the head's turn from the body (degrees, mouse right +)
    bool head_on = false;    // the mouse turns the head (cam+0x24) instead of the body
    bool head_mouse = false; // the mouse has moved since: its angle is written each frame
    uint32_t pad_yaw = 0;    // the last frame the pad's own right stick turned (it keeps the head then)
    float look_yaw = 0, look_pitch = 0;  // cutscenes and the bed (view modes 3 to 5): degrees for the look object
    bool hold_pitch = false;  // on a ladder or the bar the mouse has set the pitch: kept against the game's moves
    int32_t pitch_value = 0;  // that pitch (+0x14)
    bool pitch_stopped = false;  // the scripts stopped the player's pitch (0x5D790) and have not moved it since (0x5D760)
    uint32_t cam = 0;      // the player's view controller (nearest the camera last frame)
    uint32_t best = 0;     // this frame's nearest so far
    float best_d = 0;
    uint32_t best_frame = 0;
};
DirectPitch g_dp;
constexpr float kHeadUnits = 65536.0f / 360.0f, kHeadSign = -1.0f;  // the head's turn (+0x24): mouse right, it falls
bool g_on_ladder = false;  // +0x5198 is 3 and the hero is where it took hold (the 0x5C610 hook)
// the smallest stored value the scripts turn the view by, each way: walking in hon_under, 100 down accelerates the
// view (54) but -100 up does not move it at all; -128 up accelerates it (-91), the nearest to the downward response
int32_t g_probe_down = 100, g_probe_up = 128;

#ifdef BREAKDOWN_APP
// a background test run's mouse (docs/testing.md): "mouse dx,dy,from,to[;...]" feeds those counts each frame from
// frame from to before frame to; "mouse_log 1" logs each frame's pitch and what the mouse wrote;
// "pitch_probe down,up" sets the probe values
struct TestMouse {
    struct Run { int dx, dy; long from, to; };
    std::vector<Run> runs;
    bool log = false;
    TestMouse() {
        // BD_MOUSE_LOG=1: the log in a normal run too (a play tester on a bar)
        if (const char* e = std::getenv("BD_MOUSE_LOG")) log = e[0] == '1';
        if (!app::Testing()) return;
        std::string s = app::TestOption("mouse");
        for (size_t p = 0; p < s.size();) {
            Run r{};
            if (std::sscanf(s.c_str() + p, "%d,%d,%ld,%ld", &r.dx, &r.dy, &r.from, &r.to) == 4) runs.push_back(r);
            size_t q = s.find(';', p);
            p = q == std::string::npos ? s.size() : q + 1;
        }
        log = app::TestOption("mouse_log") == "1";
        std::sscanf(app::TestOption("pitch_probe").c_str(), "%d,%d", &g_probe_down, &g_probe_up);
    }
};
const TestMouse& Test() {
    static TestMouse t;
    return t;
}
#endif

#ifdef MOUSE_TEST_AID
// harness diagnostic: WATCH=addr,from,to logs every guest write to addr..addr+7 in those frames with the host code
// address that made it (resolve with nm against the "watch base" line). The page is made read-only; a write faults,
// is let through with the page writable for one single-stepped instruction, and the page is protected again.
uintptr_t g_watch_page = 0;
uint32_t g_watch_va = 0;
volatile sig_atomic_t g_watch_on = 0;
void WatchSegv(int, siginfo_t* si, void* uc) {
    uintptr_t a = reinterpret_cast<uintptr_t>(si->si_addr);
    if (a < g_watch_page || a >= g_watch_page + 4096) {
        signal(SIGSEGV, SIG_DFL);
        return;
    }
    auto* ctx = static_cast<ucontext_t*>(uc);
    uint32_t va = uint32_t(a - reinterpret_cast<uintptr_t>(kernel::g_base));
    if (va >= g_watch_va && va < g_watch_va + 8) {
        char b[96];
        int n = std::snprintf(b, sizeof b, "watch: write %08X rip %llx frame %ld\n", va,
                              static_cast<unsigned long long>(ctx->uc_mcontext.gregs[REG_RIP]), long(harness::g_frames.load()));
        if (n > 0) (void)!write(2, b, size_t(n));
    }
    mprotect(reinterpret_cast<void*>(g_watch_page), 4096, PROT_READ | PROT_WRITE);
    ctx->uc_mcontext.gregs[REG_EFL] |= 0x100;  // trap after this one instruction
}
void WatchTrap(int, siginfo_t*, void* uc) {
    auto* ctx = static_cast<ucontext_t*>(uc);
    ctx->uc_mcontext.gregs[REG_EFL] &= ~0x100LL;
    if (g_watch_on) mprotect(reinterpret_cast<void*>(g_watch_page), 4096, PROT_READ);
}
void Watch(long frame) {
    static const char* w = std::getenv("WATCH");
    static unsigned va = 0;
    static long from = 0, to = 0;
    static bool ok = w && std::sscanf(w, "%x,%ld,%ld", &va, &from, &to) == 3;
    if (!ok) return;
    if (frame == from && !g_watch_on) {
        g_watch_va = va;
        g_watch_page = reinterpret_cast<uintptr_t>(kernel::g_base + va) & ~uintptr_t(4095);
        struct sigaction sa = {};
        sa.sa_flags = SA_SIGINFO;
        sa.sa_sigaction = WatchSegv;
        sigaction(SIGSEGV, &sa, nullptr);
        sa.sa_sigaction = WatchTrap;
        sigaction(SIGTRAP, &sa, nullptr);
        LOGR("watch base: Apply at %p", reinterpret_cast<void*>(&WatchTrap));
        g_watch_on = 1;
        mprotect(reinterpret_cast<void*>(g_watch_page), 4096, PROT_READ);
    } else if (frame >= to && g_watch_on) {
        g_watch_on = 0;
        mprotect(reinterpret_cast<void*>(g_watch_page), 4096, PROT_READ | PROT_WRITE);
    }
}
#endif

#ifdef _WIN32
// test aid: "watch off,len,from,to" makes the page of player+off read-only in those test frames and records each host
// code address that writes player+off..+len, with the guest return addresses on the guest stack, logged at "to"
namespace wwatch {
uint8_t* g_page = nullptr;
uintptr_t g_lo = 0, g_hi = 0;
std::atomic<bool> g_on{false};
thread_local bool t_rearm = false;
struct Hit { uintptr_t rip = 0; uint32_t count = 0; uint32_t ret[6] = {}; };
Hit g_hits[64];
std::atomic<int> g_nhits{0};
LONG CALLBACK Veh(EXCEPTION_POINTERS* e) {
    auto* r = e->ExceptionRecord;
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2 && g_page) {
        uintptr_t a = r->ExceptionInformation[1];
        if (a < uintptr_t(g_page) || a >= uintptr_t(g_page) + 4096) return EXCEPTION_CONTINUE_SEARCH;
        if (a >= g_lo && a < g_hi) {
            uintptr_t rip = e->ContextRecord->Rip;
            int n = g_nhits.load();
            int i = 0;
            while (i < n && g_hits[i].rip != rip) i++;
            if (i == n && n < 64) {
                g_hits[n].rip = rip;
                if (kernel::Thread* t = kernel::Current(); t && t->ctx) {
                    int k = 0;
                    for (uint32_t w = 0; w < 64 && k < 6; w++) {
                        uint32_t sa = t->ctx->esp + w * 4;
                        uint32_t v = kernel::R32(sa);
                        if (v >= 0x11000 && v < 0x1BD840) g_hits[n].ret[k++] = v;
                    }
                }
                g_nhits = n + 1;
            }
            if (i < 64) g_hits[i].count++;
        }
        DWORD old;
        VirtualProtect(g_page, 4096, PAGE_READWRITE, &old);
        e->ContextRecord->EFlags |= 0x100;
        t_rearm = true;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (r->ExceptionCode == EXCEPTION_SINGLE_STEP && t_rearm) {
        t_rearm = false;
        DWORD old;
        if (g_on) VirtualProtect(g_page, 4096, PAGE_READONLY, &old);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
void Step(uint32_t player, long frame) {
    static unsigned off = 0, len = 0;
    static long from = 0, to = 0;
    static bool ok = std::sscanf(app::TestOption("watch").c_str(), "%x,%x,%ld,%ld", &off, &len, &from, &to) == 4;
    static bool started = false, done = false;
    if (!ok || done || !player) return;
    if (!started && frame >= from) {
        started = true;
        uintptr_t a = uintptr_t(kernel::g_base + player + off);
        g_page = reinterpret_cast<uint8_t*>(a & ~uintptr_t(4095));
        g_lo = a;
        g_hi = a + len;
        AddVectoredExceptionHandler(1, Veh);
        g_on = true;
        DWORD old;
        VirtualProtect(g_page, 4096, PAGE_READONLY, &old);
        LOGR("watch: player+%X..+%X (%08X) from %ld", off, off + len, player + off, frame);
    } else if (started && frame >= to) {
        done = true;
        g_on = false;
        DWORD old;
        VirtualProtect(g_page, 4096, PAGE_READWRITE, &old);
        HMODULE dll = GetModuleHandleW(L"Breakdown.dll");
        for (int i = 0; i < g_nhits.load(); i++) {
            const Hit& h = g_hits[i];
            LOGR("watch: %zu writes from %s+%llX, guest returns %08X %08X %08X %08X %08X %08X", size_t(h.count),
                 dll && h.rip >= uintptr_t(dll) && h.rip < uintptr_t(dll) + 0x4000000 ? "Breakdown.dll" : "exe",
                 (unsigned long long)(h.rip - (dll ? uintptr_t(dll) : 0)), h.ret[0], h.ret[1], h.ret[2], h.ret[3],
                 h.ret[4], h.ret[5]);
        }
    }
}
// test aid (overnight audit): "watch_abs addr,len,from,to", the same for a guest address (hex), from the main loop
// whether or not a hero is up (frame_rate.cpp calls it each frame)
void StepAbs(long frame) {
    static unsigned addr = 0, len = 0;
    static long from = 0, to = 0;
    static bool ok = std::sscanf(app::TestOption("watch_abs").c_str(), "%x,%x,%ld,%ld", &addr, &len, &from, &to) == 4;
    static bool started = false, done = false;
    if (!ok || done) return;
    if (!started && frame >= from) {
        started = true;
        uintptr_t a = uintptr_t(kernel::g_base + addr);
        g_page = reinterpret_cast<uint8_t*>(a & ~uintptr_t(4095));
        g_lo = a;
        g_hi = a + len;
        AddVectoredExceptionHandler(1, Veh);
        g_on = true;
        DWORD old;
        VirtualProtect(g_page, 4096, PAGE_READONLY, &old);
        LOGR("watch: %08X..+%X from %ld", addr, len, frame);
    } else if (started && frame >= to) {
        done = true;
        g_on = false;
        DWORD old;
        VirtualProtect(g_page, 4096, PAGE_READWRITE, &old);
        HMODULE dll = GetModuleHandleW(L"Breakdown.dll");
        for (int i = 0; i < g_nhits.load(); i++) {
            const Hit& h = g_hits[i];
            LOGR("watch: %zu writes from %s+%llX, guest returns %08X %08X %08X %08X %08X %08X", size_t(h.count),
                 dll && h.rip >= uintptr_t(dll) && h.rip < uintptr_t(dll) + 0x4000000 ? "Breakdown.dll" : "exe",
                 (unsigned long long)(h.rip - (dll ? uintptr_t(dll) : 0)), h.ret[0], h.ret[1], h.ret[2], h.ret[3],
                 h.ret[4], h.ret[5]);
        }
    }
}
}  // namespace wwatch
#endif

void Apply(uint32_t obj) {
    int16_t player = int16_t(kernel::R32(obj + 2) & 0xFFFF);
    if (player != 0) return;
    if (PhotoMode()) return;  // breakdown-recomp patch: photo mode's camera takes the mouse (photo_mode.cpp)
    int32_t dx = g_dx.exchange(0), dy = g_dy.exchange(0);
#ifdef BREAKDOWN_APP
    long test_frame = long(app::TestFrames());
    for (const TestMouse::Run& r : Test().runs) {
        if (test_frame >= r.from && test_frame < r.to) {
            dx += r.dx;
            dy += r.dy;
        }
    }
#endif
    // breakdown-recomp patch (Modern Combat): while locked on the mouse moves the lock (modern_combat.cpp)
    if (ModernCombatMouse(dx, dy)) return;
#ifdef MOUSE_TEST_AID
    // harness test aid: MOUSE_TEST=dx,dy,from,to feeds those counts each frame from frame from to before frame to
    // (no window or mouse in the harness) and logs the view's yaw and pitch from frame from
    static const char* test = std::getenv("MOUSE_TEST");
    static int test_args[4] = {};
    static bool parsed = test && std::sscanf(test, "%d,%d,%d,%d", &test_args[0], &test_args[1], &test_args[2], &test_args[3]) == 4;
    long frame = long(harness::g_frames.load());
    Watch(frame);
    if (parsed && frame >= test_args[2]) {
        if (frame < test_args[3]) {
            dx = test_args[0];
            dy = test_args[1];
        }
        auto f = [](uint32_t a) { uint32_t u = kernel::R32(a); float x; std::memcpy(&x, &u, 4); return x; };
        // ROT_TEST=addr,degrees,frame: turns the 3x3 rows at addr about the world's up axis once at that frame
        static const char* rot = std::getenv("ROT_TEST");
        static unsigned rot_addr = 0;
        static float rot_deg = 0;
        static long rot_frame = 0;
        static bool rot_ok = rot && std::sscanf(rot, "%x,%f,%ld", &rot_addr, &rot_deg, &rot_frame) == 3;
        if (rot_ok && frame == rot_frame) {
            float c = std::cos(rot_deg / 57.29578f), sn = std::sin(rot_deg / 57.29578f);
            auto w = [](uint32_t a, float x) { uint32_t u; std::memcpy(&u, &x, 4); kernel::W32(a, u); };
            for (int r = 0; r < 3; r++) {
                uint32_t a = rot_addr + uint32_t(r) * 16;
                float x = f(a), z = f(a + 8);
                w(a, x * c + z * sn);
                w(a + 8, -x * sn + z * c);
            }
            LOGR("mouse test: rotated %08X by %.1f at frame %ld", rot_addr, rot_deg, frame);
        }
        // POKE=addr,value,frame[;addr,value,frame...]: writes a 32-bit value once at that frame
        static const char* poke = std::getenv("POKE");
        for (const char* q = poke; q && *q;) {
            unsigned pa = 0;
            int pv = 0;
            long pf = 0;
            if (std::sscanf(q, "%x,%d,%ld", &pa, &pv, &pf) == 3 && pf == frame) {
                kernel::W32(pa, uint32_t(pv));
                LOGR("mouse test: poked %08X = %d at frame %ld", pa, pv, frame);
            }
            q = std::strchr(q, ';');
            if (q) q++;
        }
        float ty = 0, tp = 0;
        ViewAngles(ty, tp);
        LOGR("mouse test: frame %ld dx %d yaw %.3f pitch %.3f", frame, dx, ty, tp);
    }
#endif
    static Axis yaw_axis, pitch_axis;
    static float last_yaw = 0, last_pitch = 0;
    static bool have_last = false;
    if (!g_mouse_look) {
        yaw_axis = pitch_axis = {};
        return;
    }
    float k = 0.04f * float(g_mouse_sensitivity) / 100.0f * IronSightsZoom(), fscale = FrameScale();
    // pitch > 0 looks down: a positive stored value tilts the view down (the key/pad up stores a negative one)
    yaw_axis.Ask(float(dx) * k);
    pitch_axis.Ask(float(dy) * k * (g_mouse_invert_y ? -1.0f : 1.0f));

    // what last frame's values turned: the view's change since then, mouse right and down positive
    float yaw = 0, pitch = 0;
    bool seen = ViewAngles(yaw, pitch);
    if (seen && have_last) {
        yaw_axis.Turned(-Wrap(yaw - last_yaw), kYaw[std::size(kYaw) - 1].deg * fscale);
        // the camera's vector at 0x29BC50 points back: its pitch rises as the view tilts down
        pitch_axis.Turned(pitch - last_pitch, kPitch[std::size(kPitch) - 1].deg * fscale);
    } else {
        yaw_axis.Turned(yaw_axis.predicted, 0);
        pitch_axis.Turned(pitch_axis.predicted, 0);
    }
    yaw_axis.Tick(dx != 0, fscale);
    pitch_axis.Tick(dy != 0, fscale);
    have_last = seen;
    last_yaw = yaw;
    last_pitch = pitch;

    // walking, the yaw is set directly (DirectYaw in the 0x5C610 hook): no cap, no backlog, any speed
    bool walking = g_dp.frames + 1 - g_dp.seen <= 2 && g_dp.frames + 1 - g_dp.held > 2;
    if (walking) {
        g_dp.yaw = std::clamp(g_dp.yaw + float(dx) * k, -720.0f, 720.0f);
        yaw_axis = {};
    } else if (g_dp.yaw) {
        g_dp.yaw = 0;
    }
    if (kernel::R32(obj + 0x10) != 0) g_dp.pad_yaw = g_dp.frames + 1;
    // cutscenes and the bed: view modes 3 to 5 look through their own look object, which 0x5C270 turns from the
    // sticks; the mouse's degrees go straight into its angles there (LookObject), at the mouse's own speed
    int16_t view_mode = g_dp.cam ? int16_t(kernel::R16(g_dp.cam + 0xC)) : int16_t(-1);
    bool look_object = view_mode >= 3 && view_mode <= 5;
    // the pad's own right stick wins; the mouse's backlog is dropped
    if (walking) {
    } else if (kernel::R32(obj + 0x10) != 0) {
        yaw_axis = {};
        g_dp.look_yaw = 0;
    } else if (look_object) {
        g_dp.look_yaw = std::clamp(g_dp.look_yaw + float(dx) * k, -360.0f, 360.0f);
        yaw_axis = {};
    } else if (view_mode == 2) {
        yaw_axis = {};  // an animation's view (climbing off a ladder): the mouse waits for it to end
    } else {
        float turned;
        float rate = fscale * (yaw_axis.turning ? (yaw_axis.pending < 0 ? kLeftRate : kRightRate) : kFirstFrame);
        int v = !yaw_axis.Due()   ? 0
                : yaw_axis.Coarse() ? YawValue(kYaw[1].deg * rate, rate, turned)
                                    : YawValue(std::fabs(yaw_axis.pending), rate, turned);
        if (v && yaw_axis.Coarse()) turned = yaw_axis.smallest;
        yaw_axis.Wrote(v, turned);
        if (v) kernel::W32(obj + 0x10, uint32_t(yaw_axis.pending > 0 ? v : -v));
    }
    g_dp.frames++;
    bool direct = g_dp.frames - g_dp.seen <= 2;
    g_dp.asked = 0;
    if (kernel::R32(obj + 0x14) != 0) {
        pitch_axis = {};
        g_dp.pending = 0;
        g_dp.look_pitch = 0;
    } else if (view_mode == 2) {
        g_dp.pending = 0;
        pitch_axis = {};
    } else if (look_object) {
        g_dp.pending = 0;
        g_dp.look_pitch = std::clamp(g_dp.look_pitch + float(dy) * k * (g_mouse_invert_y ? -1.0f : 1.0f), -360.0f, 360.0f);
        pitch_axis = {};
    } else if (direct) {
        // walking: the hook in 0x5C610 turns the exact angle when the scripts let the view move that way
        g_dp.pending = std::clamp(g_dp.pending + float(dy) * k * (g_mouse_invert_y ? -1.0f : 1.0f), -kMaxPending, kMaxPending);
        pitch_axis = {};
        if (std::fabs(g_dp.pending) >= 0.01f) {
            g_dp.dir = g_dp.pending > 0 ? 1 : -1;
            g_dp.asked = g_dp.frames;
            kernel::W32(obj + 0x14, uint32_t(g_dp.dir > 0 ? g_probe_down : -g_probe_up));
        } else if (dy == 0) {
            g_dp.pending = 0;
        }
    } else {
        g_dp.pending = 0;
        float turned;
        int v = !pitch_axis.Due()   ? 0
                : pitch_axis.Coarse() ? PitchValue(kPitch[1].deg * fscale, fscale, turned)
                                      : PitchValue(std::fabs(pitch_axis.pending), fscale, turned);
        if (v && pitch_axis.Coarse()) turned = pitch_axis.smallest;
        pitch_axis.Wrote(v, turned);
        if (v) kernel::W32(obj + 0x14, uint32_t(pitch_axis.pending > 0 ? v : -v));
    }
#ifdef BREAKDOWN_APP
#ifdef _WIN32  // the write watch is Windows only
    if (g_dp.cam) wwatch::Step(g_dp.cam - 0x3A0, test_frame);
#endif
    if (Test().log && (dx || yaw_axis.pending))
        LOGR("mouse: frame %ld dx %d yaw %.2f pending %.2f wrote %d", test_frame, dx, yaw, yaw_axis.pending,
             int32_t(kernel::R32(obj + 0x10)));
    if (Test().log && (dy || g_dp.pending || pitch_axis.pending))
        LOGR("mouse: frame %ld dy %d pitch %.2f %s pending %.2f stick %.2f wrote %d", test_frame, dy, pitch,
             direct ? "walking" : "stick", g_dp.pending, pitch_axis.pending, int32_t(kernel::R32(obj + 0x14)));
#endif
#ifdef MOUSE_TEST_AID
    if (parsed && frame >= test_args[2])
        LOGR("mouse test: frame %ld pending %.2f %.2f debt %.2f %.2f smallest %.2f %.2f wrote %d %d", frame, yaw_axis.pending,
             pitch_axis.pending, yaw_axis.debt, pitch_axis.debt, yaw_axis.smallest, pitch_axis.smallest, int32_t(kernel::R32(obj + 0x10)),
             int32_t(kernel::R32(obj + 0x14)));
#endif
}

#ifdef _WIN32
bool g_captured = false;
// the window is being moved or sized (title bar or border held): the cursor is Windows' until it lets go
bool g_moving = false;
bool g_nc_down = false;  // a button went down on the title bar or a border and may not have come up yet

// the cursor is over the window's client area (not its title bar or borders)
bool CursorInClient(HWND hwnd) {
    POINT p;
    RECT r;
    if (!GetCursorPos(&p) || !GetClientRect(hwnd, &r)) return false;
    MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&r), 2);
    return PtInRect(&r, p) != 0;
}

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
#elif defined(XBE_NATIVE_LINUX)
// breakdown-recomp patch (native Linux build): SDL's relative mouse mode holds and hides the cursor
bool g_captured = false;

void Capture(SDL_Window* w) {
    if (g_captured) return;
    SDL_SetWindowRelativeMouseMode(w, true);
    g_captured = true;
}

void Release() {
    if (!g_captured) return;
    if (SDL_Window* w = static_cast<SDL_Window*>(app::Window())) SDL_SetWindowRelativeMouseMode(w, false);
    g_captured = false;
    g_dx = 0;
    g_dy = 0;
}
#endif

}  // namespace

// frame_rate.cpp: the absolute watch test aid, each main loop frame
void WatchAbsFrame() {
#if defined(_WIN32) && defined(BREAKDOWN_APP)
    if (app::Testing()) wwatch::StepAbs(long(app::TestFrames()));
    // test aid: "peek ptr,off,count,every" logs count dwords at [ptr]+off every that many frames
    if (app::Testing()) {
        static unsigned ptr = 0, off = 0, count = 0, every = 0;
        static bool ok = std::sscanf(app::TestOption("peek").c_str(), "%x,%x,%x,%u", &ptr, &off, &count, &every) == 4;
        static long last = -1000000;
        long f = long(app::TestFrames());
        if (ok && every && f - last >= long(every)) {
            last = f;
            uint32_t b = kernel::R32(ptr);
            char line[600];
            int n = std::snprintf(line, sizeof(line), "peek %ld [%X]=%X:", f, ptr, b);
            for (unsigned i = 0; b && i < count && i < 48 && n < 560; i++)
                n += std::snprintf(line + n, sizeof(line) - n, " %08X", kernel::R32(b + off + i * 4));
            LOGR("%s", line);
        }
    }
#endif
}

// breakdown-recomp patch: photo mode (photo_mode.cpp) flies its camera with the raw counts the game has not taken
void TakeMouse(int32_t& dx, int32_t& dy) {
    dx = g_dx.exchange(0);
    dy = g_dy.exchange(0);
}

// bug_state.cpp: the player object while walking (0 otherwise)
uint32_t PlayerObject() { return g_dp.cam && g_dp.frames - g_dp.seen <= 2 ? g_dp.cam - 0x3A0 : 0; }

// breakdown-recomp patch (j, 2026-11-29, the training: punch icons swapping as a key is pressed): the hero whatever the
// camera does. PlayerObject is the hero only while walking with the camera on it; the training's fights are watched
// from outside the glass, so the matching-hand swap (keyboard_pad.cpp) dropped there and its key caps with it. The
// hero's view controller is remembered once found and kept while the game still steps it each frame.
uint32_t g_hero_cam = 0, g_hero_seen = 0;
uint32_t HeroObject() { return g_hero_cam && g_dp.frames - g_hero_seen <= 2 ? g_hero_cam - 0x3A0 : 0; }

// breakdown-recomp patch (j, 2026-12-14, a player's video: eating a snack bar and picking up the phone look broken at a
// wide field of view): the hero's view controller's mode (+0x0C), -1 while there is no hero. Mode 2 is an animation's
// own view, looking from the head bone (0x5CE87): climbing off a ladder, eating, drinking, the phone. Those scenes are
// framed for the game's 65 degrees, so the field of view setting leaves them alone (widescreen.cpp FovFactor).
int HeroViewMode() {
    if (!HeroObject()) return -1;
    int mode = int16_t(kernel::R16(g_hero_cam + 0xC));
    static int last = -100;
    static int logged = 0;
    if (mode != last && logged < 64) {
        logged++;
        LOGR("view: the hero's view mode %d -> %d", last, mode);
    }
    last = mode;
    return mode;
}

// bug_state.cpp: the player's position (player + 0), and the view's yaw and pitch (pitch > 0 down), while walking
bool PlayerPose(float pos[3], float& yaw, float& pitch) {
    if (!g_dp.cam || g_dp.frames - g_dp.seen > 2) return false;
    uint32_t player = g_dp.cam - 0x3A0;
    for (int i = 0; i < 3; i++) {
        uint32_t u = kernel::R32(player + uint32_t(i) * 4);
        std::memcpy(&pos[i], &u, 4);
    }
    return ViewAngles(yaw, pitch);
}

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
    if (MenuPointerMessage(hwnd_, msg, lp)) return false;  // a click in a game menu (the game still sees it as usual)
    switch (msg) {
        case WM_INPUT: {
            if (app::Testing()) break;  // a background test run leaves the mouse alone
            // the game's own menus take the mouse as a pointer (menu_mouse.cpp)
            // breakdown-recomp patch: not while the window is dragged or sized, and the cursor is only taken from
            // inside the client area: taken from the title bar, it was clipped into the window mid drag and the
            // window shot down the screen after it (j)
            // the button up after a title bar click that did not drag never comes as a message
            if (g_nc_down && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000) && !(GetAsyncKeyState(VK_RBUTTON) & 0x8000))
                g_nc_down = false;
            bool want = (g_mouse_look || PhotoMode()) && !app::MenuOpen() && !MenuPointer() && GetForegroundWindow() == hwnd &&
                        !IsIconic(hwnd) && !g_moving && !g_nc_down && (g_captured || CursorInClient(hwnd));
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
        case WM_NCLBUTTONDOWN:
        case WM_NCRBUTTONDOWN:
            g_nc_down = true;
            Release();
            break;
        case WM_ENTERSIZEMOVE:
            g_moving = true;
            Release();
            break;
        case WM_EXITSIZEMOVE:
            g_moving = false;
            g_nc_down = false;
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
#elif defined(XBE_NATIVE_LINUX)
    // breakdown-recomp patch (native Linux build): the Linux host passes SDL's relative mouse motion as WM_INPUT
    // (linuxhost::MotionParam), and the window's focus, the keys and the wheel as their Win32 messages
    (void)result;
    SDL_Window* w = static_cast<SDL_Window*>(hwnd_);
    if (MenuPointerMessage(hwnd_, msg, lp)) return false;
    switch (msg) {
        case WM_INPUT: {
            if (app::Testing()) break;  // a background test run leaves the mouse alone
            bool want = (g_mouse_look || PhotoMode()) && !app::MenuOpen() && !MenuPointer() && SDL_GetKeyboardFocus() == w;
            if (!want) {
                Release();
                break;
            }
            if (!g_captured) {
                Capture(w);  // the first movement takes the cursor; that one is not a turn
                break;
            }
            int dx = 0, dy = 0;
            linuxhost::MotionOf(lp, dx, dy);
            g_dx += dx;
            g_dy += dy;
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
    }
#else
    (void)hwnd_, (void)msg, (void)wp, (void)lp, (void)result;
#endif
    return false;
}

}  // namespace breakdown

// breakdown-recomp patch (j, 2026-11-17: "crouch moves the camera down about 20 degrees on its own ... I'd like to
// just be looking where I was looking standing up"; then "a frame of the snap" while it was turned back afterwards).
// The tilt is the hero's script: every frame it sets the view's pitch offset with this command (0x99500: degrees, to
// the view controller's +0x18 through 0x5D520), 0 standing and 20 while crouched (a test: 359 calls of 0 standing,
// 200 of 20 crouched, nothing else). While crouched, its 20 becomes 0, so the view never tilts.
namespace breakdown {
extern bool g_crouch_keeps_view;
input::Pad LastPad();  // bug_state.cpp: the pad as the game last read it (keyboard and mouse included)
void CameraComfortView(X86Context& ctx, uint32_t cam, uint32_t model);  // camera_comfort.cpp: after the hero's view is built
uint32_t CameraComfortHero();  // camera_comfort.cpp: the hero's view controller, also with Mouse look off
}

// the scripts' "stop the pitch" (native 0x89D30 through 0x99470: the view controller's pitch velocity and acceleration
// 0) and "accelerate the pitch" (native 0x99670, from the stick: 0x5D760 sets +0xFC): noted for the player, so the
// view step's hook knows the scripts hold the pitch (an attack held: stopped once as it starts, then never moved)
X86_EXTERN_FUNC(__imp__sub_0005D790);
X86_FUNC(sub_0005D790) {
    uint32_t cam = kernel::R32(ctx.esp + 4);
    if (cam && cam == breakdown::g_dp.cam) breakdown::g_dp.pitch_stopped = true;
    __imp__sub_0005D790(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_0005D760);
X86_FUNC(sub_0005D760) {
    uint32_t cam = kernel::R32(ctx.esp + 4);
    if (cam && cam == breakdown::g_dp.cam) breakdown::g_dp.pitch_stopped = false;
    __imp__sub_0005D760(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00099500);
X86_FUNC(sub_00099500) {
    uint32_t pl = breakdown::g_dp.cam ? breakdown::g_dp.cam - 0x3A0 : 0;
    float deg = std::bit_cast<float>(kernel::R32(ctx.esp + 4));
    if (breakdown::g_crouch_keeps_view && pl && kernel::R32(pl + 0x5FB8) == 1 && std::fabs(deg - 20.0f) < 0.01f) {
        kernel::W32(ctx.esp + 4, 0);
        static int logged = 0;
        if (logged++ < 4) LOGR("mouse: crouched, the script's 20 degree view tilt left out");
    }
    __imp__sub_00099500(ctx, base);
}
// the controller code: stores the right stick in obj (esi) after its cut; the mouse writes after it
X86_EXTERN_FUNC(__imp__sub_00053CA0);
X86_FUNC(sub_00053CA0) {
    uint32_t obj = ctx.esi;
    __imp__sub_00053CA0(ctx, base);
    if (int16_t(kernel::R32(obj + 2) & 0xFFFF) == 0) {  // breakdown-recomp patch (iron sights test): slower while aimed
        kernel::W32(obj + 0x10, uint32_t(breakdown::IronSightsStick(int32_t(kernel::R32(obj + 0x10)))));
        kernel::W32(obj + 0x14, uint32_t(breakdown::IronSightsStick(int32_t(kernel::R32(obj + 0x14)))));
    }
    breakdown::Apply(obj);
}

// breakdown-recomp patch (j, 2026-11-17/20: "bed scene mouse feels joystick-locked", "same in cut scenes"). In view
// modes 3 to 5 (the bed, cutscenes) 0x5C910 looks through a look object (0x2A9EE0's element +0xDC of the view
// controller): +0 pitch and +4 yaw, whole-number angles kept within +0x0C..+0x08 and +0x14..+0x10, which 0x5C270
// (the object in esi) turns from the sticks each frame before 0x5C390 builds the look's rotation from them. The
// mouse's degrees are added after it, at the mouse's own speed, within the same limits.
X86_EXTERN_FUNC(__imp__sub_0005C270);
X86_FUNC(sub_0005C270) {
    using namespace breakdown;
    uint32_t look = ctx.esi;
    __imp__sub_0005C270(ctx, base);
    auto& dp = g_dp;
    if (!dp.cam || (!dp.look_yaw && !dp.look_pitch)) return;
    int16_t index = int16_t(kernel::R16(dp.cam + 0xDC));
    constexpr uint32_t kLooks = 0x2A9EE0;
    if (index < 0 || int16_t(kernel::R16(kLooks + 2)) <= 0) return;
    if (kernel::R32(kernel::R32(kLooks + 0x14)) + uint32_t(index) * kernel::R32(kLooks + 8) != look) return;
    constexpr float kUnits = 65536.0f / 360.0f;
    auto turn = [](uint32_t at, float deg, uint32_t hi_at, uint32_t lo_at) {
        int32_t v = int32_t(kernel::R32(at)) + int32_t(std::lround(deg * kUnits));
        int32_t lo = int32_t(kernel::R32(lo_at)), hi = int32_t(kernel::R32(hi_at));
        if (lo <= hi) v = std::clamp(v, lo, hi);
        kernel::W32(at, uint32_t(v));
    };
    turn(look + 4, -dp.look_yaw, look + 0x10, look + 0x14);   // mouse right: the angle falls, as the stick's
    turn(look, dp.look_pitch, look + 8, look + 0xC);           // mouse down: it rises
    dp.look_yaw = dp.look_pitch = 0;
}

// breakdown-recomp patch (j, 2026-11-22: on the bar "one or two instances where the camera flicked up again" and "when
// I stop on the bar ... it does jitter a little"): the game also sets the pitch and the head's turn between the view
// controller's step and the view being built, so the values put back after the step sometimes reached the picture a
// frame late. They are written again right before 0x5C910 builds the view.
X86_EXTERN_FUNC(__imp__sub_0005C910);
X86_FUNC(sub_0005C910) {
    using namespace breakdown;
    auto& dp = g_dp;
    uint32_t cam = kernel::R32(ctx.esp + 4);
    // breakdown-recomp patch (j, 2026-11-24: "When reaching the top of the ladder the game puts me into a climbing up
    // animation ... during this animation I'd expect to be looking forward and body facing forward ... not be able to
    // move the camera or my body until I am out of the animation"). Climbing off, the controller is in view mode 2,
    // whose view is the animation's (0x5CE87: the head bone, no turn added); the head's turn is dropped there, the
    // mouse does nothing until it ends (MouseLook), and the hero comes out facing where the animation leaves it.
    if (cam && cam == dp.cam && dp.head_on && kernel::R16(cam + 0xC) == 2 && (dp.head_mouse || dp.hold_pitch)) {
        LOGR("mouse: climbing off: the head's turn (%.1f) dropped, the animation's view", dp.head);
        dp.head = 0;
        dp.head_mouse = dp.hold_pitch = false;
        kernel::W32(cam + 0x24, 0);
        kernel::W32(cam + 0xE0, 0);
    }
    if (cam && cam == dp.cam && dp.head_on) {
        if (dp.head_mouse) kernel::W32(cam + 0x24, uint32_t(int32_t(std::lround(dp.head * kHeadUnits * kHeadSign))));
        if (dp.hold_pitch) kernel::W32(cam + 0x14, uint32_t(dp.pitch_value));
    }
    uint32_t model = kernel::R32(ctx.esp + 0xC);
    __imp__sub_0005C910(ctx, base);
    if (cam && cam == (dp.cam ? dp.cam : CameraComfortHero())) CameraComfortView(ctx, cam, model);
#ifdef BREAKDOWN_APP
    if (cam && cam == dp.cam && Test().log) {
        auto rf = [](uint32_t at) { return std::bit_cast<float>(kernel::R32(at)); };
        LOGR("view: frame %llu mode %d yaw %.1f head %.1f", (unsigned long long)app::TestFrames(), int16_t(kernel::R16(cam + 0xC)),
             std::atan2(rf(cam + 0x50), rf(cam + 0x58)) * 57.29578f, dp.head);
    }
#endif
}

// the view controller step (see DirectPitch)
X86_EXTERN_FUNC(__imp__sub_0005C610);
X86_FUNC(sub_0005C610) {
    using namespace breakdown;
    auto& dp = g_dp;
    uint32_t cam = kernel::R32(ctx.esp + 4);
    int32_t acc = int32_t(kernel::R32(cam + 0xFC)), before = int32_t(kernel::R32(cam + 0x14));
    __imp__sub_0005C610(ctx, base);

    // the player's controller is the one whose owner stands nearest the camera (first person); decided per frame
    auto f = [](uint32_t a) { uint32_t u = kernel::R32(a); float x; std::memcpy(&x, &u, 4); return x; };
    uint32_t owner = cam - 0x3A0;
    float dx = f(owner) - f(0x29BC60), dz = f(owner + 8) - f(0x29BC68), d = dx * dx + dz * dz;
    if (dp.best_frame != dp.frames) {
        dp.cam = dp.best_frame + 1 == dp.frames && dp.best_d < 30.0f * 30.0f ? dp.best : 0;
        dp.best_frame = dp.frames;
        dp.best = 0;
    }
    if (std::isfinite(d) && (!dp.best || d < dp.best_d)) dp.best = cam, dp.best_d = d;
    if (dp.cam) g_hero_cam = dp.cam;  // HeroObject
    if (cam == g_hero_cam) g_hero_seen = dp.frames;
#ifdef MOUSE_TEST_AID
    static const char* e = std::getenv("CAMLOG");
    static long from = 0, to = 0;
    static bool ok = e && std::sscanf(e, "%ld,%ld", &from, &to) == 2;
    long frame = long(harness::g_frames.load());
    if (ok && frame >= from && frame < to)
        LOGR("camlog %ld cam %08X player %08X mode %d acc %d a14 %d -> %d asked %d dir %d pending %.3f", frame, cam, dp.cam,
             int16_t(kernel::R16(cam + 0xC)), acc, before, int32_t(kernel::R32(cam + 0x14)), dp.asked == dp.frames, dp.dir, dp.pending);
#endif
    if (cam != dp.cam) return;
#ifdef BREAKDOWN_APP
    // test aid "camdump F[,F...]": the view controller's first 0x400 bytes at those frames, as floats (TEMP)
    if (app::Testing()) {
        static const std::string opt = app::TestOption("camdump");
        if (!opt.empty()) {
            uint64_t now = app::TestFrames();
            static uint64_t last = 0;
            for (const char* p = opt.c_str(); *p;) {
                char* e = nullptr;
                uint64_t fr = std::strtoull(p, &e, 10);
                if (e == p) break;
                p = *e ? e + 1 : e;
                if (fr == now && last != now) {
                    last = now;
                    std::string s;
                    char b[48];
                    for (uint32_t i = 0; i < 0x400; i += 4) {
                        std::snprintf(b, sizeof(b), "%X=%g ", i, f(cam + i));
                        s += b;
                    }
                    LOGR("camdump %llu mode %d: %s", (unsigned long long)now, int16_t(kernel::R16(cam + 0xC)), s.c_str());
                    // and the whole hero (0x8000 bytes from the player) beside the test's pictures, to compare
                    std::string out = app::TestOption("out");
                    if (!out.empty()) {
                        char name[64];
                        std::snprintf(name, sizeof(name), "\\pl_%llu.bin", (unsigned long long)now);
                        if (FILE* fp = std::fopen((out + name).c_str(), "wb")) {
                            std::fwrite(kernel::HostPtr(cam - 0x3A0), 1, 0x8000, fp);
                            std::fclose(fp);
                        }
                    }
                }
            }
        }
    }
#endif
    if (kernel::R16(cam + 0xC) != 0) return;

    dp.seen = dp.frames;
    // breakdown-recomp patch: test aid "teleport F:x,y,z,turn[;F:...]": at test frame F the hero is put at that spot
    // facing that way (a bug mark's position and facing, as the mark prints them), for places a test cannot start in
    // (the opening, whose start is its scripted wake-up; its tutorial holds the view in mode 3 until the hero first
    // walks, so a test presses LS before the frame)
#ifdef BREAKDOWN_APP
    if (app::Testing()) {
        static std::vector<std::array<float, 5>> jumps = [] {
            std::vector<std::array<float, 5>> v;
            std::string t = app::TestOption("teleport");
            for (size_t at = 0; at < t.size();) {
                size_t end = t.find(';', at);
                std::array<float, 5> j{};
                if (std::sscanf(t.substr(at, end - at).c_str(), "%f:%f,%f,%f,%f", &j[0], &j[1], &j[2], &j[3], &j[4]) == 5) v.push_back(j);
                at = end == std::string::npos ? t.size() : end + 1;
            }
            return v;
        }();
        for (auto& j : jumps) {
            if (j[0] < 0 || uint64_t(j[0]) > app::TestFrames()) continue;
            uint32_t pl = cam - 0x3A0;
            auto w = [](uint32_t a, float x) { uint32_t u; std::memcpy(&u, &x, 4); kernel::W32(a, u); };
            w(pl, j[1]), w(pl + 4, j[2]), w(pl + 8, j[3]);
            float th = j[4] / 57.29578f;
            w(pl + 0x14, std::sin(th / 2)), w(pl + 0x1C, std::cos(th / 2));
            LOGR("test: teleport at frame %llu to %.1f, %.1f, %.1f turned %.1f", (unsigned long long)app::TestFrames(), j[1], j[2], j[3], j[4]);
            j[0] = -1;
        }
    }
#endif
    // Direct yaw. The player's facing is a quaternion about the vertical axis at player + 0x10 (x y z w, only y and
    // w set), which 0x60D50 turns into the player's matrix; the view follows it. Found by write-watching that matrix
    // (test option "watch") and turning the quaternion by hand: the view turned at once and stayed. The mouse's yaw is
    // added to it here, in the player's own view step, so it only turns while the player can walk and look (not in a
    // menu, a cutscene or on the bed, where the stick model above still turns the view).
    // breakdown-recomp patch: the player's movement mode (+0x5FB8): 0 on foot, 0x0A hanging from a bar (j's F8 snapshots,
    // walking against hanging). The stick does not turn the hero on a bar (left stick moves along it, the view follows);
    // the mouse's direct yaw turned the hero off it and through the wall. j then found the same on a ladder, which
    // modes 0 and 1 still let through (mode 1 is not walking: 0x4E350 moves the hero by its own branch there), so only
    // mode 0 takes it now. F8 bug marks log the mode and the action states, for the next place that needs it.
    uint32_t mode = kernel::R32(cam - 0x3A0 + 0x5FB8);
    bool bar = mode == 0x0A;
    // breakdown-recomp patch (j, 2026-11-17: "when I press crouch I can't turn with my mouse"): mode 1 is crouching
    // (marks 192608 standing, 192611 crouched at the same spot, and 113553)
    // j, 2026-11-17 again: prone (no button: certain low passages) is mode 2 (marks 195517 standing, 195521 prone)
    // breakdown-recomp patch (j, 2026-11-22: "while jumping I can't look around with the mouse"): mode 5 is a jump; the
    // mouse turns the head there (below) and the body takes the turn on landing
    bool jump = mode == 5;
    if (dp.yaw && mode > 2 && !bar && !jump && !dp.head_on) dp.yaw = 0;
    // breakdown-recomp patch (j, 2026-11-17, marks 213350..213404 climbing): the word at +0x5094 (0x12, 0x20 ...) is not
    // a ladder flag: it is 0 on a ladder and stays 0x20 after the bar, where holding the mouse back on it left the
    // mouse at stick speed until the next thing touched. Nothing holds the direct yaw back on it any more.
    // breakdown-recomp patch (j, 2026-11-17: on a ladder the pad turns about 90 degrees each way, the mouse all the
    // way round; "90 degrees each way is great for now"). The hero's word at +0x5198 is 3 on a ladder: every one of
    // j's snapshots climbing (15, on three ladders, two sessions) against 0 or 2 in a hundred on foot (2 is the bar's,
    // and like the word at +0x5094 it stays after the bar; 3 is gone once off the ladder: snapshot 213441). While it
    // is 3 the mouse turns the head, not the body (below).
    {
        static bool on_ladder = false;
        uint32_t pl = cam - 0x3A0;
        // breakdown-recomp patch (j, 2026-11-24, marks 194435 to 194449 in future2: after climbing up a ledge "my body
        // was facing another direction again"): +0x5198 is 3 while pulling up onto a ledge too, and stays 3 after it
        // while the hero stands on top, so the mouse kept turning only the head. A ladder holds the hero where it took
        // hold (climbing moves up and down only): 3 counts as a ladder while the hero is within 2 units of that spot.
        // breakdown-recomp patch (j, 2026-12-20, marks 202554 and 202608 in the opening: "I can float off the ladder"
        // with the mouse): on the opening's ladders +0x5198 is 3 only for moments (0 in both marks, climbing, the body
        // turned 120 degrees from the rungs), and the first moment of 3 came while the hero was still walking onto
        // the ladder, so the hold spot was 30 units off and the next frame called it off the ladder. The hero's move
        // (+0x17C) is 552 on a ladder, mounting and climbing off included (both marks, and camera comfort's log at the
        // climb-off), and in none of 63 marks on foot, ledges included: 552 is a ladder whatever +0x5198 says, and the
        // hold spot follows the hero while it lasts.
        constexpr int16_t kLadderMove = 552;
        bool climb = int16_t(kernel::R16(pl + 0x17C)) == kLadderMove;
        static bool held = false;
        static float hold_x = 0, hold_z = 0;
        bool raw = kernel::R32(pl + 0x5198) == 3;
        if (((raw || climb) && !held) || climb) hold_x = f(pl), hold_z = f(pl + 8);
        held = raw || climb;
        float hdx = f(pl) - hold_x, hdz = f(pl + 8) - hold_z;
        bool ladder = climb || (raw && hdx * hdx + hdz * hdz < 4.0f);
        g_on_ladder = ladder;
        if (ladder && !on_ladder) {
            LOGR("mouse: on a ladder at %.1f, %.1f, %.1f facing %.1f", f(pl), f(pl + 4), f(pl + 8),
                 2 * std::atan2(f(pl + 0x14), f(pl + 0x1C)) * 57.29578f);
        } else if (!ladder && on_ladder) {
            LOGR("mouse: off the ladder");
        }
        on_ladder = ladder;
    }
    // breakdown-recomp patch (j, 2026-11-20: on a ladder "my whole body moves when I look left and right, my body
    // should be on the ladder still"; on the bar "I'd like to look around 90 degrees while holding"; and the mouse at
    // stick speed there). The view controller's head turn is a whole-number angle at +0x24 (65536 a turn), which
    // 0x5C610 moves by a velocity (+0xE0) the scripts accelerate from the right stick and keeps within +0xF0..+0xF4;
    // 0x5C910 adds it (with +0x28) to the body's facing when it builds the view. On a ladder or the bar the mouse's
    // yaw turns that instead of the body, at the mouse's own speed, up to 90 degrees each way, and stays where the
    // mouse leaves it (written after the game's step each frame); the pad's right stick takes it back while it moves.
    // test aid "head_test 1" (and "head_test_end F"): on foot treated as a ladder (until test frame F)
    static const bool head_test_on = app::Testing() && app::TestOption("head_test") == "1";
    static const uint64_t head_test_end = std::strtoull(app::TestOption("head_test_end").c_str(), nullptr, 10);
    bool head_test = head_test_on && (!head_test_end || app::TestFrames() < head_test_end);
    bool ladder_now = g_on_ladder || head_test;
    bool head_only = ladder_now || bar || jump || head_test;
    // The head keeps its turn while the hero is in a mode past crouching (up to 120 frames), then the body takes it.
    // breakdown-recomp patch (j, 2026-11-22: off a ladder "I just want to come off the ladder body straight forward
    // and camera looking forward. This was the way the game was intended"): a ladder's head turn is not handed on;
    // the view comes off the ladder facing where the body does.
    static bool was_ladder = false;
    static uint32_t grace = 0;
    if (head_only) {
        grace = 0;
        was_ladder = ladder_now;
    } else if (dp.head_on && dp.head_mouse) {
        grace++;
        if (mode > 2 && grace <= 120 && !was_ladder) head_only = true;
    }
    if (head_only) {
        if (!dp.head_on) {
            dp.head_on = true;
            dp.head_mouse = false;
            LOGR("mouse: the mouse turns the head (%s)", bar ? "the bar" : jump ? "a jump" : head_test ? "head_test" : "a ladder");
        }
        if (dp.pad_yaw + 2 >= dp.frames) dp.head_mouse = false;  // the pad's stick has it
        if (dp.yaw && !dp.head_mouse) {
            dp.head_mouse = true;
            dp.head = float(int32_t(kernel::R32(cam + 0x24))) / kHeadUnits * kHeadSign;
            // breakdown-recomp patch (j, 2026-11-22: on the bar, looking to the side and moving with A or D "auto flicks
            // the camera"; marks 152006 to 152019: a move accelerates the pitch, +0xFC, and sets its return timer,
            // +0x11C): once the mouse turns the head the pitch is the mouse's too, held where it is
            if (!dp.hold_pitch && !jump) dp.hold_pitch = true, dp.pitch_value = int32_t(kernel::R32(cam + 0x14));
        }
        if (dp.head_mouse) {
            dp.head = std::clamp(dp.head + dp.yaw, -90.0f, 90.0f);
            kernel::W32(cam + 0x24, uint32_t(int32_t(std::lround(dp.head * kHeadUnits * kHeadSign))));
            kernel::W32(cam + 0xE0, 0);  // no velocity left to carry on
        }
        dp.yaw = 0;
        // breakdown-recomp patch (j, 2026-11-22: moving along the bar and letting go, "the camera just points up"):
        // a move along the bar sets the hanging pitch again (+0x14 = -8192, 45 degrees up) and swings the head along
        // the bar. Once the mouse has set the pitch here it is kept: the game's changes to it are put back.
        if (dp.hold_pitch && dp.asked != dp.frames && int32_t(kernel::R32(cam + 0x14)) != dp.pitch_value) {
            kernel::W32(cam + 0x14, uint32_t(dp.pitch_value));
            kernel::W32(cam + 0xF8, 0);
        }
    } else if (dp.head_on) {
        // the head's turn goes to the body, so the view stays where the mouse left it instead of swinging back (the
        // bar, a jump); off a ladder the view faces forward with the body
        if (was_ladder) {
            // off a ladder the hero faces where the climb-off left it, the head straight (j, 2026-11-24)
            kernel::W32(cam + 0x24, 0);
            kernel::W32(cam + 0xE0, 0);
        } else if (dp.head_mouse && mode <= 2) {
            dp.yaw += dp.head;
            kernel::W32(cam + 0x24, 0);
        }
        was_ladder = false;
        LOGR("mouse: the mouse turns the body again (head turned %.1f)", dp.head);
        dp.head_on = dp.head_mouse = dp.hold_pitch = false;
        dp.head = 0;
    }
    if (mode > 2) dp.yaw = 0;  // the body is the game's here
    // breakdown-recomp patch (j, 2026-11-22: after climbing off a ladder "my body and my head aren't aligned ... I press
    // W to move forward and I just end up going right or left"; marks 151920/151921: on foot, the head at -17.8 then
    // -62 degrees, +0xE4 accelerating it with no stick, limits +-62, body unchanged). Off a ladder the hero looks
    // around by itself for a while, and walking then went where the body faces, not the view. On foot (no ladder, bar
    // or jump) a head turn the game left is given to the body once the hero walks, so the view and W agree.
    {
        static float last_x = 0, last_z = 0;
        uint32_t pl = cam - 0x3A0;
        float px = f(pl), pz = f(pl + 8);
        bool moving = (px - last_x) * (px - last_x) + (pz - last_z) * (pz - last_z) > 0.0004f;
        last_x = px, last_z = pz;
        // test aid "head_poke F:angle": the head's turn set to that whole-number angle at test frame F
        if (app::Testing()) {
            static int64_t poke_at = -1;
            static int32_t poke_value = 0;
            static bool parsed = std::sscanf(app::TestOption("head_poke").c_str(), "%lld:%d", &poke_at, &poke_value) == 2;
            if (parsed && poke_at >= 0 && app::TestFrames() >= uint64_t(poke_at)) {
                kernel::W32(cam + 0x24, uint32_t(poke_value));
                LOGR("test: head turn set to %d", poke_value);
                poke_at = -1;
            }
        }
        // j, 2026-11-22 again: "after I get off the ladder the camera seems to move on its own ... slow ... I just want
        // ... camera looking forward": with the mouse the view on foot is the body's, so the head is kept straight
        // (the game's own look-around after a ladder included)
        (void)moving;
        int32_t h = int32_t(kernel::R32(cam + 0x24));
        if (!head_only && !dp.head_on && mode <= 2 && dp.pad_yaw + 2 < dp.frames && g_mouse_look &&
            (h != 0 || kernel::R32(cam + 0xE0) != 0)) {
            kernel::W32(cam + 0x24, 0);
            kernel::W32(cam + 0xE0, 0);
            static int logged = 0;
            if (logged++ < 8) LOGR("mouse: on foot the head is kept straight (it was turned %.1f)", float(h) / kHeadUnits * kHeadSign);
        }
    }
    if (dp.yaw) {
        uint32_t q = cam - 0x3A0 + 0x10;
        float qx = f(q), qy = f(q + 4), qz = f(q + 8), qw = f(q + 12);
        if (std::isfinite(qy) && std::isfinite(qw) && std::fabs(qx) < 0.01f && std::fabs(qz) < 0.01f &&
            std::fabs(qy * qy + qw * qw - 1) < 0.05f) {
            float th = 2 * std::atan2(qy, qw) - dp.yaw / 57.29578f;  // mouse right turns right: the angle falls
            auto w = [](uint32_t a, float x) { uint32_t u; std::memcpy(&u, &x, 4); kernel::W32(a, u); };
            w(q + 4, std::sin(th / 2));
            w(q + 12, std::cos(th / 2));
        }
        dp.yaw = 0;
    }
#ifdef BREAKDOWN_APP
    if (Test().log) {
        uint32_t pl = cam - 0x3A0;
        float qy = f(pl + 0x14), qw = f(pl + 0x1C);
        LOGR("mouse: frame %u facing %.2f turn %d %d %d mode %d state %04X %04X %04X %04X", dp.frames,
             2 * std::atan2(qy, qw) * 57.29578f, int32_t(kernel::R32(pl + 0x380)), int32_t(kernel::R32(pl + 0x384)),
             int32_t(kernel::R32(pl + 0x394)), int32_t(kernel::R32(pl + 0x5FB8)), kernel::R16(pl + 0x5AAE), kernel::R16(pl + 0x5AEC),
             kernel::R16(pl + 0x6022), kernel::R16(pl + 0x601E));
    }
    if (Test().log && dp.asked == dp.frames)
        LOGR("mouse: view controller acc %d angle %d -> %d limits %d %d dir %d", acc, before,
             int32_t(kernel::R32(cam + 0x14)), int32_t(kernel::R32(cam + 0x108)), int32_t(kernel::R32(cam + 0x10C)), dp.dir);
#endif
    if (dp.asked != dp.frames || !dp.dir) return;
    // breakdown-recomp patch (j, 2026-11-24: "While charging the energy ball I'd like to also aim it up and down not
    // just left and right"): as an attack starts (the energy ball charging, RT held) the hero's script stops the pitch
    // through native 0x89D30 (0x5D790: velocity and acceleration 0) and then no longer accelerates it from the stick,
    // while the body still turns. On foot with an attack button held, that stop no longer holds the mouse back.
    bool attack_aim = false;
#ifdef BREAKDOWN_APP
    if (acc == 0 && dp.pitch_stopped && mode <= 1 && !dp.head_on) {
        input::Pad pad = LastPad();
        if (app::Testing()) app::TestPad(0, pad);  // a test run's pad file (it never reaches the keyboard pad)
        attack_aim = pad.analog[6] > 30 || pad.analog[7] > 30;
    }
#endif
    if (attack_aim) {
        static int logged = 0;
        if (logged++ < 4) LOGR("mouse: an attack held: the mouse aims up and down (the scripts stop the pitch)");
    } else if (acc == 0 || (acc > 0) != (dp.dir > 0)) {
        dp.pending = 0;  // the scripts do not turn the view that way here
        return;
    }
    int32_t lo = (std::max)(int32_t(kernel::R32(cam + 0x108)), -0x471C), hi = (std::min)(int32_t(kernel::R32(cam + 0x10C)), 0x471C);
    // breakdown-recomp patch (j, 2026-11-22: on the bar, moving the mouse up while stopping a move "snaps up"): the
    // move's end sets the hanging pitch again before this step, and the mouse's angle was added to that; while the
    // pitch is held it is added to the held pitch instead
    int32_t base_pitch = dp.hold_pitch && dp.head_on ? dp.pitch_value : before;
    int32_t want = base_pitch + int32_t(std::lround(dp.pending * (65536.0f / 360.0f)));
    int32_t got = std::clamp(want, lo, hi);
    kernel::W32(cam + 0x14, uint32_t(got));
    kernel::W32(cam + 0xF8, 0);  // no velocity left to carry on
    if (dp.head_on && !jump) dp.hold_pitch = true, dp.pitch_value = got;
    dp.pending = got == want ? dp.pending - float(got - base_pitch) * (360.0f / 65536.0f) : 0;
}

#if defined(MOUSE_TEST_AID) || defined(_WIN32)
// harness diagnostic: NATIVELOG=f1,f2,... logs every script native call in those frames with the arguments it reads
// and the value it returns (int 0xAB8C0, float 0xAB8E0, pointer 0xAB900 read argument i from the script stack;
// 0xAB920 and 0xAB930 set the int or float result), to find the natives the scripts turn the view with. Windows test
// runs: "native_log from,to" (test frames), each call with its native's address (the table at 0x24B478)
namespace {
bool g_native_log = false;
long g_native_frame = 0;
bool NativeLogFrame(long frame) {
#ifdef BREAKDOWN_APP
    if (!app::Testing()) return false;
    static long from = -1, to = -1;
    static bool parsed = std::sscanf(app::TestOption("native_log").c_str(), "%ld,%ld", &from, &to) == 2;
    return parsed && frame >= from && frame < to;
#else
    static const char* frames = std::getenv("NATIVELOG");
    if (!frames) return false;
    static std::string list = std::string(",") + frames + ",";
    char key[24];
    std::snprintf(key, sizeof key, ",%ld,", frame);
    return list.find(key) != std::string::npos;
#endif
}
uint32_t ScriptArg(uint32_t i) {
    uint32_t vm = kernel::R32(0x382788);
    return kernel::R32(vm + (kernel::R32(vm + 0x800) + i) * 4);
}
float AsFloat(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
}  // namespace
X86_EXTERN_FUNC(__imp__sub_00096CE0);
X86_FUNC(sub_00096CE0) {
    uint32_t index = kernel::R32(ctx.esp + 4);
#ifdef BREAKDOWN_APP
    // thousands of calls a frame: nothing more than this check unless a test run asked for the log
    static const bool enabled = app::Testing() && !app::TestOption("native_log").empty();
    if (!enabled) {
        __imp__sub_00096CE0(ctx, base);
        return;
    }
    g_native_frame = long(app::TestFrames());
#else
    g_native_frame = long(harness::g_frames.load());
#endif
    bool was = g_native_log;
    g_native_log = NativeLogFrame(g_native_frame);
    if (g_native_log) LOGR("native %ld %u at %08X", g_native_frame, index, kernel::R32(0x24B478 + index * 4));
    __imp__sub_00096CE0(ctx, base);
    g_native_log = was;
}
X86_EXTERN_FUNC(__imp__sub_000AB8C0);
X86_FUNC(sub_000AB8C0) {
    if (g_native_log) {
        uint32_t i = kernel::R32(ctx.esp + 4), u = ScriptArg(i);
        LOGR("native %ld   arg%u int %d (%g)", g_native_frame, i, int32_t(u), AsFloat(u));
    }
    __imp__sub_000AB8C0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_000AB8E0);
X86_FUNC(sub_000AB8E0) {
    if (g_native_log) {
        uint32_t i = kernel::R32(ctx.esp + 4), u = ScriptArg(i);
        LOGR("native %ld   arg%u float %g", g_native_frame, i, AsFloat(u));
    }
    __imp__sub_000AB8E0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_000AB900);
X86_FUNC(sub_000AB900) {
    if (g_native_log) {
        uint32_t i = kernel::R32(ctx.esp + 4), u = ScriptArg(i);
        LOGR("native %ld   arg%u ptr %08X", g_native_frame, i, u);
    }
    __imp__sub_000AB900(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_000AB920);
X86_FUNC(sub_000AB920) {
    if (g_native_log) LOGR("native %ld   = int %d", g_native_frame, int32_t(kernel::R32(ctx.esp + 4)));
    __imp__sub_000AB920(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_000AB930);
X86_FUNC(sub_000AB930) {
    if (g_native_log) LOGR("native %ld   = float %g", g_native_frame, AsFloat(kernel::R32(ctx.esp + 4)));
    __imp__sub_000AB930(ctx, base);
}
#endif
