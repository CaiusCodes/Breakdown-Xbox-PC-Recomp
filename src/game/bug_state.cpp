// What Breakdown tells an F8 bug mark (GameInfo::bug_state, sdk/runtime/app/bug_mark.cpp): the area and block loaded
// last, the player's position and facing, the PC settings that change play, and pad 1 over the last few seconds.
//
// The area: 0x2DF10 loads an area's block (0, "area/<name>", 3, a, b, callback, "BLK<letter>"; level_select.cpp calls
// it the same way for New Game). Each new area or block is also logged, so any log shows where the player went.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include <cstdlib>
#include <filesystem>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"  // SetPipelineStage
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

namespace breakdown {

bool PlayerPose(float pos[3], float& yaw, float& pitch);  // mouse_look.cpp
uint32_t PlayerObject();                                    // mouse_look.cpp
extern uint32_t g_frame_rate;                              // frame_rate.cpp
extern bool g_infinite_health;                             // cheats.cpp
extern bool g_mouse_look;                                  // mouse_look.cpp
extern std::string g_start_area;                           // level_select.cpp

namespace {

std::mutex g_lock;
std::string g_area, g_block;  // the last area load

using Clock = std::chrono::steady_clock;
struct Sample {
    Clock::time_point at;
    input::Pad pad;
};
std::deque<Sample> g_pad;  // pad 1's changes, the last kInputSeconds
constexpr double kInputSeconds = 5;

bool Same(const input::Pad& a, const input::Pad& b) {
    return a.buttons == b.buttons && std::equal(a.analog, a.analog + 8, b.analog) && a.lx / 8192 == b.lx / 8192 &&
           a.ly / 8192 == b.ly / 8192 && a.rx / 8192 == b.rx / 8192 && a.ry / 8192 == b.ry / 8192;
}

std::string Describe(const input::Pad& p) {
    static const char* const kButtons[] = {"Up", "Down", "Left", "Right", "Start", "Back", "LS", "RS"};
    static const char* const kAnalog[] = {"A", "B", "X", "Y", "Black", "White", "LT", "RT"};
    std::string s;
    for (int i = 0; i < 8; i++)
        if (p.buttons >> i & 1) s += std::string(s.empty() ? "" : "+") + kButtons[i];
    for (int i = 0; i < 8; i++)
        if (p.analog[i] > 0x40) s += std::string(s.empty() ? "" : "+") + kAnalog[i];
    char sticks[64] = "";
    if (std::abs(p.lx) > 8192 || std::abs(p.ly) > 8192 || std::abs(p.rx) > 8192 || std::abs(p.ry) > 8192)
        std::snprintf(sticks, sizeof(sticks), "%sL %.1f,%.1f R %.1f,%.1f", s.empty() ? "" : " ", p.lx / 32767.0,
                      p.ly / 32767.0, p.rx / 32767.0, p.ry / 32767.0);
    s += sticks;
    return s.empty() ? "nothing" : s;
}

}  // namespace

// keyboard_pad.cpp: pad 1 as the game reads it, every poll
input::Pad g_last_pad;  // pad 1 as the game last read it (cheats.cpp's no-clip)
input::Pad LastPad() {
    std::lock_guard l(g_lock);
    return g_last_pad;
}

void RecordPad(const input::Pad& pad) {
    std::lock_guard l(g_lock);
    g_last_pad = pad;
    Clock::time_point now = Clock::now();
    while (!g_pad.empty() && std::chrono::duration<double>(now - g_pad.front().at).count() > kInputSeconds &&
           g_pad.size() > 1)
        g_pad.pop_front();
    if (!g_pad.empty() && Same(g_pad.back().pad, pad)) return;
    if (g_pad.size() >= 200) g_pad.pop_front();
    g_pad.push_back({now, pad});
}

std::vector<std::string> BugState() {
    std::vector<std::string> out;
    char line[256];
    {
        std::lock_guard l(g_lock);
        // breakdown-recomp patch: a loaded save brings its area in by a path that is not followed yet, so with the
        // hero walking and no area seen the name is unknown, not missing (the position below still places the mark)
        float p[3], y = 0, pt = 0;
        std::string none = PlayerPose(p, y, pt) ? "(not known: a loaded save; the position below places the mark)"
                                                : "(none loaded yet: title or menus)";
        out.push_back("Area: " + (g_area.empty() ? none : g_area + " " + g_block));
    }
    float pos[3], yaw = 0, pitch = 0;
    if (PlayerPose(pos, yaw, pitch)) {
        std::snprintf(line, sizeof(line), "Player: at %.1f, %.1f, %.1f, facing %.1f degrees, looking %.1f degrees %s",
                      pos[0], pos[1], pos[2], yaw, std::fabs(pitch), pitch > 0 ? "down" : "up");
        out.push_back(line);
    } else {
        out.push_back("Player: not walking (a menu, a cutscene, the bed, or loading)");
    }
    // breakdown-recomp patch: the movement mode (+0x5FB8: 0 on foot, 0x0A hanging from a bar) and the action states
    // (+0x5AAE, +0x5AEC), so a mark on a ladder or a ledge says which mode the mouse must leave alone (mouse_look.cpp)
    if (uint32_t pl = PlayerObject(); pl && mem::IsCommitted(pl) && mem::IsCommitted(pl + 0x7FFF)) {
        // +0x5094: 0x12 on foot, 0x20 on a ladder (mouse_look.cpp)
        // +0x5198: 3 on a ladder, 2 after a bar (mouse_look.cpp); the view pitch at the view controller's +0x18
        std::snprintf(line, sizeof(line), "Movement: mode %d, action %04X, hold %d, states %04X %04X %04X %04X",
                      int32_t(kernel::R32(pl + 0x5FB8)), kernel::R16(pl + 0x5094), int32_t(kernel::R32(pl + 0x5198)),
                      kernel::R16(pl + 0x5AAE), kernel::R16(pl + 0x5AEC), kernel::R16(pl + 0x6022),
                      kernel::R16(pl + 0x601E));
        out.push_back(line);
    }
    // the player object's first 0x8000 bytes beside the mark, to compare states (walking against hanging from a bar, say)
    // by diffing two marks; 32 KB a mark, on unless BD_PLAYER_DUMP=0
    if (const char* e = std::getenv("BD_PLAYER_DUMP"); !e || e[0] != '0') {
        if (uint32_t pl = PlayerObject(); pl && mem::IsCommitted(pl) && mem::IsCommitted(pl + 0x7FFF)) {
            std::time_t t = std::time(nullptr);
            std::tm tm{};
#ifdef _WIN32
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);  // breakdown-recomp: the Linux harness
#endif
            std::snprintf(line, sizeof(line), "player-%04d%02d%02d-%02d%02d%02d-%08X.bin", tm.tm_year + 1900, tm.tm_mon + 1,
                          tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, pl);
            std::filesystem::path f = app::Paths().logs / "bugs" / line;
#ifdef _WIN32
            FILE* o = _wfopen(f.c_str(), L"wb");
#else
            FILE* o = std::fopen(f.c_str(), "wb");
#endif
            if (o) {
                fwrite(kernel::HostPtr(pl), 1, 0x8000, o);
                fclose(o);
                out.push_back(std::string("Player object dump: ") + line);
            }
        }
    }
    static const char* const kRates[] = {"30", "60", "120", "144", "165", "240", "display"};
    std::snprintf(line, sizeof(line), "Settings: %s fps, infinite health %s, mouse look %s, level select %s",
                  kRates[g_frame_rate < 7 ? g_frame_rate : 0], g_infinite_health ? "on" : "off",
                  g_mouse_look ? "on" : "off", g_start_area.empty() ? "off" : g_start_area.c_str());
    out.push_back(line);
    std::lock_guard l(g_lock);
    Clock::time_point now = Clock::now();
    out.push_back("Pad 1 over the last seconds (keyboard and controller, as the game read them):");
    for (const Sample& s : g_pad) {
        double ago = std::chrono::duration<double>(now - s.at).count();
        if (ago > kInputSeconds && &s != &g_pad.back()) continue;
        std::snprintf(line, sizeof(line), "  %5.2f s ago: %s", ago, Describe(s.pad).c_str());
        out.push_back(line);
    }
    return out;
}

}  // namespace breakdown

// an area's block loads: (0, name, 3, a, b, callback, block)
X86_EXTERN_FUNC(__imp__sub_0002DF10);
X86_FUNC(sub_0002DF10) {
    uint32_t name = kernel::R32(ctx.esp + 8), block = kernel::R32(ctx.esp + 0x1C);
    if (name && mem::IsCommitted(name) && block && mem::IsCommitted(block)) {
        std::string n = kernel::ReadCString(name, 64), b = kernel::ReadCString(block, 16);
        if (b.compare(0, 3, "BLK") != 0) b.clear();  // other callers pass something else there
        if (n.compare(0, 5, "area/") == 0) {
            std::lock_guard l(breakdown::g_lock);
            if (b.empty() && n == breakdown::g_area) b = breakdown::g_block;
            if (n != breakdown::g_area || b != breakdown::g_block) {
                breakdown::g_area = n, breakdown::g_block = b;
                LOGR("breakdown: area %s %s", n.c_str(), b.c_str());
                gpu::SetPipelineStage(n);  // the area's recorded pipelines are built while it loads
            }
        }
    }
    __imp__sub_0002DF10(ctx, base);
}
