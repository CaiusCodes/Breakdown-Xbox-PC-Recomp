// breakdown-recomp patch (j, 2026-12-28): iron sights, a TEST only ("treat this as a test and something we may not put
// in the game, just seeing if it's viable with modern controls switched on"). Thread "Investigate iron sights for
// weapons". Only with F1 > Controls > Combat: Modern and the hidden setting iron_sights (settings.toml, test option
// iron_sights 1). Holding the aim (LT, right click) with a gun in hand then, instead of locking on:
// - holds the gun up in the game's own aimed pose: the hero's first motion slot (char + 0x4F0) plays the weapon's
//   firing motion as the scripts start it for a shot (native 85, 0x98F40 -> 0x84CC0(slot, motion, 0, hold)), only
//   with a long hold, so the gun stays pointed at the centre instead of dropping back after a quarter of a second;
//   the scripts' own shots still play their recoil, and the hold is started again once they go back to the idle;
// - draws the picture from a little lower and to the side (the camera slot moved for the render only, as camera
//   comfort does), so the gun's sights sit on the screen's centre, and narrows the field of view;
// - tightens the gun's spread and slows the mouse by the zoom; the crosshair goes (the sights are the aim).
// Shots stay the game's own and still go to the point under the screen's centre (modern_combat.cpp).
//
// Measured (j's GAME 06 save, 7F, cloud build, 2026-12-28): the motions on the hero's slot 0 by weapon slot:
//   slot 1 handgun   idle 369, fire 416 (30), back 238 (2)
//   slot 2 SMG       idle 304, fire 353/354/352 a burst (2), back 228
//   slot 3 launcher  idle 3013, fire 3533 (30), back 3065 (2)
//   slot 4 laser     idle 3013, fire 3566 on the second pull, back 6945
// The slot's sequence: +0x118 its state (1 just queued: a call adds an entry; 2 playing: a call starts a new one),
// +0x11A entries, +0x11C the one playing, +0x124 the entries (hold, motion, 0), +2 the motion now.
#include "common/app_build.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

#ifdef BREAKDOWN_APP
#include "app/app.h"
#endif

namespace breakdown {
uint32_t HeroObject();    // mouse_look.cpp
uint32_t PlayerObject();  // mouse_look.cpp: the hero while walking with the camera on him
bool PhotoMode();         // photo_mode.cpp
input::Pad LastPad();     // bug_state.cpp
extern bool g_modern_combat;
bool g_iron_sights = false;  // settings.toml iron_sights (test)
}  // namespace breakdown

namespace {

struct Gun {
    int idle, fire, back;  // the motions on slot 0
    float x, y, z;         // the camera's move while aimed, in its own space: right, up, forward (units, 10 cm)
    float zoom;            // the field of view times this (tan of the half angle)
};
// by weapon slot (0 the fists)
Gun g_guns[5] = {
    {0, 0, 0, 0, 0, 0, 1},
    {369, 416, 238, 0.34f, -0.58f, 0.0f, 0.72f},   // the slide's sights on the centre
    {304, 353, 228, 0.30f, -0.40f, -0.3f, 0.72f},  // over the receiver to the front sight, a little further back
    {3013, 3533, 3065, 0.0f, 0.0f, 0.0f, 0.8f},    // shoulder weapons: the view along the tube, zoomed only
    {3013, 3566, 6945, 0.0f, 0.0f, 0.0f, 0.8f},
};
constexpr int kHold = 30000;   // the hold of the aimed pose (the slot plays it until told otherwise)
constexpr float kTau = 0.07f;  // seconds: the sights come up in about a fifth of a second

float g_weight = 0;     // how far up the sights are (0 down, 1 aimed)
int g_gun = 0;          // the weapon slot the weight is for
bool g_posed = false;   // our hold is on the slot

long g_log_from = -1, g_log_to = -1;  // test option sights_log from,to
long g_aim_from = -1, g_aim_to = -1;  // test option sights_aim from,to: the aim held in those frames

long Frame() {
#ifdef BREAKDOWN_APP
    return long(app::TestFrames());
#else
    return 0;
#endif
}

bool AimButton() {
    long f = Frame();
    if (f >= g_aim_from && f < g_aim_to) return true;
    input::Pad pad = breakdown::LastPad();
#ifdef BREAKDOWN_APP
    if (app::Testing()) app::TestPad(0, pad);
#endif
    return pad.analog[6] > 0x40;
}

}  // namespace

namespace breakdown {

bool IronSightsOn() { return g_modern_combat && g_iron_sights; }

void IronSightsTestInit() {
#ifdef BREAKDOWN_APP
    if (!app::Testing()) return;
    if (std::string v = app::TestOption("iron_sights"); !v.empty()) g_iron_sights = v == "1";
    std::sscanf(app::TestOption("sights_log").c_str(), "%ld,%ld", &g_log_from, &g_log_to);
    std::sscanf(app::TestOption("sights_aim").c_str(), "%ld,%ld", &g_aim_from, &g_aim_to);
    // sights_gun slot:x,y,z,zoom[;slot:...]: the camera's move and zoom for a weapon slot, to try them
    std::string g = app::TestOption("sights_gun");
    for (size_t at = 0; at < g.size();) {
        size_t end = g.find(';', at);
        std::string part = g.substr(at, end == std::string::npos ? std::string::npos : end - at);
        at = end == std::string::npos ? g.size() : end + 1;
        int slot;
        float x, y, z, k;
        if (std::sscanf(part.c_str(), "%d:%f,%f,%f,%f", &slot, &x, &y, &z, &k) == 5 && slot > 0 && slot < 5)
            g_guns[slot].x = x, g_guns[slot].y = y, g_guns[slot].z = z, g_guns[slot].zoom = k;
    }
#endif
}

// modern_combat.cpp's 0x50EA0 hook (the hero's weapon update, each game frame), after the game's own: state = char +
// 0x5A44 (+0 the weapon slot in hand)
void IronSightsWeapon(X86Context& ctx, uint32_t hero, uint32_t state, uint32_t, uint32_t, bool after) {
    if (!after) return;
    long f = Frame();
    int gun = int16_t(kernel::R16(state));
    uint32_t slot = hero + 0x4F0;
    int motion = int16_t(kernel::R16(slot + 2));
    bool locked = kernel::R16(hero + 0x4F54 + 4) != 0;
    bool can = IronSightsOn() && gun >= 1 && gun <= 4 && PlayerObject() == hero && !PhotoMode() && !locked;
    bool want = can && AimButton();
    if (gun != g_gun) g_weight = 0, g_posed = false;  // a weapon change: start from down
    g_gun = gun;
    const Gun& g = g_guns[std::clamp(gun, 0, 4)];
    if (want) {
        // the aimed pose: started again whenever the slot is back at the weapon's idle or its way back from a shot
        // (the scripts' own shot plays its recoil and then lowers the gun)
        if (!g_posed || motion == g.idle || motion == g.back) {
            kernel::CallGuest(ctx, 0x84CC0, {slot, uint32_t(g.fire), 0, uint32_t(kHold)});
            g_posed = true;
        }
    } else if (g_posed) {
        g_posed = false;
        if (motion == g.fire) kernel::CallGuest(ctx, 0x84CC0, {slot, uint32_t(g.back), 0, 2});  // lowered as after a shot
    }
    // the weight, in real time (the same at every frame rate)
    using Clock = std::chrono::steady_clock;
    static Clock::time_point last = Clock::now();
    Clock::time_point now = Clock::now();
    float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
#ifdef BREAKDOWN_APP
    if (app::Testing()) dt = 1.0f / 30;  // test runs: by game frames, so pictures land the same each run
#endif
    float a = 1 - std::exp(-dt / kTau);
    g_weight += ((want ? 1.0f : 0.0f) - g_weight) * a;
    if (!can || g_weight < 0.001f) g_weight = 0;
    if (f >= g_log_from && f < g_log_to)
        LOGR("sights: f%ld gun %d motion %d want %d posed %d weight %.2f", f, gun, motion, want, g_posed, g_weight);
}

// the camera's move for the render (right, up, forward in the view's own space, units); false when not aimed
bool IronSightsOffset(float& x, float& y, float& z) {
    if (g_weight <= 0) return false;
    const Gun& g = g_guns[std::clamp(g_gun, 0, 4)];
    x = g.x * g_weight, y = g.y * g_weight, z = g.z * g_weight;
    return true;
}
// widescreen.cpp: the field of view times this (tan of the half angle); mouse_look.cpp: the mouse times this
float IronSightsZoom() {
    if (g_weight <= 0) return 1;
    return 1 + (g_guns[std::clamp(g_gun, 0, 4)].zoom - 1) * g_weight;
}
// modern_combat.cpp: the spread drawn times this
float IronSightsSpread() { return 1 - 0.6f * g_weight; }
// modern_combat.cpp: no crosshair while the sights are up
bool IronSightsUp() { return g_weight > 0.3f; }

}  // namespace breakdown
