// Camera comfort: optional steadier views for players who get motion sick, all at the original by default
// (F1 > Display > Camera comfort). Thread "Add camera comfort settings" (j, 2026-12-16).
//
// How the game moves the hero's view (measured in test runs, docs/progress.md entry 146): the view controller
// (player + 0x3A0) is built once a frame by 0x5C910 into a view in the player's own space (rows right +0x30, up
// +0x40, forward +0x50, eye +0x60), which 0x64220 hands to the camera slot unchanged (root matrix player + 0x70 times
// it, turned 180 degrees) and 0x21F90 copies to the renderer. What moves the view is:
// - walking (view mode 0): the eye is the head node of the walk animation and the turn only the player's angles, so
//   the head bob is a sway of the eye alone, never a tilt or a roll: about 0.85 units (8.5 cm) up and down a step
//   walking, 0.5 running or crouch-walking, a third of a unit forward and back, half a unit sideways turning on the
//   spot. Head bob below takes that sway out (a steadied eye position; jumps, ladders, bars and blends keep the
//   game's own, as the body itself moves there).
// - the animation's own view (view mode 2, 0x5CE87: the head bone, turn and all): the scripts switch to it for the
//   hero's melee attacks (a punch swings the view 9 degrees side to side and up to 15 up and down, the eye up to 4.5
//   units, a little roll), for things he does with his hands (the vest at the start: 95 degrees of turn, 60 of drop,
//   11 of roll; the burger: 280 of turn, 80 of roll) and for scripted story moments (the operating table, the bed,
//   the soldiers' attack), where the view is the story's. Combat camera and Interaction camera below only touch the
//   first two: a view-mode 2 stretch counts as an attack when it starts right after an attack button, as an
//   interaction right after Access, and is left alone otherwise (story scenes, hits taken, climbing off a ladder).
//   An interaction stops counting when the scripts take the hero over (move id 0), so a story scene that follows it
//   keeps its own camera.
// Both can halve the swing (Reduced) or hold the view where the player aims (Off), with a level horizon either way:
// roll only ever comes from the animation's view, so it is no option of its own. An attack also moves the body: the
// hero's root steps up to 6 units forward and back with a punch or a kick, which the camera rides on. Combat camera
// smooths that step in the picture (all of it Off, half Reduced), so the view glides to where he ends up instead of
// lurching there; Off also follows the head's dip and lean only smoothed, so the arms stay as big on screen as the
// game shows them (the eye held at standing height made them look small: j, 2026-12-17).
// - the camera shake (any view mode, 0x5C090 at the end of 0x5C910): the view's look object (0x2A9EE0's element +0xDC)
//   holds two shake channels, a turn, a zoom and a sway of the eye each, which scripts start through natives (0x97BC0
//   to 0x5D7D0 the turn, 0x5D890 the sway, 0x5D950 the zoom): in fights a small kick with each shot the hero fires
//   (about a degree) and a 2 to 4 degree jolt, back and forth a frame at a time, with each bullet that hits him.
//   Camera shake takes the turn and sway out of the picture (Off) or halves them (Reduced); cutscenes keep theirs.
// - locking on (the lock button, or an attack's own lock-on) turns the whole hero onto the target in a few frames,
//   fastest in the first (15 degrees of a 73 degree turn). Lock-on turn (Smooth) eases the picture's turn there.
// The steadier view only goes to the picture: the game's own view stays everywhere the game reads it back. The view
// controller's rows are read by the game (0x4ABB0 and 0x4AC70 aim and place things from them, 0x3BD34 and 0x4A924
// use its eye), and so are the camera slot and the renderer's camera (0x29BC30, through 0x21ED0 by many script
// natives; 0x6B7E9 tests what is in view): steadying the view controller itself made the burger at the start take
// 12 to 16 seconds instead of 7, its script waiting on the view. So the steadied camera is put into the hero's slot
// only while the render (0x222C0) draws it (0x21F90 copies a slot into the renderer's camera and builds the view
// test 0x24880 from it), and the slot and the renderer's camera get the game's own back as soon as the render is
// done (CameraComfortAfterRender); the burger then takes its 7 seconds at every setting. The slot has to stay
// swapped for the whole render: its draws read the slot itself after 0x21F90 (a test turn of 5 degrees put back
// right after 0x21F90 never reached the picture on foot; kept until the render's end it moved it the full 44
// pixels). (Eating waits up to four
// seconds between bites for Access, at any setting: test runs whose press came early show that pause.)
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>

#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

#ifdef BREAKDOWN_APP
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {

// settings.toml (F1 > Display > Camera comfort): head_bob, percent of the game's (100 the original); combat_camera,
// interaction_camera and camera_shake, 0 Original, 1 Reduced, 2 Off; lock_on_turn 0 Original, 1 Smooth; centre_dot
uint32_t g_head_bob = 100;
uint32_t g_combat_camera = 0;
uint32_t g_interaction_camera = 0;
uint32_t g_camera_shake = 0;  // camera_shake: 0 Original, 1 Reduced, 2 Off
uint32_t g_lock_on_turn = 0;  // lock_on_turn: 0 Original, 1 Smooth
bool g_centre_dot = false;    // centre_dot

extern bool g_mouse_look;  // mouse_look.cpp (the test aid cam_head turns it off)
input::Pad LastPad();  // bug_state.cpp: the pad as the game last read it (keyboard and mouse included)
bool PhotoMode();      // photo_mode.cpp: its own camera is drawn then
bool IronSightsOffset(float& x, float& y, float& z);  // iron_sights.cpp (test): the camera's move while aimed

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kAngleUnits = 65536.0f / (2 * kPi);  // the view controller's angles: 65536 a turn

float F(uint32_t a) { return std::bit_cast<float>(kernel::R32(a)); }
void WF(uint32_t a, float v) { kernel::W32(a, std::bit_cast<uint32_t>(v)); }

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Len(V3 a) { return std::sqrt(Dot(a, a)); }
V3 Norm(V3 a) {
    float l = Len(a);
    return l > 1e-6f ? a * (1 / l) : a;
}
V3 Lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }
V3 ReadV(uint32_t a) { return {F(a), F(a + 4), F(a + 8)}; }
void WriteV(uint32_t a, V3 v) { WF(a, v.x), WF(a + 4, v.y), WF(a + 8, v.z); }

// a view's turn: its rows right, up and forward (right x up = forward)
struct Basis {
    V3 r, u, f;
};
struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};

Quat ToQuat(const Basis& b) {
    float m[3][3] = {{b.r.x, b.r.y, b.r.z}, {b.u.x, b.u.y, b.u.z}, {b.f.x, b.f.y, b.f.z}};
    Quat q;
    float t = m[0][0] + m[1][1] + m[2][2];
    if (t > 0) {
        float s = std::sqrt(t + 1) * 2;
        q = {(m[1][2] - m[2][1]) / s, (m[2][0] - m[0][2]) / s, (m[0][1] - m[1][0]) / s, s / 4};
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        float s = std::sqrt(1 + m[0][0] - m[1][1] - m[2][2]) * 2;
        q = {s / 4, (m[0][1] + m[1][0]) / s, (m[2][0] + m[0][2]) / s, (m[1][2] - m[2][1]) / s};
    } else if (m[1][1] > m[2][2]) {
        float s = std::sqrt(1 + m[1][1] - m[0][0] - m[2][2]) * 2;
        q = {(m[0][1] + m[1][0]) / s, s / 4, (m[1][2] + m[2][1]) / s, (m[2][0] - m[0][2]) / s};
    } else {
        float s = std::sqrt(1 + m[2][2] - m[0][0] - m[1][1]) * 2;
        q = {(m[2][0] + m[0][2]) / s, (m[1][2] + m[2][1]) / s, s / 4, (m[0][1] - m[1][0]) / s};
    }
    return q;
}

Basis ToBasis(Quat q) {
    float x = q.x, y = q.y, z = q.z, w = q.w;
    return {{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
            {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
            {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
}

Quat Slerp(Quat a, Quat b, float t) {
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0) b = {-b.x, -b.y, -b.z, -b.w}, d = -d;
    float ka, kb;
    if (d > 0.9995f) {
        ka = 1 - t, kb = t;
    } else {
        float th = std::acos(std::min(d, 1.0f)), s = std::sin(th);
        ka = std::sin((1 - t) * th) / s, kb = std::sin(t * th) / s;
    }
    Quat q{a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb, a.w * ka + b.w * kb};
    float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 1e-6f ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : a;
}

// the same forward with the horizon level (no roll)
Basis Level(V3 f) {
    f = Norm(f);
    V3 r{f.z, 0, -f.x};
    if (Len(r) < 1e-3f) return {{1, 0, 0}, {0, 0, -1}, f};  // straight up or down: no horizon to keep
    r = Norm(r);
    return {r, Cross(f, r), f};
}

// the turn the walking view would have now: the player's pitch (+0x14 its own, +0x18 the scripts', +0x1C the auto
// look; down positive) and the head's turn (+0x24, +0x28 the scripts'; left positive), level
Basis AimView(uint32_t cam, float yaw_fix = 0) {
    auto angle = [&](std::initializer_list<uint32_t> at) {
        int32_t sum = 0;
        for (uint32_t a : at) sum += int32_t(kernel::R32(cam + a));
        return float(sum) / kAngleUnits;
    };
    float p = angle({0x14, 0x18, 0x1C}), y = angle({0x24, 0x28}) + yaw_fix;
    return Level({std::sin(y) * std::cos(p), -std::sin(p), std::cos(y) * std::cos(p)});
}

// Combat camera Off: the smoothing (seconds, each of two stages) of the head's dip and lean and of the body's step in an
// attack; tried 0.08 to 0.2 (j, 2026-12-17: the arms as big as the game frames them, without the movement)
constexpr float kAttackEyeTau = 0.12f, kAttackStepTau = 0.12f;

// what the comfort code keeps from frame to frame
enum class Kind { None, Attack, Interaction };
struct State {
    bool started = false;
    int16_t mode = -1;  // last frame's view mode
    // head bob: the eye steadied in two stages, and how much of the game's own eye is let through (1 all of it)
    V3 s1, s2;
    float own = 1;
    float stride = 0;  // 1 while the hero walks, runs or turns, eased
    float aim_fix = 0;  // the walking view's turn less the angles' (radians)
    uint32_t hero_cam = 0;  // the view controller of the character 0x64220 hands to the camera (CameraComfortHero)
    V3 feet;           // last frame's root position, and its facing (the quaternion's y and w)
    float qy = 0, qw = 1;
    V3 last_eye;  // the eye last shown in the walking view
    // the animation's view
    Kind kind = Kind::None;
    uint32_t level = 0;  // its setting: 1 Reduced, 2 Off
    float weight = 0;    // how much of the steadied view is shown
    Quat smooth;       // the animation's turn, smoothed
    V3 smooth_eye;
    V3 entry_eye;  // the walking eye it started from
    V3 calm1, calm2;  // the animation's eye, smoothed in two stages (Combat camera Off: its dip without its jolts)
    double attack_at = -10, access_at = -10;  // seconds of play when an attack or Access was last pressed
    // the view to draw this frame, when it is not the game's own
    bool own_view = true;
    Basis view;
    V3 view_eye;
    uint32_t cam = 0;
    // the hero's camera slot and the steadied camera for it (rows right, up, back, position, 4 floats each), and its
    // inverse, set by the hand-off (0x64220) after the game's own
    bool slot_ready = false;
    uint32_t slot = 0;
    float slot_matrix[16] = {}, slot_view[16] = {};
    bool swapped = false;        // the slot holds the steadied camera for this render: the game's to be put back
    uint32_t slot_saved[32] = {};  // the game's own (the matrix, then its inverse)
    bool restoring = false;  // CameraComfortAfterRender's own call of 0x21F90
    double clock = 0;
    // camera shake: the view (rows right, up, forward, eye) before 0x5C090 shook it, for the view controller shake_cam
    uint32_t shake_cam = 0;
    bool shake_fresh = false;
    V3 shake_rows[4];
    // lock-on turn: the view's turn in the world as last drawn (two easing stages), how much easing is left (1 just
    // after a lock or a switch, 0 none), and the lock last frame
    Quat lock_q1, lock_q2;
    float lock_ease = 0;
    double lock_at = -10;
    uint32_t lock_was = 0, lock_target_was = 0;
    // the centre dot: shown while the hero is played (mode 0, or his own punches and actions in mode 2)
    bool dot_ok = false;
    // Combat camera: the body's own lunge in an attack (the hero's root steps forward and back with each punch, up to
    // 5 units) smoothed in the world for the picture (two stages); lunge_k how much of that is drawn in the attack
    // steadying (1 Off, a half Reduced), lunge that times the steadying's weight this frame
    float lunge_k = 0, lunge = 0;
    V3 lunge1, lunge2;
};
State g_state;
float g_sights_sign_x = 1;  // iron sights: the slot's first row as the view's right (1) or left (-1)

// the centre dot: whether the hero's view allows it, and when it was last built (the overlay runs on its own thread
// and hides the dot once the game stops building the hero's view: menus, loading, the game's pause)
std::atomic<bool> g_dot_ok{false};
std::atomic<int64_t> g_dot_ms{0};
int64_t SteadyMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
void NoteDot(bool ok) {
    g_dot_ok.store(ok, std::memory_order_relaxed);
    g_dot_ms.store(SteadyMs(), std::memory_order_relaxed);
}

float Follow(float dt, float tau) { return tau <= 0 ? 1 : 1 - std::exp(-dt / tau); }

// Head bob: the eye in the walking view (player space) with its step-by-step sway taken out. While the hero walks,
// runs or turns, two smoothing stages half a second each take out the one to three sways a second of a stride
// (about nine tenths of it); standing still, or when the eye moves further than any sway (crouching, standing up),
// they follow within a few frames, so stances change as quickly as in the game. bob is how much sway is kept (0 to 1).
V3 SteadyEye(State& s, V3 eye, float dt, bool steady, bool striding, float bob) {
    if (!s.started || Len(eye - s.s2) > 6) s.s1 = s.s2 = eye;  // the first frame, or a jump to another place
    s.own = std::clamp(s.own + (steady ? -dt : dt) / 0.15f, 0.0f, 1.0f);
    s.stride = std::clamp(s.stride + (striding ? dt : -dt) / 0.25f, 0.0f, 1.0f);
    if (s.own >= 1) {
        s.s1 = s.s2 = eye;
        return eye;
    }
    float far = std::clamp((Len(eye - s.s2) - 1.0f) / 1.0f, 0.0f, 1.0f);
    float tau = 0.05f + (0.5f - 0.05f) * s.stride * (1 - far);
    float a = Follow(dt, tau);
    s.s1 = Lerp(s.s1, eye, a);
    s.s2 = Lerp(s.s2, s.s1, a);
    V3 kept = Lerp(s.s2, eye, bob);
    return Lerp(kept, eye, s.own);
}

}  // namespace

// the view's look object (mouse_look.cpp's 0x5C270 notes): +0 pitch, +4 yaw from the right stick
uint32_t LookObject(uint32_t cam) {
    int16_t index = int16_t(kernel::R16(cam + 0xDC));
    constexpr uint32_t kLooks = 0x2A9EE0;
    if (index < 0 || int16_t(kernel::R16(kLooks + 2)) <= 0) return 0x29BC30;
    return kernel::R32(kernel::R32(kLooks + 0x14)) + uint32_t(index) * kernel::R32(kLooks + 8);
}

// test aids: "cam_chars F" lists every character every 3 seconds from frame F; "cam_pin F x,z [i]" holds the first
// character hostile to the hero (or character i of the list) at that spot from frame F; "cam_hp F" tops the hero's
// health back up from frame F, so hits still land (and knock the view) without killing him
void CharacterAids(X86Context& ctx, uint32_t hero) {
#ifdef BREAKDOWN_APP
    static long list_at = -1, pin_from = -1;
    static float pin_x = 0, pin_z = 0;
    static int pin_index = -1;
    static long hp_from = -1;
    static bool parsed = [] {
        std::string hp = app::TestOption("cam_hp");
        if (!hp.empty()) hp_from = std::atol(hp.c_str());
        list_at = std::atol(app::TestOption("cam_chars").c_str());
        if (list_at == 0) list_at = -1;
        std::sscanf(app::TestOption("cam_pin").c_str(), "%ld %f,%f %d", &pin_from, &pin_x, &pin_z, &pin_index);
        return true;
    }();
    (void)parsed;
    long frame = long(app::TestFrames());
    // "cam_blur F blur,zoom,alpha": the glow manager's screen blur strength and zoom blur held from frame F (as the
    // drugged-burger scene sets them), to look at them anywhere
    static long blur_from = -1;
    static int blur_n = 0;
    static float blur_zoom = 1, blur_alpha = 0;
    static bool blur_parsed =
        std::sscanf(app::TestOption("cam_blur").c_str(), "%ld %d,%f,%f", &blur_from, &blur_n, &blur_zoom, &blur_alpha) == 4;
    if (blur_parsed && frame >= blur_from && kernel::R32(0x29CC20)) {
        uint32_t glow = kernel::R32(0x29CC20);
        kernel::W32(glow + 0x54, uint32_t(blur_n));
        WF(glow + 0x4C, blur_zoom), WF(glow + 0x50, blur_alpha);
    }
    if (hp_from >= 0 && frame >= hp_from && F(hero + 0x5AAC + 4) < 120) WF(hero + 0x5AAC + 4, 204);
    bool list = list_at >= 0 && frame >= list_at && (frame - list_at) % 90 == 0;
    if (!list && (pin_from < 0 || frame < pin_from)) return;
    uint32_t n = kernel::CallGuest(ctx, 0x15CA0, {});
    uint32_t ids = kernel::CallGuest(ctx, 0x15CB0, {});
    if (!ids) return;
    uint32_t team = kernel::CallGuest(ctx, 0x3BE40, {hero});
    bool pinned = false;
    for (uint32_t i = 0; i < n && i < 128; i++) {
        uint32_t ch = kernel::CallGuest(ctx, 0x3C210, {kernel::R32(ids + i * 4)});
        if (!ch || ch == hero) continue;
        uint32_t theirs = uint32_t(int32_t(int16_t(kernel::R16(ch + 0x5AD0))));
        bool friendly = kernel::CallGuest(ctx, 0x48980, {theirs, team}) != 0;
        if (list)
            LOGR("camchars %u at %.1f,%.1f,%.1f flags %04x %s", i, F(ch), F(ch + 4), F(ch + 8),
                 kernel::R16(ch + 0x5AC8), friendly ? "friendly" : "hostile");
        if (!pinned && (pin_index >= 0 ? int(i) == pin_index : !friendly) && pin_from >= 0 && frame >= pin_from &&
            !(kernel::R16(ch + 0x5AC8) & 0x4C)) {
            pinned = true;
            WF(ch, pin_x), WF(ch + 8, pin_z), WF(ch + 0x20, pin_x), WF(ch + 0x28, pin_z);
        }
    }
#else
    (void)ctx, (void)hero;
#endif
}

// mouse_look.cpp's 0x5C910 hook, after the game built the hero's view: cam is the view controller (player + 0x3A0),
// model the hero's model ([player + 0x12B0], its eye node's matrix at +0x140)
void CameraComfortView(X86Context& ctx, uint32_t cam, uint32_t model) {
    State& s = g_state;
    uint32_t pl = cam - 0x3A0;
    int16_t mode = int16_t(kernel::R16(cam + 0xC));
    uint32_t moving = kernel::R32(pl + 0x5FB8);  // 0 on foot, 1 crouched, 2 prone, 5 jumping, 0x0A on a bar
    int16_t move = int16_t(kernel::R16(pl + 0x17C));
    float blend = F(cam + 8);  // the game's own blend between views, 1 down to 0
    float dt = F(0x29BD38);    // this frame's game time, seconds (frame_rate.cpp)
    if (!std::isfinite(dt) || dt < 0) dt = 0;
    dt = std::min(dt, 0.1f);
    s.clock += dt;

    // the buttons that start the hero's own animation views (the game's pad, so remapped keys and buttons count)
    input::Pad pad = LastPad();
    // breakdown-recomp patch (bug hunt 2026-12-27): only a press counts, and a trigger only bare-handed. Held
    // triggers counted every frame, so aiming a gun (LT held) or firing just before Access made the close-up that
    // followed count as an attack, which keeps the wide field of view there (widescreen.cpp) and showed the arms'
    // open ends. With a gun in hand the triggers aim and fire, which never start the animation's view.
    {
        static bool trig_was = false, access_was = false;
        bool trig = pad.analog[6] > 0x40 || pad.analog[7] > 0x40;  // Attack 2, Attack 1
        bool access = pad.analog[2] > 0x40;                          // Access (X)
        bool fists = int16_t(kernel::R16(pl + 0x5A44)) <= 0;        // the held weapon's slot, 0 the fists
        if (trig && !trig_was && fists) s.attack_at = s.clock;
        if (access && !access_was) s.access_at = s.clock;
        trig_was = trig, access_was = access;
    }

    Basis game{ReadV(cam + 0x30), ReadV(cam + 0x40), ReadV(cam + 0x50)};
    V3 eye = ReadV(cam + 0x60);
    // camera shake: the game's own (0x5C090, the end of the view's build: fight scripts kick the view when Derrick fires
    // or is shot at), taken out of the picture (Off) or halved (Reduced) before anything else; cutscenes and the bed
    // (view modes 3 to 5) keep theirs. The game's own view keeps it, so aim is the game's.
    bool unshaken = false;
    if (s.shake_fresh && s.shake_cam == cam) {
        s.shake_fresh = false;
        uint32_t level = std::min(g_camera_shake, 2u);
        if (level && !(mode >= 3 && mode <= 5) && !PhotoMode()) {
            float k = level == 2 ? 1.0f : 0.5f;
            Basis calm{s.shake_rows[0], s.shake_rows[1], s.shake_rows[2]};
            game = ToBasis(Slerp(ToQuat(game), ToQuat(calm), k));
            eye = Lerp(eye, s.shake_rows[3], k);
            unshaken = true;
        }
    }
    Basis out = game;
    V3 out_eye = eye;
    bool turned = false;

    // head bob: the walking view, on foot or crouched, not mid-blend or on a ladder
    bool walking = mode == 0 && blend <= 0 && (moving == 0 || moving == 1) && kernel::R32(pl + 0x5198) != 3;
    V3 feet = ReadV(pl + 0xA0);
    float qy = F(pl + 0x14), qw = F(pl + 0x1C);
    bool striding = false;
    if (s.started && dt > 0) {
        V3 d = feet - s.feet;
        float speed = std::sqrt(d.x * d.x + d.z * d.z) / dt;
        float turn = std::fabs(2 * std::atan2(qy * s.qw - qw * s.qy, qw * s.qw + qy * s.qy)) / dt;  // radians a second
        striding = (speed > 1.5f && speed < 200) || turn > 0.5f;
    }
    // the stick pushed counts too: walking into a wall plays the stride without moving him (the game's pad: keys too)
    if (std::max(std::abs(int(pad.lx)), std::abs(int(pad.ly))) > 0x2000) striding = true;
    s.feet = feet, s.qy = qy, s.qw = qw;
    out_eye = SteadyEye(s, eye, dt, walking && g_head_bob < 100, striding, float(std::min(g_head_bob, 100u)) / 100);
    if (mode == 0) s.last_eye = out_eye;
    // the walking view's turn against the angles' own, so the aim is the walking view's even where they differ (with
    // Mouse look off the walking view turns with the head, +0x24; with it on the head is kept straight on foot)
    if (mode == 0 && blend <= 0) {
        V3 f = AimView(cam).f;
        if (std::hypot(game.f.x, game.f.z) > 0.2f && std::hypot(f.x, f.z) > 0.2f)
            s.aim_fix = std::remainder(std::atan2(game.f.x, game.f.z) - std::atan2(f.x, f.z), 2 * kPi);
    }

    // the animation's view
    // the steadying in effect, 1 Reduced or 2 Off: Combat camera for attacks, Interaction camera for interactions
    auto setting = [](Kind k) {
        return std::min(k == Kind::Attack ? g_combat_camera : k == Kind::Interaction ? g_interaction_camera : 0u, 2u);
    };
    if (mode == 2 && s.mode != 2) {
        double now = s.clock;
        // the latest of the two presses decides (Access after a punch is an interaction)
        bool attack = now - s.attack_at <= 0.5, access = now - s.access_at <= 1.0;
        if (attack && access) attack = s.attack_at > s.access_at, access = !attack;
        s.kind = attack ? Kind::Attack : access ? Kind::Interaction : Kind::None;
        s.smooth = ToQuat(game);
        s.smooth_eye = eye;
        s.entry_eye = s.mode == 0 ? s.last_eye : eye;
        s.calm1 = s.calm2 = s.entry_eye;
        s.level = setting(s.kind);
        s.weight = s.level ? 1.0f : 0.0f;  // at once: the game's own blend into this view starts from the walking one
        s.lunge_k = 0;
        LOGR("camera comfort: the animation's view (move %d), %s", move,
             s.kind == Kind::Attack ? "an attack" : s.kind == Kind::Interaction ? "an interaction" : "the game's own");
    }
    if (mode != 2) s.kind = Kind::None;
    if (s.kind == Kind::Interaction && move == 0) {
        s.kind = Kind::None;  // the scripts took the hero over: the story's camera from here
        LOGR("camera comfort: the scripts took the hero over, the animation's view is the game's again");
    }
    if (mode == 2) {
        // the animation's turn and eye smoothed a little (a tenth of a second), so a swing is not a jolt
        float a = Follow(dt, 0.1f);
        s.smooth = Slerp(s.smooth, ToQuat(game), a);
        s.smooth_eye = Lerp(s.smooth_eye, eye, a);
        float c = Follow(dt, kAttackEyeTau);
        s.calm1 = Lerp(s.calm1, eye, c);
        s.calm2 = Lerp(s.calm2, s.calm1, c);
        if (uint32_t now = setting(s.kind)) s.level = now, s.weight = std::min(1.0f, s.weight + dt / 0.3f);
        else s.weight = std::max(0.0f, s.weight - dt / 0.3f);  // eased back to the game's view
        if (s.weight > 0 && s.level) {
            // Reduced: half of the animation's swing from where the player aims; Off: none; level either way
            Basis aim = AimView(cam, s.aim_fix);
            Basis steady = Level(ToBasis(Slerp(ToQuat(aim), s.smooth, s.level == 2 ? 0.0f : 0.5f)).f);
            // the eye: an attack's lunge sways it too (half of it Reduced; Off follows the head's dip and lean
            // smoothed, so the arms are framed as the game frames them without the jolts, and the body's own step is
            // smoothed at the hand-off); an interaction keeps the animation's own, so the view never ends up away from
            // the body
            V3 steady_eye = s.kind != Kind::Attack ? eye : s.level == 2 ? s.calm2 : Lerp(s.entry_eye, s.smooth_eye, 0.5f);
            s.lunge_k = s.kind == Kind::Attack ? (s.level == 2 ? 1.0f : 0.5f) : 0.0f;
            float w = s.weight;
            out = w >= 1 ? steady : ToBasis(Slerp(ToQuat(game), ToQuat(steady), w));
            out_eye = Lerp(eye, steady_eye, w);
            turned = true;
        }
    }

    // just out of the animation's view: the game blends from its own last view there into the walking one (a tenth
    // of a second), so the steadied view fades into that blend instead of jumping back to the animation's pose
    if (mode != 2 && s.weight > 0) {
        s.weight = std::max(0.0f, s.weight - dt / 0.2f);
        Basis aim = AimView(cam, s.aim_fix);
        out = ToBasis(Slerp(ToQuat(game), ToQuat(aim), s.weight));
        out_eye = Lerp(out_eye, s.view_eye, s.weight);
        turned = true;
    }
    s.lunge = turned ? s.lunge_k * std::clamp(s.weight, 0.0f, 1.0f) : 0.0f;
    s.own_view = !turned && !unshaken && out_eye.x == eye.x && out_eye.y == eye.y && out_eye.z == eye.z;
    s.dot_ok = mode == 0 || (mode == 2 && move != 0);
    NoteDot(s.dot_ok);
    s.view = turned ? out : game;
    s.view_eye = out_eye;
    s.cam = cam;
    s.mode = mode;
    s.started = true;

#ifdef BREAKDOWN_APP
    if (!app::Testing()) return;
    CharacterAids(ctx, pl);
    // test option "cam_head from,to,turn": the head turned that much (65536 a turn) for the next frame's view, in those
    // frames, to check the aim view's turn against the game's own
    {
        static long head_from = -1, head_to = -1, head_turn = 0;
        static bool head_parsed =
            std::sscanf(app::TestOption("cam_head").c_str(), "%ld,%ld,%ld", &head_from, &head_to, &head_turn) == 3;
        long now = long(app::TestFrames());
        if (head_parsed && now >= head_from && now < head_to) {
            g_mouse_look = false;  // which keeps the head straight on foot
            kernel::W32(cam + 0x24, uint32_t(int32_t(head_turn)));
        }
    }
    // test option "cam_log from,to": the view as the game built it and as shown, each frame
    static long from = -1, to = -1;
    static bool parsed = [] {
        std::string t = app::TestOption("cam_log");
        return std::sscanf(t.c_str(), "%ld,%ld", &from, &to) == 2;
    }();
    if (!parsed) return;
    long frame = long(app::TestFrames());
    if (frame < from || frame >= to) return;
    auto i32 = [](uint32_t a) { return int32_t(kernel::R32(a)); };
    Basis aim = AimView(cam, s.aim_fix);
    LOGR("camlog f=%ld mode=%d pm=%u move=%d blend=%.3f p=%d,%d,%d y=%d,%d off=%.3f,%.3f,%.3f node=%.3f,%.3f,%.3f "
         "feet=%.3f,%.3f,%.3f root=%.3f,%.3f,%.3f vpos=%.3f,%.3f,%.3f vr=%.3f,%.3f,%.3f vu=%.3f,%.3f,%.3f "
         "vb=%.3f,%.3f,%.3f cr=%.4f,%.4f,%.4f cu=%.4f,%.4f,%.4f cb=%.4f,%.4f,%.4f cp=%.3f,%.3f,%.3f fov=%d "
         "gpos=%.3f,%.3f,%.3f gr=%.3f,%.3f,%.3f gu=%.3f,%.3f,%.3f gb=%.3f,%.3f,%.3f aim=%.3f,%.3f,%.3f kind=%d w=%.2f "
         "hp=%.1f lock=%u lk=%08x,%08x shaken=%d raw=%.4f,%.4f,%.4f dc=%d look=%d,%d dt=%.4f nm=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f",
         frame, mode, moving, move, blend, i32(cam + 0x14), i32(cam + 0x18), i32(cam + 0x1C), i32(cam + 0x24),
         i32(cam + 0x28), F(cam + 0xD0), F(cam + 0xD4), F(cam + 0xD8), model ? F(model + 0x170) : 0.f,
         model ? F(model + 0x174) : 0.f, model ? F(model + 0x178) : 0.f, F(pl), F(pl + 4), F(pl + 8), F(pl + 0xA0),
         F(pl + 0xA4), F(pl + 0xA8), out_eye.x, out_eye.y, out_eye.z, out.r.x, out.r.y, out.r.z, out.u.x, out.u.y,
         out.u.z, out.f.x, out.f.y, out.f.z, F(0x29BC30), F(0x29BC34), F(0x29BC38), F(0x29BC40), F(0x29BC44),
         F(0x29BC48), F(0x29BC50), F(0x29BC54), F(0x29BC58), F(0x29BC60), F(0x29BC64), F(0x29BC68), i32(cam + 0xB0),
         eye.x, eye.y, eye.z, game.r.x, game.r.y, game.r.z, game.u.x, game.u.y, game.u.z, game.f.x, game.f.y,
         game.f.z, aim.f.x, aim.f.y, aim.f.z, int(s.kind), s.weight, F(pl + 0x5AAC + 4), kernel::R16(pl + 0x4F54 + 4),
         kernel::R32(pl + 0x4F54), kernel::R32(pl + 0x4F54 + 0x24), int(unshaken), F(cam + 0x50), F(cam + 0x54), F(cam + 0x58),
         int(int16_t(kernel::R16(cam + 0xDC))), i32(LookObject(cam)), i32(LookObject(cam) + 4), F(0x29BD38), model ? F(model + 0x140) : 0.f, model ? F(model + 0x144) : 0.f,
         model ? F(model + 0x148) : 0.f, model ? F(model + 0x150) : 0.f, model ? F(model + 0x154) : 0.f,
         model ? F(model + 0x158) : 0.f, model ? F(model + 0x160) : 0.f, model ? F(model + 0x164) : 0.f,
         model ? F(model + 0x168) : 0.f);
#else
    (void)ctx, (void)model;
#endif
}

// Lock-on turn (Smooth). Locking on (the lock button, or an attack's own lock-on) and switching targets turn the hero
// to the target in a few frames, fastest in the first (measured: 15 degrees in the first frame of a 70 degree turn,
// done in 0.6 s). For half a second after either, the view's turn in the world follows the game's through two easing
// stages of 0.07 s, so it starts and stops gently (at most 7 degrees a frame there, done 0.13 s later); then the
// easing fades out over a quarter of a second, so steady tracking of a target is the game's own. Only the picture:
// the hero, his aim and the lock are the game's. True when the view to draw is not the game's own.
bool LockOnTurn(State& s, uint32_t pl, Basis& seen) {
    Quat want = ToQuat(seen);
    uint32_t locked = kernel::R16(pl + 0x4F54 + 4), target = locked ? kernel::R32(pl + 0x4F54 + 0x24) : 0;
    float dt = F(0x29BD38);
    if (!std::isfinite(dt) || dt < 0) dt = 0;
    dt = std::min(dt, 0.1f);
    if (g_lock_on_turn && locked && (!s.lock_was || target != s.lock_target_was)) s.lock_at = s.clock;
    s.lock_was = locked, s.lock_target_was = target;
    double since = s.clock - s.lock_at;
    s.lock_ease = !g_lock_on_turn || PhotoMode() ? 0.0f : since < 0.5 ? 1.0f : std::max(0.0f, 1 - float(since - 0.5) / 0.25f);
    auto angle = [](Quat a, Quat b) {
        float d = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
        return 2 * std::acos(std::min(d, 1.0f));
    };
    if (s.lock_ease <= 0 || angle(s.lock_q2, want) > 2.0f) {  // off, or a cut (over 115 degrees): the game's own
        s.lock_q1 = s.lock_q2 = want;
        return false;
    }
    float a = Follow(dt, 0.07f * s.lock_ease);
    s.lock_q1 = Slerp(s.lock_q1, want, a);
    s.lock_q2 = Slerp(s.lock_q2, s.lock_q1, a);
    seen = ToBasis(s.lock_q2);
    return angle(s.lock_q2, want) > 1e-4f;
}

// the hero's view controller as the camera hand-off last saw it (mouse_look.cpp finds it only with Mouse look on)
uint32_t CameraComfortHero() { return g_state.hero_cam; }

// breakdown-recomp patch (bug hunt 2026-12-27): the camera the picture shows for the hero when it is not the game's own
// (camera shake taken out, head bob steadied, lock-on turn eased), so Modern Combat aims at the picture's centre where
// its crosshair is drawn. Set by the hand-off each frame; false when the picture shows the game's own camera.
namespace {
bool g_drawn = false;
float g_drawn_pos[3] = {}, g_drawn_fwd[3] = {};
int64_t g_drawn_ms = 0;
}  // namespace
bool CameraComfortDrawn(float pos[3], float fwd[3]) {
    if (!g_drawn || PhotoMode() || SteadyMs() - g_drawn_ms > 200) return false;
    for (int i = 0; i < 3; i++) pos[i] = g_drawn_pos[i], fwd[i] = g_drawn_fwd[i];
    return true;
}

// widescreen.cpp (j, 2026-12-20): the hero's animation view (view mode 2) is an attack's (a punch or kick started it),
// which keeps the field of view setting; other close-ups go back to the game's 65
bool CameraComfortAttack() { return g_state.mode == 2 && g_state.kind == Kind::Attack; }

// 0x64220 (the hero's update hands his view to the camera slot, once a frame), after the game's own: the steadied
// camera for the same slot, built the same way (the root matrix, player + 0x70, times the view, turned 180 degrees
// about the up axis: right and forward turned round), for the render to draw
void CameraComfortHandOff(uint32_t character) {
    State& s = g_state;
    s.hero_cam = character + 0x3A0;
    s.slot_ready = false;
    s.swapped = false;  // no render since the last swap: the game's own call (0x21D80) has just set the slot again
    if (!s.cam || character != s.cam - 0x3A0) return;
    uint32_t pl = character;
    uint32_t slot = uint32_t(int32_t(int16_t(kernel::R16(kernel::R32(pl + 0x168) + 0x15E))));  // 0x3AE00
    if (slot >= 4) return;
    V3 R0 = ReadV(pl + 0x70), R1 = ReadV(pl + 0x80), R2 = ReadV(pl + 0x90), T = ReadV(pl + 0xA0);
    auto world = [&](V3 v) { return R0 * v.x + R1 * v.y + R2 * v.z; };
    Basis seen{Norm(world(s.view.r)), Norm(world(s.view.u)), Norm(world(s.view.f))};
    bool eased = LockOnTurn(s, pl, seen);
#ifdef BREAKDOWN_APP
    if (app::Testing() && !app::TestOption("cam_log").empty()) {
        V3 g = Norm(world(ReadV(s.cam + 0x50)));
        V3 d = s.own_view && !eased ? g : seen.f;
        LOGR("camdraw f=%ld game=%.4f,%.4f,%.4f drawn=%.4f,%.4f,%.4f ease=%.2f", long(app::TestFrames()), g.x, g.y,
             g.z, d.x, d.y, d.z, s.lock_ease);
    }
#endif
    V3 p = world(s.view_eye) + T;
    // Combat camera: the body's lunge in an attack smoothed in the world (two stages of 0.12 s take out the quick step
    // forward and back of a punch, and follow where he ends up); eased in and out with the attack's steadying
    {
        float dt = F(0x29BD38);
        if (!std::isfinite(dt) || dt < 0) dt = 0;
        dt = std::min(dt, 0.1f);
        if (s.lunge <= 0 || Len(p - s.lunge2) > 30) {
            s.lunge1 = s.lunge2 = p;  // not in an attack (or a jump to another place): follow at once
        } else {
            float a = Follow(dt, kAttackStepTau);
            s.lunge1 = Lerp(s.lunge1, p, a);
            s.lunge2 = Lerp(s.lunge2, s.lunge1, a);
            p = Lerp(p, s.lunge2, s.lunge);
        }
    }
    g_drawn = false;
    if (!eased && s.own_view && s.lunge <= 0) return;
    g_drawn = true, g_drawn_ms = SteadyMs();
    g_drawn_pos[0] = p.x, g_drawn_pos[1] = p.y, g_drawn_pos[2] = p.z;
    g_drawn_fwd[0] = seen.f.x, g_drawn_fwd[1] = seen.f.y, g_drawn_fwd[2] = seen.f.z;
    V3 r = seen.r * -1, u = seen.u, b = seen.f * -1;
    float m[16] = {r.x, r.y, r.z, 0, u.x, u.y, u.z, 0, b.x, b.y, b.z, 0, p.x, p.y, p.z, 1};
    float v[16] = {r.x, u.x, b.x, 0, r.y, u.y, b.y, 0, r.z, u.z, b.z, 0, -Dot(p, r), -Dot(p, u), -Dot(p, b), 1};
    std::copy(m, m + 16, s.slot_matrix);
    std::copy(v, v + 16, s.slot_view);
    s.slot = slot;
    s.slot_ready = true;
#ifdef BREAKDOWN_APP
    // test runs: the first frames, the game's own slot against the same built from the game's own view (its check)
    static int checked = 0;
    if (app::Testing() && checked < 3) {
        checked++;
        uint32_t at = 0x29BD50 + slot * 0x1B0 + 0x90;
        LOGR("camera comfort: slot %u game %.3f,%.3f,%.3f | %.3f,%.3f,%.3f | %.3f,%.3f,%.3f | %.2f,%.2f,%.2f; "
             "view inverse "
             "row 3 %.2f,%.2f,%.2f",
             slot, F(at), F(at + 4), F(at + 8), F(at + 0x10), F(at + 0x14), F(at + 0x18), F(at + 0x20), F(at + 0x24),
             F(at + 0x28), F(at + 0x30), F(at + 0x34), F(at + 0x38), F(at + 0x70), F(at + 0x74), F(at + 0x78));
        V3 gr = world(ReadV(s.cam + 0x30)) * -1, gu = world(ReadV(s.cam + 0x40)), gb = world(ReadV(s.cam + 0x50)) * -1;
        V3 gp = world(ReadV(s.cam + 0x60)) + T;
        LOGR("camera comfort: slot %u built %.3f,%.3f,%.3f | %.3f,%.3f,%.3f | %.3f,%.3f,%.3f | %.2f,%.2f,%.2f; "
             "view inverse "
             "row 3 %.2f,%.2f,%.2f",
             slot, gr.x, gr.y, gr.z, gu.x, gu.y, gu.z, gb.x, gb.y, gb.z, gp.x, gp.y, gp.z, -Dot(gp, gr), -Dot(gp, gu),
             -Dot(gp, gb));
    }
#endif
}

// 0x5C090 (the end of a view's build: the camera shake): the view before it, for CameraComfortView
void CameraComfortShake(uint32_t rows, bool before) {
    State& s = g_state;
    if (before) {
        s.shake_fresh = false;
        for (int i = 0; i < 4; i++) s.shake_rows[i] = ReadV(rows + i * 0x10);
        return;
    }
    for (int i = 0; i < 4 && !s.shake_fresh; i++) {
        V3 now = ReadV(rows + i * 0x10), was = s.shake_rows[i];
        s.shake_fresh = now.x != was.x || now.y != was.y || now.z != was.z;
    }
    s.shake_cam = rows - 0x30;
}

// photo_mode.cpp's 0x21D80 hook (a slot's camera set: the hero's own hand-off, a cutscene, photo mode), before the
// game's own: a steadied camera made for that slot is out of date
void CameraComfortSlotSet(uint32_t slot) {
    State& s = g_state;
    if (slot != s.slot) return;
    s.slot_ready = false;
    s.swapped = false;
}

// 0x21F90 (the render copies a slot's camera into the renderer's camera): the steadied camera into the hero's slot,
// kept there until the render is done (CameraComfortAfterRender)
void CameraComfortDraw(uint32_t slot) {
    State& s = g_state;
    if (s.restoring || s.swapped || PhotoMode()) return;
    uint32_t at = 0x29BD50 + slot * 0x1B0 + 0x90;  // the matrix, then its inverse (+0x40)
    if (s.slot_ready && slot == s.slot) {
        for (int i = 0; i < 32; i++) s.slot_saved[i] = kernel::R32(at + i * 4);
        for (int i = 0; i < 16; i++) WF(at + i * 4, s.slot_matrix[i]), WF(at + 0x40 + i * 4, s.slot_view[i]);
        s.swapped = true;
    }
    // iron sights (test): the hero's camera moved in its own space for this render (rows right, up, back, position)
    float ox, oy, oz;
    if (!s.hero_cam || !IronSightsOffset(ox, oy, oz)) return;
    uint32_t hero = s.hero_cam - 0x3A0;
    uint32_t hero_slot = uint32_t(int32_t(int16_t(kernel::R16(kernel::R32(hero + 0x168) + 0x15E))));
    if (slot != hero_slot) return;
    if (!s.swapped) {
        for (int i = 0; i < 32; i++) s.slot_saved[i] = kernel::R32(at + i * 4);
        s.slot = slot;
        s.swapped = true;
    }
    V3 r = ReadV(at), u = ReadV(at + 0x10), b = ReadV(at + 0x20), p = ReadV(at + 0x30);
    p = p + r * (g_sights_sign_x * ox) + u * oy - b * oz;
    WriteV(at + 0x30, p);
    WF(at + 0x40 + 0x30, -Dot(p, r)), WF(at + 0x40 + 0x34, -Dot(p, u)), WF(at + 0x40 + 0x38, -Dot(p, b));
}

// photo_mode.cpp's render hook, after the render: the renderer's camera (and its view test) the game's own again, as
// the render's last slot left it
void CameraComfortAfterRender(X86Context& ctx) {
    State& s = g_state;
    if (!s.swapped) return;
    s.swapped = false;
    uint32_t at = 0x29BD50 + s.slot * 0x1B0 + 0x90;
    for (int i = 0; i < 32; i++) kernel::W32(at + i * 4, s.slot_saved[i]);
    if (s.slot + 1 != kernel::R32(0x29BD48)) return;  // a later slot was drawn last and set the renderer's camera
    s.restoring = true;
    kernel::CallGuest(ctx, 0x21F90, {s.slot});
    s.restoring = false;
}

#ifdef BREAKDOWN_APP
// build_tag.cpp's overlay, each frame: the centre dot (Centre dot), a fixed point in the middle of the picture while
// Derrick is played; not in menus, photo mode, cutscenes, the bed or story moments the scripts play
void DrawCentreDot() {
    if (!g_centre_dot || !g_dot_ok.load(std::memory_order_relaxed) || app::MenuOpen() || PhotoMode()) return;
    if (SteadyMs() - g_dot_ms.load(std::memory_order_relaxed) > 200) return;
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x, h = io.DisplaySize.y, aspect = app::PictureAspect();
    float ph = aspect > 0 ? std::min(w, h * aspect) / aspect : h;
    ImVec2 c(std::round(w / 2), std::round(h / 2));  // the picture is centred in the window in every shape
    float unit = std::max(1.0f, ph / 720);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddCircleFilled(c, 3.4f * unit, IM_COL32(0, 0, 0, 150));
    dl->AddCircleFilled(c, 2.2f * unit, IM_COL32(255, 255, 255, 230));
}
#endif

}  // namespace breakdown

X86_EXTERN_FUNC(__imp__sub_00064220);
X86_FUNC(sub_00064220) {
    uint32_t character = kernel::R32(ctx.esp + 4);
    __imp__sub_00064220(ctx, base);
    breakdown::CameraComfortHandOff(character);
}

X86_EXTERN_FUNC(__imp__sub_0005C090);
X86_FUNC(sub_0005C090) {
    uint32_t rows = kernel::R32(ctx.esp + 4);
    breakdown::CameraComfortShake(rows, true);
    __imp__sub_0005C090(ctx, base);
    breakdown::CameraComfortShake(rows, false);
}

X86_EXTERN_FUNC(__imp__sub_00021F90);
X86_FUNC(sub_00021F90) {
    uint32_t slot = kernel::R32(ctx.esp + 4);
    if (slot < 4) breakdown::CameraComfortDraw(slot);
    __imp__sub_00021F90(ctx, base);
}

