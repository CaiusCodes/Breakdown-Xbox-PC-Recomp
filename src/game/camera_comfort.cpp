// Camera comfort: optional steadier views for players who get motion sick, all at the original by default
// (F1 > Display > Camera comfort). Thread "Add camera comfort settings" (j, 2026-12-16).
//
// How the game moves the hero's view (measured in test runs, docs/progress.md entry 146): the view controller
// (player + 0x3A0) is built once a frame by 0x5C910 into a view in the player's own space (rows right +0x30, up
// +0x40, forward +0x50, eye +0x60), which 0x64220 hands to the camera slot unchanged (root matrix player + 0x70 times
// it, turned 180 degrees) and 0x21F90 copies to the renderer. Nothing on the way adds a shake: the game's random
// number function has no camera caller. What moves the view is:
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
// roll only ever comes from the animation's view, so it is no option of its own.
// The steadier view only goes to the picture: the game's own view stays everywhere the game reads it back. The view
// controller's rows are read by the game (0x4ABB0 and 0x4AC70 aim and place things from them, 0x3BD34 and 0x4A924
// use its eye), and so are the camera slot and the renderer's camera (0x29BC30, through 0x21ED0 by many script
// natives; 0x6B7E9 tests what is in view): steadying the view controller itself made the burger at the start take
// 12 to 16 seconds instead of 7, its script waiting on the view. So the steadied camera is put into the hero's slot
// only while the render (0x222C0) draws it (0x21F90 copies a slot into the renderer's camera and builds the view
// test 0x24880 from it), and the slot and the renderer's camera get the game's own back as soon as the render is
// done (CameraComfortAfterRender); the burger then takes its 7 seconds at every setting. (Eating waits up to four
// seconds between bites for Access, at any setting: test runs whose press came early show that pause.)
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <bit>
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
#include "app/app.h"
#endif

namespace breakdown {

// settings.toml (F1 > Display > Camera comfort): head_bob, percent of the game's (100 the original); combat_camera
// and interaction_camera, 0 Original, 1 Reduced, 2 Off
uint32_t g_head_bob = 100;
uint32_t g_combat_camera = 0;
uint32_t g_interaction_camera = 0;

extern bool g_mouse_look;  // mouse_look.cpp (the test aid cam_head turns it off)
input::Pad LastPad();  // bug_state.cpp: the pad as the game last read it (keyboard and mouse included)
bool PhotoMode();      // photo_mode.cpp: its own camera is drawn then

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
    bool drawn = false;      // the render drew the steadied camera: the game's to be put back
    bool restoring = false;  // CameraComfortAfterRender's own call of 0x21F90
    double clock = 0;
};
State g_state;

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

// test aids: "cam_chars F" lists every character every 3 seconds from frame F; "cam_pin F x,z [i]" holds the first
// character hostile to the hero (or character i of the list) at that spot from frame F
void CharacterAids(X86Context& ctx, uint32_t hero) {
#ifdef BREAKDOWN_APP
    static long list_at = -1, pin_from = -1;
    static float pin_x = 0, pin_z = 0;
    static int pin_index = -1;
    static bool parsed = [] {
        list_at = std::atol(app::TestOption("cam_chars").c_str());
        if (list_at == 0) list_at = -1;
        std::sscanf(app::TestOption("cam_pin").c_str(), "%ld %f,%f %d", &pin_from, &pin_x, &pin_z, &pin_index);
        return true;
    }();
    (void)parsed;
    long frame = long(app::TestFrames());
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
    if (pad.analog[6] > 0x40 || pad.analog[7] > 0x40) s.attack_at = s.clock;  // Attack 2, Attack 1
    if (pad.analog[2] > 0x40) s.access_at = s.clock;                           // Access (X)

    Basis game{ReadV(cam + 0x30), ReadV(cam + 0x40), ReadV(cam + 0x50)};
    V3 eye = ReadV(cam + 0x60);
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
        s.kind = now - s.attack_at <= 0.5 ? Kind::Attack : now - s.access_at <= 1.0 ? Kind::Interaction : Kind::None;
        s.smooth = ToQuat(game);
        s.smooth_eye = eye;
        s.entry_eye = s.mode == 0 ? s.last_eye : eye;
        s.level = setting(s.kind);
        s.weight = s.level ? 1.0f : 0.0f;  // at once: the game's own blend into this view starts from the walking one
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
        if (uint32_t now = setting(s.kind)) s.level = now, s.weight = std::min(1.0f, s.weight + dt / 0.3f);
        else s.weight = std::max(0.0f, s.weight - dt / 0.3f);  // eased back to the game's view
        if (s.weight > 0 && s.level) {
            // Reduced: half of the animation's swing from where the player aims; Off: none; level either way
            Basis aim = AimView(cam, s.aim_fix);
            Basis steady = Level(ToBasis(Slerp(ToQuat(aim), s.smooth, s.level == 2 ? 0.0f : 0.5f)).f);
            // the eye: an attack's lunge sways it too (half of it Reduced, a quarter Off); an interaction keeps the
            // animation's own, so the view never ends up away from the body
            V3 steady_eye = s.kind == Kind::Attack ? Lerp(s.entry_eye, s.smooth_eye, s.level == 2 ? 0.25f : 0.5f) : eye;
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
    s.own_view = !turned && out_eye.x == eye.x && out_eye.y == eye.y && out_eye.z == eye.z;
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
         "gpos=%.3f,%.3f,%.3f gr=%.3f,%.3f,%.3f gu=%.3f,%.3f,%.3f gb=%.3f,%.3f,%.3f aim=%.3f,%.3f,%.3f kind=%d w=%.2f",
         frame, mode, moving, move, blend, i32(cam + 0x14), i32(cam + 0x18), i32(cam + 0x1C), i32(cam + 0x24),
         i32(cam + 0x28), F(cam + 0xD0), F(cam + 0xD4), F(cam + 0xD8), model ? F(model + 0x170) : 0.f,
         model ? F(model + 0x174) : 0.f, model ? F(model + 0x178) : 0.f, F(pl), F(pl + 4), F(pl + 8), F(pl + 0xA0),
         F(pl + 0xA4), F(pl + 0xA8), out_eye.x, out_eye.y, out_eye.z, out.r.x, out.r.y, out.r.z, out.u.x, out.u.y,
         out.u.z, out.f.x, out.f.y, out.f.z, F(0x29BC30), F(0x29BC34), F(0x29BC38), F(0x29BC40), F(0x29BC44),
         F(0x29BC48), F(0x29BC50), F(0x29BC54), F(0x29BC58), F(0x29BC60), F(0x29BC64), F(0x29BC68), i32(cam + 0xB0),
         eye.x, eye.y, eye.z, game.r.x, game.r.y, game.r.z, game.u.x, game.u.y, game.u.z, game.f.x, game.f.y,
         game.f.z, aim.f.x, aim.f.y, aim.f.z, int(s.kind), s.weight);
#else
    (void)ctx, (void)model;
#endif
}

// the hero's view controller as the camera hand-off last saw it (mouse_look.cpp finds it only with Mouse look on)
uint32_t CameraComfortHero() { return g_state.hero_cam; }

// 0x64220 (the hero's update hands his view to the camera slot, once a frame), after the game's own: the steadied
// camera for the same slot, built the same way (the root matrix, player + 0x70, times the view, turned 180 degrees
// about the up axis: right and forward turned round), for the render to draw
void CameraComfortHandOff(uint32_t character) {
    State& s = g_state;
    s.hero_cam = character + 0x3A0;
    s.slot_ready = false;
    if (s.own_view || !s.cam || character != s.cam - 0x3A0) return;
    uint32_t pl = character;
    uint32_t slot = uint32_t(int32_t(int16_t(kernel::R16(kernel::R32(pl + 0x168) + 0x15E))));  // 0x3AE00
    if (slot >= 4) return;
    V3 R0 = ReadV(pl + 0x70), R1 = ReadV(pl + 0x80), R2 = ReadV(pl + 0x90), T = ReadV(pl + 0xA0);
    auto world = [&](V3 v) { return R0 * v.x + R1 * v.y + R2 * v.z; };
    V3 r = world(s.view.r) * -1, u = world(s.view.u), b = world(s.view.f) * -1, p = world(s.view_eye) + T;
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

// 0x21F90 (the render copies a slot's camera into the renderer's camera): the steadied camera for the hero's slot,
// the slot's own put back right after
bool CameraComfortDraw(uint32_t slot, bool before) {
    State& s = g_state;
    static uint32_t saved[32];
    uint32_t at = 0x29BD50 + slot * 0x1B0 + 0x90;  // the matrix, then its inverse (+0x40)
    if (before) {
        if (s.restoring || !s.slot_ready || slot != s.slot || PhotoMode()) return false;
        for (int i = 0; i < 32; i++) saved[i] = kernel::R32(at + i * 4);
        for (int i = 0; i < 16; i++) WF(at + i * 4, s.slot_matrix[i]), WF(at + 0x40 + i * 4, s.slot_view[i]);
        return true;
    }
    for (int i = 0; i < 32; i++) kernel::W32(at + i * 4, saved[i]);
    s.drawn = true;
    return false;
}

// photo_mode.cpp's render hook, after the render: the renderer's camera (and its view test) the game's own again, as
// the render's last slot left it
void CameraComfortAfterRender(X86Context& ctx) {
    State& s = g_state;
    if (!s.drawn) return;
    s.drawn = false;
    if (s.slot + 1 != kernel::R32(0x29BD48)) return;  // a later slot was drawn last and set the renderer's camera
    s.restoring = true;
    kernel::CallGuest(ctx, 0x21F90, {s.slot});
    s.restoring = false;
}

}  // namespace breakdown

X86_EXTERN_FUNC(__imp__sub_00064220);
X86_FUNC(sub_00064220) {
    uint32_t character = kernel::R32(ctx.esp + 4);
    __imp__sub_00064220(ctx, base);
    breakdown::CameraComfortHandOff(character);
}

X86_EXTERN_FUNC(__imp__sub_00021F90);
X86_FUNC(sub_00021F90) {
    uint32_t slot = kernel::R32(ctx.esp + 4);
    bool swapped = slot < 4 && breakdown::CameraComfortDraw(slot, true);
    __imp__sub_00021F90(ctx, base);
    if (swapped) breakdown::CameraComfortDraw(slot, false);
}
