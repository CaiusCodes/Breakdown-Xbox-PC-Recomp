// Level select (a test aid for now): New Game starts in another area, the hero standing at its entrance.
//
// New Game (the title task, 0x1C652) calls 0x2BFC0 (start index 0, 1, 0), which loads "area/opening" through 0x2DF10
// (0, name, 3, a, b, 0x2BF70, "BLKA"), then builds the hero's matrix (0x18C180 translate -296, -143, 94; 0x18C120
// turn 0) and makes the hero from it (0x3F2B0, its only caller). Index 0x100 is the Extras backdrop; other indexes
// read a developer start list (0x2A8E38: area, block letter at +0x17, x y z turn at +0x40) that the retail game leaves
// empty. With an area chosen, index 0 loads that area and the hero's matrix is moved to the area's entrance.
//
// Areas share one coordinate system. An area's entrance is found in the game's event data
// (romdata/area/<area>/<area>[_<block>].evd: records of named fields; an observe repeats its LOOK_ and MOVE_ fields per
// look and move): another area's EV_TYPE_LOAD with NAME_ID "AREA" and LOAD_FILENAME "area/<this area>" is started by an
// EV_TYPE_OBSERVE_AND/OR (a MOVE_TGT the load) watching an EV_TYPE_AREAHIT (a LOOK_TGT, MODE 2: the hero inside), the
// doorway. The same observe often moves the hero into the new area, and that is where the hero starts:
// - moves of HERO POSITION_X/Y/Z (and ROTATION_Y, degrees) put the hero at an exact spot (park3 to ending);
// - a move with subject HERO_JMP_SET names an areahit the hero jumps to (HERO_JMP_GO on the doorway), as on lifts
//   (plant to labo1, hill_D to silo). The hero stands just over it, facing the area's nearest walk points.
// A doorway that moves nothing keeps the hero where they stand while the next area loads. Without a doorway (the
// first area after the opening is reached by a script), the first EV_TYPE_AREAHIT of the area's first block (the
// trigger that loads its second block) is used, else a character's start in that block (EV_TYPE_CHAR_CREATE, BLOCK
// holds its block letters), else any block's trigger. The block loaded first is the one the area's own .evd loads from
// the start (an EV_TYPE_LOAD with MODE 1), else block A.
//
// Such a doorway or trigger can be in mid air or on the far side of the doorway, where nothing of this area is loaded,
// and the hero would fall. So there the hero stands on the area's AI walk point (EV_TYPE_NETWORK_PT, on walkable floor,
// in the area's own .evd) nearest that spot, facing the first block's trigger, or away from the doorway. When that
// walk point is a floor above the doorway (hon_hon: its roof, where the city beyond is not loaded yet), the hero
// stands in the doorway instead, facing on from the area before. A jump that lands on the area's own lift (an observe
// starts an EV_TYPE_MVOBJ once the hero is in the landing's areahit: axis) keeps the hero on it for the ride, facing
// the object nearest the lift's foot (the floor slabs they step onto).
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

namespace breakdown {

// the area to start in (a name from the table at 0x2439D8), empty for the opening
std::string g_start_area;
extern bool g_level_select_game;  // checkpoint_select.cpp: this game began at the level select
// the spot, "x,y,z", "x,y,z,turn" (degrees, 0 faces +z) or "x,y,z,turn,block" (a letter, the block loaded first),
// empty to find the entrance
std::string g_start_spot;

namespace {

constexpr uint32_t kAreas = 0x2439D8;  // name[16] and more, 0x24 bytes each
constexpr uint32_t kAreaBytes = 0x24;

std::string Area() {
#if !defined(BREAKDOWN_APP)
    if (const char* env = std::getenv("BD_AREA")) return env;  // harness
#endif
    return g_start_area;
}

}  // namespace

// breakdown-recomp patch (bug hunt 2026-12-28): intro_skip.cpp: an area is chosen in the level select, so New Game's
// opening credits are not played (a skip press during them was missed once in 21 starts in tests)
bool LevelSelectChosen() {
    std::string area = Area();
    return !area.empty() && area != "opening";
}

namespace {

std::string Spot() {
#if !defined(BREAKDOWN_APP)
    if (const char* env = std::getenv("BD_START")) return env;  // harness
#endif
    return g_start_spot;
}

// a field of an event record: 0 a number, 1 a float, 3 a string
struct Field {
    uint32_t type = 0;
    int32_t i = 0;
    float f = 0;
    std::string s;
};
// a record: its fields by name (a repeated name keeps its last value) and in order (an observe repeats its LOOK_ and
// MOVE_ fields once per look and move)
struct Event {
    std::unordered_map<std::string, Field> by_name;
    std::vector<std::pair<std::string, Field>> fields;
};

// .evd: ".evd" magic, then at +0x10 the offset table's place, the count and the records' base; a record is a field
// count, then per field a 32-byte name, its type and its value (a string: its offset from the record)
std::vector<Event> ParseEvd(const std::vector<uint8_t>& d) {
    std::vector<Event> out;
    auto u32 = [&](size_t o) {
        uint32_t v = 0;
        if (o + 4 <= d.size()) std::memcpy(&v, &d[o], 4);
        return v;
    };
    auto text = [&](size_t o, size_t max) {
        size_t n = 0;
        while (n < max && o + n < d.size() && d[o + n]) n++;
        return std::string(reinterpret_cast<const char*>(d.data() + o), n);
    };
    if (d.size() < 0x20 || std::memcmp(d.data(), ".evd", 4)) return out;
    uint32_t table = u32(0x10), count = u32(0x14), records = u32(0x18);
    if (size_t(table) + size_t(count) * 4 > d.size()) return out;
    out.reserve(count);
    for (uint32_t n = 0; n < count; n++) {
        size_t r = size_t(records) + u32(table + n * 4);
        uint32_t fields = u32(r);
        if (r + 4 + size_t(fields) * 0x28 > d.size()) break;
        Event e;
        for (uint32_t k = 0; k < fields; k++) {
            size_t a = r + 4 + size_t(k) * 0x28;
            Field f;
            f.type = u32(a + 0x20);
            uint32_t v = u32(a + 0x24);
            f.i = int32_t(v);
            std::memcpy(&f.f, &v, 4);
            if (f.type == 3 && r + v < d.size()) f.s = text(r + v, 256);
            std::string name = text(a, 0x20);
            e.fields.emplace_back(name, f);
            e.by_name[name] = std::move(f);
        }
        out.push_back(std::move(e));
    }
    return out;
}

std::string Str(const Event& e, const char* k) {
    auto it = e.by_name.find(k);
    return it == e.by_name.end() ? std::string() : it->second.s;
}

float Val(const Field& f) { return f.type == 1 ? f.f : float(f.i); }

std::optional<float> Num(const Event& e, const char* k) {
    auto it = e.by_name.find(k);
    if (it == e.by_name.end()) return std::nullopt;
    return Val(it->second);
}

struct Spot3 {
    float x, y, z;
};

// a field that is 0 can be left out of a record
std::optional<Spot3> Position(const Event& e) {
    auto x = Num(e, "POSITION_X"), y = Num(e, "POSITION_Y"), z = Num(e, "POSITION_Z");
    if (!x && !y && !z) return std::nullopt;
    return Spot3{x.value_or(0), y.value_or(0), z.value_or(0)};
}

constexpr float kLift = 5.0f;  // over an areahit's position (about 10-30 over the floor, below its box's centre)

float Dist2(const Spot3& a, const Spot3& b) {
    float dx = a.x - b.x, dy = (a.y - b.y) * 3.0f, dz = a.z - b.z;  // a floor above or below counts for more
    return dx * dx + dy * dy + dz * dz;
}

// an area's event files: its own, then its blocks' (A, B, ...)
// breakdown-recomp patch (bug hunt 2026-12-27): kept once read. FindStart reads every area before the chosen one
// looking for its doorway, on the game thread at New Game: 30 ms for hon_under, up to 476 ms for park2 (one frozen
// frame each time). Each area's files are now read and parsed once a session (the game files never change under it).
std::vector<std::pair<std::string, std::vector<Event>>> AreaEvents(const std::string& area) {
    static std::map<std::string, std::vector<std::pair<std::string, std::vector<Event>>>> cache;
    if (auto it = cache.find(area); it != cache.end()) return it->second;
    auto& out = cache[area];  // (file name, records)
    std::vector<std::string> names{area};
    for (char b = 'A'; b <= 'L'; b++) names.push_back(area + "_" + b);
    for (const std::string& n : names) {
        std::vector<uint8_t> d;
        if (!kernel::ReadGameFile("D:\\romdata\\area\\" + area + "\\" + n + ".evd", d)) continue;
        out.emplace_back(n, ParseEvd(d));
    }
    return out;
}

// an observe's looks or moves, in order: a target, a subject (a field name) and a value
// an observe's looks or moves, in order: a target, a subject (a field name), a value and flags
struct Step {
    std::string tgt, subject;
    Field value;
    int flag = 0;
};
std::vector<Step> Steps(const Event& o, const char* kind) {
    std::vector<Step> out;
    std::string k = kind, tgt = k + "_TGT", subject = k + "_SUBJECT", value = k + "_VALUE", flag = k + "_FLAG";
    for (const auto& [name, f] : o.fields) {
        if (name == tgt) out.push_back({f.s, {}, {}, 0});
        else if (out.empty()) continue;
        else if (name == subject) out.back().subject = f.s;
        else if (name == value) out.back().value = f;
        else if (name == flag) out.back().flag = int(Val(f));
    }
    return out;
}

using Files = std::vector<std::pair<std::string, std::vector<Event>>>;

// a record by NAME or NAME_ID (of one TYPE, or any when type is null): in this file, else in the area's other files
const Event* Named(const Files& files, size_t file, const std::string& name, const char* type) {
    auto in = [&](const std::vector<Event>& evs) -> const Event* {
        for (const Event& a : evs)
            if ((!type || Str(a, "TYPE") == type) && (Str(a, "NAME") == name || Str(a, "NAME_ID") == name)) return &a;
        return nullptr;
    };
    if (const Event* a = in(files[file].second)) return a;
    for (size_t f = 0; f < files.size(); f++)
        if (f != file)
            if (const Event* a = in(files[f].second)) return a;
    return nullptr;
}
const Event* AreaHit(const Files& files, size_t file, const std::string& name) {
    return Named(files, file, name, "EV_TYPE_AREAHIT");
}

// how the hero enters an area from another: the trigger there, and where the game puts the hero
struct Entry {
    Spot3 door{};                  // the trigger the hero walks into (or the lift they ride)
    std::optional<Spot3> at;       // set by the observe: a hero move or a jump
    std::optional<float> degrees;  // the hero's turn, from a hero move
    bool exact = false;            // at is an absolute hero move
    bool relative = false;         // at is the door moved by a relative hero move (MOVE_FLAG 32)
    bool jump = false;             // at is the areahit a jump lands on
    std::string how;
};

// the observe in this file that runs the load named target
std::optional<Entry> EntryOf(const Files& files, size_t file, const std::string& target) {
    const std::vector<Event>& evs = files[file].second;
    for (const Event& o : evs) {
        std::string type = Str(o, "TYPE");
        if (type != "EV_TYPE_OBSERVE_AND" && type != "EV_TYPE_OBSERVE_OR") continue;
        auto moves = Steps(o, "MOVE");
        if (std::none_of(moves.begin(), moves.end(), [&](const Step& m) { return m.tgt == target; })) continue;
        auto looks = Steps(o, "LOOK");
        const Event* hit = nullptr;  // the trigger: an areahit watched for MODE 2 (the hero inside), else any
        for (const Step& l : looks)
            if (const Event* a = AreaHit(files, file, l.tgt); a && (!hit || (l.subject == "MODE" && Val(l.value) == 2))) hit = a;
        const Event *jump_to = nullptr, *jump_from = nullptr;  // a jump (a lift): HERO_JMP_SET on the arrival areahit
        for (const Step& m : moves) {
            if (m.subject == "HERO_JMP_SET") jump_to = AreaHit(files, file, m.tgt);
            if (m.subject == "HERO_JMP_GO") jump_from = AreaHit(files, file, m.tgt);
        }
        if (!hit) hit = jump_from;  // a lift started by its own object: the jump starts in its areahit
        for (size_t i = 0; !hit && i < looks.size(); i++)  // else whatever is watched, if it has a place
            if (const Event* a = Named(files, file, looks[i].tgt, nullptr); a && Position(*a)) hit = a;
        auto door = hit ? Position(*hit) : std::nullopt;
        if (!door) continue;
        Entry en;
        en.door = *door;
        Spot3 hero = *door, delta{};
        bool moved = false;
        for (const Step& m : moves) {
            if (m.tgt != "HERO") continue;
            bool rel = m.flag & 32;  // added to where the hero stands (plant from hon_hon)
            float* c = m.subject == "POSITION_X" ? (rel ? &delta.x : &hero.x)
                       : m.subject == "POSITION_Y" ? (rel ? &delta.y : &hero.y)
                       : m.subject == "POSITION_Z" ? (rel ? &delta.z : &hero.z)
                                                   : nullptr;
            if (c) *c = Val(m.value), moved = true, en.relative |= rel;
            if (m.subject == "ROTATION_Y" && !rel) en.degrees = Val(m.value);
        }
        if (moved && en.relative) {
            en.at = Spot3{door->x + delta.x, door->y + delta.y, door->z + delta.z};
            en.how = ", moved on by the doorway";
        } else if (moved) {
            en.at = hero, en.exact = true, en.how = ", moved there by the doorway";
        } else if (jump_to) {
            if (auto p = Position(*jump_to)) en.at = *p, en.jump = true, en.how = ", jumping to " + Str(*jump_to, "NAME");
        }
        return en;
    }
    return std::nullopt;
}

// an observe of the area that starts a moving object (a lift) once the hero is in an areahit at about this spot: the
// hero rides it on from there (axis: silo2's lift lands the hero on axis's own lift, which takes them 1300 down). The
// object's own position, where it rests, or null
std::optional<Spot3> RideFrom(const Files& files, const Spot3& at) {
    for (size_t f = 0; f < files.size(); f++)
        for (const Event& o : files[f].second) {
            std::string type = Str(o, "TYPE");
            if (type != "EV_TYPE_OBSERVE_AND" && type != "EV_TYPE_OBSERVE_OR") continue;
            bool here = false;
            for (const Step& l : Steps(o, "LOOK"))
                if (l.subject == "MODE" && Val(l.value) == 2)
                    if (const Event* a = Named(files, f, l.tgt, "EV_TYPE_AREAHIT"))
                        if (auto p = Position(*a)) {
                            float dx = p->x - at.x, dy = p->y - at.y, dz = p->z - at.z;
                            here |= dx * dx + dy * dy + dz * dz < 100.0f * 100.0f;
                        }
            if (!here) continue;
            for (const Step& m : Steps(o, "MOVE"))
                if (const Event* lift = m.subject == "MODE" ? Named(files, f, m.tgt, "EV_TYPE_MVOBJ") : nullptr)
                    if (auto p = Position(*lift)) return p;
        }
    return std::nullopt;
}

// the area's object nearest a lift's foot at about its height, past the lift itself: what the hero steps onto (axis:
// floating floor slabs, with a drop between them)
std::optional<Spot3> StepOnto(const Files& files, const Spot3& foot) {
    std::optional<Spot3> best;
    float best_d = 300.0f * 300.0f;
    for (const auto& [name, evs] : files)
        for (const Event& e : evs) {
            if (Str(e, "TYPE") != "EV_TYPE_OBJ") continue;
            auto p = Position(e);
            if (!p || std::fabs(p->y - foot.y) > 60.0f) continue;
            float dx = p->x - foot.x, dz = p->z - foot.z, d = dx * dx + dz * dz;
            if (d > 30.0f * 30.0f && d < best_d) best = p, best_d = d;
        }
    return best;
}

std::vector<std::string> AreaNames() {
    std::vector<std::string> v;
    for (uint32_t i = 0; i < 32; i++) {
        std::string n = kernel::ReadCString(kAreas + i * kAreaBytes, 16);
        if (n.empty()) break;
        v.push_back(n);
    }
    return v;
}

struct Start {
    Spot3 at{};
    std::optional<float> turn;  // 16-bit angle units
    std::string block = "BLKA";
    std::string how;
};

// the area's entrance, its facing and its first block
std::optional<Start> FindStart(const std::string& area) {
    Start s;
    auto own = AreaEvents(area);
    if (own.empty()) {
        LOGR("breakdown: level select: no event data for area %s", area.c_str());
        return std::nullopt;
    }
    for (const Event& e : own.front().second)  // the area's own file: the block it loads from the start
        if (Str(e, "TYPE") == "EV_TYPE_LOAD" && Num(e, "MODE").value_or(0) == 1 && Str(e, "NAME_ID").rfind("BLK", 0) == 0) {
            s.block = Str(e, "NAME_ID");
            break;
        }
    std::string letter = s.block.substr(3), first = area + "_" + letter;
    std::optional<Spot3> door, inner;
    std::optional<Entry> entry;
    std::string inner_how;
    for (auto& [name, evs] : own)
        if (name == first)
            for (const Event& e : evs)
                if (Str(e, "TYPE") == "EV_TYPE_AREAHIT" && (inner = Position(e))) {
                    inner_how = "the trigger of " + first;
                    break;
                }
    if (!inner)  // a character that starts in the first block
        for (const Event& e : own.front().second)
            if (Str(e, "TYPE") == "EV_TYPE_CHAR_CREATE" && Str(e, "BLOCK").find(letter) != std::string::npos &&
                (inner = Position(e))) {
                inner_how = "a character's start in " + first;
                break;
            }
    for (size_t f = 1; !inner && f < own.size(); f++)  // any block's trigger
        for (const Event& e : own[f].second)
            if (Str(e, "TYPE") == "EV_TYPE_AREAHIT" && (inner = Position(e))) {
                inner_how = "the trigger of " + own[f].first;
                break;
            }
    std::vector<std::pair<Spot3, std::string>> walk;  // AI walk points: on floors
    for (const Event& e : own.front().second)
        if (Str(e, "TYPE") == "EV_TYPE_NETWORK_PT")
            if (auto p = Position(e)) walk.emplace_back(*p, Str(e, "NAME"));
    const std::string want = "area/" + area;
    std::optional<Spot3> came_from;  // the walk point of the area before nearest its doorway
    for (const std::string& other : AreaNames()) {
        if (other == area) continue;
        Files files = AreaEvents(other);
        for (size_t f = 0; f < files.size() && !door; f++)
            for (const Event& e : files[f].second)
                if (Str(e, "TYPE") == "EV_TYPE_LOAD" && Str(e, "NAME_ID") == "AREA" && Str(e, "LOAD_FILENAME") == want &&
                    (entry = EntryOf(files, f, Str(e, "NAME")))) {
                    door = entry->door;
                    s.how = "the doorway from " + files[f].first + entry->how;
                    break;
                }
        if (!door) continue;
        float best = 1e30f;
        for (const Event& e : files.front().second)
            if (Str(e, "TYPE") == "EV_TYPE_NETWORK_PT")
                if (auto p = Position(e); p && Dist2(*p, *door) < best) best = Dist2(*p, *door), came_from = p;
        break;
    }
    // the hero's forward is (-sin, 0, cos) of the turn (0x18C130)
    auto face = [&](float dx, float dz) {
        if (dx * dx + dz * dz < 50.0f * 50.0f) return false;
        s.turn = std::atan2(-dx, dz) * 65536.0f / 6.2831853f;
        return true;
    };
    auto nearest_walk = [&](const Spot3& p) {
        float best = 1e30f;
        for (auto& w : walk) best = std::min(best, Dist2(w.first, p));
        return std::sqrt(best);
    };
    // a jump's areahit can be over a structure (labo1), and a relative move is from somewhere in the doorway: onto the
    // nearest floor. But where the area's own lift takes the hero on from the landing, the hero stays on it, when no
    // floor is near (labo1's landing is on a hut roof beside its floor, axis's 1300 over it)
    std::optional<Spot3> ride;
    if (entry && entry->jump && entry->at && !walk.empty()) {
        Spot3 landing = *entry->at;
        landing.y += kLift;
        bool floor_far_below = std::all_of(walk.begin(), walk.end(), [&](const auto& w) {
            return w.first.y < landing.y - 300.0f || Dist2(w.first, landing) > 1000.0f * 1000.0f;
        });
        if (floor_far_below) ride = RideFrom(own, landing);
    }
    // a jump that lands far from any floor of this area, on no lift, is a script's (tunnel2 to park: 4568 from the
    // nearest walk point, a black void): the area's own trigger or a character's start is a better guess
    if (entry && entry->jump && entry->at && !ride && inner && !walk.empty() && nearest_walk(*entry->at) > 1500.0f) {
        entry.reset();
        door.reset();
        inner_how += " (the jump from the area before lands far from any floor here)";
    }
    if (entry && entry->at) {  // where the game itself puts the hero
        s.at = *entry->at;
        if (!entry->exact) s.at.y += kLift;  // an areahit's position is a little over the floor
        if (ride) s.how += ", riding the area's lift on";
        if (!entry->exact && !ride && !walk.empty()) {
            auto best = std::min_element(walk.begin(), walk.end(), [&](const auto& a, const auto& b) {
                return Dist2(a.first, s.at) < Dist2(b.first, s.at);
            });
            if (float d = std::sqrt(Dist2(best->first, s.at)); !entry->relative || d < 300.0f) {
                char note[96];
                std::snprintf(note, sizeof note, ", on walk point %s %.0f away", best->second.c_str(), d);
                s.how += note;
                s.at = best->first;
            }
        }
        std::optional<Spot3> step = ride ? StepOnto(own, *ride) : std::nullopt;
        if (entry->degrees) {  // degrees, 0 facing +z like the given spot's turn
            s.turn = *entry->degrees * 65536.0f / 360.0f;
        } else if (step && face(step->x - ride->x, step->z - ride->z)) {  // off the lift where it stops
        } else if (!walk.empty()) {  // toward the walk points nearby: into the area
            std::vector<std::pair<float, Spot3>> near;
            for (auto& w : walk) near.emplace_back(Dist2(w.first, s.at), w.first);
            size_t n = std::min<size_t>(8, near.size());
            std::partial_sort(near.begin(), near.begin() + n, near.end(),
                              [](const auto& a, const auto& b) { return a.first < b.first; });
            float cx = 0, cz = 0;
            for (size_t i = 0; i < n; i++) cx += near[i].second.x / n, cz += near[i].second.z / n;
            if (!face(cx - s.at.x, cz - s.at.z) && inner) face(inner->x - s.at.x, inner->z - s.at.z);
        } else if (inner) {
            face(inner->x - s.at.x, inner->z - s.at.z);
        }
        return s;
    }
    // a doorway that moves nothing and lies far from any floor of this area is a script's placeholder (silo to future:
    // an areahit at 0, -2970, 0 that a cutscene switches on): the area's own trigger is a better guess
    if (door && inner && !walk.empty() && nearest_walk(*door) > 1500.0f) {
        door.reset();
        inner_how += " (the doorway from the area before is a script's)";
    }
    Spot3 anchor;
    if (door) {
        anchor = *door;
    } else if (inner) {
        anchor = *inner;
        s.how = inner_how;
    } else if (!walk.empty()) {
        anchor = walk.front().first;
        s.how = "the first walk point";
    } else {
        LOGR("breakdown: level select: no entrance found for area %s", area.c_str());
        return std::nullopt;
    }
    s.at = anchor;
    if (!walk.empty()) {
        auto best = std::min_element(walk.begin(), walk.end(), [&](const auto& a, const auto& b) {
            return Dist2(a.first, anchor) < Dist2(b.first, anchor);
        });
        // the nearest walk point a floor above the doorway (hon_hon from bettou: the roof, 110 up, where the city
        // beyond is not loaded yet; the lobby past the doorway has none): the hero stands in the doorway, a little over
        // its trigger, and walks on the way they came
        if (door && best->first.y - door->y > 60.0f) {
            s.at = {door->x, door->y + kLift, door->z};
            s.how += ", in the doorway (the nearest walk point is a floor above)";
            if (!(came_from && face(door->x - came_from->x, door->z - came_from->z)) && inner) {
                face(inner->x - s.at.x, inner->z - s.at.z);
            }
            return s;
        }
        s.at = best->first;
        char note[96];
        std::snprintf(note, sizeof note, ", on walk point %s %.0f away", best->second.c_str(),
                      std::sqrt(Dist2(best->first, anchor)));
        s.how += note;
    }
    if (!(inner && face(inner->x - s.at.x, inner->z - s.at.z)) && door) face(s.at.x - door->x, s.at.z - door->z);
    return s;
}

std::optional<Start> g_start;  // New Game took the chosen area: the hero goes there

}  // namespace

void SpeedrunNewGame();  // speedrun_timer.cpp
}  // namespace breakdown

// (start index, a, b) -> 0x2A8E20, the start position
X86_EXTERN_FUNC(__imp__sub_0002BFC0);
X86_FUNC(sub_0002BFC0) {
    uint32_t index = kernel::R32(ctx.esp + 4);
    std::string area = breakdown::Area();
    breakdown::g_start.reset();
    if (index == 0) breakdown::g_level_select_game = false;  // set again below when the level select starts this game
    // speedrun_timer.cpp: New Game (the title task's call, from 0x1C691) starts a run if its credits movie did not;
    // 0x2C130 calls this too (index, 0, 1), for other starts than a New Game
    if (index == 0 && kernel::R32(ctx.esp) == 0x1C696) breakdown::SpeedrunNewGame();
    if (index != 0 || area.empty() || area == "opening") {
        __imp__sub_0002BFC0(ctx, base);
        return;
    }
    breakdown::Start s;
    std::string spot = breakdown::Spot();
    float x, y, z, turn;
    char letter = 0;
    int got = spot.empty() ? 0 : std::sscanf(spot.c_str(), "%f,%f,%f,%f,%c", &x, &y, &z, &turn, &letter);
    if (got >= 3) {
        s.at = {x, y, z};
        if (got >= 4) s.turn = turn * 65536.0f / 360.0f;
        if (got == 5) s.block = std::string("BLK") + letter;
        s.how = "the given spot";
    } else if (auto found = breakdown::FindStart(area)) {
        s = *found;
    } else {
        __imp__sub_0002BFC0(ctx, base);  // the opening, as without a choice
        return;
    }
    breakdown::g_start = s;
    breakdown::g_level_select_game = true;
    static const uint32_t name = mem::AllocSystem(64), block = mem::AllocSystem(16);
    std::string path = "area/" + area;
    path.resize(std::min<size_t>(path.size(), 63));
    s.block.resize(std::min<size_t>(s.block.size(), 15));
    std::memcpy(kernel::HostPtr(name), path.c_str(), path.size() + 1);
    std::memcpy(kernel::HostPtr(block), s.block.c_str(), s.block.size() + 1);
    for (uint32_t a = 0x2A8E20; a < 0x2A8E30; a += 4) kernel::W32(a, 0);
    uint32_t a1 = kernel::R32(ctx.esp + 8), a2 = kernel::R32(ctx.esp + 12);
    LOGR("breakdown: level select: new game starts in %s %s at %g, %g, %g turned %g (%s)", path.c_str(),
         s.block.c_str(), s.at.x, s.at.y, s.at.z, s.turn.value_or(0) * 360.0f / 65536.0f, s.how.c_str());
    kernel::CallGuest(ctx, 0x2DF10, {0, name, 3, a1, a2, 0x2BF70, block});
    kernel::Return(ctx, 0x2A8E20, 0);
}

// (matrix, b): New Game's hero, made at the matrix
X86_EXTERN_FUNC(__imp__sub_0003F2B0);
X86_FUNC(sub_0003F2B0) {
    if (const auto& s = breakdown::g_start) {
        uint32_t m = kernel::R32(ctx.esp + 4);
        auto put = [&](uint32_t o, float v) {
            uint32_t u;
            std::memcpy(&u, &v, 4);
            kernel::W32(m + o, u);
        };
        if (s->turn) {  // rows 0 and 2 as 0x18C130 turns them from the identity
            float a = *s->turn * 6.2831853f / 65536.0f, c = std::cos(a), sn = std::sin(a);
            put(0x00, c), put(0x04, 0), put(0x08, sn);
            put(0x20, -sn), put(0x24, 0), put(0x28, c);
        }
        put(0x30, s->at.x), put(0x34, s->at.y), put(0x38, s->at.z);
        breakdown::g_start.reset();
    }
    __imp__sub_0003F2B0(ctx, base);
}
