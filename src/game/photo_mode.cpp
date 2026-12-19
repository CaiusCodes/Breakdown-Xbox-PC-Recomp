// breakdown-recomp patch (j, 2026-12-08: "Photomode sounds fun"): photo mode. P on the keyboard, or View (Back) + X
// together on a controller, stops the game where it is and frees the camera: fly it anywhere near, turn it, zoom,
// hide the help and save the picture. P (or Esc, or B) again carries on from the same moment.
//
// Stopping the world is the game's own pause: its task tree (0x17E350, run once a frame from 0x22410) skips the update
// of every task of kind 2 (+8) while the byte 0x2988AC is set, which the pause menu sets; drawing (the tasks' +0x28,
// through 0x21920) and kind 1 tasks go on. So the frame keeps being drawn as it was, characters, effects and all.
// Photo mode sets that byte without opening the pause menu, and puts back what was there when it ends.
//
// The camera: the game keeps four camera slots (0x29BD50, 0x1B0 bytes each, 0x29BD48 of them in use). 0x21D80(slot,
// matrix, room, field of view) sets a slot's camera matrix (+0x90: rows right, up, back, position), its view (+0xD0,
// the inverse) and the room the camera is in (+0x84, 0x25010 searching from the room given or the last one), which
// decides what the portals show. The player's update calls it each frame (0x642D6) and cutscenes call it too; the
// render (0x222C0) then draws each slot through 0x21F90, which also feeds the game's own view test (0x24880). With
// the world stopped nobody calls it, so photo mode calls it itself before each render, and swaps its own matrix into
// anyone else's call for that slot. The view's rows: right (+0x00), up (+0x10), back out of the screen (+0x20; the
// hero walks along minus it) and the position (+0x30).
//
// Zoom goes through the field of view's widening (widescreen.cpp), so the projection and every culling test follow
// it. The HUD (the 2D display's draw 0x128FD0) is left out while photo mode is on, and the hero gets his head back
// (ShowHead below). A picture is the window's frame as shown, in the display's shape, without the overlay
// (app::RequestScreenPicture), into Pictures\Breakdown.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>

#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

#ifdef BREAKDOWN_APP
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#else
#include <windows.h>  // the runtime's Win32 stand-ins on SDL3 (native Linux build)
#endif
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {

bool MenuPointer();                          // menu_mouse.cpp: a game menu has the mouse
void TakeMouse(int32_t& dx, int32_t& dy);   // mouse_look.cpp: the raw counts not taken yet
uint32_t HeroObject();                       // mouse_look.cpp: the hero (his feet at +0, +4, +8)
bool PromptsForKeyboard();                    // keyboard_pad.cpp: keys and the mouse used last (else a controller)
void CameraComfortAfterRender(X86Context& ctx);  // camera_comfort.cpp: after the render, the game's own camera back
void CameraComfortSlotSet(uint32_t slot);       // camera_comfort.cpp: a slot's camera set, its steadied one out of date
void NoteKeyboardUse();                       // and photo mode's keys or mouse in use
int ControllerIconStyle();                    // the controller's icons: 1 original Xbox, 2 Xbox, 3 PlayStation, 4 Nintendo,
                                              // 5 Steam Deck (F1 > Controls > Controller icons, or the pad's kind)
// prompt_icons.cpp: a controller button's icon (pad 0 A ... 15 d-pad right, 17 and 18 the sticks), its width w
// centred on (x, y)
void DrawMenuIcon(ImDrawList* dl, const std::string& binding, int pad, int style, float x, float y, float w);
extern uint32_t g_field_of_view;             // widescreen.cpp

namespace {

constexpr uint32_t kPaused = 0x2988AC;     // byte: the game's pause (kind 2 tasks skip their update)
constexpr uint32_t kLoadState = 0x29F6E0;  // 0 in play; 1 to 3 around loading
constexpr uint32_t kSlotCount = 0x29BD48;  // camera slots in use
constexpr uint32_t kSlots = 0x29BD50;      // camera slots, 0x1B0 bytes each
constexpr uint32_t kSlotSize = 0x1B0;
constexpr uint32_t kSlotMatrix = 0x90;     // the camera's matrix in a slot
constexpr uint32_t kSetCamera = 0x21D80;   // (slot, matrix, room, field of view)

constexpr float kPi = 3.14159265f;
constexpr float kDeg = kPi / 180;
constexpr float kGameFov = 65.0f;    // the game's view across at 4:3
constexpr float kMinFov = 20.0f, kMaxFov = 120.0f;
constexpr float kSpeed = 50.0f;      // units a second (a unit is about 10 cm: the hero's eyes are 15 over his feet)
constexpr float kRange = 150.0f;     // how far the camera may go across from where photo mode started
constexpr float kAbove = 10.0f;      // and above it (office ceilings are about 13 over the eyes)
constexpr float kOverFloor = 3.0f;   // and down to this far over the hero's feet (12 under the start without him)
constexpr float kHeadClear = 6.0f;   // the hero's head is shown once the camera is this far from his eyes
constexpr float kMouseDeg = 0.04f;   // degrees a mouse count, as mouse look at 100%
constexpr float kStickDeg = 120.0f;  // degrees a second, a stick all the way over

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V3 a) { return std::sqrt(Dot(a, a)); }
V3 Norm(V3 a) {
    float l = Len(a);
    return l > 1e-6f ? a * (1 / l) : a;
}

float F(uint32_t va) { return std::bit_cast<float>(kernel::R32(va)); }
V3 Row(uint32_t va) { return {F(va), F(va + 4), F(va + 8)}; }
void Put(uint32_t va, V3 v, float w) {
    kernel::W32(va, std::bit_cast<uint32_t>(v.x));
    kernel::W32(va + 4, std::bit_cast<uint32_t>(v.y));
    kernel::W32(va + 8, std::bit_cast<uint32_t>(v.z));
    kernel::W32(va + 12, std::bit_cast<uint32_t>(w));
}

// the camera, as photo mode flies it
struct Cam {
    V3 start, pos;
    float floor = 0;  // the lowest the camera goes
    float yaw = 0, pitch = 0;  // degrees; yaw as mouse_look.cpp's ViewAngles (atan2(-right z, right x)), pitch > 0 up
    float hand = 1;            // which way the back row points from right times up (kept from the game's matrix)
    float fov = kGameFov;      // across at 4:3, what the player sees (the setting's widening included)
    float start_yaw = 0, start_pitch = 0, start_fov = kGameFov;
};

std::atomic<bool> g_on{false};
std::atomic<bool> g_help{true};
std::atomic<float> g_fov_now{0};  // the field of view while on (widescreen.cpp), 0 off
std::atomic<int> g_wheel{0};      // mouse wheel while on (keyboard_pad.cpp's OnWheel hands it over)
Cam g_cam;
V3 g_good;                      // the camera's last place inside a room
uint32_t g_good_room = 0;       // and that room, where the game's search starts
uint32_t g_slot = 0;            // the slot photo mode drives
uint32_t g_game_slot = 0;       // the slot the game last set (0x21D80) outside photo mode
uint32_t g_room = 0;            // the room argument the game last gave for it
uint32_t g_matrix = 0;          // guest copy of photo mode's matrix (16 byte aligned: the game reads it with movaps)
uint8_t g_paused_before = 0;
bool g_calling = false;         // photo mode's own call of 0x21D80 is under way
input::Pad g_pad;               // the controller as it was before the game was kept from it (KeyboardPad)
std::mutex g_pad_lock;
bool g_hold = false;            // after photo mode, the game gets no buttons until they are all let go
bool g_combo_latch = false;     // View + X pressed: both kept from the game until both are let go

// the controller's photo mode switch: View (Back) held and X pressed, on the controller's own buttons (before F1 >
// Controls' remapping)
constexpr uint16_t kBackBit = 0x20;
bool PadCombo(const input::Pad& pad) { return (pad.buttons & kBackBit) && pad.analog[2] > 0x40; }

std::mutex g_msg_lock;
std::string g_msg;              // "Saved ..." under the help
int64_t g_msg_until = 0;
std::atomic<int64_t> g_shot_at{0};  // when the last picture was taken: the camera button lights up
std::atomic<int> g_shot_frames{0};  // and the frames it stays lit for at least, however slow they are

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void Say(std::string s) {
    std::lock_guard l(g_msg_lock);
    g_msg = std::move(s);
    g_msg_until = NowMs() + 3000;
}

uint32_t SlotBase(uint32_t slot) { return kSlots + slot * kSlotSize; }

// the slot's camera rows: right, up, back, position; false when they are not a camera (no 3D view)
bool SlotCamera(uint32_t slot, V3& r, V3& u, V3& b, V3& p) {
    uint32_t m = SlotBase(slot) + kSlotMatrix;
    r = Row(m), u = Row(m + 0x10), b = Row(m + 0x20), p = Row(m + 0x30);
    auto unit = [](V3 v) { float l = Dot(v, v); return std::isfinite(l) && std::fabs(l - 1) < 0.1f; };
    return unit(r) && unit(u) && unit(b) && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

// The game's camera rows (checked against its own while the hero walks: he moves along minus the third row): right,
// up, and a row pointing back out of the screen. From a yaw and a pitch (> 0 up): where the view looks, right, up.
struct Frame3 {
    V3 fwd, right, up;
};
Frame3 Axes(const Cam& c) {
    float y = c.yaw * kDeg, p = c.pitch * kDeg;
    V3 world_up{0, 1, 0};
    Frame3 a;
    a.right = {std::cos(y), 0, -std::sin(y)};
    V3 back_level = Cross(a.right, world_up) * c.hand;
    a.fwd = back_level * -std::cos(p) + world_up * std::sin(p);
    a.up = world_up * std::cos(p) + back_level * std::sin(p);  // tilts back as the view looks up
    return a;
}
void Rows(const Cam& c, V3& r0, V3& r1, V3& r2) {
    Frame3 a = Axes(c);
    r0 = a.right;
    r1 = a.up;
    r2 = a.fwd * -1;
}

void WriteMatrix() {
    if (!g_matrix) g_matrix = mem::AllocSystem(64, 16);
    V3 r, u, b;
    Rows(g_cam, r, u, b);
    Put(g_matrix, r, 0);
    Put(g_matrix + 0x10, u, 0);
    Put(g_matrix + 0x20, b, 0);
    Put(g_matrix + 0x30, g_cam.pos, 1);
}

// in play, with a 3D view and no menu of the game's or the PC's up
bool CanStart() {
    if (kernel::R32(kLoadState) != 0 || kernel::G<uint8_t>(kPaused) != 0) return false;
    uint32_t n = kernel::R32(kSlotCount);
    if (n == 0 || n > 4) return false;
#ifdef BREAKDOWN_APP
    if (app::MenuOpen()) return false;
#endif
    if (MenuPointer()) return false;
    V3 r, u, b, p;
    return SlotCamera(g_game_slot < n ? g_game_slot : 0, r, u, b, p);
}

float SettingFov() { return g_field_of_view > kGameFov + 0.5f ? std::min(float(g_field_of_view), 110.0f) : kGameFov; }

// breakdown-recomp patch (j, 2026-12-09: "hero's body has no head! ... can we fix that for photo mode?"): the game has
// two hero characters in its character table (0x248FE0, 0x34 bytes each, looked up by 0x64380): id 10, "me_fp" (the
// first-person hero, no head) and id 9, "me_tp" ("with face"), both on the same model files. Each has three part
// lists (entry +0x14..+0x1C), and each list three part groups (list +0x0C, +0x14, +0x18: two file ids, a count and
// up to eight part numbers, 0x2C bytes) that the hero's draw reads every frame. The third-person groups add the head
// (part 5), so while photo mode is on the first-person groups are given the third-person parts, and put back after.
constexpr uint32_t kHeroFp = 0x248FE0, kHeroTp = 0x249014;  // character table entries, ids 10 and 9
constexpr uint32_t kGroupWords = 11;
struct HeadGroup {
    uint32_t at = 0;
    uint32_t saved[kGroupWords] = {};
};
HeadGroup g_head[9];
bool g_head_on = false;

void ShowHead(bool on) {
    if (on == g_head_on) return;
    if (!on) {
        for (const HeadGroup& h : g_head)
            if (h.at)
                for (uint32_t i = 0; i < kGroupWords; i++) kernel::W32(h.at + i * 4, h.saved[i]);
        g_head_on = false;
        LOGR("photo mode: the hero's head hidden again");
        return;
    }
    for (HeadGroup& h : g_head) h.at = 0;
    if (kernel::R16(kHeroFp) != 10 || kernel::R16(kHeroTp) != 9) return;
    int swapped = 0;
    for (uint32_t list = 0; list < 3; list++) {
        uint32_t fp = kernel::R32(kHeroFp + 0x14 + list * 4), tp = kernel::R32(kHeroTp + 0x14 + list * 4);
        if (!fp || !tp) continue;
        static const uint32_t kGroupAt[3] = {0x0C, 0x14, 0x18};
        for (int g = 0; g < 3; g++) {
            uint32_t from = kernel::R32(tp + kGroupAt[g]), to = kernel::R32(fp + kGroupAt[g]);
            // the same model files and a sane part count, or this is not the table this was written for
            if (!from || !to || kernel::R32(from) != kernel::R32(to) || kernel::R32(from + 4) != kernel::R32(to + 4) ||
                kernel::R32(from + 8) > kGroupWords - 3)
                continue;
            HeadGroup& h = g_head[list * 3 + g];
            h.at = to;
            for (uint32_t i = 0; i < kGroupWords; i++) h.saved[i] = kernel::R32(to + i * 4);
            for (uint32_t i = 0; i < kGroupWords; i++) kernel::W32(to + i * 4, kernel::R32(from + i * 4));
            swapped++;
        }
    }
    g_head_on = true;
    LOGR("photo mode: the hero's head shown (%d part groups)", swapped);
}

// breakdown-recomp patch (j, 2026-12-09: "we can always have the poses and reset his position back to the original
// state before photo mode pose was changed ... jumping, crouching or prone too!"): poses. The world stays paused; only
// the hero is run, through his own character task's update (0x3E710, a kind 2 task the pause skips), for the frames of
// a move, with the pad pressed as a player would (input::Override, then the game's pad read 0x18C5A0 and its button
// state 0x22E80), so every pose is one of the game's own moves at a chosen frame, and the game's frame step is held at
// 1/30 s meanwhile so the frames are the same at any frame rate. Before each pose, and when photo mode ends, the hero
// (his whole character, 0x79A0 bytes from the pool 0x2A97A0, and his task past its links) is put back as photo mode
// found him. Lying down (the moves the game calls Huse: down from standing or a crouch, prone, crawling) is the
// player's own, but only under something low: the hero's flag +0x5D78, set while 0x59F80 finds the hero in a low place
// (0x5AD00 on), is what the scripts read (native 469) before they lie him down, and back in the open they get him up
// again. The prone poses hold that flag, with the spot it was set at (+0x5D7C) where he is, so he stays down anywhere.
constexpr uint32_t kTaskRoot = 0x298A40;   // the task tree the main loop runs (first task at +8, next at +0x18)
constexpr uint32_t kCharUpdate = 0x3E710;  // a character task's update (the task's character index at +0x142)
constexpr uint32_t kCharOf = 0x4FF20;      // (index) the character
constexpr uint32_t kCharSize = 0x79A0;
constexpr uint32_t kTaskKeep = 0x30, kTaskSize = 0x200;  // a task's own fields, after its header and links
constexpr uint32_t kPadPoll = 0x18C5A0, kPadButtons = 0x22E80;
constexpr uint32_t kFrameTimes[] = {0x29BD3C, 0x29BD38, 0x434F68};  // seconds, and twice scaled (frame_rate.cpp)

enum PadBit : uint8_t { kBlack = 0x10, kLT = 0x40, kRT = 0x80 };  // analog buttons, as bits
constexpr uint16_t kStickL = 0x40, kStickR = 0x80;
constexpr uint32_t kLowPlace = 0x5D78, kLowSpot = 0x5D7C;  // the hero's "under something low" flag and its spot
struct PoseStep {
    int frames;
    uint16_t buttons;      // digital
    uint8_t analog;        // PadBit
    bool forward = false;  // the left stick pushed forward
};
struct Pose {
    const char* name;
    PoseStep steps[6];
    bool low = false;  // as if under something low: lying down and crawling (j: "i swear he can go prone")
};
// tried in bettou (2026-12-09): no kick came from any press, both triggers together, a direction, a hold or a chain
const Pose kPoses[] = {
    {"Original", {{1, 0, 0}}},  // one frame standing still: the shadow gets his head too
    {"Crouching", {{4, kStickR, 0}, {20, 0, 0}}},
    {"Prone", {{4, kStickR, 0}, {20, 0, 0}}, true},
    {"Crawling", {{4, kStickR, 0}, {20, 0, 0}, {12, 0, 0, true}}, true},
    {"Crouch punch", {{4, kStickR, 0}, {18, 0, 0}, {3, 0, kLT}, {3, 0, 0}}},
    {"Jumping", {{3, 0, kBlack}, {5, 0, 0}}},
    {"Jump tuck", {{3, 0, kBlack}, {13, 0, 0}}},
    {"Right punch", {{3, 0, kRT}, {7, 0, 0}}},
    {"Left punch", {{3, 0, kLT}, {5, 0, 0}}},
    {"Hook", {{2, 0, kLT}, {6, 0, 0}, {2, 0, kLT}, {6, 0, 0}, {2, 0, kLT}, {6, 0, 0}}},
    {"Combo finish", {{2, 0, kRT}, {6, 0, 0}, {2, 0, kLT}, {6, 0, 0}, {2, 0, kRT}, {3, 0, 0}}},
    {"Guard", {{15, kStickL, 0}}},
    {"Fists up", {{40, 0, kRT}}},
};
constexpr int kPoseCount = int(std::size(kPoses));

std::vector<uint32_t> g_hero_was, g_task_was;  // the hero and his task as photo mode found them
uint32_t g_hero = 0, g_hero_task = 0;
int g_pose = 0;
bool g_posed = false;  // the hero was run since photo mode began

void KeepHero(X86Context& ctx) {
    g_pose = 0;
    g_posed = false;
    g_hero_task = 0;
    g_hero = HeroObject();
    if (!g_hero) return;
    for (uint32_t t = kernel::R32(kTaskRoot + 8), n = 0; t && n < 8000; n++, t = kernel::R32(t + 0x18))
        if (kernel::R32(t + 0x20) == kCharUpdate &&
            kernel::CallGuest(ctx, kCharOf, {uint32_t(int32_t(int16_t(kernel::R16(t + 0x142))))}) == g_hero) {
            g_hero_task = t;
            break;
        }
    if (!g_hero_task) return;
    g_hero_was.resize(kCharSize / 4);
    for (uint32_t i = 0; i < kCharSize / 4; i++) g_hero_was[i] = kernel::R32(g_hero + i * 4);
    g_task_was.clear();
    for (uint32_t o = kTaskKeep; o < kTaskSize; o += 4) g_task_was.push_back(kernel::R32(g_hero_task + o));
}

void PutHeroBack() {
    if (!g_posed || !g_hero_task) return;
    for (uint32_t i = 0; i < kCharSize / 4; i++) kernel::W32(g_hero + i * 4, g_hero_was[i]);
    for (uint32_t o = kTaskKeep, i = 0; o < kTaskSize; o += 4, i++) kernel::W32(g_hero_task + o, g_task_was[i]);
}

// breakdown-recomp patch (j, 2026-12-12: "the shadows when changing poses doesn't react or anything so it looks
// weird"). The shadow maps are drawn each frame (0x2FE59, from the render), from the shadow manager's caster list
// (0x2A8E70: count +0x38, 8 byte entries from +0x184: model id, the lights the caster is in as a bit mask at +3, a
// skinned flag at +4, a scene object at +6). A character's update adds its parts there, each with a new scene object
// (0x2A8D10: in use +0x3C of +0x38, 64 bytes each from [+0x50]) holding the part's matrix, and the game's frame
// update, which the pause stops, empties both lists and works out which lights each caster is in. So in photo mode
// the shadow stayed the hero's from before it, and every pose frame added more casters, no lights, and more scene
// objects (90 a frame here, toward the 2048 there are). Now each pose frame starts both lists where photo mode found
// them, and after the last one the posed parts take over the light masks of the hero's parts from before, which are
// left out (their mask cleared). The hero is run with his head (ShowHead) so the shadow has it.
constexpr uint32_t kShadows = 0x2A8E70, kSceneObjects = 0x2A8D10;
constexpr uint32_t kCasterCount = 0x38, kCasters = 0x184, kObjectsUsed = 0x3C, kObjectsMax = 0x38;
struct ShadowKeep {
    uint32_t mgr = 0, objs = 0, count = 0, used = 0;
    std::vector<uint32_t> entries;
};
ShadowKeep g_shadow;

void KeepShadow() {
    g_shadow = ShadowKeep{};
    uint32_t mgr = kernel::R32(kShadows), objs = kernel::R32(kSceneObjects);
    if (!mgr || !objs) return;
    uint32_t count = kernel::R32(mgr + kCasterCount), used = kernel::R32(objs + kObjectsUsed);
    if (count > 256 || used > kernel::R32(objs + kObjectsMax)) return;  // not the lists this was written for
    g_shadow.mgr = mgr, g_shadow.objs = objs, g_shadow.count = count, g_shadow.used = used;
    for (uint32_t i = 0; i < count * 2; i++) g_shadow.entries.push_back(kernel::R32(mgr + kCasters + i * 4));
}

// both lists as photo mode found them
void PutShadowBack() {
    const ShadowKeep& k = g_shadow;
    if (!k.mgr) return;
    for (uint32_t i = 0; i < k.count * 2; i++) kernel::W32(k.mgr + kCasters + i * 4, k.entries[i]);
    kernel::W32(k.mgr + kCasterCount, k.count);
    kernel::W32(k.objs + kObjectsUsed, k.used);
}

// before each frame the hero is run: his parts go after the casters and scene objects there were
void ShadowFrame() {
    const ShadowKeep& k = g_shadow;
    if (!k.mgr) return;
    kernel::W32(k.mgr + kCasterCount, k.count);
    kernel::W32(k.objs + kObjectsUsed, k.used);
}

// after the last frame: the casters added (the posed hero) take the lights of the ones they match from before
int ShadowPosed() {
    const ShadowKeep& k = g_shadow;
    if (!k.mgr) return 0;
    uint32_t now = kernel::R32(k.mgr + kCasterCount);
    if (now <= k.count || now > 256) return 0;
    std::vector<bool> taken(k.count);
    uint8_t mask = 0;
    int moved = 0;
    for (uint32_t n = k.count; n < now; n++) {
        uint32_t e = k.mgr + kCasters + n * 8;
        for (uint32_t o = 0; o < k.count; o++) {
            uint32_t old = k.mgr + kCasters + o * 8;
            if (taken[o] || kernel::R16(old) != kernel::R16(e) || kernel::G<uint8_t>(old + 4) != kernel::G<uint8_t>(e + 4)) continue;
            taken[o] = true;
            if (!mask) mask = kernel::G<uint8_t>(old + 3);
            uint8_t lights = kernel::G<uint8_t>(old + 3);
            kernel::W32(old, kernel::R32(e));
            kernel::W32(old + 4, kernel::R32(e + 4));
            kernel::G<uint8_t>(old + 3) = lights;
            kernel::W32(e, 0xFFFFFFFF);  // taken: dropped below
            moved++;
            break;
        }
    }
    // the parts placed in the old ones' slots go; any the hero had no caster for before stay, with the first's lights
    uint32_t keep = k.count;
    for (uint32_t n = k.count; n < now; n++) {
        uint32_t e = k.mgr + kCasters + n * 8;
        if (kernel::R32(e) == 0xFFFFFFFF) continue;
        uint32_t to = k.mgr + kCasters + keep * 8;
        kernel::W32(to, kernel::R32(e));
        kernel::W32(to + 4, kernel::R32(e + 4));
        if (!kernel::G<uint8_t>(to + 3)) kernel::G<uint8_t>(to + 3) = mask;
        keep++;
    }
    kernel::W32(k.mgr + kCasterCount, keep);
    kernel::G<uint8_t>(k.mgr + 0x0A) |= 1;  // as the frame's update leaves it: the shadow maps are drawn again
    return moved;
}

void SetPose(X86Context& ctx, int which) {
    which = (which % kPoseCount + kPoseCount) % kPoseCount;
    if (!g_hero_task) {
        LOGR("photo mode: no poses here (the hero's task was not found)");
        return;
    }
    PutHeroBack();
    PutShadowBack();
    g_pose = which;
    const Pose& pose = kPoses[which];
    bool head = g_head_on;
    ShowHead(true);
    uint32_t times[std::size(kFrameTimes)];
    for (size_t i = 0; i < std::size(kFrameTimes); i++) {
        times[i] = kernel::R32(kFrameTimes[i]);
        float step = 1.0f / 30;
        uint32_t u;
        std::memcpy(&u, &step, 4);
        kernel::W32(kFrameTimes[i], u);
    }
    int frames = 0;
    for (const PoseStep& st : pose.steps) {
        input::Pad pad;
        pad.connected = true;
        pad.buttons = st.buttons;
        for (int b = 0; b < 8; b++)
            if (st.analog & (1 << b)) pad.analog[b] = 255;
        if (st.forward) pad.ly = 32767;
        for (int i = 0; i < st.frames; i++, frames++) {
            if (pose.low) {
                kernel::W16(g_hero + kLowPlace, 1);
                for (uint32_t k = 0; k < 12; k += 4) kernel::W32(g_hero + kLowSpot + k, kernel::R32(g_hero + k));
            }
            ShadowFrame();
            input::Override(0, &pad);
            kernel::CallGuest(ctx, kPadPoll, {});
            kernel::CallGuest(ctx, kPadButtons, {});
            kernel::CallGuest(ctx, kCharUpdate, {g_hero_task});
            g_posed = true;
        }
    }
    input::Override(0, nullptr);
    for (size_t i = 0; i < std::size(kFrameTimes); i++) kernel::W32(kFrameTimes[i], times[i]);
    int shadow = frames ? ShadowPosed() : 0;
    ShowHead(head);
    LOGR("photo mode: pose %s (%d frames, the hero's move %d, %d shadow parts)", pose.name, frames,
         int16_t(kernel::R16(g_hero + 0x17C)), shadow);
}

void Start(X86Context& ctx) {
    uint32_t n = kernel::R32(kSlotCount);
    g_slot = g_game_slot < n ? g_game_slot : 0;
    V3 r, u, b, p;
    SlotCamera(g_slot, r, u, b, p);
    Cam c;
    c.start = c.pos = p;
    c.yaw = std::atan2(-r.z, r.x) / kDeg;
    c.hand = Dot(Cross(Norm(V3{r.x, 0, r.z}), V3{0, 1, 0}), b) >= 0 ? 1.0f : -1.0f;
    c.pitch = std::asin(std::clamp(-b.y, -1.0f, 1.0f)) / kDeg;
    c.fov = SettingFov();
    c.floor = p.y - 12;
    if (uint32_t hero = HeroObject()) {
        float feet = F(hero + 4);
        if (std::isfinite(feet) && feet < p.y && feet > p.y - 40) c.floor = feet + kOverFloor;
    }
    c.start_yaw = c.yaw, c.start_pitch = c.pitch, c.start_fov = c.fov;
    g_cam = c;
    g_good = c.pos;
    g_good_room = kernel::R32(SlotBase(g_slot) + kSlotMatrix + 0x84);
    g_paused_before = kernel::G<uint8_t>(kPaused);
    kernel::G<uint8_t>(kPaused) = 1;
    KeepHero(ctx);
    KeepShadow();
    SetPose(ctx, 0);
    g_fov_now = c.fov;
    g_on = true;
    LOGR("photo mode: on (slot %u of %u, camera at %.1f %.1f %.1f, floor %.1f, yaw %.1f pitch %.1f, rows r %.2f %.2f %.2f b %.2f %.2f %.2f)",
         g_slot, n, p.x, p.y, p.z, c.floor, c.yaw, c.pitch, r.x, r.y, r.z, b.x, b.y, b.z);
}

void Stop() {
    if (!g_on) return;
    g_on = false;
    g_fov_now = 0;
    PutHeroBack();
    PutShadowBack();
    g_posed = false;
    g_pose = 0;
    kernel::G<uint8_t>(kPaused) = g_paused_before;
    ShowHead(false);
    g_hold = true;
    LOGR("photo mode: off");
}

#ifdef BREAKDOWN_APP
bool Key(int vk) {
#ifdef _WIN32
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (!fg || !GetWindowThreadProcessId(fg, &pid) || pid != GetCurrentProcessId()) return false;
#endif
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}
#else
bool Key(int) { return false; }
#endif

std::filesystem::path PicturesDir() {
    std::filesystem::path dir;
#if defined(_WIN32)
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &p)) && p) dir = std::filesystem::path(p) / L"Breakdown";
    if (p) CoTaskMemFree(p);
#else
    if (const char* home = std::getenv("HOME")) {
        std::error_code ec;
        std::filesystem::path pics = std::filesystem::path(home) / "Pictures";
        dir = (std::filesystem::is_directory(pics, ec) ? pics : std::filesystem::path(home)) / "Breakdown";
    }
#endif
#ifdef BREAKDOWN_APP
    if (app::Testing()) dir = app::TestOut() / "pictures";
    if (dir.empty()) dir = app::ExeDir() / "pictures";
#endif
    return dir;
}

void TakePicture() {
    g_shot_at = NowMs();
    g_shot_frames = 3;
#ifdef BREAKDOWN_APP
    std::filesystem::path dir = PicturesDir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char name[64];
    std::strftime(name, sizeof(name), "Breakdown %Y-%m-%d %H-%M-%S", &tm);
    std::filesystem::path file = dir / (std::string(name) + ".png");
    for (int i = 2; std::filesystem::exists(file, ec) && i < 100; i++)
        file = dir / (std::string(name) + " (" + std::to_string(i) + ").png");
    app::RequestScreenPicture(file);
    LOGR("photo mode: picture %s", reinterpret_cast<const char*>(file.u8string().c_str()));
#ifdef _WIN32
    Say("Saved to Pictures\\Breakdown");
#else
    Say("Saved to " + dir.string());
#endif
#endif
}

// a test run's "photo F[,F...]" switches photo mode at those frames, "photo_shot F[,F...]" takes pictures,
// "photo_fov F:degrees" zooms and "photo_pose F:number[,...]" poses the hero; the file's presses drive the camera
struct TestPlan {
    std::vector<uint64_t> toggles, shots;
    std::vector<std::pair<uint64_t, float>> fovs;
    std::vector<std::pair<uint64_t, float>> poses;  // "photo_pose F:pose number"
};
const TestPlan& Plan() {
    static const TestPlan plan = [] {
        TestPlan p;
#ifdef BREAKDOWN_APP
        if (!app::Testing()) return p;
        auto list = [](const std::string& s, std::vector<uint64_t>& out) {
            for (const char* c = s.c_str(); *c;) {
                char* end = nullptr;
                uint64_t v = std::strtoull(c, &end, 10);
                if (end == c) break;
                out.push_back(v);
                c = *end ? end + 1 : end;
            }
        };
        list(app::TestOption("photo"), p.toggles);
        list(app::TestOption("photo_shot"), p.shots);
        std::string f = app::TestOption("photo_fov");
        for (const char* c = f.c_str(); *c;) {
            char* end = nullptr;
            uint64_t at = std::strtoull(c, &end, 10);
            if (end == c || *end != ':') break;
            float deg = std::strtof(end + 1, &end);
            p.fovs.push_back({at, deg});
            c = *end ? end + 1 : end;
        }
        f = app::TestOption("photo_pose");
        for (const char* c = f.c_str(); *c;) {
            char* end = nullptr;
            uint64_t at = std::strtoull(c, &end, 10);
            if (end == c || *end != ':') break;
            float m = std::strtof(end + 1, &end);
            p.poses.push_back({at, m});
            c = *end ? end + 1 : end;
        }
#endif
        return p;
    }();
    return plan;
}

// once a frame, game thread, before the render: input, the toggle, the camera
void Frame(X86Context& ctx) {
    static auto last = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;

    input::Pad pad;
    bool test = false;
    // a test run's frames since the last pass: (test_from, test_to]; what the file has due in them happens now
    uint64_t test_from = 0, test_to = 0;
#ifdef BREAKDOWN_APP
    test = app::Testing();
    if (test) {
        static uint64_t last_frame = 0;
        test_from = last_frame;
        test_to = last_frame = app::TestFrames();
        dt = float(test_to - test_from) / 30;  // the same camera moves at any test speed
    }
    if (test) {
        app::TestPad(0, pad);
    } else {
        std::lock_guard l(g_pad_lock);
        pad = g_pad;
    }
#endif
    auto button = [&](int i) { return pad.analog[i] > 0x40; };
    constexpr uint16_t kL3 = 0x40, kUp = 1, kDown = 2;
    // breakdown-recomp patch (j, 2026-12-14: "You need the two thumb stick buttons to use one of the best powers in
    // the game and photo mode is already mapped to the thumbsticks and it keeps going into photomode"): the
    // controller's switch is View (Back) held with X, as View + Menu opens the F1 menu; L3 + R3 is the game's again
    bool combo = PadCombo(pad);

    // the switch: P, View + X; Esc and B also leave
    static bool p_was = false, combo_was = false, esc_was = false, b_was = false;
    bool p_key = Key('P'), esc = Key(VK_ESCAPE), b = button(1);
    bool toggle = (p_key && !p_was) || (combo && !combo_was);
    bool leave = g_on && ((esc && !esc_was) || (b && !b_was));
    p_was = p_key, combo_was = combo, esc_was = esc, b_was = b;
#ifdef BREAKDOWN_APP
    for (uint64_t at : Plan().toggles)
        if (at > test_from && at <= test_to) toggle = true;
#endif
    if (toggle || leave) {
        if (g_on) {
            Stop();
        } else if (toggle) {
            if (CanStart()) Start(ctx);
            else LOGR("photo mode: not now (not in play)");
        }
    }
    if (!g_on) return;
    // the game may end the view under photo mode (a load): let go
    if (kernel::R32(kLoadState) != 0 || g_slot >= kernel::R32(kSlotCount)) {
        Stop();
        return;
    }

    int32_t mx = 0, my = 0;
    TakeMouse(mx, my);
    // the help shows the device used last: photo mode's keys or the mouse in use count as the keyboard's
    if (!test) {
        bool keys = mx || my;
        for (int vk : {int('W'), int('A'), int('S'), int('D'), int('E'), int('Q'), int('C'), int('F'), int('G'), int('H'),
                       int('R'), int(VK_SPACE), int(VK_LCONTROL), int(VK_LSHIFT), int(VK_LMENU), int(VK_RETURN),
                       int(VK_LBUTTON), int(VK_LEFT), int(VK_RIGHT), int(VK_UP), int(VK_DOWN)})
            keys = keys || Key(vk);
        if (keys) NoteKeyboardUse();
    }
    Cam& c = g_cam;
    // turning: the mouse at mouse look's speed, the right stick, the arrow keys
    auto stick = [](int16_t v) {
        float f = v / 32767.0f;
        float dead = 0.2f;
        if (std::fabs(f) < dead) return 0.0f;
        f = (std::fabs(f) - dead) / (1 - dead) * (f < 0 ? -1.0f : 1.0f);
        return f * std::fabs(f);  // finer near the middle
    };
    float zoom = c.fov / kGameFov;  // slower turns zoomed in
    c.yaw -= mx * kMouseDeg * zoom;
    c.pitch -= my * kMouseDeg * zoom;
    c.yaw -= stick(pad.rx) * kStickDeg * dt * zoom;
    c.pitch += stick(pad.ry) * kStickDeg * dt * zoom;
    if (Key(VK_LEFT)) c.yaw += kStickDeg * 0.6f * dt * zoom;
    if (Key(VK_RIGHT)) c.yaw -= kStickDeg * 0.6f * dt * zoom;
    if (Key(VK_UP)) c.pitch += kStickDeg * 0.6f * dt * zoom;
    if (Key(VK_DOWN)) c.pitch -= kStickDeg * 0.6f * dt * zoom;
    c.yaw = std::remainder(c.yaw, 360.0f);
    c.pitch = std::clamp(c.pitch, -89.0f, 89.0f);

    // moving: WASD and the left stick along the view, Space / E up, Ctrl / Q down (the triggers on a controller);
    // Shift (or the left stick held in) faster, Alt slower
    Frame3 ax = Axes(c);
    float fwd = stick(pad.ly), side = stick(pad.lx);
    float rise = (pad.analog[7] - pad.analog[6]) / 255.0f;
    if (Key('W')) fwd += 1;
    if (Key('S')) fwd -= 1;
    if (Key('D')) side += 1;
    if (Key('A')) side -= 1;
    if (Key(VK_SPACE) || Key('E')) rise += 1;
    if (Key(VK_LCONTROL) || Key('Q') || Key('C')) rise -= 1;
    float speed = kSpeed;
    if (Key(VK_LSHIFT) || Key(VK_RSHIFT) || (pad.buttons & kL3)) speed *= 3;
    if (Key(VK_LMENU)) speed *= 0.25f;
    V3 move = ax.fwd * fwd + ax.right * (side * c.hand) + V3{0, 1, 0} * rise;
    if (Len(move) > 1) move = Norm(move);
    V3 to = c.pos + move * (speed * dt);
    // a leash: across, past it the rooms are not drawn; up and down, the ceiling and the floor (the game's room test
    // below only keeps the camera inside a room's box, and over the ceiling or under the floor the picture is black)
    V3 off = to - c.start;
    off.y = 0;
    if (Len(off) > kRange) {
        off = Norm(off) * kRange;
        to.x = c.start.x + off.x, to.z = c.start.z + off.z;
    }
    to.y = std::clamp(to.y, c.floor, c.start.y + kAbove);
    c.pos = to;
    // the head sits around the eyes, where the camera starts: shown once the camera is clear of it
    ShowHead(Len(c.pos - c.start) > kHeadClear);

    // zoom: the wheel, + and -, the white and black buttons (LB and RB), the d-pad
    float fov_step = 0;
    int wheel = g_wheel.exchange(0);
    fov_step -= wheel * 5.0f;
    float rate = 40.0f * dt;
    if (Key(VK_OEM_PLUS) || Key(VK_ADD) || button(4) || (pad.buttons & kUp)) fov_step -= rate;
    if (Key(VK_OEM_MINUS) || Key(VK_SUBTRACT) || button(5) || (pad.buttons & kDown)) fov_step += rate;
    c.fov = std::clamp(c.fov + fov_step, kMinFov, kMaxFov);
#ifdef BREAKDOWN_APP
    for (auto& [at, deg] : Plan().fovs)
        if (at > test_from && at <= test_to) c.fov = std::clamp(deg, kMinFov, kMaxFov);
#endif
    g_fov_now = c.fov;

    // the rest: H or Y hides the help, R or X puts the camera back, Enter, left click or A takes the picture
    static bool h_was = false, r_was = false, shot_was = false;
    bool h = Key('H') || button(3), reset = Key('R') || button(2);
    bool shot = Key(VK_RETURN) || Key(VK_LBUTTON) || Key(VK_F12) || button(0);
#ifdef BREAKDOWN_APP
    for (uint64_t at : Plan().shots)
        if (at > test_from && at <= test_to) shot = true;
#endif
    if (h && !h_was) g_help = !g_help;
    if (reset && !r_was) {
        c.pos = c.start;
        c.yaw = c.start_yaw, c.pitch = c.start_pitch, c.fov = c.start_fov;
    }
    if (shot && !shot_was) TakePicture();
    h_was = h, r_was = reset, shot_was = shot;

    // poses: F or d-pad right the next, G or d-pad left the one before
    constexpr uint16_t kLeft = 4, kRight = 8;
    static bool next_was = false, back_was = false;
    bool next = Key('F') || (pad.buttons & kRight), back = Key('G') || (pad.buttons & kLeft);
    int want = g_pose;
    if (next && !next_was) want = g_pose + 1;
    if (back && !back_was) want = g_pose - 1;
    next_was = next, back_was = back;
#ifdef BREAKDOWN_APP
    for (auto& [at, number] : Plan().poses)
        if (at > test_from && at <= test_to) want = int(number);
#endif
    if (want != g_pose) SetPose(ctx, want);

    WriteMatrix();
#ifdef BREAKDOWN_APP
    if (test && test_to != test_from && test_to % 5 == 0)
        LOGR("photo mode: frame %llu at %.1f %.1f %.1f yaw %.1f pitch %.1f fov %.0f, room %08X %08X", (unsigned long long)test_to,
             c.pos.x, c.pos.y, c.pos.z, c.yaw, c.pitch, c.fov, kernel::R32(SlotBase(g_slot) + 0x110), kernel::R32(SlotBase(g_slot) + 0x114));
#endif
    uint32_t fov_arg = kernel::R32(SlotBase(g_slot) + 0x184);  // the game's own, zoom is the projection's (widescreen.cpp)
    g_calling = true;
    kernel::CallGuest(ctx, kSetCamera, {g_slot, g_matrix, g_good_room, fov_arg});
    // the camera stays inside the level: where the game finds no room for it (slot +0x114, 0x25010: through a wall,
    // under the floor), it goes back to the last place that had one
    uint32_t room = kernel::R32(SlotBase(g_slot) + kSlotMatrix + 0x84);
    if (room == 0) {
        c.pos = g_good;
        WriteMatrix();
        kernel::CallGuest(ctx, kSetCamera, {g_slot, g_matrix, g_good_room, fov_arg});
    } else {
        g_good = c.pos;
        g_good_room = room;
    }
    g_calling = false;
}

}  // namespace

bool PhotoMode() { return g_on; }
bool PhotoHidesHud() { return g_on; }

// widescreen.cpp: the field of view while photo mode is on (degrees across at 4:3), 0 when off
float PhotoFov() { return g_fov_now; }

// keyboard_pad.cpp: the mouse wheel zooms while photo mode is on; true when it took the notches
bool PhotoWheel(int delta) {
    if (!g_on) return false;
    g_wheel += delta / 120;
    return true;
}

// keyboard_pad.cpp, port 1 as it is polled (the controller, before the keyboard is added): photo mode reads it, and
// while photo mode is on (and after, until every button is let go) the game gets an idle controller instead
bool PhotoPad(int port, input::Pad& pad) {
    if (port != 0) return false;
    {
        std::lock_guard l(g_pad_lock);
        g_pad = pad;
    }
    // View + X belongs to photo mode: the game sees neither while they are held together, nor after until both are let
    // go (X is the game's Access; View alone still reaches it, as for View + Menu)
    if (PadCombo(pad)) g_combo_latch = true;
    else if (!(pad.buttons & kBackBit) && pad.analog[2] <= 0x20) g_combo_latch = false;
    if (g_combo_latch) {
        pad.buttons &= uint16_t(~kBackBit);
        pad.analog[2] = 0;
    }
    bool held = (pad.buttons & 0xF0) ||
                std::any_of(std::begin(pad.analog), std::end(pad.analog), [](uint8_t a) { return a > 0x20; });
#ifdef BREAKDOWN_APP
    for (int vk : {int('P'), int(VK_ESCAPE), int(VK_RETURN), int(VK_LBUTTON), int(VK_SPACE), int('E'), int('Q'), int('R'), int('H'),
                   int('F'), int('G')})
        if (GetAsyncKeyState(vk) & 0x8000) held = true;
#endif
    if (g_on || (g_hold && held)) {
        input::Pad idle;
        idle.connected = pad.connected;
#ifdef BREAKDOWN_APP
        // breakdown-recomp patch (j's v0.8.2 play test: "Pressing P to get into photo mode also paused the game at the
        // same time bringing up the pause menu"). This returns before keyboard_pad.cpp marks the keyboard's port
        // connected, so with no controller plugged in the game saw its controller pulled out, paused with its
        // "reconnect the controller" menu, and that menu ended photo mode an eighth of a second later (j's log). The
        // keyboard stays plugged in here too.
        idle.connected = true;
#endif
        pad = idle;
        return true;
    }
    g_hold = false;
    return false;
}

#ifdef BREAKDOWN_APP
// GameInfo::ui (build_tag.cpp): the help, bottom left of the picture, in the F1 menu's look
void DrawPhotoMode() {
    if (!g_on || app::MenuOpen()) return;
    std::string msg;
    {
        std::lock_guard l(g_msg_lock);
        if (NowMs() < g_msg_until) msg = g_msg;
    }
    if (!g_help && msg.empty()) return;
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x, h = io.DisplaySize.y, aspect = app::PictureAspect();
    float pw = aspect > 0 ? std::min(w, h * aspect) : w, ph = aspect > 0 ? pw / aspect : h;
    float left = (w - pw) / 2, bottom = (h + ph) / 2;
    ImFont* font = ImGui::GetFont();
    float em = std::max(12.0f, std::round(ph * 0.022f));
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImU32 red = IM_COL32(196, 30, 38, 255), text = IM_COL32(238, 232, 230, 235),
                muted = IM_COL32(140, 120, 118, 255), bg = IM_COL32(13, 9, 10, 215);
    auto tracked = [&](float x, float y, float size, ImU32 col, const char* s, float gap) {
        for (const char* c = s; *c; c++) {
            dl->AddText(font, size, ImVec2(x, y), col, c, c + 1);
            x += font->CalcTextSizeA(size, 1e9f, 0, c, c + 1).x + gap;
        }
        return x;
    };
    auto hexagon = [&](ImVec2 c, float r, ImU32 col) {
        ImVec2 pts[6];
        for (int i = 0; i < 6; i++) pts[i] = ImVec2(c.x + r * std::cos(i * kPi / 3), c.y + r * std::sin(i * kPi / 3));
        dl->AddConvexPolyFilled(pts, 6, col);
    };
    // the controller's lines, its own icons (j, 2026-12-09: "is it possible to use gamepad icons? or make sure at least
    // it may change based on the type of gamepad connected?"), when it was used last, as the prompts (F1 > Controls >
    // Button prompts and Controller icons; a test run: "button_prompts 2", "controller_icons N")
    bool pad = !PromptsForKeyboard();
    int style = ControllerIconStyle();
    struct Line {
        const char* keys;
        const char* what;
    };
    std::string pose = std::string("Pose: ") + kPoses[g_pose].name;
    const Line kKeys[] = {{"MOUSE", "Look"},      {"W A S D", "Move"},       {"SPACE  CTRL", "Up and down"},
                          {"SHIFT  ALT", "Faster, slower"}, {"WHEEL", "Zoom"}, {"F  G", pose.c_str()},
                          {"ENTER  CLICK", "Take picture"}, {"H", "Hide this"}, {"R", "Reset camera"},
                          {"P  ESC", "Back to the game"}};
    const Line kPad[] = {{"R STICK", "Look"},     {"L STICK", "Move"},          {"RT  LT", "Up and down"},
                         {"L3", "Faster"},        {"LB  RB", "Zoom"},           {"D-PAD L  R", pose.c_str()},
                         {"A", "Take picture"},   {"Y", "Hide this"},           {"X", "Reset camera"},
                         {"B", "Back to the game"}};
    // the same lines' buttons as icons: the right and left sticks (18, 17), RT LT, L3, LB RB (White 5, Black 4),
    // d-pad left and right, A, Y, X, B
    const int kPadIcons[10][2] = {{18, -1}, {17, -1}, {7, 6}, {10, -1}, {5, 4}, {14, 15}, {0, -1}, {3, -1}, {2, -1}, {1, -1}};
    const Line* lines = pad ? kPad : kKeys;
    const int count = 10;
    float line_h = em * (pad ? 1.7f : 1.45f), key_w = em * (pad ? 4.2f : 7.2f), pad_x = em * 1.1f, pad_y = em * 0.9f;
    float title = em * 1.1f;
    float box_w = em * 18.0f;
    float box_h = pad_y * 2 + title * 1.6f + (g_help ? count * line_h : 0) + (msg.empty() ? 0 : line_h * 1.2f);
    float x0 = std::floor(left + ph * 0.03f), y0 = std::floor(bottom - ph * 0.03f - box_h);
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + box_w, y0 + box_h), bg, em * 0.3f);
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + em * 0.18f, y0 + box_h), red);  // the red edge
    float x = x0 + pad_x, y = y0 + pad_y;
    hexagon(ImVec2(x + title * 0.35f, y + title * 0.55f), title * 0.36f, red);
    tracked(x + title * 1.0f, y, title, text, "PHOTO MODE", title * 0.22f);
    char fov[32];
    std::snprintf(fov, sizeof(fov), "%.0f\xC2\xB0", g_cam.fov);
    float fw = font->CalcTextSizeA(em, 1e9f, 0, fov).x;
    dl->AddText(font, em, ImVec2(x0 + box_w - pad_x - fw, y + (title - em) * 0.5f), muted, fov);
    y += title * 1.6f;
    if (g_help) {
        for (int i = 0; i < count; i++) {
            if (pad) {
                float w = em * 1.4f, ix = x + w / 2, cy = y + em * 0.42f;
                for (int b : kPadIcons[i]) {
                    if (b < 0) continue;
                    DrawMenuIcon(dl, std::string(), b, style, ix, cy, w);
                    ix += w + em * 0.2f;
                }
            } else {
                tracked(x, y, em * 0.82f, red, lines[i].keys, em * 0.08f);
            }
            dl->AddText(font, em, ImVec2(x + key_w, y - em * 0.08f), text, lines[i].what);
            y += line_h;
        }
    }
    if (!msg.empty()) dl->AddText(font, em, ImVec2(x, y + line_h * 0.2f), muted, msg.c_str());

    // the camera button (j, 2026-12-09: "add a photo icon button to take the picture", then "remove the click
    // text under the camera icon"), bottom right: a click or a tap on it takes the picture, as a left click anywhere,
    // Enter or the controller's A do, and it lights up red as each picture is taken
    if (g_help) {
        float r = std::round(em * 2.0f);  // the hexagon's corners; it stands 1.73 r high
        float cx = std::floor(left + pw - ph * 0.03f - em * 0.9f - r);
        float cy = std::floor(bottom - ph * 0.03f - em * 0.9f - r * 0.866f);
        bool lit = NowMs() - g_shot_at.load() < 250 || g_shot_frames > 0;
        if (g_shot_frames > 0) g_shot_frames--;
        float u = lit ? r * 0.92f : r;
        ImVec2 pts[6];
        for (int i = 0; i < 6; i++) pts[i] = ImVec2(cx + u * std::cos(i * kPi / 3), cy + u * std::sin(i * kPi / 3));
        dl->AddConvexPolyFilled(pts, 6, lit ? red : bg);
        dl->AddPolyline(pts, 6, red, ImDrawFlags_Closed, std::max(2.0f, std::round(em * 0.14f)));
        // a camera: body, the bump on top, the lens as a ring and the flash
        ImU32 ink = lit ? IM_COL32(13, 9, 10, 255) : text, hole = lit ? red : bg;
        dl->AddRectFilled(ImVec2(cx - u * 0.2f, cy - u * 0.4f), ImVec2(cx + u * 0.2f, cy - u * 0.2f), ink, u * 0.06f);
        dl->AddRectFilled(ImVec2(cx - u * 0.52f, cy - u * 0.27f), ImVec2(cx + u * 0.52f, cy + u * 0.36f), ink, u * 0.1f);
        dl->AddCircleFilled(ImVec2(cx, cy + u * 0.05f), u * 0.24f, hole, 32);
        dl->AddCircleFilled(ImVec2(cx, cy + u * 0.05f), u * 0.13f, ink, 32);
        dl->AddCircleFilled(ImVec2(cx + u * 0.37f, cy - u * 0.15f), u * 0.05f, hole, 12);
    }
}
#else
void DrawPhotoMode() {}
#endif

}  // namespace breakdown

// (task): the render, each camera slot through 0x21F90; photo mode moves its camera first
X86_EXTERN_FUNC(__imp__sub_000222C0);
X86_FUNC(sub_000222C0) {
    breakdown::Frame(ctx);
    __imp__sub_000222C0(ctx, base);
    breakdown::CameraComfortAfterRender(ctx);  // breakdown-recomp patch: camera_comfort.cpp, the game's camera back
}

// a slot's camera (slot, matrix, room, field of view): noted outside photo mode; while it is on, anyone else's call
// for its slot gets photo mode's matrix
X86_EXTERN_FUNC(__imp__sub_00021D80);
X86_FUNC(sub_00021D80) {
    using namespace breakdown;
    uint32_t slot = kernel::R32(ctx.esp + 4);
    CameraComfortSlotSet(slot);  // breakdown-recomp patch: camera_comfort.cpp
    if (!g_on) {
        if (slot < 4) {
            g_game_slot = slot;
            g_room = kernel::R32(ctx.esp + 12);
        }
#ifdef BREAKDOWN_APP
        static const bool dump = app::Testing() && app::TestOption("photo_dump") == "1";
        static uint64_t dumped = 0;
        if (dump && app::TestFrames() != dumped && app::TestFrames() % 10 == 0) {
            dumped = app::TestFrames();
            uint32_t m = kernel::R32(ctx.esp + 8);
            V3 a = Row(m), b = Row(m + 0x10), c = Row(m + 0x20), d = Row(m + 0x30);
            LOGR("photo dump: frame %llu slot %u rows %.2f %.2f %.2f | %.2f %.2f %.2f | %.2f %.2f %.2f | pos %.1f %.1f %.1f",
                 (unsigned long long)dumped, slot, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z, d.x, d.y, d.z);
        }
#endif
        __imp__sub_00021D80(ctx, base);
        return;
    }
    if (g_calling || slot != g_slot || !g_matrix) {
        __imp__sub_00021D80(ctx, base);
        return;
    }
    uint32_t m = kernel::R32(ctx.esp + 8);
    kernel::W32(ctx.esp + 8, g_matrix);
    __imp__sub_00021D80(ctx, base);
    kernel::W32(ctx.esp + 8, m);
}
