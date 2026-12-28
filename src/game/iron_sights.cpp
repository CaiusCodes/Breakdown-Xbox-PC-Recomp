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
// Walking, strafing and crouching each start their own arm motions (handgun 381-383, 389-391, 395-397, 375-377), so
// the pose is started again whenever anything but the shot, a reload or a switch plays. The SMG's 353 ends by itself
// (17 frames), so it is held at its frame 10. Launcher and laser: zoom only (see the table).
// The slot's sequence: +0x118 its state (1 just queued: a call adds an entry; 2 playing: a call starts a new one),
// +0x11A entries, +0x11C the one playing, +0x124 the entries (hold, motion, 0), +2 the motion now.
#include "common/app_build.h"
#include <algorithm>
#include <bit>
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
    float freeze = 0;      // the held motion stopped at this frame of it (0: it holds by itself)
};
// by weapon slot (0 the fists)
Gun g_guns[5] = {
    {0, 0, 0, 0, 0, 0, 1},
    {369, 416, 238, 0.34f, -0.58f, 0.0f, 0.72f},   // the slide's sights on the centre
    {304, 353, 228, 0.30f, -0.40f, -0.3f, 0.72f, 10.0f},  // over the receiver to the front sight, a little further back
    // shoulder weapons: zoomed only, with no motion (fire 0). The launcher's firing motion ends after 14 frames
    // whatever its hold, so starting it again bobbed the tube every half second; the laser's fires a real shot.
    {3013, 0, 3065, 0.0f, 0.0f, 0.0f, 0.8f},
    {3013, 0, 6945, 0.0f, 0.0f, 0.0f, 0.8f},
};
constexpr int kHold = 30000;   // the hold of the aimed pose (the slot plays it until told otherwise)
constexpr float kTau = 0.07f;      // seconds: the sights come up in about a fifth of a second
constexpr float kTauDown = 0.09f;  // and go down a little slower

// the weapon's shot (the burst's other two frames for the SMG): left alone while aimed
bool Firing(int gun, int motion) {
    if (motion == g_guns[std::clamp(gun, 0, 4)].fire) return true;
    return gun == 2 && (motion == 352 || motion == 354);
}
// a reload or a weapon change on slot 0: never cut short (measured, j's GAME 06 save): handgun reload 543, SMG 3142,
// launcher/laser reload and charge 79xx, the switches 1241-1246, 3061, 3134, 3143, 6947
bool Busy(int motion) {
    return motion >= 7900 || motion == 543 || motion == 3142 || motion == 3143 || (motion >= 1241 && motion <= 1246) ||
           motion == 3061 || motion == 3134 || motion == 6947;
}

float g_weight = 0;     // how far up the sights are (0 down, 1 aimed)
int g_gun = 0;          // the weapon slot the weight is for
bool g_posed = false;   // our hold is on the slot
bool g_take = false;    // the last weapon update: a gun in hand with the sights on, not locked: the aim is theirs
bool g_aim_raw = false; // the aim trigger as the player holds it (keyboard_pad.cpp hides it from the game then)
bool g_aim_seen = false; // keyboard_pad.cpp has passed the pad on (a test run without pad_hook never does)
// eased weight for the picture: no sudden start or stop of the camera's move and zoom
float Eased() { return g_weight * g_weight * (3 - 2 * g_weight); }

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
    if (g_aim_seen) return g_aim_raw;
    input::Pad pad = breakdown::LastPad();
#ifdef BREAKDOWN_APP
    if (app::Testing()) app::TestPad(0, pad);
#endif
    return pad.analog[6] > 0x40;
}

}  // namespace

namespace breakdown {

bool IronSightsOn() { return g_modern_combat && g_iron_sights; }

// keyboard_pad.cpp, pad 1 as the game gets it: true when the aim trigger is the sights' and the game must not see it
// (its own aim with a gun is a lock-on, and with no target the trigger held kept RT's shots from firing)
bool IronSightsTakeAim(bool held) {
    g_aim_seen = true;
    g_aim_raw = held;
    return held && g_take;
}

void IronSightsTestInit() {
#ifdef BREAKDOWN_APP
    if (!app::Testing()) return;
    if (std::string v = app::TestOption("iron_sights"); !v.empty()) g_iron_sights = v == "1";
    std::sscanf(app::TestOption("sights_log").c_str(), "%ld,%ld", &g_log_from, &g_log_to);
    std::sscanf(app::TestOption("sights_aim").c_str(), "%ld,%ld", &g_aim_from, &g_aim_to);
    // sights_fire slot:motion: the held motion for a weapon slot, to try others (0 = zoom only)
    {
        int sl, m;
        if (std::sscanf(app::TestOption("sights_fire").c_str(), "%d:%d", &sl, &m) == 2 && sl > 0 && sl < 5) g_guns[sl].fire = m;
    }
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
    // every armed character's weapon runs through here (the clones' too): only the player's hero counts. The player
    // object is picked each frame as the character nearest the camera, so with an enemy close by it can flip between
    // the two from frame to frame (seen with a clone a few steps away, 2026-12-28): the hero is kept until another
    // character has been picked for a third of a second without him
    static uint32_t s_hero = 0;
    static int s_away = 0;  // the hero's updates since the player object last was him
    static int s_other = 0; // another character's updates while picked
    uint32_t pl = PlayerObject();
    if (hero != s_hero) {
        if (hero == pl && (!s_hero || ++s_other > 10)) s_hero = hero, s_other = 0, s_away = 0, g_weight = 0, g_posed = false;
        if (hero != s_hero) return;
    }
    if (pl == hero) s_away = 0, s_other = 0;
    else ++s_away;
    long f = Frame();
    int gun = int16_t(kernel::R16(state));
    uint32_t slot = hero + 0x4F0;
    int motion = int16_t(kernel::R16(slot + 2));
    bool locked = kernel::R16(hero + 0x4F54 + 4) != 0;
    bool can = IronSightsOn() && gun >= 1 && gun <= 4 && s_away < 10 && !PhotoMode() && !locked;
    // the aim stays the sights' through a reload or a stumble too, so the game never sees it and locks on meanwhile
    g_take = IronSightsOn() && gun >= 1 && gun <= 4 && s_away < 10 && !PhotoMode() && !locked;
    // a reload or a weapon change lowers the sights while it plays; they come back up after it if still held
    bool want = can && AimButton() && !Busy(motion);
    if (gun != g_gun) g_weight = 0, g_posed = false;  // a weapon change: start from down
    g_gun = gun;
    const Gun& g = g_guns[std::clamp(gun, 0, 4)];
    bool queued = kernel::R16(slot + 0x118) == 1;  // a sequence was just started this frame
    if (want && g.fire) {
        // the aimed pose: started again whenever the slot plays anything but the shot itself or a reload/switch
        // (walking, strafing, crouching and the idle each lower the gun otherwise; the scripts' own shot plays its
        // recoil and then its way back down, which is where the hold comes back)
        if (!queued && (!g_posed || (!Firing(gun, motion) && !Busy(motion)))) {
            kernel::CallGuest(ctx, 0x84CC0, {slot, uint32_t(g.fire), 0, uint32_t(kHold)});
            g_posed = true;
        }
        // a firing motion that ends by itself whatever its hold (the SMG's: 17 frames, then its way back down) is
        // stopped at a frame where the gun is up: the slot's time (+0x14 now, +0x18 before, +0x1C the length, in the
        // motion's frames, two a game frame) held there. Only our own entry (hold kHold): the scripts' shots play
        // their recoil
        if (g.freeze > 0 && motion == g.fire && kernel::R16(slot + 0x124) == kHold) {
            float t = std::bit_cast<float>(kernel::R32(slot + 0x14));
            if (t > g.freeze) {
                kernel::W32(slot + 0x14, std::bit_cast<uint32_t>(g.freeze));
                kernel::W32(slot + 0x18, std::bit_cast<uint32_t>(g.freeze));
            }
        }
    } else if (g_posed) {
        g_posed = false;
        if (g.fire && Firing(gun, motion)) kernel::CallGuest(ctx, 0x84CC0, {slot, uint32_t(g.back), 0, 2});  // lowered as after a shot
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
    // up a little quicker than down, as a gun is raised to the eye and let fall
    float a = 1 - std::exp(-dt / (want ? kTau : kTauDown));
    g_weight += ((want ? 1.0f : 0.0f) - g_weight) * a;
    // gone at once only without a gun or with Modern or the sights turned off; a reload, a lock or a cutscene lowers
    // the sights at their own pace instead of jumping the view (they come back up after a reload if still held)
    if (!IronSightsOn() || gun < 1 || gun > 4 || PhotoMode() || g_weight < 0.001f) g_weight = 0;
    if (f >= g_log_from && f < g_log_to)
        LOGR("sights: f%ld gun %d motion %d want %d posed %d weight %.2f moving %d hero %X player %X", f, gun, motion,
             want, g_posed, g_weight, int(kernel::R32(hero + 0x5FB8)), hero, pl);
}

// the camera's move for the render (right, up, forward in the view's own space, units); false when not aimed
bool IronSightsOffset(float& x, float& y, float& z) {
    if (g_weight <= 0) return false;
    const Gun& g = g_guns[std::clamp(g_gun, 0, 4)];
    float w = Eased();
    x = g.x * w, y = g.y * w, z = g.z * w;
    return true;
}
// widescreen.cpp: the field of view times this (tan of the half angle); mouse_look.cpp: the mouse times this
float IronSightsZoom() {
    if (g_weight <= 0) return 1;
    return 1 + (g_guns[std::clamp(g_gun, 0, 4)].zoom - 1) * Eased();
}
// modern_combat.cpp: the spread drawn times this
float IronSightsSpread() { return 1 - (g_gun == 2 ? 0.7f : 0.6f) * g_weight; }  // the SMG a little steadier still
// mouse_look.cpp's 0x53CA0 hook: the pad's right stick as stored (about -255..255; nothing below 72, then about 0.06
// degrees a frame per unit above 77) slowed by the zoom while aimed, as the mouse is
int32_t IronSightsStick(int32_t v) {
    float k = IronSightsZoom();
    if (k >= 1 || std::abs(v) <= 96) return v;
    float m = 77 + (float(std::abs(v)) - 77) * k;
    return v < 0 ? -int32_t(m + 0.5f) : int32_t(m + 0.5f);
}
// modern_combat.cpp: no crosshair while the sights are up
bool IronSightsUp() { return g_weight > 0.3f; }

}  // namespace breakdown
