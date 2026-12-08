// Speedrun timer (j, 2026-12-08): an on-screen timer, off by default (F1 > Game > Speedrun timer), with a split as
// each area of the story is reached, the time without loads, and the best times kept beside the settings.
//
// What it follows in the game:
// - The start: New Game's opening credits movie ("opening_credit", through 0x11B30 in intro_skip.cpp), which plays
//   as soon as a difficulty is chosen. 0x2BFC0 (New Game's area load, level_select.cpp) starts it too if that movie
//   was not seen.
// - Splits: 0x2DD50 (obj, "area/<name>", mode, kind, ...) starts every area load: mode 3 the area, mode 4 one of
//   its blocks ("area/bettou_A"). A doorway's load (from 0x2DF04, kind 0; hon_under into bettou in a test) of a
//   later area in story order (the table at 0x2439D8, as the level select lists them) ends the area before. New
//   Game's own load (kind 1, through 0x2DF10) and the title task's early load of hon_under while the credits play
//   (kind 2) are not splits; a restart after a game over reloads the same area.
// - The end: the ending movie (ED_01, ED_02 or ED_02E), which the title task starts through 0x11D30 after the last
//   fight (0x1C736: ED_01 or ED_02 by the story's state at 0x29F694 +0x68).
// - Loads: the game pauses itself while it loads ("SYSTEM PAUSE", state at 0x29F6E0 = 2) for reasons kept as bits at
//   0x29F6F0: 1 an area or block load (the loader 0x2C3D0 family; NOW LOADING shows when 0x29F704 is set), 4 an event
//   pack. 0x21AE0 (bits) adds reasons and starts the pause, 0x21B60 (bits) takes them away and ends it when none are
//   left. Time with either bit set is the load time "Without loads" leaves out. Movies pause the game too, without a
//   reason bit: they count, as cutscenes do.
//
// A run with a cheat on (F1 > Game > Cheats) or started by the level select is shown, but its times are not kept as
// bests: a level select start is practice, and cheats are not a real run.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

#ifdef BREAKDOWN_APP
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {

// settings.toml
bool g_speedrun_timer = false;     // speedrun_timer: shown (and timing); off by default
uint32_t g_speedrun_timing = 0;    // speedrun_timing: 0 without loads, 1 real time
bool g_speedrun_splits = true;     // speedrun_splits: the list of areas under the timer

extern bool g_infinite_health;  // cheats.cpp
extern bool g_no_clip;
extern bool g_all_key_items;
extern bool g_unlimited_ammo;
extern bool g_infinite_energy;
extern std::string g_start_area;  // level_select.cpp

namespace {

using Clock = std::chrono::steady_clock;

// the story's areas in order (the table at 0x2439D8), one split each; the last ends at the ending movie
constexpr std::array<const char*, 22> kAreas = {"opening", "hon_under", "bettou",  "hon_hon", "plant",   "labo1",
                                                "labo2",   "shaft",     "kyodo1",  "gesui",   "tunnel2", "park",
                                                "hill",    "silo",      "future",  "future2", "park2",   "hill2",
                                                "silo2",   "axis",      "park3",   "ending"};
constexpr int kCount = int(kAreas.size());
constexpr uint32_t kPauseReasons = 0x29F6F0;
constexpr uint32_t kLoadReasons = 1 | 4;

int AreaIndex(const std::string& name) {
    for (int i = 0; i < kCount; i++)
        if (name == kAreas[i]) return i;
    return -1;
}

enum class State { Idle, Running, Finished, Stopped };

struct Run {
    State state = State::Idle;
    Clock::time_point start{};
    Clock::time_point end{};           // Finished or Stopped: the moment it ended
    double loads = 0;                  // seconds of loading so far (ended loads)
    bool loading = false;              // a load is going on now
    Clock::time_point load_start{};
    int first = 0;                     // the area the run began in (0 unless a level select start)
    int current = 0;                   // the area being played
    std::array<double, kCount> real{};  // split times, real time, seconds from the start (0: not reached)
    std::array<double, kCount> loadless{};
    bool cheats = false;               // a cheat was on at some point
    bool practice = false;             // started by the level select
};

// the best times, per timing: the personal best's splits (cumulative) and the best time of each area alone
struct Bests {
    std::array<double, kCount> pb{};    // 0: none
    std::array<double, kCount> best{};  // 0: none
    double Total() const { return pb[kCount - 1]; }
};

std::mutex g_lock;
Run g_run;
Bests g_bests[2];  // [0] without loads, [1] real time
bool g_bests_loaded = false;

bool Cheating() { return g_infinite_health || g_no_clip || g_all_key_items || g_unlimited_ammo || g_infinite_energy; }

double Seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }

// the run's times now (or at its end): real and without loads
void Times(const Run& r, Clock::time_point now, double& real, double& loadless) {
    if (r.state == State::Idle) {
        real = loadless = 0;
        return;
    }
    Clock::time_point at = r.state == State::Running ? now : r.end;
    real = Seconds(at - r.start);
    double loads = r.loads;
    if (r.loading && r.state == State::Running) loads += Seconds(now - r.load_start);
    loadless = std::max(0.0, real - loads);
}

// speedrun-times.txt beside the settings: one line per time, "<timing> <pb|best> <area> <seconds>"
std::filesystem::path BestsFile() {
#ifdef BREAKDOWN_APP
    return app::Paths().settings / "speedrun-times.txt";
#else
    return "speedrun-times.txt";
#endif
}

void LoadBests() {
    if (g_bests_loaded) return;
    g_bests_loaded = true;
#ifdef BREAKDOWN_APP
    if (app::Testing()) return;  // a test run keeps nothing
#endif
    std::ifstream f(BestsFile());
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string timing, kind, area;
        double s = 0;
        if (!(in >> timing >> kind >> area >> s) || s <= 0) continue;
        int t = timing == "without_loads" ? 0 : timing == "real_time" ? 1 : -1;
        int i = AreaIndex(area);
        if (t < 0 || i < 0) continue;
        if (kind == "pb") g_bests[t].pb[i] = s;
        else if (kind == "best") g_bests[t].best[i] = s;
    }
}

void SaveBests() {
#ifdef BREAKDOWN_APP
    if (app::Testing()) return;
#endif
    std::ofstream f(BestsFile(), std::ios::trunc);
    if (!f) {
        LOGR("speedrun: could not write %s", BestsFile().string().c_str());
        return;
    }
    f << "# Breakdown speedrun times (F1 > Game > Speedrun timer): timing, pb (the personal best's split, from the\n"
         "# start) or best (the area alone), area, seconds. Delete this file to start again.\n";
    static const char* const kTimings[] = {"without_loads", "real_time"};
    char buf[96];
    for (int t = 0; t < 2; t++)
        for (int i = 0; i < kCount; i++) {
            if (g_bests[t].pb[i] > 0) {
                std::snprintf(buf, sizeof buf, "%s pb %s %.3f\n", kTimings[t], kAreas[i], g_bests[t].pb[i]);
                f << buf;
            }
            if (g_bests[t].best[i] > 0) {
                std::snprintf(buf, sizeof buf, "%s best %s %.3f\n", kTimings[t], kAreas[i], g_bests[t].best[i]);
                f << buf;
            }
        }
}

// the run's splits for a timing
const std::array<double, kCount>& Splits(const Run& r, int timing) { return timing == 0 ? r.loadless : r.real; }

bool Counts(const Run& r) { return !r.cheats && !r.practice; }

// area i is done at the times given: its split, and its time alone a best when it is the best yet
void Split(Run& r, int i, double real, double loadless) {
    r.real[i] = real;
    r.loadless[i] = loadless;
    // an area's time alone counts without cheats; in level select practice not for the first area, which began at
    // its entrance and not at the doorway from the area before
    if (r.cheats || (r.practice && i == r.first)) return;
    bool saved = false;
    for (int t = 0; t < 2; t++) {
        const auto& s = Splits(r, t);
        if (i > r.first && s[i - 1] <= 0) continue;  // the area before has no time (skipped)
        double alone = s[i] - (i > r.first ? s[i - 1] : 0);
        if (alone > 0 && (g_bests[t].best[i] <= 0 || alone < g_bests[t].best[i])) {
            g_bests[t].best[i] = alone;
            saved = true;
        }
    }
    if (saved) SaveBests();
}

void Start(const char* why) {
    std::lock_guard l(g_lock);
    LoadBests();
    if (g_run.state == State::Running) {
        double real, loadless;
        Times(g_run, Clock::now(), real, loadless);
        LOGR("speedrun: the run before ended unfinished at %.3f s (%.3f s without loads)", real, loadless);
    }
    g_run = Run{};
    g_run.state = State::Running;
    g_run.start = Clock::now();
    g_run.loading = (kernel::R32(kPauseReasons) & kLoadReasons) != 0;
    g_run.load_start = g_run.start;
    int first = g_start_area.empty() ? 0 : AreaIndex(g_start_area);
    g_run.first = g_run.current = std::max(first, 0);
    g_run.practice = first > 0;
    g_run.cheats = Cheating();
    LOGR("speedrun: started (%s)%s%s", why, g_run.practice ? ", level select practice" : "",
         g_run.cheats ? ", cheats on" : "");
}

}  // namespace

void SpeedrunArea(const std::string& path, uint32_t mode, uint32_t kind);

// intro_skip.cpp: a movie started; level_select.cpp: New Game's area load (index 0)
void SpeedrunMovie(const char* name) {
    if (!std::strncmp(name, "opening_credit", 14)) Start("New Game");
}
void SpeedrunNewGame() {
    {
        std::lock_guard l(g_lock);
        // the credits movie started it a moment ago
        if (g_run.state == State::Running && Seconds(Clock::now() - g_run.start) < 600 && g_run.real[0] <= 0 &&
            g_run.current == g_run.first)
            return;
    }
    Start("New Game's first load");
}

// 0x2DD50: an area load (mode 3) of kind 0 (a doorway or a script)
void SpeedrunArea(const std::string& path, uint32_t mode, uint32_t kind) {
    if (mode != 3 || kind == 2 || path.compare(0, 5, "area/") != 0) return;
    int i = AreaIndex(path.substr(5));
    std::lock_guard l(g_lock);
    if (g_run.state != State::Running || i <= g_run.current) return;
    double real, loadless;
    Times(g_run, Clock::now(), real, loadless);
    g_run.cheats |= Cheating();
    // a skip over areas (not seen in the story, but a save or a script could): those areas are left without times
    Split(g_run, g_run.current, real, loadless);
    LOGR("speedrun: %s done at %.3f s (%.3f s without loads), now %s", kAreas[g_run.current], real, loadless,
         kAreas[i]);
    g_run.current = i;
}

// menu_mouse.cpp (through TitleShown): the title or the main menu is up; a run still going was given up
void SpeedrunTitle() {
    std::lock_guard l(g_lock);
    if (g_run.state != State::Running) return;
    g_run.end = Clock::now();
    if (g_run.loading) g_run.loads += Seconds(g_run.end - g_run.load_start), g_run.loading = false;
    g_run.state = State::Stopped;
    LOGR("speedrun: back at the title, the run stopped at %.3f s", Seconds(g_run.end - g_run.start));
}

namespace {

void Finish(const char* movie) {
    std::lock_guard l(g_lock);
    if (g_run.state != State::Running) return;
    double real, loadless;
    Clock::time_point now = Clock::now();
    Times(g_run, now, real, loadless);
    g_run.end = now;
    if (g_run.loading) g_run.loads += Seconds(now - g_run.load_start), g_run.loading = false;
    g_run.cheats |= Cheating();
    int last = kCount - 1;
    if (g_run.current != last) {  // the ending movie ends every area left
        Split(g_run, g_run.current, real, loadless);
        g_run.current = last;
    }
    Split(g_run, last, real, loadless);
    g_run.state = State::Finished;
    bool pb = false;
    if (Counts(g_run))
        for (int t = 0; t < 2; t++) {
            const auto& s = Splits(g_run, t);
            if (g_bests[t].Total() <= 0 || s[last] < g_bests[t].Total()) {
                g_bests[t].pb = s;
                pb = true;
            }
        }
    if (pb) SaveBests();
    LOGR("speedrun: finished (%s) at %.3f s, %.3f s without loads%s%s", movie, real, loadless,
         pb ? ", a personal best" : "", Counts(g_run) ? "" : " (not kept: practice or cheats)");
}

// a load began or ended (game thread or the file worker)
void LoadChanged() {
    bool now_loading = (kernel::R32(kPauseReasons) & kLoadReasons) != 0;
    std::lock_guard l(g_lock);
    if (g_run.state != State::Running || now_loading == g_run.loading) return;
    Clock::time_point now = Clock::now();
    if (now_loading) g_run.load_start = now;
    else g_run.loads += Seconds(now - g_run.load_start);
    g_run.loading = now_loading;
}

}  // namespace

#ifdef BREAKDOWN_APP
namespace {

constexpr ImU32 kRed = IM_COL32(196, 30, 38, 255);  // the F1 menu's red (overlay.cpp)
constexpr ImU32 kRedHi = IM_COL32(236, 74, 60, 255);
constexpr ImU32 kText = IM_COL32(238, 232, 230, 255);
constexpr ImU32 kMuted = IM_COL32(140, 120, 118, 255);
constexpr ImU32 kAhead = IM_COL32(96, 196, 120, 255);
constexpr ImU32 kGold = IM_COL32(232, 184, 64, 255);

// "1:02:03.45", "2:03.45", "3.45"; tenths for deltas
std::string Format(double s, bool sign = false, int decimals = 2) {
    char b[48];
    const char* plus = sign ? (s < 0 ? "-" : "+") : "";
    s = std::fabs(s);
    double scale = decimals == 2 ? 100 : 10;
    long long units = (long long)std::floor(s * scale + 1e-6);
    long long whole = units / (long long)scale, frac = units % (long long)scale;
    long long h = whole / 3600, m = whole / 60 % 60, sec = whole % 60;
    if (h) std::snprintf(b, sizeof b, "%s%lld:%02lld:%02lld.%0*lld", plus, h, m, sec, decimals, frac);
    else if (m || !sign) std::snprintf(b, sizeof b, "%s%lld:%02lld.%0*lld", plus, m, sec, decimals, frac);
    else std::snprintf(b, sizeof b, "%s%lld.%0*lld", plus, sec, decimals, frac);
    return b;
}

float TextWidth(ImFont* f, float size, const char* text, float tracking = 0) {
    float w = 0;
    for (const char* p = text; *p; p++) w += f->CalcTextSizeA(size, 1e9f, 0, p, p + 1).x + tracking;
    return *text ? w - tracking : 0;
}
// spaced capitals, as the game's menu titles and the F1 menu's are set
void Tracked(ImDrawList* d, ImFont* f, float size, ImVec2 at, ImU32 col, const char* text, float tracking) {
    for (const char* p = text; *p; p++) {
        d->AddText(f, size, at, col, p, p + 1);
        at.x += f->CalcTextSizeA(size, 1e9f, 0, p, p + 1).x + tracking;
    }
}
void Hexagon(ImDrawList* d, ImVec2 c, float r, ImU32 col, bool filled, float thickness) {
    ImVec2 pts[6];
    for (int i = 0; i < 6; i++) {
        float a = 3.14159265f / 3.0f * float(i);
        pts[i] = ImVec2(c.x + r * std::cos(a), c.y + r * std::sin(a));
    }
    if (filled) d->AddConvexPolyFilled(pts, 6, col);
    else d->AddPolyline(pts, 6, col, ImDrawFlags_Closed, thickness);
}
std::string Upper(const char* s) {
    std::string u;
    for (; *s; s++) u += *s == '_' ? ' ' : char(std::toupper((unsigned char)*s));
    return u;
}
ImU32 Fade(ImU32 c, float a) { return (c & 0x00FFFFFF) | (ImU32(std::clamp(a, 0.0f, 1.0f) * ((c >> 24) & 0xFF)) << 24); }

}  // namespace

// GameInfo::ui through build_tag.cpp, inside the ImGui frame: the timer in the picture's top right corner
void DrawSpeedrunTimer() {
    if (!g_speedrun_timer) return;
    Run r;
    Bests b;
    int timing = g_speedrun_timing == 1 ? 1 : 0;
    double real = 0, loadless = 0;
    {
        std::lock_guard l(g_lock);
        LoadBests();
        // a load whose end was not seen (the reasons cleared some other way)
        if (g_run.state == State::Running && g_run.loading && !(kernel::R32(kPauseReasons) & kLoadReasons)) {
            g_run.loads += Seconds(Clock::now() - g_run.load_start);
            g_run.loading = false;
        }
        if (g_run.state == State::Running && Cheating()) g_run.cheats = true;
        r = g_run;
        b = g_bests[timing];
    }
    Times(r, Clock::now(), real, loadless);
    double now = timing == 0 ? loadless : real;
    const auto& splits = Splits(r, timing);

    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x, h = io.DisplaySize.y, aspect = app::PictureAspect();
    float pw = aspect > 0 ? std::min(w, h * aspect) : w, ph = aspect > 0 ? pw / aspect : h;
    float right = (w + pw) / 2, top = (h - ph) / 2;
    ImFont* font = ImGui::GetFont();
    ImDrawList* d = ImGui::GetBackgroundDrawList();

    const float u = std::max(0.5f, ph / 720.0f);  // 1 at 720 lines
    const float small = std::round(11.5f * u), row = std::round(15.0f * u), big = std::round(34.0f * u);
    const float pad = std::round(12 * u), margin = std::round(16 * u), width = std::round(260 * u);
    const float track = 0.16f * small, row_h = std::round(row * 1.55f);

    // which areas the list shows: up to 3 done before the current one and the next ones, 8 rows in all
    int first_row = 0, rows = 0;
    if (g_speedrun_splits) {
        const int kRows = 8;
        int cur = r.state == State::Idle ? 0 : r.current;
        first_row = std::clamp(cur - 3, 0, kCount - kRows);
        rows = kRows;
    }
    bool has_pb = b.Total() > 0;
    float height = pad + small + std::round(6 * u) + big + std::round(4 * u) + (rows ? std::round(10 * u) + rows * row_h : 0) +
                   std::round(8 * u) + small + pad;
    ImVec2 lo(std::floor(right - margin - width), std::floor(top + margin)), hi(lo.x + width, lo.y + height);

    // the panel: black, the F1 menu's red edge on the left
    d->AddRectFilled(lo, hi, IM_COL32(13, 9, 10, 205), 6 * u);
    d->AddRectFilled(lo, ImVec2(lo.x + std::round(3 * u), hi.y), kRed, 6 * u, ImDrawFlags_RoundCornersLeft);
    float x = lo.x + pad + 4 * u, xr = hi.x - pad, y = lo.y + pad;

    // the heading: SPEEDRUN and the timing
    Tracked(d, font, small, ImVec2(x, y), kRedHi, "SPEEDRUN", track);
    const char* method = timing == 0 ? "WITHOUT LOADS" : "REAL TIME";
    Tracked(d, font, small, ImVec2(xr - TextWidth(font, small, method, track), y), kMuted, method, track);
    y += small + std::round(6 * u);

    // the time: white while running, gold for a new personal best, muted when stopped
    std::string t = Format(now);
    bool finished = r.state == State::Finished;
    bool new_pb = finished && Counts(r) && has_pb && std::fabs(b.Total() - splits[kCount - 1]) < 1e-6;
    ImU32 tc = r.state == State::Stopped ? kMuted : new_pb ? kGold : kText;
    if (r.loading && r.state == State::Running && timing == 0) tc = Fade(kText, 0.6f);  // held while loading
    // the digits in a fixed width each, so the time does not jiggle
    float digit = font->CalcTextSizeA(big, 1e9f, 0, "0").x;
    float tw = 0;
    for (char c : t) tw += c >= '0' && c <= '9' ? digit : font->CalcTextSizeA(big, 1e9f, 0, &c, &c + 1).x;
    float tx = xr - tw;
    for (char c : t) {
        float cw = c >= '0' && c <= '9' ? digit : font->CalcTextSizeA(big, 1e9f, 0, &c, &c + 1).x;
        float gx = c >= '0' && c <= '9' ? (digit - font->CalcTextSizeA(big, 1e9f, 0, &c, &c + 1).x) / 2 : 0;
        d->AddText(font, big, ImVec2(tx + gx, y), tc, &c, &c + 1);
        tx += cw;
    }
    // the state, left of the time
    const char* note = r.state == State::Idle      ? "NEW GAME STARTS"
                       : r.state == State::Stopped ? "STOPPED"
                       : finished                  ? (new_pb ? "PERSONAL BEST" : "FINISHED")
                       : r.loading && timing == 0  ? "LOADING"
                                                   : "";
    if (*note) Tracked(d, font, small, ImVec2(x, y + big - small - 2 * u), new_pb ? kGold : kMuted, note, track);
    y += big + std::round(4 * u);

    if (rows) {
        y += std::round(4 * u);
        d->AddLine(ImVec2(x, y), ImVec2(xr, y), IM_COL32(255, 255, 255, 26), std::max(1.0f, u));
        y += std::round(6 * u);
        for (int i = first_row; i < first_row + rows; i++) {
            bool done = splits[i] > 0 && (i < r.current || finished);
            bool current = r.state == State::Running && i == r.current;
            bool skipped = r.state != State::Idle && i < r.first;
            float cy = y + row_h / 2;
            if (current) d->AddRectFilled(ImVec2(lo.x + 3 * u, y), ImVec2(hi.x, y + row_h), IM_COL32(196, 30, 38, 46));
            float hr = row * 0.34f;
            Hexagon(d, ImVec2(x + hr, cy), hr, current ? kRedHi : done ? kRed : IM_COL32(255, 255, 255, 60),
                    current || done, std::max(1.0f, 1.2f * u));
            char label[48];
            std::snprintf(label, sizeof label, "%02d  %s", i + 1, Upper(kAreas[i]).c_str());
            float ty = cy - row / 2;
            Tracked(d, font, row * 0.82f, ImVec2(x + 2 * hr + 8 * u, ty + row * 0.09f),
                    skipped ? kMuted : current || done ? kText : Fade(kText, 0.7f), label, 0.1f * row);
            // right: the split (done), the live delta (current, once behind the best), or the personal best's split
            std::string right_text, delta;
            ImU32 rc = kMuted, dc = kMuted;
            double pb = b.pb[i];
            if (done) {
                right_text = Format(splits[i], false, 1);
                rc = kText;
                if (pb > 0) {
                    delta = Format(splits[i] - pb, true, 1);
                    dc = splits[i] <= pb ? kAhead : kRedHi;
                    double alone = splits[i] - (i > r.first ? splits[i - 1] : 0);
                    if (!r.cheats && b.best[i] > 0 && std::fabs(alone - b.best[i]) < 1e-6) dc = kGold;
                }
            } else if (current) {
                right_text = pb > 0 ? Format(pb, false, 1) : "-";
                if (pb > 0 && now > pb - 10) {  // show the delta once within ten seconds of the best's split
                    delta = Format(now - pb, true, 1);
                    dc = now <= pb ? kAhead : kRedHi;
                }
            } else {
                right_text = pb > 0 ? Format(pb, false, 1) : "-";
            }
            float rw = TextWidth(font, row, right_text.c_str());
            d->AddText(font, row, ImVec2(xr - rw, ty), rc, right_text.c_str());
            if (!delta.empty()) {
                float dw = TextWidth(font, row * 0.9f, delta.c_str());
                d->AddText(font, row * 0.9f, ImVec2(xr - rw - 10 * u - dw, ty + row * 0.05f), dc, delta.c_str());
            }
            y += row_h;
        }
    }

    // the foot: the personal best, or why this run is not kept
    y += std::round(8 * u);
    std::string foot;
    ImU32 fc = kMuted;
    if (r.state != State::Idle && r.cheats) foot = "CHEATS ON  -  NOT KEPT", fc = kRedHi;
    else if (r.state != State::Idle && r.practice) foot = "LEVEL SELECT PRACTICE";
    else foot = has_pb ? "PERSONAL BEST  " + Format(b.Total()) : "NO PERSONAL BEST YET";
    Tracked(d, font, small, ImVec2(x, y), fc, foot.c_str(), track * 0.8f);
}

// F1 > Game > Clear best times
void ClearSpeedrunBests() {
    std::lock_guard l(g_lock);
    LoadBests();
    g_bests[0] = g_bests[1] = Bests{};
    std::error_code ec;
    std::filesystem::remove(BestsFile(), ec);
    LOGR("speedrun: best times cleared");
}
bool HasSpeedrunBests() {
    std::lock_guard l(g_lock);
    LoadBests();
    for (auto& b : g_bests)
        for (int i = 0; i < kCount; i++)
            if (b.pb[i] > 0 || b.best[i] > 0) return true;
    return false;
}
#else
void DrawSpeedrunTimer() {}
void ClearSpeedrunBests() {}
bool HasSpeedrunBests() { return false; }
#endif

}  // namespace breakdown

// (reasons): the game pauses itself, here for a load when reason 1 or 4 is among them
X86_EXTERN_FUNC(__imp__sub_00021AE0);
X86_FUNC(sub_00021AE0) {
    __imp__sub_00021AE0(ctx, base);
    breakdown::LoadChanged();
}
// (reasons): those reasons are over; the pause ends when none is left
X86_EXTERN_FUNC(__imp__sub_00021B60);
X86_FUNC(sub_00021B60) {
    __imp__sub_00021B60(ctx, base);
    breakdown::LoadChanged();
}
// (obj, name, mode, kind, ...): an area or block load starts
X86_EXTERN_FUNC(__imp__sub_0002DD50);
X86_FUNC(sub_0002DD50) {
    uint32_t name_va = kernel::R32(ctx.esp + 8);
    if (name_va && mem::IsCommitted(name_va))
        breakdown::SpeedrunArea(kernel::ReadCString(name_va, 64), kernel::R32(ctx.esp + 12), kernel::R32(ctx.esp + 16));
    __imp__sub_0002DD50(ctx, base);
}
// (name, flags) -> al 1 once the movie has started: the title task's movies, the ending among them
X86_EXTERN_FUNC(__imp__sub_00011D30);
X86_FUNC(sub_00011D30) {
    uint32_t name_va = kernel::R32(ctx.esp + 4);
    std::string name = name_va && mem::IsCommitted(name_va) ? kernel::ReadCString(name_va, 32) : "";
    if (name == "ED_01" || name == "ED_02" || name == "ED_02E") breakdown::Finish(name.c_str());
    __imp__sub_00011D30(ctx, base);
}
