// True widescreen (Hor+). Breakdown draws a 4:3 picture whatever the console reports (harness: the same frames told a
// 4:3 and a 16:9 TV). Its camera's projection lives at 0x4355B0. The setters (0x191DC0 field of view and aspect,
// 0x191E00 horizontal field of view, 0x191E70 off centre, 0x191EC0 a given matrix) fill it and then reach 0x191BF0
// (through 0x191D30, the viewport, or after 0x191930, the offset projections), which sets it on the device and
// inverts it into the culling frustum (0x18BD20); 0x18D730 sets it again for each 3D pass. Those three widen it in
// place first:
// scaling the clip x column by 1 / WideView shows more at the sides with nothing stretched once the frame is shown
// in the display's shape, and the game culls with the same wider frustum. The renderer squeezes flat draws (HUD,
// menus) back to 4:3 in the middle (gpu/widescreen.h), except the HUD's corner pieces, kept to the display's edges
// (below).
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "gpu/widescreen.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

namespace breakdown {

// breakdown-recomp patch (overnight audit, 2026-12-06; j's wishlist and players' feedback, FOV at 32:9): F1 > Display
// > Field of view. The game's view is 65 degrees across at 4:3 (the angle it gives its own view test, 0x24880); the
// setting is that angle, 65 the game's own, up to 110. It widens the view both ways (clip x and y columns, on top of
// the widescreen's x) in every 3D view: walking, cutscenes, the bed, the ending. It first applied only while the
// hero walked (cutscenes kept the game's framing); j tested it in cutscenes with a toggle (opening, park2, the ending
// and the credits at 65, 90 and 110, nothing broke) and asked for the slider alone (2026-12-07). A change of the
// setting eases in over a quarter of a second. Every culling test the widescreen widens (the projection's own
// frustum, the camera objects' 0x18B080, the game's view test 0x24880) is widened by the same amount, so nothing at
// the wider edges is left out. settings.toml: field_of_view (0 or 65: the game's).
uint32_t g_field_of_view = 0;
float PhotoFov();  // photo_mode.cpp: its field of view while on, 0 off
int HeroViewMode();  // mouse_look.cpp: the hero's view mode, 2 an animation's own view (eating, the phone, ladders)
bool CameraComfortAttack();  // camera_comfort.cpp: that view mode 2 was started by a punch or kick
// F1 > Display > Game's view in close-ups (j, 2026-12-20): on, view mode 2 goes back to 65 except for attacks; off,
// the field of view setting holds there too. settings.toml: fov_close_ups
bool g_fov_close_ups = true;
bool PhotoHidesHud();
float IronSightsZoom();  // iron_sights.cpp (test): the field of view times this while aimed

namespace {

constexpr float kGameFov = 65.0f;
constexpr float kDeg = 3.14159265f / 180;

// how many times wider (tan of the half angle) the view is than the game's, both ways; eased toward the target
float FovFactor() {
    static float current = 1;
    static auto last = std::chrono::steady_clock::now();
    float want = 1;
    if (float photo = PhotoFov(); photo > 0) {
        want = std::tan(photo * 0.5f * kDeg) / std::tan(kGameFov * 0.5f * kDeg);  // photo mode's zoom (photo_mode.cpp)
    } else if (g_field_of_view > kGameFov + 0.5f &&
               (!g_fov_close_ups || HeroViewMode() != 2 || CameraComfortAttack())) {
        // breakdown-recomp patch (j, 2026-12-14): not in the hero's own close-up animations (view mode 2: eating and
        // drinking, picking up the phone, climbing off a ladder). They look from his head bone with his hands a few
        // inches away, framed for 65 degrees: wider, the open ends of the first-person arms and the hands' cut
        // insides came into view (a player's video, a wide field of view).
        float fov = std::min(float(g_field_of_view), 110.0f);
        want = std::tan(fov * 0.5f * kDeg) / std::tan(kGameFov * 0.5f * kDeg);
    }
    static float logged_want = 1;
    static int logs = 0;
    if (want != logged_want && logs < 200) {  // the field of view's target, for test runs and j's logs
        logs++;
        LOGR("fov: target x%.3f (view mode %d%s)", want, HeroViewMode(), CameraComfortAttack() ? ", an attack" : "");
    }
    logged_want = want;
    auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - last).count();
    last = now;
    if (current != want) {
        float step = std::max(dt, 0.0f) * 4.0f * std::max(want, current);  // a quarter of a second for the whole way
        current = current < want ? std::min(want, current + step) : std::max(want, current - step);
    }
    return current * IronSightsZoom();
}

constexpr uint32_t kProjection = 0x4355B0;

std::mutex g_lock;
float g_in[16], g_out[16], g_k = 1, g_f = 1;  // the game's last matrix, what it became, by how much (across, both ways)
bool g_have = false;

void Read(float m[16]) {
    for (int i = 0; i < 16; i++) m[i] = std::bit_cast<float>(kernel::R32(kProjection + uint32_t(i) * 4));
}
void Write(const float m[16]) {
    for (int i = 0; i < 16; i++) kernel::W32(kProjection + uint32_t(i) * 4, std::bit_cast<uint32_t>(m[i]));
}

void Widen() {
    float k = app::WideView();
    std::lock_guard lock(g_lock);
    float f = FovFactor();
    float m[16];
    Read(m);
    if (g_have && std::memcmp(m, g_out, sizeof(m)) == 0) {
        if (k == g_k && f == g_f) return;   // already widened by this much
        std::memcpy(m, g_in, sizeof(m));    // the setting changed: start again from the game's
    }
    if (m[11] == 0) return;                 // orthographic: flat draws, the renderer's (row major, _24)
    std::memcpy(g_in, m, sizeof(m));
    for (int r = 0; r < 4; r++) {
        m[r * 4] /= k * f;
        m[r * 4 + 1] /= f;
    }
    std::memcpy(g_out, m, sizeof(m));
    bool changed = k != g_k || f != g_f;
    g_k = k;
    g_f = f;
    g_have = true;
    if (k != 1 || f != 1 || changed) Write(m);
    static int logged = 0;
    if (logged++ < 4) LOGR("breakdown: camera x scale %.4f -> %.4f (view %.3f times 4:3)", g_in[0], m[0], k);
}

}  // namespace

// Widen, logging (the first few times) when it found the projection still 4:3
void WidenLogged(const char* where) {
    float before = std::bit_cast<float>(kernel::R32(kProjection));
    Widen();
    float after = std::bit_cast<float>(kernel::R32(kProjection));
    static int logged = 0;
    if (after != before && logged++ < 6) LOGR("breakdown: projection widened at the %s (%.4f -> %.4f)", where, before, after);
}

}  // namespace breakdown

X86_EXTERN_FUNC(__imp__sub_00191D30);
X86_FUNC(sub_00191D30) {
    breakdown::Widen();
    __imp__sub_00191D30(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00191930);
X86_FUNC(sub_00191930) {
    breakdown::Widen();
    __imp__sub_00191930(ctx, base);
}

// breakdown-recomp patch (j, 2026-11-17, marks 224221/224223, 224225/224226, 224232/224234: a doorway at the wide
// edge shows black, the room behind it and its door left out, until it comes into the 4:3 middle). The view
// setters 0x191B30 and 0x191B90 multiply the view (0x435670) by the projection into the view-projections 0x435370
// and 0x435410 (0x435630, the projection scaled) that later culling reads; when the projection had just been set
// again by the game and not yet widened (Widen runs at 0x191D30, 0x191930 and 0x18D730), those products were 4:3.
// The projection is widened here first too.
X86_EXTERN_FUNC(__imp__sub_00191B30);
X86_FUNC(sub_00191B30) {
    breakdown::WidenLogged("view setter 0x191B30");
    __imp__sub_00191B30(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00191B90);
X86_FUNC(sub_00191B90) {
    breakdown::WidenLogged("view setter 0x191B90");
    __imp__sub_00191B90(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0018D730);
X86_FUNC(sub_0018D730) {
    breakdown::Widen();
    __imp__sub_0018D730(ctx, base);
}

// breakdown-recomp patch (j, 2026-11-13/16: in 16:9 the sides stay black until they come into the 4:3 middle). The
// camera objects keep projections of their own (0x187C20, 0x187C70: off centre and field of view) and build their
// culling frustum from them with 0x18B080 (thiscall, the matrix as its argument: inverted, the clip cube's corners
// taken through it), which the rooms and the objects in them are tested against. That projection is the game's 4:3
// one, so a room seen only at the wide sides was culled: j's captures 232705 (a corridor through a doorway at the
// right edge, black) and 232707 (the same corridor in the middle, drawn: 11 more textures). The frustum is built
// from a copy of the matrix widened as Widen does. A matrix already widened only culls a little less.
X86_EXTERN_FUNC(__imp__sub_0018B080);
X86_FUNC(sub_0018B080) {
    float k = app::WideView(), f = breakdown::g_f;  // f: the field of view's factor Widen last used
    uint32_t arg = ctx.esp + 4, m = kernel::R32(arg);
    static uint32_t copy = 0;
    if ((k > 1.001f || f > 1.001f) && m && mem::IsCommitted(m) && mem::IsCommitted(m + 63) &&
        std::bit_cast<float>(kernel::R32(m + 11 * 4)) != 0) {  // perspective only (row major _24)
        if (!copy) copy = mem::AllocSystem(64);
        for (uint32_t i = 0; i < 16; i++) {
            float v = std::bit_cast<float>(kernel::R32(m + i * 4));
            if (i % 4 == 0) v /= k * f;  // the clip x column, as Widen
            if (i % 4 == 1) v /= f;      // and y for the field of view
            kernel::W32(copy + i * 4, std::bit_cast<uint32_t>(v));
        }
        static uint32_t seen[8];  // each caller once
        uint32_t caller = kernel::R32(ctx.esp);
        for (uint32_t& c : seen) {
            if (c == caller) break;
            if (!c) {
                c = caller;
                LOGR("breakdown: camera frustum widened by %.3f (from %08X)", k, caller);
                break;
            }
        }
        kernel::W32(arg, copy);
        __imp__sub_0018B080(ctx, base);
        kernel::W32(arg, m);
        return;
    }
    __imp__sub_0018B080(ctx, base);
}

// HUD at the screen edges. In true widescreen the renderer squeezes every flat draw back into the 4:3 frame in the
// middle, which suits menus, subtitles and prompts but leaves the corner HUD inset from the display's edges. The
// game's HUD is its own 2D display (0x3EA470, made by 0x1290D0, drawn each frame by the 2D manager task's callback
// 0x128FD0): a list of groups (+0x38 first, +0x10 next; +0x08 first entry, +0x0C end, +0x40 shown), each a run of
// tagged entries: 'TEXT' sprites (0x50 bytes, drawn by 0x192A90), 'GTEX' (0x80, 0x138550) and 'BRDR' boxes (0x30,
// 0x138340), all with their x in 640 x 448 frame pixels first. The health bar, its gauges and the like are groups
// there; subtitles, menus and pause screens draw elsewhere. Each group that lies wholly in the frame's left or right
// third is moved gpu::wide::kAnchorShift frame widths out for the draw (and put back after), which the renderer reads
// as "keep to this edge": it lands as far from the display's edge as it was from the frame's. The gauges' tick
// marks are drawn apart by their tasks' callbacks (0x129FC0 life, 0x12A7C0 the second gauge, 0x1295A0 the life
// effect) from copies of those sprites, so sprites drawn inside those take the same rule one by one.
namespace breakdown {

// settings.toml: hud_edges; on by default, only acts in true widescreen
bool g_hud_edges = true;

// breakdown-recomp patch (j, 2026-11-26: "Is there a way to remove the black bars on top and bottom of the screen?
// ... make it an option"): the game draws a 640 x 448 picture into its 640 x 480 frame from line 16 (its 2D camera
// and viewport), leaving 16 black lines above and below, as the Xbox showed them. F1 > Display > Black bars "Hidden"
// leaves those lines off and lets the picture fill the screen's height; the renderer and the true widescreen view
// adjust with it (app::FrameCrop), so nothing is stretched. settings.toml: hide_black_bars, off by default.
bool g_hide_black_bars = false;
float FrameCrop() { return g_hide_black_bars ? 16.0f / 480.0f : 0.0f; }
void PromptGroupsBegin(uint32_t display);  // src/game/prompt_icons.cpp
void PromptGroupsEnd();

namespace {

constexpr float kFrame = 640;                                  // the 2D camera's width (0x129240)
constexpr float kShift = gpu::wide::kAnchorShift * kFrame;     // what the renderer reads as kept to an edge
constexpr uint32_t kTagText = 0x54455854, kTagGtex = 0x47544558, kTagBrdr = 0x42524452;

float Fl(uint32_t a) { return std::bit_cast<float>(kernel::R32(a)); }

bool Active() {
#if !defined(BREAKDOWN_APP)
    static const bool off = std::getenv("BD_HUD_CENTRED") != nullptr;  // harness: the old look
    if (off) return false;
#endif
    return g_hud_edges && app::WideView() > 1.001f;
}

// a sprite's x extent: centre x + half width times the pivot's x (0x225580: 1 for anchors 0-2, 0 for 3-5, -1 for 6-8)
void SpriteExtent(uint32_t s, float& lo, float& hi) {
    float half = 0.5f * Fl(s + 0x18) * Fl(s + 0x20);
    uint32_t anchor = kernel::R32(s + 0x2C);
    float pivot = anchor < 3 ? 1.0f : anchor < 6 ? 0.0f : anchor < 9 ? -1.0f : 1.0f;
    float centre = Fl(s) + half * pivot;
    lo = std::min(lo, centre - std::abs(half));
    hi = std::max(hi, centre + std::abs(half));
}

// -1 left, 1 right, 0 middle
// breakdown-recomp patch (j, 2026-11-24, marks 203926 to 203933: the health bar "looks off"): with the hero's powers
// raised (the cheat's level 8) the life and arm energy gauges grow past the left third (the life bar is a 2 texel
// sprite stretched 320 times from x 44, its right texel clear, so it spans 44..684 though it shows to 364), so their
// group was squeezed into the middle while the tick marks in the left third stayed at the edge, and the bars came
// apart from their frame. A group that starts near the frame's edge (8 to 80 frame pixels in) and is not centred
// (full-width overlays start at 0, centred lines sit as far from both sides) keeps to that edge too.
int Side(float lo, float hi) {
    if (!(lo <= hi)) return 0;
    if (hi <= kFrame / 3) return -1;
    if (lo >= kFrame * 2 / 3) return 1;
    bool centred = std::abs(lo - (kFrame - hi)) <= 24;
    if (!centred && lo > 8 && lo <= kFrame / 8) return -1;
    if (!centred && hi < kFrame - 8 && hi >= kFrame * 7 / 8) return 1;
    return 0;
}
int g_gauge_side = 2;  // inside a gauge's draw: the side its first tick mark took (2: none yet)

template <typename F>
void ForEachEntry(uint32_t group, F f) {
    uint32_t end = kernel::R32(group + 0x0C);
    for (uint32_t e = kernel::R32(group + 0x08), n = 0; e && e < end && n < 4096; n++) {
        uint32_t tag = kernel::R32(e);
        f(tag, e + 4);
        e += 4 + (tag == kTagText ? 0x50 : tag == kTagGtex ? 0x80 : tag == kTagBrdr ? 0x30 : 0);
    }
}

struct Moved {
    uint32_t addr, bits;
};
std::vector<Moved> g_moved;  // x fields moved for this draw, to put back exactly
int g_task_depth = 0;        // inside a gauge task's own draw

void Move(uint32_t addr, int side) {
    uint32_t bits = kernel::R32(addr);
    g_moved.push_back({addr, bits});
    kernel::W32(addr, std::bit_cast<uint32_t>(std::bit_cast<float>(bits) + side * kShift));
}
void PutBack(size_t from) {
    while (g_moved.size() > from) {
        kernel::W32(g_moved.back().addr, g_moved.back().bits);
        g_moved.pop_back();
    }
}

void MoveGroups(uint32_t display) {
    uint32_t n = 0;
    for (uint32_t g = kernel::R32(display + 0x38); g && n < 1024; g = kernel::R32(g + 0x10), n++) {
        if (!kernel::R32(g + 0x40)) continue;
        float lo = 1e9f, hi = -1e9f;
        ForEachEntry(g, [&](uint32_t tag, uint32_t p) {
            if (tag == kTagText || tag == kTagGtex) SpriteExtent(p, lo, hi);
            else if (tag == kTagBrdr) {
                lo = std::min(lo, Fl(p));
                hi = std::max(hi, Fl(p) + float(kernel::R16(p + 0x0C)));
            }
        });
        int side = Side(lo, hi);
        if (!side) continue;
        ForEachEntry(g, [&](uint32_t tag, uint32_t p) {
            if (tag == kTagText || tag == kTagGtex || tag == kTagBrdr) Move(p, side);
        });
        static int logged = 0, by_edge = 0;
        if (logged++ < 8) LOGR("breakdown: HUD group %08X x %.0f..%.0f kept to the %s edge", g, lo, hi, side < 0 ? "left" : "right");
        if (hi > kFrame / 3 && lo < kFrame * 2 / 3 && by_edge++ < 8)
            LOGR("breakdown: HUD group %08X x %.0f..%.0f kept to the %s edge (it starts there)", g, lo, hi, side < 0 ? "left" : "right");
    }
}

}  // namespace
}  // namespace breakdown

// (task): the 2D manager's draw, every group of the HUD display
X86_EXTERN_FUNC(__imp__sub_00128FD0);
X86_FUNC(sub_00128FD0) {
    if (breakdown::PhotoHidesHud()) {  // breakdown-recomp patch: photo mode shows the picture alone (photo_mode.cpp)
        ctx.esp += 4;                   // its ret: the return address only, the caller pops the display
        return;
    }
    uint32_t display = kernel::R32(ctx.esp + 4);
    breakdown::PromptGroupsBegin(display);  // the button prompts' key caps (prompt_icons.cpp)
    if (!breakdown::Active()) {
        __imp__sub_00128FD0(ctx, base);
        breakdown::PromptGroupsEnd();
        return;
    }
    size_t mark = breakdown::g_moved.size();
    breakdown::MoveGroups(display);
    __imp__sub_00128FD0(ctx, base);
    breakdown::PutBack(mark);
    breakdown::PromptGroupsEnd();
}

// (task): the gauges' own draws of their tick marks
// The ticks are copies of the gauge's first sprite stepped to the right (0x129FC0: [task+0x58] through 0x128C60), so
// the first one drawn is at the gauge's left end: the side it takes holds for the rest of that gauge's draw (a long
// gauge's far ticks would otherwise land in the middle third and be squeezed away from the rest).
#define BREAKDOWN_GAUGE_DRAW(addr)                         \
    X86_EXTERN_FUNC(__imp__sub_##addr);                    \
    X86_FUNC(sub_##addr) {                                 \
        if (breakdown::PhotoHidesHud()) {                  \
            ctx.esp += 4;                                  \
            return;                                        \
        }                                                  \
        int side = breakdown::g_gauge_side;                \
        breakdown::g_gauge_side = 2;                       \
        breakdown::g_task_depth++;                         \
        __imp__sub_##addr(ctx, base);                      \
        breakdown::g_task_depth--;                         \
        breakdown::g_gauge_side = side;                    \
    }
BREAKDOWN_GAUGE_DRAW(00129FC0)
BREAKDOWN_GAUGE_DRAW(0012A7C0)
BREAKDOWN_GAUGE_DRAW(001295A0)

// (sprite): one 'TEXT' sprite; inside a gauge's draw, kept to an edge by its own place
X86_EXTERN_FUNC(__imp__sub_00192A90);
X86_FUNC(sub_00192A90) {
    if (!breakdown::g_task_depth || !breakdown::Active()) return __imp__sub_00192A90(ctx, base);
    uint32_t s = kernel::R32(ctx.esp + 4);
    float lo = 1e9f, hi = -1e9f;
    breakdown::SpriteExtent(s, lo, hi);
    int side = breakdown::g_gauge_side != 2 ? breakdown::g_gauge_side : (breakdown::g_gauge_side = breakdown::Side(lo, hi));
    size_t mark = breakdown::g_moved.size();
    if (side) breakdown::Move(s, side);
    __imp__sub_00192A90(ctx, base);
    breakdown::PutBack(mark);
}

// breakdown-recomp patch (j, 2026-11-17 to 11-20: rooms seen through doorways and windows, and the wall cameras, at
// the 16:9 edges were left out until they came into the 4:3 middle). The game keeps its own view test apart from
// the renderer's: 0x24880 (camera matrix, 65 degrees, 4/3, 2000) turns the field of view into the half angles of
// four planes (0x2A8DB8 across, from the field of view; 0x2A8DBC up and down, from it over the aspect), and
// 0x24900 / 0x24950 test spheres against them: each room behind a portal (0x24BD0 through 0x24B50), objects, and
// what the AI counts as on screen. Reproduced with tests/wide_doorway.txt (j's GAME03 save: the room through the
// glass on the left goes black around frame 2340). The angle across is widened as the projection is
// (tan(half) times WideView); the aspect is changed with it so the angle up and down stays the game's.
X86_EXTERN_FUNC(__imp__sub_00024880);
X86_FUNC(sub_00024880) {
    float k = app::WideView(), f = breakdown::g_f;  // f: the field of view's factor (both ways), as Widen last set
    uint32_t pf = ctx.esp + 8, pa = ctx.esp + 12;  // after the return address: matrix, field of view, aspect, far
    uint32_t f0 = kernel::R32(pf), a0 = kernel::R32(pa);
    float fov = std::bit_cast<float>(f0), aspect = std::bit_cast<float>(a0);
    if ((k > 1.001f || f > 1.001f) && fov > 1 && fov < 170 && aspect > 0.1f) {
        constexpr float kRad = 3.14159265f / 180;
        float wide = 2 * std::atan(k * f * std::tan(fov * 0.5f * kRad)) / kRad;
        // the angle up and down is the field of view over the aspect (the game's); widened by f as the projection
        float up = fov / aspect, up_wide = 2 * std::atan(f * std::tan(up * 0.5f * kRad)) / kRad;
        kernel::W32(pf, std::bit_cast<uint32_t>(wide));
        kernel::W32(pa, std::bit_cast<uint32_t>(wide / up_wide));
        static int logged = 0;
        if (logged++ < 2) LOGR("breakdown: the game's view test widened from %.1f to %.1f degrees across", fov, wide);
    }
    __imp__sub_00024880(ctx, base);
    kernel::W32(pf, f0);
    kernel::W32(pa, a0);
}
