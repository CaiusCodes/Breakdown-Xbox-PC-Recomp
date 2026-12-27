// Speedrun timer (j, 2026-12-08): an on-screen timer, off by default (F1 > Speedrun), with a split as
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
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <ctime>
#include <string>
#include <vector>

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
uint32_t g_speedrun_size = 0;      // speedrun_size: 0 small, 1 medium, 2 large (the first size, j 2026-12-09: "a little big")
uint32_t g_speedrun_split_rows = 5;  // speedrun_split_rows: areas listed under the timer, 0 none (up to 8)
uint32_t g_speedrun_split_times = 0;  // speedrun_split_times: 0 the run's time at each split, 1 each area's time alone
uint32_t g_speedrun_compare = 0;   // speedrun_compare: deltas against 0 the personal best, 1 the best areas, 2 nothing

extern bool g_infinite_health;  // cheats.cpp
extern bool g_no_clip;
extern bool g_all_key_items;
extern bool g_unlimited_ammo;
extern bool g_infinite_energy;
extern std::string g_start_area;  // level_select.cpp
extern bool g_checkpoint_game;     // checkpoint_select.cpp: this game resumed at a checkpoint through New Game
extern std::string g_checkpoint_area;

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
    int64_t pb_when = 0;                // when the personal best was set (seconds since 1970), 0 unknown
    double Total() const { return pb[kCount - 1]; }
    // every area's best alone put together; 0 while one has none (the ending has no time of its own: its split is
    // the moment its movie starts)
    double SumOfBest() const {
        double sum = 0;
        for (int i = 0; i < kCount - 1; i++) {
            if (best[i] <= 0) return 0;
            sum += best[i];
        }
        return sum;
    }
};

// a finished run, as the history keeps it (speedrun-history.txt)
struct Past {
    int64_t when = 0;  // seconds since 1970, when it finished
    std::array<double, kCount> loadless{}, real{};  // splits from the start, 0 not reached
    int first = 0;
    bool cheats = false, practice = false;
    bool pb[2] = {false, false};  // a new personal best then, per timing
    const std::array<double, kCount>& Splits(int t) const { return t == 0 ? loadless : real; }
};

std::mutex g_lock;
Run g_run;
Bests g_bests[2];  // [0] without loads, [1] real time
std::vector<Past> g_history;  // oldest first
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

// beside the settings; a test run keeps its own in its output folder (or none), never touching the player's
std::filesystem::path Folder() {
#ifdef BREAKDOWN_APP
    if (app::Testing()) return app::TestOption("out");
    return app::Paths().settings;
#else
    return {};
#endif
}
bool Keeps() {
#ifdef BREAKDOWN_APP
    return !app::Testing() || !app::TestOption("out").empty();
#else
    return false;
#endif
}
// speedrun-times.txt: one line per time, "<timing> <pb|best> <area> <seconds>", and "<timing> pb_when <unix time>"
std::filesystem::path BestsFile() { return Folder() / "speedrun-times.txt"; }
// speedrun-history.txt: one line per finished run, "run <unix time> <flags> <first area>" then each area's split
// without loads and in real time (0 not reached); flags: p practice, c cheats, 0/1 personal best per timing
std::filesystem::path HistoryFile() { return Folder() / "speedrun-history.txt"; }

int64_t UnixNow() { return int64_t(std::time(nullptr)); }

void LoadHistory() {
    std::ifstream f(HistoryFile());
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string tag, flags;
        Past r;
        if (!(in >> tag >> r.when >> flags >> r.first) || tag != "run") continue;
        r.practice = flags.find('p') != std::string::npos;
        r.cheats = flags.find('c') != std::string::npos;
        r.pb[0] = flags.find('L') != std::string::npos;
        r.pb[1] = flags.find('R') != std::string::npos;
        for (int i = 0; i < kCount && in; i++) in >> r.loadless[i] >> r.real[i];
        r.first = std::clamp(r.first, 0, kCount - 1);
        g_history.push_back(r);
    }
}

void AppendHistory(const Past& r) {
    g_history.push_back(r);
    if (!Keeps()) return;
    bool fresh = !std::filesystem::exists(HistoryFile());
    std::ofstream f(HistoryFile(), std::ios::app);
    if (!f) {
        LOGR("speedrun: could not write %s", HistoryFile().string().c_str());
        return;
    }
    if (fresh)
        f << "# Breakdown speedrun history (F1 > Speedrun): run, when (unix time), flags (p practice, c cheats, L/R a\n"
             "# personal best without loads / in real time), first area (0 opening), then per area the split from the\n"
             "# start without loads and in real time, in seconds (0: not reached)\n";
    std::string flags = std::string(r.practice ? "p" : "") + (r.cheats ? "c" : "") + (r.pb[0] ? "L" : "") +
                        (r.pb[1] ? "R" : "");
    if (flags.empty()) flags = "-";
    char buf[64];
    std::snprintf(buf, sizeof buf, "run %lld %s %d", (long long)r.when, flags.c_str(), r.first);
    f << buf;
    for (int i = 0; i < kCount; i++) {
        std::snprintf(buf, sizeof buf, " %.3f %.3f", r.loadless[i], r.real[i]);
        f << buf;
    }
    f << "\n";
}

void LoadBests() {
    if (g_bests_loaded) return;
    g_bests_loaded = true;
    if (!Keeps()) return;
    LoadHistory();
    std::ifstream f(BestsFile());
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string timing, kind, area;
        double s = 0;
        if (!(in >> timing >> kind >> area >> s) || s <= 0) continue;
        int t = timing == "without_loads" ? 0 : timing == "real_time" ? 1 : -1;
        if (t >= 0 && kind == "pb_when") {
            g_bests[t].pb_when = int64_t(std::atoll(area.c_str()));
            continue;
        }
        int i = AreaIndex(area);
        if (t < 0 || i < 0) continue;
        if (kind == "pb") g_bests[t].pb[i] = s;
        else if (kind == "best") g_bests[t].best[i] = s;
    }
}

void SaveBests() {
    if (!Keeps()) return;
    std::ofstream f(BestsFile(), std::ios::trunc);
    if (!f) {
        LOGR("speedrun: could not write %s", BestsFile().string().c_str());
        return;
    }
    f << "# Breakdown speedrun times (F1 > Speedrun): timing, pb (the personal best's split, from the\n"
         "# start) or best (the area alone), area, seconds. Delete this file to start again.\n";
    static const char* const kTimings[] = {"without_loads", "real_time"};
    char buf[96];
    for (int t = 0; t < 2; t++) {
        if (g_bests[t].pb_when) {
            std::snprintf(buf, sizeof buf, "%s pb_when %lld 1\n", kTimings[t], (long long)g_bests[t].pb_when);
            f << buf;
        }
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
    // breakdown-recomp patch (bug hunt 2026-12-27): a New Game that resumed at a checkpoint (Checkpoint select) is
    // practice from that checkpoint's area, never a full run: its finish would have been taken as a personal best
    if (g_checkpoint_game) first = std::max(AreaIndex(g_checkpoint_area), 1);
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

// checkpoint_select.cpp: New Game has just resumed at a checkpoint. A run its New Game started (the credits movie,
// if it played first) becomes practice from the checkpoint's area.
void SpeedrunCheckpoint() {
    std::lock_guard l(g_lock);
    if (g_run.state != State::Running || g_run.practice) return;
    int first = std::max(AreaIndex(g_checkpoint_area), 1);
    g_run.first = g_run.current = first;
    g_run.practice = true;
    LOGR("speedrun: New Game resumed at a checkpoint in %s: practice", kAreas[first]);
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
    Past past;
    past.when = UnixNow();
    past.loadless = g_run.loadless;
    past.real = g_run.real;
    past.first = g_run.first;
    past.cheats = g_run.cheats;
    past.practice = g_run.practice;
    if (Counts(g_run))
        for (int t = 0; t < 2; t++) {
            const auto& s = Splits(g_run, t);
            if (g_bests[t].Total() <= 0 || s[last] < g_bests[t].Total()) {
                g_bests[t].pb = s;
                g_bests[t].pb_when = past.when;
                past.pb[t] = pb = true;
            }
        }
    if (pb) SaveBests();
    AppendHistory(past);  // every finished run, kept or not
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
    // a test run's "speedrun_end F": the ending movie's stop at frame F, to check the finish, the bests and the history
    static const uint64_t end_at = app::Testing() ? std::strtoull(app::TestOption("speedrun_end").c_str(), nullptr, 10) : 0;
    static bool ended = false;
    if (end_at && !ended && app::TestFrames() >= end_at) {
        ended = true;
        Finish("test");
    }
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

    // F1 > Speedrun > Timer size: Large is 1 at 720 lines
    static const float kSizes[] = {0.72f, 0.86f, 1.0f};
    const float u = std::max(0.5f, ph / 720.0f) * kSizes[std::min(g_speedrun_size, 2u)];
    const float small = std::round(11.5f * u), row = std::round(15.0f * u), big = std::round(34.0f * u);
    const float pad = std::round(12 * u), margin = std::round(16 * u), width = std::round(260 * u);
    const float track = 0.16f * small, row_h = std::round(row * 1.55f);

    // which areas the list shows: the current one, about half the rows done before it and the rest coming next
    const int rows = int(std::min(g_speedrun_split_rows, 8u));
    int first_row = 0;
    if (rows) {
        int cur = r.state == State::Idle ? 0 : r.current;
        first_row = std::clamp(cur - (rows - 1) / 2, 0, kCount - rows);
    }
    bool has_pb = b.Total() > 0;

    // F1 > Speedrun > Split times and Compare with
    const bool alone_view = g_speedrun_split_times == 1;
    const uint32_t compare = std::min(g_speedrun_compare, 2u);
    const int from = r.state == State::Idle ? 0 : r.first;  // a level select run's times begin at its first area
    // the comparison's time for area i: from the run's first area to the end of i, or the area alone; 0 none
    auto target = [&](int i) -> double {
        if (compare == 2) return 0;
        if (compare == 0) {  // the personal best's splits
            if (b.pb[i] <= 0) return 0;
            int base = alone_view ? i : from;
            if (base == 0) return b.pb[i];
            return b.pb[base - 1] > 0 ? b.pb[i] - b.pb[base - 1] : 0;
        }
        if (alone_view) return b.best[i];  // the best areas, put together
        double sum = 0;
        for (int k = from; k <= std::min(i, kCount - 2); k++) {
            if (b.best[k] <= 0) return 0;
            sum += b.best[k];
        }
        return sum;
    };
    // the run's own time for area i, done: its split or the area alone; 0 unknown (the area before was skipped)
    auto mine = [&](int i) -> double {
        if (!alone_view || i == r.first) return splits[i];
        return splits[i - 1] > 0 ? splits[i] - splits[i - 1] : 0;
    };
    float height = pad + small + std::round(6 * u) + big + std::round(4 * u) + (rows ? std::round(10 * u) + rows * row_h : 0) +
                   std::round(8 * u) + small + pad;
    ImVec2 lo(std::floor(right - margin - width), std::floor(top + margin)), hi(lo.x + width, lo.y + height);

    app::ReserveTopRight(hi.x, hi.y);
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
    const char* note = r.state == State::Idle      ? "READY"
                       : r.state == State::Stopped ? "STOPPED"
                       : finished                  ? (new_pb ? "PERSONAL BEST" : "FINISHED")
                       : r.loading && timing == 0  ? "LOADING"
                                                   : "";
    // only where it fits beside the time (a long time leaves no room)
    if (*note && x + TextWidth(font, small, note, track) < xr - tw - 8 * u)
        Tracked(d, font, small, ImVec2(x, y + big - small - 2 * u), new_pb ? kGold : kMuted, note, track);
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
            double aim = target(i);
            if (done) {
                double t = mine(i);
                right_text = t > 0 ? Format(t, false, 1) : "-";
                rc = kText;
                if (aim > 0 && t > 0) {
                    delta = Format(t - aim, true, 1);
                    dc = t <= aim ? kAhead : kRedHi;
                    double alone = splits[i] - (i > r.first ? splits[i - 1] : 0);
                    if (!r.cheats && b.best[i] > 0 && std::fabs(alone - b.best[i]) < 1e-6) dc = kGold;
                }
            } else if (skipped) {
                right_text = "-";  // before a level select run's first area
            } else {
                right_text = aim > 0 ? Format(aim, false, 1) : "-";
                // the area being played: its time so far against the comparison, once within ten seconds of it
                double live = !alone_view || i == r.first ? now : splits[i - 1] > 0 ? now - splits[i - 1] : 0;
                if (current && aim > 0 && live > 0 && live > aim - 10) {
                    delta = Format(live - aim, true, 1);
                    dc = live <= aim ? kAhead : kRedHi;
                }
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
    else if (compare == 1 && b.SumOfBest() > 0) foot = "SUM OF BEST  " + Format(b.SumOfBest());
    else foot = has_pb ? "PERSONAL BEST  " + Format(b.Total()) : "NO PERSONAL BEST YET";
    Tracked(d, font, small, ImVec2(x, y), fc, foot.c_str(), track * 0.8f);
}

namespace {

std::string When(int64_t t, bool brief = false) {
    if (!t) return "-";
    std::time_t tt = std::time_t(t);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &tt);
#else
    localtime_r(&tt, &tm);
#endif
    char b[48];
    // brief: no year when it is this year's
    std::time_t now = std::time(nullptr);
    std::tm nt{};
#ifdef _WIN32
    localtime_s(&nt, &now);
#else
    localtime_r(&now, &nt);
#endif
    std::strftime(b, sizeof b, brief && nt.tm_year == tm.tm_year ? "%d %b  %H:%M" : "%d %b %Y  %H:%M", &tm);
    return b[0] == '0' ? b + 1 : b;
}

// a table header in spaced capitals, muted
void Header(const char* text) {
    ImGui::TableNextColumn();
    ImVec2 at = ImGui::GetCursorScreenPos();
    float size = ImGui::GetFontSize() * 0.78f;
    Tracked(ImGui::GetWindowDrawList(), ImGui::GetFont(), size, ImVec2(at.x, at.y + ImGui::GetFontSize() * 0.12f),
            ImGui::GetColorU32(ImGuiCol_TextDisabled), text, size * 0.16f);
    ImGui::Dummy(ImVec2(TextWidth(ImGui::GetFont(), size, text, size * 0.16f), ImGui::GetFontSize()));
}

void Cell(const std::string& text, ImU32 col = 0) {
    ImGui::TableNextColumn();
    if (col) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
    ImGui::TextUnformatted(text.c_str());
    if (col) ImGui::PopStyleColor();
}

// the run's last area reached, from the splits (the area after the last done one, or the ending)
int Reached(const Past& r, int t) {
    int last = r.first;
    for (int i = r.first; i < kCount; i++)
        if (r.Splits(t)[i] > 0) last = i;
    return last;
}

// a section title as the F1 menu's headings are set, with a red hexagon
void Section(const char* text) {
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.6f));
    ImVec2 at = ImGui::GetCursorScreenPos();
    float em = ImGui::GetFontSize(), r = em * 0.32f;
    ImDrawList* d = ImGui::GetWindowDrawList();
    Hexagon(d, ImVec2(at.x + r, at.y + em * 0.5f), r, kRed, true, 1);
    Tracked(d, ImGui::GetFont(), em * 0.9f, ImVec2(at.x + 2 * r + em * 0.6f, at.y + em * 0.05f), kText, text, em * 0.2f);
    ImGui::Dummy(ImVec2(0, em * 1.2f));
}

}  // namespace

// F1 > Speedrun: the timer's settings, then the best times and the history of finished runs
void SpeedrunPage() {
    auto check = [](const char* label, bool& v, const char* hint) {
        app::Row(label);
        ImGui::PushID(label);
        bool c = app::Toggle("##v", v);
        ImGui::PopID();
        app::Hint(hint);
        return c;
    };
    app::Heading("Timer");  // breakdown-recomp patch (j, 2026-12-27): a heading over every page's first group
    if (check("Speedrun timer", g_speedrun_timer,
              "A timer in the top right corner: it starts when you choose a difficulty for a New Game, splits as "
              "you reach each area and stops when the ending movie starts. Your times are kept on this page."))
        app::Save();
    app::Row("Timing");
    {
        int v = g_speedrun_timing == 1 ? 1 : 0;
        const char* timings[] = {"Without loads", "Real time"};
        if (ImGui::Combo("##timing", &v, timings, 2)) {
            g_speedrun_timing = uint32_t(v);
            app::Save();
        }
    }
    app::Hint("Without loads: the time the game spends loading an area (NOW LOADING) is left out, so a faster PC "
              "does not give a faster time. Real time: every second from the start. Both are kept; this page and "
              "the timer show this one.");
    auto choose = [](const char* label, uint32_t& value, const char* const* names, int count, const char* hint) {
        app::Row(label);
        ImGui::PushID(label);
        int v = value < uint32_t(count) ? int(value) : 0;
        if (ImGui::Combo("##v", &v, names, count)) {
            value = uint32_t(v);
            app::Save();
        }
        ImGui::PopID();
        app::Hint(hint);
    };
    // j, 2026-12-09: "a couple options for the speedrun timer size and split options"
    {
        const char* sizes[] = {"Small", "Medium", "Large"};
        choose("Timer size", g_speedrun_size, sizes, 3,
               "How big the timer and its list of areas are drawn: Small keeps it out of the way, Large reads easily "
               "from across the room.");
    }
    app::Row("Splits shown");
    {
        static const uint32_t kRowCounts[] = {0, 1, 3, 5, 8};
        const char* names[] = {"Off", "Current area only", "3 areas", "5 areas", "8 areas"};
        int v = 3;
        for (int i = 0; i < 5; i++)
            if (g_speedrun_split_rows == kRowCounts[i]) v = i;
        if (ImGui::Combo("##rows", &v, names, 5)) {
            g_speedrun_split_rows = kRowCounts[v];
            app::Save();
        }
    }
    app::Hint("How many areas are listed under the timer: the one you are in, the ones just done above it and the "
              "next ones below. Off shows the time alone.");
    ImGui::BeginDisabled(g_speedrun_split_rows == 0);
    {
        const char* views[] = {"From the start", "Area alone"};
        choose("Split times", g_speedrun_split_times, views, 2,
               "From the start: each area shows the run's time when you left it. Area alone: how long you took in "
               "that area by itself.");
        const char* against[] = {"Personal best", "Best areas", "Nothing"};
        choose("Compare with", g_speedrun_compare, against, 3,
               "What each area's difference is measured against: your personal best run, or your best time in each "
               "area put together (the sum of best). Green is ahead, red behind, gold your best time yet for that "
               "area alone. Nothing leaves the differences out.");
    }
    ImGui::EndDisabled();
    app::Rows(false);

    Bests b;
    std::vector<Past> history;
    int t = g_speedrun_timing == 1 ? 1 : 0;
    {
        std::lock_guard l(g_lock);
        LoadBests();
        b = g_bests[t];
        history = g_history;
    }
    const float em = ImGui::GetFontSize();
    const ImU32 muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);

    // the personal best and the sum of the best areas
    Section(t == 0 ? "BEST TIMES  -  WITHOUT LOADS" : "BEST TIMES  -  REAL TIME");
    double sum = 0;
    int bests = 0;
    for (int i = 0; i < kCount - 1; i++)  // the ending's own time is the moment its movie starts
        if (b.best[i] > 0) sum += b.best[i], bests++;
    if (ImGui::BeginTable("##summary", 2, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthFixed, 11 * em);
        ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch);
        Cell("Personal best");
        Cell(b.Total() > 0 ? Format(b.Total()) + "   " + When(b.pb_when) : "None yet: finish a run from New Game",
             b.Total() > 0 ? kText : muted);
        Cell("Sum of best areas");
        char note[64];
        std::snprintf(note, sizeof note, "   (%d of %d areas)", bests, kCount - 1);
        Cell(bests ? Format(sum) + (bests < kCount - 1 ? note : "") : "-", bests ? kGold : muted);
        ImGui::EndTable();
    }

    // each area: its best time alone, and the personal best's time there and split
    ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX;
    if (ImGui::BeginTable("##areas", 4, tf)) {
        ImGui::TableSetupColumn("area", ImGuiTableColumnFlags_WidthStretch);
        for (int c = 0; c < 3; c++) ImGui::TableSetupColumn("t", ImGuiTableColumnFlags_WidthFixed, 5.6f * em);
        ImGui::TableNextRow();
        Header("AREA");
        Header("BEST ALONE");
        Header("IN YOUR PB");
        Header("PB SPLIT");
        for (int i = 0; i < kCount; i++) {
            ImGui::TableNextRow();
            char label[48];
            std::snprintf(label, sizeof label, "%02d  %s", i + 1, kAreas[i]);
            Cell(label, b.best[i] > 0 || b.pb[i] > 0 ? kText : muted);
            double in_pb = b.pb[i] > 0 && (i == 0 || b.pb[i - 1] > 0) ? b.pb[i] - (i ? b.pb[i - 1] : 0) : 0;
            Cell(b.best[i] > 0 ? Format(b.best[i]) : "-", b.best[i] > 0 ? kGold : muted);
            Cell(in_pb > 0 ? Format(in_pb) : "-", in_pb > 0 ? kText : muted);
            Cell(b.pb[i] > 0 ? Format(b.pb[i]) : "-", b.pb[i] > 0 ? kText : muted);
        }
        ImGui::EndTable();
    }

    // every finished run, newest first; one picked shows its areas
    Section("FINISHED RUNS");
    static int picked = app::Testing() && !app::TestOption("speedrun_pick").empty()  // a test run's picture
                            ? int(g_history.size()) - std::atoi(app::TestOption("speedrun_pick").c_str())
                            : -1;
    if (history.empty()) {
        ImGui::TextDisabled("None yet. A run is kept here when the ending movie starts.");
    } else if (ImGui::BeginTable("##runs", 4, tf)) {
        ImGui::TableSetupColumn("when", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("time", ImGuiTableColumnFlags_WidthFixed, 5.6f * em);
        ImGui::TableSetupColumn("other", ImGuiTableColumnFlags_WidthFixed, 5.6f * em);
        ImGui::TableSetupColumn("note", ImGuiTableColumnFlags_WidthFixed, 7.0f * em);
        ImGui::TableNextRow();
        Header("FINISHED");
        Header(t == 0 ? "NO LOADS" : "REAL TIME");
        Header(t == 0 ? "REAL TIME" : "NO LOADS");
        Header("");
        int shown = 0;
        for (int k = int(history.size()) - 1; k >= 0 && shown < 50; k--, shown++) {
            const Past& r = history[size_t(k)];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(k);
            std::string label = When(r.when, true);
            if (ImGui::Selectable(label.c_str(), picked == k, ImGuiSelectableFlags_SpanAllColumns))
                picked = picked == k ? -1 : k;
            ImGui::PopID();
            double a = r.Splits(t)[kCount - 1], o = r.Splits(1 - t)[kCount - 1];
            Cell(a > 0 ? Format(a) : "-", r.pb[t] ? kGold : kText);
            Cell(o > 0 ? Format(o) : "-", muted);
            std::string note = r.cheats ? "cheats" : r.practice ? std::string("from ") + kAreas[r.first]
                               : r.pb[t]  ? "personal best"
                                          : "";
            Cell(note, r.cheats ? kRedHi : r.pb[t] ? kGold : muted);
        }
        ImGui::EndTable();
        if (picked >= 0 && picked < int(history.size())) {
            const Past& r = history[size_t(picked)];
            std::string title = "RUN OF " + When(r.when);
            for (char& c : title) c = char(std::toupper((unsigned char)c));
            Section(title.c_str());
            if (ImGui::BeginTable("##run", 4, tf)) {
                ImGui::TableSetupColumn("area", ImGuiTableColumnFlags_WidthStretch);
                for (int c = 0; c < 3; c++) ImGui::TableSetupColumn("t", ImGuiTableColumnFlags_WidthFixed, 5.6f * em);
                ImGui::TableNextRow();
                Header("AREA");
                Header("TIME THERE");
                Header("SPLIT");
                Header("VS BEST");
                const auto& sp = r.Splits(t);
                for (int i = r.first; i <= Reached(r, t); i++) {
                    if (sp[i] <= 0) continue;
                    ImGui::TableNextRow();
                    char label[48];
                    std::snprintf(label, sizeof label, "%02d  %s", i + 1, kAreas[i]);
                    Cell(label);
                    double there = i > r.first && sp[i - 1] > 0 ? sp[i] - sp[i - 1] : (i == 0 ? sp[i] : 0);
                    Cell(there > 0 ? Format(there) : "-", there > 0 ? kText : muted);
                    Cell(Format(sp[i]));
                    if (there > 0 && b.best[i] > 0) {
                        double d = there - b.best[i];
                        Cell(std::fabs(d) < 0.005 ? "best" : Format(d, true), std::fabs(d) < 0.005 ? kGold : muted);
                    } else {
                        Cell("-", muted);
                    }
                }
                ImGui::EndTable();
            }
        }
    }

    // starting again
    ImGui::Dummy(ImVec2(0, em * 0.8f));
    bool any = b.Total() > 0 || bests > 0 || !history.empty();
    if (!any) ImGui::BeginDisabled();
    static bool confirm = false;
    if (!confirm) {
        if (ImGui::Button("Clear all speedrun times")) confirm = true;
    } else {
        ImGui::TextUnformatted("Forget every best time and finished run?");
        ImGui::SameLine();
        if (ImGui::Button("Clear")) {
            std::lock_guard l(g_lock);
            g_bests[0] = g_bests[1] = Bests{};
            g_history.clear();
            std::error_code ec;
            std::filesystem::remove(BestsFile(), ec);
            std::filesystem::remove(HistoryFile(), ec);
            picked = -1;
            confirm = false;
            LOGR("speedrun: all times cleared");
        }
        ImGui::SameLine();
        if (ImGui::Button("Keep them")) confirm = false;
    }
    if (!any) ImGui::EndDisabled();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Kept in speedrun-times.txt and speedrun-history.txt beside the settings.");
    ImGui::PopStyleColor();
    // a test run's "menu_scroll F": the page scrolled to its foot from frame F, for a picture of the rest
    static const uint64_t scroll_at =
        app::Testing() ? std::strtoull(app::TestOption("menu_scroll").c_str(), nullptr, 10) : 0;
    if (scroll_at && app::TestFrames() >= scroll_at) ImGui::SetScrollHereY(1.0f);
}
#else
void DrawSpeedrunTimer() {}
void SpeedrunPage() {}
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
