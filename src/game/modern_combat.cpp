// breakdown-recomp patch (j, 2026-12-15: "an optional Modern Combat mode while retaining the original combat
// experience"): F1 > Controls > Combat. Original (the default) leaves every hook here calling the game's own function
// untouched. Modern adds, for the hero only:
// - free aim with guns: each bullet leaves the gun toward the point under the screen's centre (what the crosshair
//   covers: the first wall or enemy on the camera's line, else the gun's reach), keeping the gun's own random spread;
// - a crosshair at the centre, with a gap as wide as the gun's current spread, red over an enemy (drawn in place of
//   camera_comfort.cpp's centre dot);
// - with a gun in hand a trigger pull no longer locks on by itself (the game's Auto Lock-on), so the shot goes to the
//   crosshair; fists keep it;
// - aim assist (0 to 100%): with nothing locked, a bullet aimed within a few degrees of an enemy goes to that enemy;
// - lock-on that takes the enemy nearest the centre of the screen that the hero can see;
// - while locked, a flick of the mouse or the right stick moves the lock to the next enemy that way (none that way:
//   the lock lets go), as the locked view ignores both anyway;
// - lock-on as a toggle (press to lock, press again to let go) or held (locked while the button is held).
// Everything that decides a hit stays the game's: the bullets are its own projectiles (0x3F6A0) with its own collision
// and damage, the lock is its own lock (the view's turn to the target, the scripts' target natives), melee, the
// T'lan's weak points and the energy arm are not touched.
//
// How the original works (measured in fights at 7F from j's GAME 06 save and in hon_under_F from GAME 05, cloud build,
// 2026-12-15 to 12-19):
// - Lock-on (0x17000..0x17BBF): each locker (40, at [0x29CC48] + 0x48 + id * 4) keeps the enemies that registered
//   with it this frame (lists at +0x64 + bank * 0x84: a count and 32 pointers; a candidate's +0 is the enemy, +4..+0xC
//   its lock point), its eye (+0x38), its body's facing (+0x44) and its current candidate (+0x60). The scripts call the
//   lock button (0x485C0, natives 0x9CFD0 and 0x9CFF0) on A, and on a trigger pull when Auto Lock-on is on: it locks
//   the first target, or moves to the next while locked (0x17930), each one passing a line of sight ray (0x17450) and
//   the button's check (0x48090: not too close, a kind that can be locked); a refused one hands over to the next in
//   the list. The first target (0x17730) is the lowest (2.1 - 2 cos(a / 2)) * distance, a the angle off the body's
//   facing (within 63.6 degrees of it unless its flag says any angle), so near and central; "next" rotates the list
//   in registration order, with no left or right. While locked the view turns onto the target and the mouse and
//   right stick do not move it. The reach is the lock state's +0x1C (35 units on the ground).
// - The hero's lock state is the character + 0x4F54 (+0 its locker, +4 locked, +0xC a target a script asked for,
//   +0x24 the soft target). 0x48240 is "the target": [[locker + 0x60]], else the soft target.
// - A weapon's update (0x50EA0, each frame for the weapon in hand: eax its muzzle matrix, rows right, up, forward,
//   position; edx the weapon records, char + 0x5718, 0x48 each by slot; arg 1 the held weapon's state, char + 0x5A44,
//   +0 its slot) fires when asked: a projectile from the muzzle along the muzzle's forward (the camera's), turned by a
//   random spread of up to the record's +0x14 (65536 a turn) each way, which the game narrows while the gun is held
//   steady. 0x50A40(matrix out, pitch, yaw, 0) builds the bullet's direction from the final angles (yaw atan2(x, z),
//   pitch positive down). A record with +0x0C bit 0 bends the shot toward the target instead; none of the hero's guns
//   has it (handgun, slot 1: 2.4 degrees, 1.0 held steady, speed 200 for 1; sub-machine gun, slot 2: 2.7 degrees, 300
//   for 1, bursts; rocket launcher 0x191, slot 3: no spread, 5 for 100; anti-T'lan laser 0x1BD, slot 4: no spread, 7.5
//   for 40, fires on the second pull). So shots never needed the lock: they go where the view looks, from a muzzle
//   about a unit below, beside and behind the eye, parallel to the view.
#include "common/app_build.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

#ifdef BREAKDOWN_APP
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {
uint32_t HeroObject();    // mouse_look.cpp: the hero (the character the 0x4E350 update steps), 0 when none
uint32_t PlayerObject();  // mouse_look.cpp: the hero while walking with the camera on him, else 0
bool PhotoMode();         // photo_mode.cpp
bool CameraComfortDrawn(float pos[3], float fwd[3]);  // camera_comfort.cpp: the picture's camera when not the game's
input::Pad LastPad();     // bug_state.cpp: pad 1 as the game last read it (keys and the mouse included)
extern uint32_t g_mouse_sensitivity;  // mouse_look.cpp: percent, 100 = 0.04 degrees a count
extern uint32_t g_field_of_view;      // widescreen.cpp: degrees across at 4:3, 0 the game's 65

void IronSightsWeapon(X86Context& ctx, uint32_t hero, uint32_t state, uint32_t rec, uint32_t matrix, bool after);  // iron_sights.cpp
void IronSightsTestInit();
bool IronSightsOn();       // iron_sights.cpp: the aim button is the sights' (test)
float IronSightsSpread();  // the spread drawn times this
bool IronSightsUp();       // the sights are up: no crosshair

bool g_modern_combat = false;  // settings.toml modern_combat: F1 > Controls > Combat (false: Original)
uint32_t g_aim_assist = 50;    // settings.toml aim_assist: percent; 100 = a bullet goes to an enemy within 6 degrees
bool g_lock_hold = false;      // settings.toml lock_on_hold: locked only while the lock-on button is held
bool g_crosshair = true;       // settings.toml crosshair: shown with a gun in hand (Modern only)
}  // namespace breakdown

namespace {

using breakdown::g_modern_combat;

constexpr float kPi = 3.14159265f;
constexpr float kTurn = 65536.0f;  // the game's angles: a whole turn
constexpr uint32_t kLockers = 0x29CC48;
constexpr uint32_t kLC = 0x4F54;       // the character's lock state
constexpr uint32_t kWeapons = 0x5718;  // the weapon records
constexpr uint32_t kHeld = 0x5A44;     // the held weapon's state (+0 its slot, 0 the fists)
constexpr uint32_t kCamBack = 0x29BC50, kCamPos = 0x29BC60;  // the view: its back row and position

float F(uint32_t a) {
    uint32_t u = kernel::R32(a);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
void WF(uint32_t a, float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    kernel::W32(a, u);
}

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Len(V3 a) { return std::sqrt(Dot(a, a)); }
V3 Norm(V3 a) {
    float l = Len(a);
    return l > 1e-6f ? a * (1 / l) : V3{0, 0, 1};
}
V3 Read3(uint32_t a) { return {F(a), F(a + 4), F(a + 8)}; }
// breakdown-recomp patch (bug hunt 2026-12-27): the camera the picture shows, where the crosshair is: with camera
// comfort's Camera shake Off or Reduced (or Head bob, Lock-on turn Smooth) it is not the game's own, and shots aimed
// along the game's shaken camera went 1 to 4 degrees off the crosshair while firing or being shot
V3 CamPos() {
    float p[3], f[3];
    if (breakdown::CameraComfortDrawn(p, f)) return {p[0], p[1], p[2]};
    return Read3(kCamPos);
}
V3 CamFwd() {
    float p[3], f[3];
    if (breakdown::CameraComfortDrawn(p, f)) return Norm({f[0], f[1], f[2]});
    return Norm(Read3(kCamBack) * -1);
}
// the game's angles of a direction: yaw atan2(x, z), pitch positive down, in 65536ths of a turn
int32_t Yaw(V3 d) { return int32_t(std::lround(std::atan2(d.x, d.z) * kTurn / (2 * kPi))); }
int32_t Pitch(V3 d) { return int32_t(std::lround(std::atan2(-d.y, std::hypot(d.x, d.z)) * kTurn / (2 * kPi))); }
float Deg(float rad) { return rad * 180 / kPi; }
float OffDeg(V3 to, V3 dir) {  // degrees between to and the unit dir
    float l = Len(to);
    return l > 1e-6f ? Deg(std::acos(std::clamp(Dot(to, dir) / l, -1.0f, 1.0f))) : 180;
}

bool g_log = false;  // test option combat_log 1
long Frame() {
#ifdef BREAKDOWN_APP
    return long(app::TestFrames());
#else
    return 0;
#endif
}

// pad 1 as the game reads it (keys and the mouse included); in a test run the file's presses, which never reach the
// keyboard pad
input::Pad Pad() {
    input::Pad pad = breakdown::LastPad();
#ifdef BREAKDOWN_APP
    if (app::Testing()) app::TestPad(0, pad);
#endif
    return pad;
}
// the hero's weapon slot in hand (0: the fists)
int16_t HeldSlot(uint32_t hero) { return int16_t(kernel::R16(hero + kHeld)); }
// a lock-on button is down: A, or with a gun in hand LT (the game's aim, which locks on; right click on the keyboard)
bool LockButton(const input::Pad& pad, bool gun) {
    return pad.analog[0] > 0x40 || (gun && pad.analog[6] > 0x40 && !breakdown::IronSightsOn());
}

uint32_t Locker(uint32_t hero) {
    uint32_t lockers = kernel::R32(kLockers), id = kernel::R32(hero + kLC);
    return lockers && id < 40 ? kernel::R32(lockers + 0x48 + id * 4) : 0;
}
uint32_t LockList(uint32_t entry) { return entry + 0x64 + (kernel::R32(entry + 0x54) & 1) * 0x84; }
bool Locked(uint32_t hero) { return kernel::R16(hero + kLC + 4) != 0; }

// the game's line of sight test for a lock candidate (0x17450: ecx the locker's eye, esi the candidate)
bool InSight(X86Context& ctx, uint32_t entry, uint32_t cand) {
    uint32_t ecx = ctx.ecx, esi = ctx.esi;
    ctx.ecx = entry + 0x38, ctx.esi = cand;
    bool seen = (kernel::CallGuest(ctx, 0x17450, {}) & 0xFF) == 1;
    ctx.ecx = ecx, ctx.esi = esi;
    return seen;
}

// true if the world blocks the line a..b: the game's ray 0x18E60(segment, 0, 2, 0, 0x102, 0), as its line of sight
// test casts it for a target that is not a character. The segment goes in scratch below the guest's stack.
bool Blocked(X86Context& ctx, V3 a, V3 b) {
    uint32_t esp = ctx.esp;
    ctx.esp = (esp - 0x200) & ~0xFu;
    uint32_t seg = ctx.esp + 0x100;
    WF(seg, a.x), WF(seg + 4, a.y), WF(seg + 8, a.z), WF(seg + 12, b.x), WF(seg + 16, b.y), WF(seg + 20, b.z);
    bool blocked = kernel::CallGuest(ctx, 0x18E60, {seg, 0, 2, 0, 0x102, 0}) != 0;
    ctx.esp = esp;
    return blocked;
}

// the living characters hostile to the hero (the list 0x50D00 walks for a shot's own target)
template <typename Fn>
void ForEachEnemy(X86Context& ctx, uint32_t hero, Fn fn) {
    uint32_t n = kernel::CallGuest(ctx, 0x15CA0, {});
    uint32_t ids = kernel::CallGuest(ctx, 0x15CB0, {});
    if (!ids) return;
    uint32_t team = kernel::CallGuest(ctx, 0x3BE40, {hero});
    for (uint32_t i = 0; i < n && i < 128; i++) {
        uint32_t ch = kernel::CallGuest(ctx, 0x3C210, {kernel::R32(ids + i * 4)});
        if (!ch || ch == hero || (kernel::R16(ch + 0x5AC8) & 0x4C)) continue;  // 0x40 dead, 0x0C down or out
        uint32_t theirs = uint32_t(int32_t(int16_t(kernel::R16(ch + 0x5AD0))));
        if (kernel::CallGuest(ctx, 0x48980, {theirs, team})) continue;  // nonzero: on the hero's side
        fn(ch);
    }
}

// a character's body as an upright cylinder: feet at +0..+8, 17 units tall (eyes 15 over the feet), 2.5 across
constexpr float kBodyHeight = 17, kBodyRadius = 2.5f, kChest = 11;

// how far along the line from o (unit d) it first meets the body standing on feet, or a negative number
float HitBody(V3 o, V3 d, V3 feet) {
    float ox = o.x - feet.x, oz = o.z - feet.z;
    float a = d.x * d.x + d.z * d.z, b = 2 * (ox * d.x + oz * d.z), c = ox * ox + oz * oz - kBodyRadius * kBodyRadius;
    if (a < 1e-6f) return -1;
    float disc = b * b - 4 * a * c;
    if (disc < 0) return -1;
    float t = (-b - std::sqrt(disc)) / (2 * a);
    if (t < 0) t = (-b + std::sqrt(disc)) / (2 * a);
    if (t < 0) return -1;
    float y = o.y + d.y * t;
    return y >= feet.y && y <= feet.y + kBodyHeight ? t : -1;
}

// what the crosshair covers: the first enemy's body or wall on the camera's line within reach
struct Aim {
    V3 point;
    float dist = 0;
    uint32_t enemy = 0;  // the enemy under the crosshair, or the aim assist's
    bool assisted = false;
};

Aim AimPoint(X86Context& ctx, uint32_t hero, float reach, bool find_wall, uint32_t assist) {
    V3 o = CamPos(), d = CamFwd();
    Aim aim;
    float best = reach;
    ForEachEnemy(ctx, hero, [&](uint32_t ch) {
        float t = HitBody(o, d, Read3(ch));
        if (t > 0 && t < best) best = t, aim.enemy = ch;
    });
    if (find_wall) {
        // the first wall: halve the line until it is known to half a unit
        if (Blocked(ctx, o, o + d * best)) {
            float lo = 0, hi = best;
            for (int i = 0; i < 12 && hi - lo > 0.5f; i++) {
                float mid = (lo + hi) / 2;
                (Blocked(ctx, o, o + d * mid) ? hi : lo) = mid;
            }
            best = hi, aim.enemy = 0;
        }
    } else if (aim.enemy && Blocked(ctx, o, o + d * best)) {
        aim.enemy = 0;  // behind a wall or glass
    }
    best = std::max(best, 4.0f);  // never a point beside the gun
    aim.point = o + d * best, aim.dist = best;
    // aim assist: the enemy whose body (its upright line from knee to head height) passes nearest the line, within
    // assist% of 6 degrees, in reach, in sight and before the wall; the shot goes to that nearest point of the body
    if (!aim.enemy && assist) {
        float nearest = 6.0f * float(std::min(assist, 100u)) / 100;
        uint32_t pick = 0;
        V3 at;
        ForEachEnemy(ctx, hero, [&](uint32_t ch) {
            V3 feet = Read3(ch);
            // the point of the body's line closest to the camera's line
            V3 a = feet + V3{0, 3, 0}, u{0, 1, 0};
            float len = kBodyHeight - 4;
            V3 w = a - o;
            float b = Dot(u, d), dd = Dot(d, w), e = Dot(u, w);
            float denom = 1 - b * b;
            float s = denom > 1e-6f ? (b * dd - e) / denom : 0;
            V3 p = a + u * std::clamp(s, 0.0f, len);
            float dist = Len(p - o), off = OffDeg(p - o, d);
            if (dist > 4 && dist <= aim.dist + kBodyRadius && off < nearest) nearest = off, pick = ch, at = p;
        });
        if (pick && !Blocked(ctx, o, at)) aim.point = at, aim.dist = Len(at - o), aim.enemy = pick, aim.assisted = true;
    }
    return aim;
}

// ---- the crosshair, drawn by the overlay; its state comes from the game's thread ----
std::atomic<bool> g_cross_show{false};
std::atomic<float> g_cross_spread{0};  // degrees each way
std::atomic<bool> g_cross_enemy{false};  // over an enemy

// ---- the lock: held, toggled, and moved by a flick ----
std::atomic<int> g_flick{0};            // -1 left, 1 right, waiting for the game's thread
std::atomic<bool> g_locked_now{false};  // the hero is locked in Modern (the mouse is the lock's)
bool g_lock_by_hold = false;            // this lock was made with the button held (held mode lets it go on release)

bool g_switching = false;  // SwitchTarget is running the game's lock button
bool g_aim_held_off = false;  // a second aim press let go: no new lock until the aim is let go
bool g_in_button = false;  // the hero's lock button is running (test logging)

// moves the hero's lock to the next enemy left (-1) or right (1) of the current one on the screen; false if none. The
// move is the game's own "next target" (the lock button while locked, 0x485C0): it takes the next candidate in the
// list that is in sight and that its checks (0x48090: reach, kind) accept. So the list is laid out as the current
// target, then the enemies that way, nearest the current one first, and nothing else for this frame (the locker's
// lists are filled anew each frame).
bool SwitchTarget(X86Context& ctx, uint32_t hero, int dir) {
    uint32_t e = Locker(hero);
    if (!e) return false;
    uint32_t list = LockList(e), cur = kernel::R32(e + 0x60), n = std::min(kernel::R32(list), 32u);
    if (!cur) return false;
    V3 o = CamPos(), f = CamFwd(), eye = Read3(e + 0x38);
    auto right_of_centre = [&](uint32_t cand) {  // degrees; the game's yaw falls turning right
        V3 to = Read3(cand + 4) - o;
        return -Deg(std::remainder(std::atan2(to.x, to.z) - std::atan2(f.x, f.z), 2 * kPi));
    };
    float now = right_of_centre(cur);
    std::pair<float, uint32_t> way[32];
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t c = kernel::R32(list + 4 + i * 4);
        if (!c || c == cur || !kernel::R32(c) || Len(Read3(c + 4) - eye) < 4) continue;  // the hero's own entry too
        float x = right_of_centre(c), gap = (x - now) * float(dir);
        if (gap >= 1 && std::fabs(x) <= 90 && k < 31) way[k++] = {gap, c};  // room for 31 after the current one
    }
    if (!k) return false;
    std::sort(way, way + k);
    kernel::W32(list, k + 1);
    kernel::W32(list + 4, cur);
    // the list holds 32: the current target, then 31 more (32 here wrote one past its end, into the other list's
    // count or past the locker)
    for (uint32_t i = 0; i < 31; i++) kernel::W32(list + 8 + i * 4, i < k ? way[i].second : 0);
    g_switching = true;
    kernel::CallGuest(ctx, 0x485C0, {hero + kLC});
    g_switching = false;
    uint32_t now_target = kernel::R32(e + 0x60);
    bool moved = Locked(hero) && now_target && now_target != cur;
    if (g_log)
        LOGR("combat: f%ld switch %s: %u that way, %s %08X", Frame(), dir > 0 ? "right" : "left", k,
             moved ? "now on" : "stays on", now_target);
    return moved;
}

void Unlock(X86Context& ctx, uint32_t hero, const char* why) {
    kernel::CallGuest(ctx, 0x48180, {hero + kLC});  // the game's own let-go (0x17650 on the hero's locker)
    g_lock_by_hold = false;
    if (g_log) LOGR("combat: f%ld lock let go (%s)", Frame(), why);
}

// ---- test logging ----
void LogScene(X86Context& ctx, uint32_t hero) {
    V3 h = Read3(hero), f = CamFwd();
    uint32_t e = Locker(hero);
    LOGR("combat: f%ld hero %.1f,%.1f,%.1f move %d weapon %d locked %u target %08X, cam fwd %.3f,%.3f,%.3f", Frame(), h.x,
         h.y, h.z, int16_t(kernel::R16(hero + 0x17C)), int16_t(kernel::R16(hero + kHeld)), kernel::R16(hero + kLC + 4),
         e ? kernel::R32(e + 0x60) : 0, f.x, f.y, f.z);
    if (e) {
        V3 b = Norm(Read3(e + 0x44)) * -1;  // the body's facing, kept as its back
        LOGR("combat:   body faces %.3f,%.3f,%.3f, %.1f deg from the view", b.x, b.y, b.z,
             Deg(std::remainder(std::atan2(b.x, b.z) - std::atan2(f.x, f.z), 2 * kPi)));
    }
    V3 o = CamPos();
    ForEachEnemy(ctx, hero, [&](uint32_t ch) {
        V3 p = Read3(ch);
        LOGR("combat:   enemy %08X at %.1f,%.1f,%.1f dist %.1f, %.1f deg off centre, health %.0f, move %d", ch, p.x, p.y,
             p.z, Len(p - h), OffDeg(p + V3{0, kChest, 0} - o, f), F(ch + 0x5AAC + 4), int16_t(kernel::R16(ch + 0x17C)));
    });
}

#ifdef BREAKDOWN_APP
// test aids, for fights that play out the same way each run:
// - "combat_pin F x,z x,z ...[|F2 x,z ...]": from frame F the hostile characters (in the game's order) are held at
//   those spots on the ground, each frame (their own height and animation kept);
// - "combat_probe F": at frame F, the distance to the first wall from the camera every 15 degrees around
void TestAids(X86Context& ctx, uint32_t hero) {
    struct Phase {
        long from;
        std::vector<std::pair<float, float>> spots;
    };
    static std::vector<Phase> phases;
    static long probe = -1;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        std::string pin = app::TestOption("combat_pin");
        for (size_t at = 0; at < pin.size();) {
            size_t end = pin.find('|', at);
            std::string part = pin.substr(at, end == std::string::npos ? std::string::npos : end - at);
            at = end == std::string::npos ? pin.size() : end + 1;
            Phase ph{};
            const char* q = part.c_str();
            char* next = nullptr;
            ph.from = std::strtol(q, &next, 10);
            q = next;
            float x, z;
            int used = 0;
            while (std::sscanf(q, " %f,%f%n", &x, &z, &used) == 2) ph.spots.push_back({x, z}), q += used;
            phases.push_back(ph);
        }
        if (std::string v = app::TestOption("combat_probe"); !v.empty()) probe = std::atol(v.c_str());
    }
    const Phase* now = nullptr;
    for (const Phase& ph : phases)
        if (Frame() >= ph.from) now = &ph;
    if (now) {
        size_t i = 0;
        ForEachEnemy(ctx, hero, [&](uint32_t ch) {
            if (i >= now->spots.size()) return;
            auto [x, z] = now->spots[i++];
            WF(ch, x), WF(ch + 8, z), WF(ch + 0x20, x), WF(ch + 0x28, z);
        });
    }
    if (probe >= 0 && Frame() >= probe) {
        probe = -1;
        V3 o = CamPos(), f = CamFwd();
        float fa = std::atan2(f.x, f.z);
        for (int deg = 0; deg < 360; deg += 15) {
            float a = fa - float(deg) * kPi / 180;  // clockwise: to the right
            V3 d{std::sin(a), 0, std::cos(a)};
            float lo = 0, hi = 200;
            if (Blocked(ctx, o, o + d * hi)) {
                for (int k = 0; k < 14; k++) {
                    float mid = (lo + hi) / 2;
                    (Blocked(ctx, o, o + d * mid) ? hi : lo) = mid;
                }
            } else {
                lo = hi;
            }
            LOGR("combat: probe %3d deg right of the view: wall at %.1f (%.1f,%.1f)", deg, lo, o.x + d.x * lo, o.z + d.z * lo);
        }
    }
}
#endif

}  // namespace

// the per-frame lock update of a character (arg 1: its lock state, char + 0x4F54): Modern's per-frame work
X86_EXTERN_FUNC(__imp__sub_00048440);
X86_FUNC(sub_00048440) {
    uint32_t lc = kernel::R32(ctx.esp + 4);
    uint32_t hero = breakdown::HeroObject();
    bool mine = hero && lc == hero + kLC;
    if (mine && g_log) {
        static long last = -1000, every_from = -1, every_to = -1;
        static bool parsed = false;
#ifdef BREAKDOWN_APP
        if (!parsed) std::sscanf(app::TestOption("combat_log_every").c_str(), "%ld,%ld", &every_from, &every_to);
#endif
        parsed = true;
        if (Frame() - last >= 30 || (Frame() >= every_from && Frame() < every_to)) last = Frame(), LogScene(ctx, hero);
    }
#ifdef BREAKDOWN_APP
    if (mine && app::Testing()) TestAids(ctx, hero);
#endif
    uint32_t was = mine ? kernel::R16(lc + 4) : 0;
    __imp__sub_00048440(ctx, base);
    if (!mine) return;
    bool locked = Locked(hero);
    if (g_log && locked != (was != 0)) LOGR("combat: f%ld lock %u -> %u", Frame(), was, kernel::R16(lc + 4));
    if (!g_modern_combat) {
        g_cross_show = false;
        g_locked_now = false;
        return;
    }
    input::Pad pad = Pad();
    int16_t slot = HeldSlot(hero);
    bool button = LockButton(pad, slot > 0);
    if (locked && !was) g_lock_by_hold = button;
    // held lock-on: let go when the button is up (a lock an attack made by itself stays, as in Original)
    if (locked && breakdown::g_lock_hold && g_lock_by_hold && !button) {
        Unlock(ctx, hero, "button up");
        locked = false;
    }
    // the right stick's flick while locked (the locked view does not use it)
    static int stick_was = 0;
    float rx = pad.rx / 32767.0f;
    int stick = rx > 0.7f ? 1 : rx < -0.7f ? -1 : std::fabs(rx) < 0.35f ? 0 : stick_was;
    if (locked && stick && stick != stick_was) g_flick = stick;
    stick_was = stick;
    if (int flick = g_flick.exchange(0); flick && locked && !SwitchTarget(ctx, hero, flick)) {
        Unlock(ctx, hero, "no enemy that way");
        locked = false;
    }
    // toggled lock-on with a gun: LT (the aim) again lets go, as A does; the game itself leaves LT alone while locked
    // (X lets go). On the keyboard the aim key pressed while locked is already X (keyboard_pad.cpp).
    static bool aim_was = false, locked_before = false;
    bool aim = pad.analog[6] > 0x40;
    if (aim && !aim_was && slot > 0 && locked && locked_before && !breakdown::g_lock_hold && !breakdown::IronSightsOn()) {
        Unlock(ctx, hero, "pressed again");
        locked = false;
        g_aim_held_off = true;  // the game asks to lock again while the aim is held: not until it is let go
    }
    if (!aim) g_aim_held_off = false;
    aim_was = aim;
    locked_before = locked;
    g_locked_now = locked;
    // the crosshair: a gun in hand, walking with the camera on the hero
    bool show = breakdown::g_crosshair && slot > 0 && slot < 16 && breakdown::PlayerObject() == hero &&
                !breakdown::PhotoMode();
    if (show) {
        uint32_t rec = hero + kWeapons + uint32_t(slot) * 0x48;
        float reach = std::clamp(F(rec + 0x38) * F(rec + 0x28), 50.0f, 400.0f);
        g_cross_enemy = AimPoint(ctx, hero, reach, false, 0).enemy != 0;
        g_cross_spread = float(int32_t(kernel::R32(rec + 0x14))) * 360.0f / kTurn;
    }
    g_cross_show = show;
}

// the lock button (arg 1: a lock state; the game also calls it when an attack locks on by itself). Modern, while the
// hero is locked and the button is down: toggle lets go (cycling has its own controls), held keeps the lock.
X86_EXTERN_FUNC(__imp__sub_000485C0);
X86_FUNC(sub_000485C0) {
    uint32_t lc = kernel::R32(ctx.esp + 4);
    uint32_t hero = breakdown::HeroObject();
    bool mine = hero && lc == hero + kLC;
    if (mine && g_modern_combat && !g_switching) {
        input::Pad pad = Pad();
        bool locked = Locked(hero), gun = HeldSlot(hero) > 0;
        bool button = LockButton(pad, gun), fire = pad.analog[7] > 0x40;
        bool asked = kernel::R32(lc + 0xC) != 0;  // a script asked for one target: the game's own path, untouched
        if (g_aim_held_off && pad.analog[6] <= 0x40) g_aim_held_off = false;
        // iron sights (test): the aim with a gun holds the sights up instead of locking on
        if (!asked && gun && breakdown::IronSightsOn() && pad.analog[6] > 0x40 && pad.analog[0] <= 0x40 && !locked) {
            ctx.eax = 0;
            ctx.esp += 4;  // return; cdecl: the caller pops the argument
            return;
        }
        if (!asked && g_aim_held_off && pad.analog[0] <= 0x40) {
            ctx.eax = 0;
            ctx.esp += 4;  // return; cdecl: the caller pops the argument
            return;
        }
        // locked, a lock-on button again: toggle lets go (switching has its own controls), held keeps the lock. Firing
        // a gun does not lock on by itself (the game's Auto Lock-on option): the shot goes to the crosshair; fists keep
        // it.
        if (!asked && ((locked && button) || (!locked && !button && fire && gun))) {
            if (locked && !breakdown::g_lock_hold) Unlock(ctx, hero, "pressed again");
            if (!locked && g_log) LOGR("combat: f%ld the trigger's own lock-on left out (gun in hand)", Frame());
            ctx.eax = 0;
            ctx.esp += 4;  // return; cdecl: the caller pops the argument
            return;
        }
    }
    g_in_button = mine;
    __imp__sub_000485C0(ctx, base);
    g_in_button = false;
    if (g_log && mine) {
        uint32_t e = Locker(hero);
        LOGR("combat: f%ld lock button: locked %u, candidate %08X", Frame(), kernel::R16(lc + 4), e ? kernel::R32(e + 0x60) : 0);
    }
}

// the lock button's check of a candidate (0x48090: arg 1 the candidate; 1 it can be locked): logged in a test run
X86_EXTERN_FUNC(__imp__sub_00048090);
X86_FUNC(sub_00048090) {
    uint32_t cand = kernel::R32(ctx.esp + 4);
    __imp__sub_00048090(ctx, base);
    if (g_log && g_in_button)
        LOGR("combat:   the button's check of %08X (kind %X, args 6 and 7: %d %d): %u", cand,
             kernel::R16(kernel::R32(cand) + 0x100), int32_t(kernel::R32(ctx.esp + 24)), int32_t(kernel::R32(ctx.esp + 28)),
             ctx.eax);
}

// the first target (eax: the locker; arg 1 its candidate list, arg 2 any angle; al: one was found, now at the list's
// front). Modern, for the hero: the candidate nearest the screen's centre that he can see (within 45 degrees of the
// camera's line unless any angle; a degree counts as 20 units of distance, so the nearer of two in line wins).
X86_EXTERN_FUNC(__imp__sub_00017730);
X86_FUNC(sub_00017730) {
    uint32_t entry = ctx.eax, list = kernel::R32(ctx.esp + 4);
    bool any_angle = (kernel::R32(ctx.esp + 8) & 0xFF) != 0;
    uint32_t hero = breakdown::HeroObject();
    if (!g_modern_combat || !hero || entry != Locker(hero)) {
        __imp__sub_00017730(ctx, base);
        if (g_log && hero && entry == Locker(hero))
            LOGR("combat: f%ld first target (original): %08X, found %u", Frame(), kernel::R32(list + 4), ctx.eax & 0xFF);
        return;
    }
    V3 o = CamPos(), f = CamFwd(), eye = Read3(entry + 0x38), feet = Read3(hero);
    float range = F(hero + kLC + 0x1C);  // the lock's reach on the ground (35 units, 3.5 m), which the button checks
    uint32_t n = std::min(kernel::R32(list), 32u);
    // every candidate, the ones that can be locked (in front, in reach) first, each group nearest the centre first;
    // the game's checks after this (line of sight in 0x17930, the button's 0x48090) step through the list in this
    // order, so the first one they accept is the one nearest the centre
    struct Cand {
        int group;  // 0 in front and in reach, 1 not, 2 the hero's own entry
        float score;
        uint32_t c;
    } cands[32];
    uint32_t count = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t c = kernel::R32(list + 4 + i * 4);
        if (!c || !kernel::R32(c)) continue;
        V3 p = Read3(c + 4);
        float dist = Len(p - o), off = OffDeg(p - o, f), ground = std::hypot(p.x - feet.x, p.z - feet.z);
        bool self = Len(p - eye) < 4, in_reach = !(range > 0) || ground <= range;
        int group = self ? 2 : (any_angle || off <= 45) && in_reach ? 0 : 1;
        cands[count++] = {group, off + dist * 0.05f, c};
        if (g_log && !self)
            LOGR("combat:   candidate %08X (object %08X kind %X) dist %.1f (%.1f of %.1f on the ground), %.1f deg off "
                 "centre, score %.1f%s",
                 c, kernel::R32(c), kernel::R16(kernel::R32(c) + 0x100), dist, ground, range, off, off + dist * 0.05f,
                 group ? ", out of reach or behind" : "");
    }
    std::sort(cands, cands + count, [](const Cand& a, const Cand& b) {
        return a.group != b.group ? a.group < b.group : a.score < b.score;
    });
    // the first one in sight leads; those before it (not in sight) go to the back
    uint32_t lead = count;
    for (uint32_t k = 0; k < count && cands[k].group == 0; k++) {
        bool seen = InSight(ctx, entry, cands[k].c);
        if (g_log) LOGR("combat:   %08X in sight: %d", cands[k].c, seen);
        if (seen) {
            lead = k;
            break;
        }
    }
    uint32_t pick = lead < count ? cands[lead].c : 0;
    if (pick) {
        std::rotate(cands, cands + lead, cands + count);
        kernel::W32(list, count);
        for (uint32_t i = 0; i < 32; i++) kernel::W32(list + 4 + i * 4, i < count ? cands[i].c : 0);
    }
    if (g_log) LOGR("combat: f%ld first target (centre first): %08X", Frame(), pick);
    ctx.eax = (ctx.eax & ~0xFFu) | (pick ? 1u : 0u);
    ctx.esp += 4;  // return; cdecl
}

// a weapon's update (each frame for the weapon in hand; it fires when the trigger asks): which shots are the hero's
namespace {
uint32_t g_shot_hero = 0;  // set while the hero's weapon update runs
uint32_t g_shot_rec = 0, g_shot_matrix = 0;
}  // namespace
X86_EXTERN_FUNC(__imp__sub_00050EA0);
X86_FUNC(sub_00050EA0) {
    uint32_t hero = breakdown::HeroObject();
    bool mine = hero && ctx.edx == hero + kWeapons;
    g_shot_hero = mine ? hero : 0;
    if (mine) {
        int16_t slot = int16_t(kernel::R16(kernel::R32(ctx.esp + 4)));
        g_shot_rec = ctx.edx + uint32_t(slot) * 0x48;
        g_shot_matrix = ctx.eax;
    }
    uint32_t state = kernel::R32(ctx.esp + 4), matrix = ctx.eax;
    if (mine) breakdown::IronSightsWeapon(ctx, hero, state, g_shot_rec, matrix, false);
    __imp__sub_00050EA0(ctx, base);
    if (mine) breakdown::IronSightsWeapon(ctx, hero, state, g_shot_rec, matrix, true);
    g_shot_hero = 0;
}

// the bullet's direction from its final angles (args: matrix out, pitch, yaw, roll): a shot is leaving the gun.
// Modern: the spread the game drew, around the line from the muzzle to what the crosshair covers.
X86_EXTERN_FUNC(__imp__sub_00050A40);
X86_FUNC(sub_00050A40) {
    if (uint32_t hero = g_shot_hero) {
        uint32_t m = g_shot_matrix, rec = g_shot_rec;
        V3 muzzle = Read3(m + 0x30), forward = Read3(m + 0x20);
        int32_t pitch = int32_t(kernel::R32(ctx.esp + 8)), yaw = int32_t(kernel::R32(ctx.esp + 12));
        int32_t spread_pitch = int16_t(pitch - Pitch(forward)), spread_yaw = int16_t(yaw - Yaw(forward));
        if (g_modern_combat && breakdown::IronSightsOn()) {
            float k = breakdown::IronSightsSpread();
            spread_pitch = int32_t(std::lround(float(spread_pitch) * k));
            spread_yaw = int32_t(std::lround(float(spread_yaw) * k));
        }
        if (g_modern_combat) {
            float reach = std::clamp(F(rec + 0x38) * F(rec + 0x28), 50.0f, 400.0f);
            Aim aim = AimPoint(ctx, hero, reach, true, Locked(hero) ? 0 : breakdown::g_aim_assist);
            V3 to = aim.point - muzzle;
            int32_t new_pitch = Pitch(to) + spread_pitch, new_yaw = Yaw(to) + spread_yaw;
            kernel::W32(ctx.esp + 8, uint32_t(new_pitch));
            kernel::W32(ctx.esp + 12, uint32_t(new_yaw));
            if (g_log)
                LOGR("combat: f%ld SHOT modern (slot %u kind %d speed %.1f life %.1f): aim %.1f,%.1f,%.1f, %.1f away%s%s; "
                     "pitch %d -> %d, yaw %d -> %d (spread %d,%d), cone %.1f deg",
                     Frame(), (rec - hero - kWeapons) / 0x48, int16_t(kernel::R16(rec + 0x44)), F(rec + 0x38), F(rec + 0x28),
                     aim.point.x, aim.point.y, aim.point.z, aim.dist, aim.enemy ? ", on an enemy" : "",
                     aim.assisted ? " (aim assist)" : "", pitch, new_pitch, int16_t(yaw), int16_t(new_yaw), spread_pitch,
                     spread_yaw, int32_t(kernel::R32(rec + 0x14)) * 360.0f / kTurn);
        } else if (g_log) {
            LOGR("combat: f%ld SHOT original: flags %04X cone %.1f deg speed %.1f life %.1f kind %d; pitch %d yaw %d "
                 "(muzzle line %d,%d) from %.1f,%.1f,%.1f",
                 Frame(), kernel::R16(rec + 0xC), int32_t(kernel::R32(rec + 0x14)) * 360.0f / kTurn, F(rec + 0x38),
                 F(rec + 0x28), int16_t(kernel::R16(rec + 0x44)), pitch, int16_t(yaw), Pitch(forward),
                 int16_t(Yaw(forward)), muzzle.x, muzzle.y, muzzle.z);
        }
    }
    __imp__sub_00050A40(ctx, base);
}

namespace breakdown {

// mouse_look.cpp, each poll before the mouse turns the view: while locked in Modern the mouse is the lock's (the
// locked view ignores it). A flick, 8 degrees' worth of movement with no pause over a quarter of a second, moves the
// lock to the next enemy that way. True: the counts are taken. Timed by the clock, so the same at any frame rate.
bool ModernCombatMouse(int32_t dx, int32_t) {
    if (!g_modern_combat || !g_locked_now) return false;
    using Clock = std::chrono::steady_clock;
    static float sum = 0;
    static Clock::time_point last{}, cooldown{};
    Clock::time_point now = Clock::now();
    if (now - last > std::chrono::milliseconds(250)) sum = 0;
    if (dx) last = now;
    sum += float(dx) * 0.04f * float(g_mouse_sensitivity) / 100;
    if (now >= cooldown && std::fabs(sum) >= 8) {
        g_flick = sum > 0 ? 1 : -1;
        sum = 0;
        cooldown = now + std::chrono::milliseconds(300);
    }
    return true;
}

#ifdef BREAKDOWN_APP
// build_tag.cpp's overlay, each frame: the crosshair at the picture's centre, its gap the gun's spread. True when it
// was drawn: it has its own centre point, so the centre dot (camera_comfort.cpp) is left out then.
bool DrawModernCombat() {
    if (!g_modern_combat || !g_cross_show || app::MenuOpen()) return false;
    if (IronSightsUp()) return true;  // the sights are the aim (and no centre dot either)
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x, h = io.DisplaySize.y, aspect = app::PictureAspect();
    float pw = aspect > 0 ? std::min(w, h * aspect) : w, ph = aspect > 0 ? pw / aspect : h;
    ImVec2 c(std::round(w / 2), std::round(h / 2));
    // the view is 65 degrees (or the setting) across at 4:3, its height fixed: pixels from the centre for an angle
    float fov = g_field_of_view > 65 ? float(std::min(g_field_of_view, 110u)) : 65.0f;
    float focal = (ph * 2 / 3) / std::tan(fov / 2 * kPi / 180);
    float spread = std::tan(g_cross_spread.load() * kPi / 180) * focal;
    float unit = std::max(1.0f, ph / 720);
    float gap = std::max(4 * unit, spread), len = 7 * unit;
    ImU32 col = g_cross_enemy ? IM_COL32(235, 45, 45, 240) : IM_COL32(255, 255, 255, 225);
    ImU32 shade = IM_COL32(0, 0, 0, 140);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    auto ticks = [&](ImU32 colour, float thick) {
        dl->AddLine(ImVec2(c.x - gap - len, c.y), ImVec2(c.x - gap, c.y), colour, thick);
        dl->AddLine(ImVec2(c.x + gap, c.y), ImVec2(c.x + gap + len, c.y), colour, thick);
        dl->AddLine(ImVec2(c.x, c.y - gap - len), ImVec2(c.x, c.y - gap), colour, thick);
        dl->AddLine(ImVec2(c.x, c.y + gap), ImVec2(c.x, c.y + gap + len), colour, thick);
    };
    ticks(shade, 3.5f * unit);
    ticks(col, 1.6f * unit);
    dl->AddCircleFilled(c, 2.0f * unit, shade);
    dl->AddCircleFilled(c, 1.2f * unit, col);
    return true;
}
#endif

void ModernCombatTestInit() {
#ifdef BREAKDOWN_APP
    if (!app::Testing()) return;
    IronSightsTestInit();
    g_log = app::TestOption("combat_log") == "1";
    if (std::string v = app::TestOption("modern_combat"); !v.empty()) g_modern_combat = v == "1";
    if (std::string v = app::TestOption("aim_assist"); !v.empty()) g_aim_assist = uint32_t(std::atoi(v.c_str()));
    if (std::string v = app::TestOption("lock_on_hold"); !v.empty()) g_lock_hold = v == "1";
    if (std::string v = app::TestOption("crosshair"); !v.empty()) g_crosshair = v == "1";
#endif
}

}  // namespace breakdown
