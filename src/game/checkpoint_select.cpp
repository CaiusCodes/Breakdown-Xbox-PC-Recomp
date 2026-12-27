// Checkpoint select: New Game starts at a checkpoint the player has already reached, with that moment's story,
// weapons, items and health (j, 2026-12-27: "Checkpoints you have reached").
//
// The game keeps one snapshot of the running game in memory, the save buffer (*(*(0x2A8E08) + 0x3C), 0x1FC50 bytes,
// exactly what Save writes to data.sav and Load reads back). Two routines fill it:
// - 0x29E00 (checkpoint name): a checkpoint, an EV_TYPE_LOAD with SAVE_POINT 1 in an area's .evd (save_cpXXy_NN,
//   159 of them; save_cpai.. ones come from scripts). It sets bit 2 of the flags at +4;
// - 0x28030: an area's start ("AREA START SAVE"), flags 1.
// Both sign the buffer (0x12E40) and return 0. The name is at +0x120, the area ("area/<name>") at +0x90, the block at
// +0xB8. The table at 0x270988 (16 bytes: name, two text numbers, a location number) lists every start and checkpoint
// in story order.
//
// Each time one of them succeeds the buffer is copied to <saves>/checkpoints/<name>.sav, the latest reach winning.
// Load Game reads data.sav into the buffer and then calls 0x1CAC0, which sets the title task (0x1C130) to state 6:
// with bit 1 or 2 set (0x27F40) it resumes from the buffer (0x2AE80: a checkpoint through task 0x2A920, an area start
// through 0x2AC10). New Game, after the difficulty, calls 0x1CB20 (title state 0x12). With a checkpoint chosen, that
// call puts the kept copy in the buffer and goes on as Load Game does, so the game resumes from it with its own code.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"
#ifdef BREAKDOWN_APP
#include "app/app.h"
#endif

namespace breakdown {

// the checkpoint New Game starts at (a name from the table at 0x270988), empty for none; not saved
std::string g_start_checkpoint;
// breakdown-recomp patch (bug hunt 2026-12-27): the game being played began at the level select (level_select.cpp
// sets it at New Game, Load Game and a checkpoint start clear it). Its snapshots have a new game's story, weapons and
// items wherever it starts, so keeping them would put a weaker copy over a checkpoint the player reached in the story.
bool g_level_select_game = false;
// breakdown-recomp patch (bug hunt 2026-12-27): the game being played resumed at a checkpoint through New Game, and
// that checkpoint's area (speedrun_timer.cpp: never a full run, which New Game would otherwise look like)
bool g_checkpoint_game = false;
std::string g_checkpoint_area;
void SpeedrunCheckpoint();  // speedrun_timer.cpp

namespace {

constexpr uint32_t kGame = 0x2A8E08;       // the save manager: +0x3C the buffer's holder
constexpr uint32_t kBufferBytes = 0x1FC50;  // data.sav's size
constexpr uint32_t kStarts = 0x270988;      // name, a, b, location; 16 bytes each, story order
constexpr uint32_t kNameAt = 0x120, kAreaAt = 0x90;

std::mutex g_mutex;  // the folder: written on the game thread, listed by the menu

std::filesystem::path Folder() {
#ifdef BREAKDOWN_APP
    if (app::Testing()) return app::TestOut() / "hdd" / "checkpoints";  // a test run's own hard disk
    return app::Paths().saves / "checkpoints";
#else
    const char* env = std::getenv("BD_CHECKPOINTS");  // harness
    return env ? std::filesystem::path(env) : std::filesystem::path("checkpoints");
#endif
}

uint32_t Buffer() {
    uint32_t game = kernel::R32(kGame);
    if (!game) return 0;
    uint32_t holder = kernel::R32(game + 0x3C);
    return holder ? kernel::R32(holder) : 0;
}

std::string Text(uint32_t va, size_t max) {
    const char* p = static_cast<const char*>(kernel::HostPtr(va));
    return std::string(p, strnlen(p, max));
}

// a name safe as a file name: the game's are letters, digits and _
bool Plain(const std::string& s) {
    if (s.empty() || s.size() > 31) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

// the snapshot just made: keep it under its name
void Keep(const char* who) {
    uint32_t buf = Buffer();
    if (!buf) return;
    std::string name = Text(buf + kNameAt, 32), area = Text(buf + kAreaAt, 40);
    if (!Plain(name)) {
        LOGR("breakdown: checkpoint select: %s snapshot with an odd name, not kept", who);
        return;
    }
    if (g_level_select_game) {
        LOGR("breakdown: checkpoint select: %s %s not kept (a level select game)", who, name.c_str());
        return;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    std::error_code ec;
    std::filesystem::path dir = Folder();
    std::filesystem::create_directories(dir, ec);
    std::filesystem::path file = dir / (name + ".sav"), part = dir / (name + ".sav.part");
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(static_cast<const char*>(kernel::HostPtr(buf)), kBufferBytes);
        if (!out) {
            LOGR("breakdown: checkpoint select: could not write %s", file.filename().string().c_str());
            return;
        }
    }
    std::filesystem::rename(part, file, ec);
    if (ec) {
        std::filesystem::remove(part, ec);
        return;
    }
    LOGR("breakdown: checkpoint select: kept %s (%s)", name.c_str(), area.c_str());
}

// the chosen copy into the buffer; false leaves the buffer alone
bool Put(const std::string& name) {
    uint32_t buf = Buffer();
    if (!buf || !Plain(name)) return false;
    std::vector<char> data(kBufferBytes);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        std::ifstream in(Folder() / (name + ".sav"), std::ios::binary);
        if (!in.read(data.data(), kBufferBytes) || in.peek() != std::ifstream::traits_type::eof()) return false;
    }
    uint32_t flags;
    std::memcpy(&flags, data.data() + 4, 4);
    if (!(flags & 3) || std::string(data.data() + kNameAt, strnlen(data.data() + kNameAt, 32)) != name) return false;
    std::memcpy(kernel::HostPtr(buf), data.data(), kBufferBytes);
    return true;
}

// chapter code (save_cp<code>_NN) -> area, from the areas' .evd files
struct Chapter {
    const char* code;
    const char* area;
};
constexpr Chapter kChapters[] = {{"02a", "hon_under"}, {"02b", "bettou"}, {"03", "hon_hon"},  {"04", "plant"},
                                 {"05a", "labo1"},     {"05b", "labo2"},  {"06a", "shaft"},   {"06b", "kyodo1"},
                                 {"06c", "gesui"},     {"06d", "tunnel2"}, {"07a", "park"},   {"07b", "hill"},
                                 {"07c", "silo"},      {"08a", "future"}, {"08b", "future2"}, {"09a", "park2"},
                                 {"09b", "hill2"},     {"09c", "silo2"},  {"09d", "axis"},    {"09e", "park3"}};

// how the menu names a start: "hon_under  start", "hon_under  checkpoint 3", "hon_under  event 1"
std::string Label(const std::string& name) {
    auto from = [&](const char* prefix, const char* kind, int first) -> std::string {
        size_t n = std::strlen(prefix);
        if (name.compare(0, n, prefix) != 0) return {};
        size_t bar = name.find('_', n);
        if (bar == std::string::npos) return {};
        std::string code = name.substr(n, bar - n);
        int number = std::atoi(name.c_str() + bar + 1) - first + 1;
        for (const Chapter& c : kChapters)
            if (code == c.code) return std::string(c.area) + "  " + kind + " " + std::to_string(number);
        return {};
    };
    if (std::string s = from("save_cpai", "event", 1); !s.empty()) return s;
    if (std::string s = from("save_cp", "checkpoint", 2); !s.empty()) return s;
    return name + "  start";
}

}  // namespace

// the kept checkpoints in story order: (name, label)
std::vector<std::pair<std::string, std::string>> KeptCheckpoints() {
    std::vector<std::string> have;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        std::error_code ec;
        for (auto it = std::filesystem::directory_iterator(Folder(), ec); !ec && it != std::filesystem::directory_iterator();
             it.increment(ec)) {
            if (it->path().extension() != ".sav") continue;
            std::string stem = it->path().stem().string();
            if (Plain(stem) && it->file_size(ec) == kBufferBytes) have.push_back(stem);
        }
    }
    std::vector<std::pair<std::string, std::string>> out;
    for (uint32_t e = kStarts; e < kStarts + 0x10 * 512; e += 0x10) {
        uint32_t p = kernel::R32(e);
        if (!p) break;
        std::string name = Text(p, 32);
        if (std::find(have.begin(), have.end(), name) != have.end()) out.emplace_back(name, Label(name));
    }
    return out;
}

}  // namespace breakdown

// (checkpoint name): a checkpoint's snapshot into the save buffer; 0 when made
X86_EXTERN_FUNC(__imp__sub_00029E00);
X86_FUNC(sub_00029E00) {
    __imp__sub_00029E00(ctx, base);
    if (ctx.eax == 0) breakdown::Keep("checkpoint");
}

// an area start's snapshot into the save buffer; 0 when made
X86_EXTERN_FUNC(__imp__sub_00028030);
X86_FUNC(sub_00028030) {
    __imp__sub_00028030(ctx, base);
    if (ctx.eax == 0) breakdown::Keep("area start");
}

// (): the title task resumes from the save buffer (state 6): Load Game, and a checkpoint start below
X86_EXTERN_FUNC(__imp__sub_0001CAC0);
X86_FUNC(sub_0001CAC0) {
    breakdown::g_level_select_game = false;
    breakdown::g_checkpoint_game = false;
    __imp__sub_0001CAC0(ctx, base);
}

// New Game, after the difficulty: the title task goes on to a new game (state 0x12). With a checkpoint chosen and
// its copy loaded, it goes on as Load Game does after reading data.sav (0x1CAC0: state 6).
X86_EXTERN_FUNC(__imp__sub_0001CB20);
X86_FUNC(sub_0001CB20) {
    std::string name = breakdown::g_start_checkpoint;
    breakdown::g_checkpoint_game = false;
    if (name.empty() || !breakdown::Put(name)) {
        if (!name.empty()) LOGR("breakdown: checkpoint select: %s could not be loaded, a new game starts", name.c_str());
        __imp__sub_0001CB20(ctx, base);
        return;
    }
    LOGR("breakdown: checkpoint select: new game resumes at %s", name.c_str());
    kernel::CallGuest(ctx, 0x1CAC0, {});
    {
        std::string area = breakdown::Text(breakdown::Buffer() + breakdown::kAreaAt, 40);  // "area/<name>"
        breakdown::g_checkpoint_area = area.compare(0, 5, "area/") == 0 ? area.substr(5) : "";
        breakdown::g_checkpoint_game = true;
        breakdown::SpeedrunCheckpoint();
    }
    kernel::Return(ctx, 0, 0);
}
