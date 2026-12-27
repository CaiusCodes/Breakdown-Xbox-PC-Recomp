// Infinite health: the setup's and the F1 menu's cheat; off by default.
//
// Every change to a character's health goes through script natives: 0x97710 and 0x97760 for the character whose
// script is running (0x2A9800, set around each character's script by 0x4E5F5 and read through 0x49620), 0x7C250 and
// 0x7C2A0 for the character a script object belongs to, 0x7CF70 and 0x7CFC0 for one named by id. Each adds the amount
// to the character's status block at +0x5AAC (health at +4, its most at +8): 0x48D50 clamps it, 0x48DA0 also plays
// the pain voice and marks the hit. For an amount of zero or less, each first asks 0x50390 whether the character can
// be hurt at all, and skips the change when it cannot: the status block's flags (+0x2A bits 0 and 2, which scripts
// set and clear around scenes) or the character's +0x170 bit 2. With the cheat on, that check answers "cannot be
// hurt" for the player's character, so nothing lowers the player's health. Healing, and every other character, work
// as before. The player's character is the one of the entity the player controls: 0x3A160 keeps the entity without
// the AI flag (+0x154 bit 1) at 0x2A92D0, and 0x3AE70 maps a human entity (type 0x3E8 at +0x3C) to its character
// (index +0x142 into the pool at 0x2A97A0, 0x4FF20).
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <string>
#include <utility>
#include <array>
#include <vector>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

#if !defined(_WIN32) && __has_include("harness.h")
#include <algorithm>
#include <functional>
#include <vector>
#include "harness.h"
#define BD_CHEATS_HARNESS 1
#endif

namespace breakdown {

// settings.toml: infinite_health; off by default
bool g_infinite_health = false;
// breakdown-recomp patch: settings.toml: no_clip; off by default (see the 0x5B190 hook)
bool g_no_clip = false;
// breakdown-recomp patch: F1 > Cheats > All key items; not saved (see the 0x5B190 hook)
bool g_all_key_items = false;
// breakdown-recomp patch: F1 > Cheats > Unlimited ammo; settings.toml unlimited_ammo (see the 0x5B190 hook)
bool g_unlimited_ammo = false;
// breakdown-recomp patch: F1 > Cheats > Infinite energy; settings.toml infinite_energy (see the 0x5B190 hook)
bool g_infinite_energy = false;

namespace {

constexpr uint32_t kPlayerEntity = 0x2A92D0;  // the entity the player controls
constexpr uint32_t kCharacters = 0x2A97A0;    // the characters' pool: count +2, size +8, first at [[+0x14]]
constexpr uint32_t kStatus = 0x5AAC;          // a character's status block
constexpr uint32_t kHealth = kStatus + 4;     // float
constexpr uint32_t kMost = kStatus + 8;       // float

float F32cheat(uint32_t va) {
    uint32_t u = kernel::R32(va);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

// the player's character, as 0x3AE70 finds it for the player's entity; 0 when there is none
uint32_t PlayerCharacter() {
    uint32_t ent = kernel::R32(kPlayerEntity);
    if (!ent || kernel::R16(ent + 0x3C) != 0x3E8) return 0;
    int index = int16_t(kernel::R16(ent + 0x142));
    if (index < 0 || int16_t(kernel::R16(kCharacters + 2)) <= 0) return 0;
    return kernel::R32(kernel::R32(kCharacters + 0x14)) + kernel::R32(kCharacters + 8) * uint32_t(index);
}

bool On() {
#if !defined(BREAKDOWN_APP)
    static const bool env = std::getenv("BD_GOD") != nullptr;  // harness
    return env || g_infinite_health;
#else
    return g_infinite_health;
#endif
}

#ifdef BD_CHEATS_HARNESS
constexpr uint32_t kSelf = 0x2A9800;  // the character whose script is running

float F32(uint32_t va) {
    uint32_t u = kernel::R32(va);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

// BD_HURT=f1,f2,...: at the first player update from each of those frames the player takes 40 damage through the
// scripts' own native (0x97760), and the health before and after is logged; with BD_GOD=1 it stays where it was
bool HurtDue(long frame) {
    static std::vector<long> due = [] {
        std::vector<long> v;
        if (const char* list = std::getenv("BD_HURT"))
            for (const char* p = list; *p;) {
                char* end = nullptr;
                long f = std::strtol(p, &end, 10);
                if (end == p) break;
                v.push_back(f);
                p = *end ? end + 1 : end;
            }
        std::sort(v.begin(), v.end(), std::greater<long>());  // the next one last
        return v;
    }();
    if (due.empty() || frame < due.back()) return false;
    while (!due.empty() && frame >= due.back()) due.pop_back();
    return true;
}
#endif

}  // namespace
}  // namespace breakdown

// (character) -> 1 if it cannot be hurt now
X86_EXTERN_FUNC(__imp__sub_00050390);
X86_FUNC(sub_00050390) {
    uint32_t ch = kernel::R32(ctx.esp + 4);
    if (ch && breakdown::On() && ch == breakdown::PlayerCharacter()) {
        static int logged = 0;
        if (logged++ < 4) LOGR("breakdown: infinite health: a hit on the player left out");
        kernel::Return(ctx, 1, 0);
        return;
    }
    __imp__sub_00050390(ctx, base);
}

#ifdef BD_CHEATS_HARNESS
// (character): its update, once a frame for each character
X86_EXTERN_FUNC(__imp__sub_0005B190);
X86_FUNC(sub_0005B190) {
    uint32_t ch = kernel::R32(ctx.esp + 4);
    __imp__sub_0005B190(ctx, base);
    long frame = long(harness::g_frames.load());
    if (!ch || ch != breakdown::PlayerCharacter() || !breakdown::HurtDue(frame)) return;
    float before = breakdown::F32(ch + breakdown::kHealth);
    // the native hurts the character whose script runs: the player's, for this call
    uint32_t self = kernel::R32(breakdown::kSelf);
    kernel::W32(breakdown::kSelf, ch);
    kernel::CallGuest(ctx, 0x97760, {uint32_t(-40)});  // puts the registers back
    kernel::W32(breakdown::kSelf, self);
    LOGR("breakdown: hurt test frame %ld: player health %g -> %g of %g (infinite health %s)", frame, before,
         breakdown::F32(ch + breakdown::kHealth), breakdown::F32(ch + breakdown::kMost),
         breakdown::On() ? "on" : "off");
}
#endif

// breakdown-recomp patch: no-clip, a test aid: the hero flies through walls and doors. The game runs its own movement,
// gravity and collision as usual; after the hero's update (0x5B190, each character once a frame) the hero is put back
// where no-clip has them, moved by the left stick where the view faces, Space (jump) up, C (crouch) down (y grows upward), Shift
// (guard) four times as fast; with neither Space nor C held the height is the game's own (it falls to the floor). The position is player+0 (x y z) and the matrix
// 0x60D50 builds from it player+0x70 (translation at +0xA0). Off again, the game's own physics carries on from there.
namespace breakdown {
uint32_t PlayerObject();                       // mouse_look.cpp: the player while walking, else 0
input::Pad LastPad();                          // bug_state.cpp
bool PlayerPose(float pos[3], float& yaw, float& pitch);  // mouse_look.cpp
}  // namespace breakdown

#ifndef BD_CHEATS_HARNESS
namespace {
// a weapon's ammunition block: magazine size +0, magazine +2, chamber size +4, chambered +6, spare size +8, spare +0xA.
// Moves magazine rounds into an empty chamber as the game's 0x52570 does; true if it moved any.
bool Chamber(uint32_t ammo) {
    int16_t size = int16_t(kernel::R16(ammo + 4)), in = int16_t(kernel::R16(ammo + 6)), mag = int16_t(kernel::R16(ammo + 2));
    if (size <= 0 || in >= size || mag <= 0) return false;
    int16_t take = int16_t((std::min)(int(size - in), int(mag)));
    kernel::W16(ammo + 6, uint16_t(in + take));
    kernel::W16(ammo + 2, uint16_t(mag - take));
    return true;
}

// breakdown-recomp patch (issue #7, "I can't pickup the Rocket Launcher to destroy the tank in the tunnels ... He just
// takes the ammo clips"): the weapons and their slots as the story gives them. The hero's start script registers one
// weapon per slot through the give native (script native 0x8D040, 0x9B5F0 -> 0x520F0): slot 1 the handgun 0x68, 2 the
// sub-machine gun 0x5E, 3 the rocket launcher 0x191 (the area files' obj_arms_ATM), 4 the anti-T'lan laser 0x1BD
// (obj_arms_AToranW); each weapon's own pickup script gives it at that slot and then sets the slot's magazine
// (0x8D2B0 -> 0x9B240: size +0, rounds +2) and chamber (0x8D3D0 -> 0x9B270: size +4, rounds +6): handgun 12 and 1,
// sub-machine gun 30 and 1, launcher 3 and 1, laser 10 and none. The spare's size (+8) is the slot's own.
struct Weapon {
    int slot, id, magazine, chamber;
};
constexpr Weapon kWeapons[] = {{1, 0x68, 12, 1}, {2, 0x5E, 30, 1}, {3, 0x191, 3, 1}, {4, 0x1BD, 10, 0}};

uint32_t WeaponRecord(uint32_t ch, int slot) { return ch + 0x5650 + 0x14 * uint32_t(slot); }

// a slot's ammunition block, or 0
uint32_t WeaponAmmo(uint32_t ch, int slot) {
    uint32_t ammo = kernel::R32(WeaponRecord(ch, slot) + 0x10);
    return ammo >= ch && ammo < ch + 0x8000 ? ammo : 0;
}

// gives a weapon at its own slot as its pickup script does, through 0x520F0(inventory, slot, id, player+0x168), with
// the pickup's magazine and chamber, all full, and the spares full; false if the slot was taken
bool GiveWeapon(X86Context& ctx, uint32_t ch, const Weapon& w) {
    kernel::CallGuest(ctx, 0x520F0, {ch + 0x5550, uint32_t(w.slot), uint32_t(w.id), kernel::R32(ch + 0x168)});
    uint32_t rec = WeaponRecord(ch, w.slot), ammo = WeaponAmmo(ch, w.slot);
    if (int16_t(kernel::R16(rec)) != w.id || int16_t(kernel::R16(rec + 2)) <= 0) return false;
    if (ammo) {
        kernel::W16(ammo, uint16_t(w.magazine)), kernel::W16(ammo + 2, uint16_t(w.magazine));
        kernel::W16(ammo + 4, uint16_t(w.chamber)), kernel::W16(ammo + 6, uint16_t(w.chamber));
        if (int16_t(kernel::R16(ammo + 8)) > 0) kernel::W16(ammo + 0xA, kernel::R16(ammo + 8));
    }
    return true;
}

// breakdown-recomp patch (issue #7): All items and weapons gave the launcher at slot 6 (v0.8.2; v0.8 had the
// launcher at 4 and the laser at 6). The launcher's pickup script asks first whether the hero has it (0x8D090 ->
// 0x9B660: the slot holding id 0x191 in the weapon list, 0x519C0); with the cheat's launcher at slot 6 it answered 6,
// so the script took its "already have it" branch, which only adds the clip's rockets to slot 3's spares (0x8D2E0 ->
// 0x9B3F0 -> 0x50C00); the launcher stayed at slot 6, where the change-weapon script (Y) shows the laser, and the
// armoured car in shaft could not be destroyed. A slot can also never take a second weapon (0x51820 refuses a slot
// that holds another id), so a story give could not fix it either. Any of the four found at another slot than its
// own is moved to its own slot here: taken out as the scripts' remove native does (0x8D070 -> 0x9B620 -> 0x52120(inventory,
// slot), once per count), then given at its own slot, full. Never while it is the weapon in hand (+0x5638, a place in
// the order +0x563A); checked whether the cheat is on or not, so a save made with the old cheat comes right before the
// pickup. The story never puts these ids elsewhere.
int RepairWeaponSlots(X86Context& ctx, uint32_t ch) {
    int room = (std::min)(int(int16_t(kernel::R16(ch + 0x5636))), 16);
    auto hand = [&] {  // the slot in hand (+0x5638, a place in the order +0x563A), or -1
        int order = int16_t(kernel::R16(ch + 0x5634)), cursor = int16_t(kernel::R16(ch + 0x5638));
        return cursor >= 0 && cursor < order ? int(int16_t(kernel::R16(ch + 0x563A + 2 * uint32_t(cursor)))) : -1;
    };
    auto id_at = [&](int slot) {  // the weapon a slot holds, or -1
        uint32_t rec = WeaponRecord(ch, slot);
        return int16_t(kernel::R16(rec + 2)) > 0 ? int(int16_t(kernel::R16(rec))) : -1;
    };
    // breakdown-recomp patch (issue #7 follow-up, Karakan666 2026-12-21: still stuck after v0.8.3 with "another weapon
    // in the Rocket Launcher's slot"): v0.8.3 took a weapon out of the wrong slot before it knew its own slot could
    // take it, and 0x51820 refuses a slot that holds another id, so the weapon was lost (a laser held in hand at
    // slot 3 is skipped, then the launcher was taken out of slot 6 and could not go into 3). Now a weapon is moved
    // only once its own slot is free (or already holds the same weapon), and the moves repeat, so a weapon in the way
    // that is itself in the wrong slot moves out first. One in hand still waits until it is put away.
    int done = 0;
    for (int pass = 0; pass < 4; pass++) {
        bool progress = false;
        for (int s = 0; s < room; s++) {
            int id = id_at(s);
            if (id < 0 || s == hand()) continue;
            for (const Weapon& w : kWeapons) {
                if (w.id != id || w.slot == s) continue;
                int there = w.slot < room ? id_at(w.slot) : -2;
                if (there != -1 && there != w.id) {
                    static int blocked_logs = 0;  // checked a few times a second: logged a few times only
                    if (pass == 0 && blocked_logs++ < 4)
                        LOGR("breakdown: weapon %X is at slot %d, but its own slot %d holds %X: left where it is for now",
                             id, s, w.slot, there);
                    continue;
                }
                uint32_t rec = WeaponRecord(ch, s);
                for (int n = 0; n < 8 && int16_t(kernel::R16(rec + 2)) > 0 && int16_t(kernel::R16(rec)) == id; n++)
                    kernel::CallGuest(ctx, 0x52120, {ch + 0x5550, uint32_t(s)});
                bool held = there == w.id || GiveWeapon(ctx, ch, w);
                LOGR("breakdown: weapon %X was at slot %d: %s at its slot %d", id, s, held ? "now" : "could not be put",
                     w.slot);
                done += held;
                progress = true;
            }
        }
        if (!progress) break;
    }
    return done;
}
}  // namespace

X86_EXTERN_FUNC(__imp__sub_0005B190);
X86_FUNC(sub_0005B190) {
    using namespace breakdown;
    uint32_t ch = kernel::R32(ctx.esp + 4);
    __imp__sub_0005B190(ctx, base);
    static bool active = false;
    static float pos[3];
    static bool test_on = app::Testing() && app::TestOption("no_clip") == "1";
    // a test run's "no_clip_until F" switches it off again at frame F
    static const uint64_t test_until = app::Testing() ? std::strtoull(app::TestOption("no_clip_until").c_str(), nullptr, 10) : 0;
    // and "no_clip_from F" switches it on only from frame F (the opening's start spot holds without it)
    static const uint64_t test_from = app::Testing() ? std::strtoull(app::TestOption("no_clip_from").c_str(), nullptr, 10) : 0;
    bool on = g_no_clip || ((test_on || (test_from && app::TestFrames() >= test_from)) &&
                            !(test_until && app::TestFrames() >= test_until));
    uint32_t pl = PlayerObject();
    if (!ch || ch != pl) return;
    // breakdown-recomp patch: a test run's "give_items a-b[,list]": once the player walks, those item ids go into the
    // hero's item list +list (hex offset from the player; default 5550, the key items) through the game's own
    // 0x51E30(list, id, player+0x168), to read their names off the pause menu's INVENTORY & SKILLS page
    static bool given = false;
    if (!given && app::Testing() && !app::TestOption("give_items").empty()) {
        given = true;
        unsigned list = 0x5550;
        if (!app::TestOption("give_list").empty()) list = unsigned(std::strtoul(app::TestOption("give_list").c_str(), nullptr, 16));
        std::string spec = app::TestOption("give_items");  // ids and ranges: 251,252,675-684
        for (const char* p = spec.c_str(); *p;) {
            char* end = nullptr;
            long a = std::strtol(p, &end, 0), b = a;
            if (end == p) break;
            if (*end == '-') b = std::strtol(end + 1, &end, 0);
            for (long id = a; id <= b; id++) kernel::CallGuest(ctx, 0x51E30, {ch + list, uint32_t(id), kernel::R32(ch + 0x168)});
            p = *end ? end + 1 : end;
        }
        LOGR("breakdown: gave items %s into +%X: the list holds %d", spec.c_str(), list, int(int16_t(kernel::R16(ch + list))));
    }
    // breakdown-recomp patch: a test run's "give_weapons 1": every weapon at its own slot as its pickup gives it
    // (GiveWeapon), logged with its ammunition block
    static bool weapons_given = false;
    if (!weapons_given && app::Testing() && app::TestOption("give_weapons") == "1") {
        weapons_given = true;
        for (const Weapon& w : kWeapons) {
            bool ok = GiveWeapon(ctx, ch, w);
            uint32_t rec = WeaponRecord(ch, w.slot), ammo = WeaponAmmo(ch, w.slot);
            LOGR("breakdown: weapon %X at slot %d%s: record %04X %04X, ammo at +%X: %d/%d chamber %d/%d spare %d/%d", w.id,
                 w.slot, ok ? "" : " (refused)", kernel::R16(rec), kernel::R16(rec + 2), ammo - ch,
                 int16_t(kernel::R16(ammo + 2)), int16_t(kernel::R16(ammo)), int16_t(kernel::R16(ammo + 6)),
                 int16_t(kernel::R16(ammo + 4)), int16_t(kernel::R16(ammo + 0xA)), int16_t(kernel::R16(ammo + 8)));
        }
    }
    // breakdown-recomp patch: a test run's "old_cheat_weapons 1": the weapons as v0.8.2's All items and weapons gave
    // them (launcher at slot 6, laser at 4), once, to stand in for a save made with it (issue #7)
    static bool old_given = false;
    if (!old_given && app::Testing() && app::TestOption("old_cheat_weapons") == "1") {
        old_given = true;
        for (auto [slot, id] : {std::pair{1, 0x68}, std::pair{2, 0x5E}, std::pair{4, 0x1BD}, std::pair{6, 0x191}}) {
            kernel::CallGuest(ctx, 0x520F0, {ch + 0x5550, uint32_t(slot), uint32_t(id), kernel::R32(ch + 0x168)});
            if (uint32_t ammo = WeaponAmmo(ch, slot)) Chamber(ammo);
        }
        LOGR("breakdown: old cheat weapons given (slots 1, 2, 4 and 6)");
    }
    // breakdown-recomp patch: a test run's "weapon_log 1": the weapon list each time it changes: its order (+0x5634
    // count, +0x5636 room, +0x5638 the weapon in hand's place in the order, +0x563A the slots in order) and each
    // slot's record (id +0, count +2) with its ammunition (magazine, chamber, spare, each rounds/size)
    static const bool weapon_log = app::Testing() && app::TestOption("weapon_log") == "1";
    if (weapon_log) {
        static std::string last;
        char buf[96];
        int n = int16_t(kernel::R16(ch + 0x5634)), room = int16_t(kernel::R16(ch + 0x5636));
        std::snprintf(buf, sizeof buf, "order %d of %d, in hand %d:", n, room, int16_t(kernel::R16(ch + 0x5638)));
        std::string s = buf;
        for (int i = 0; i < n && i < 16; i++) s += " " + std::to_string(int16_t(kernel::R16(ch + 0x563A + 2 * uint32_t(i))));
        s += " |";
        for (int i = 0; i < room && i < 16; i++) {
            uint32_t rec = ch + 0x5650 + 0x14 * uint32_t(i), ammo = kernel::R32(rec + 0x10);
            if (int16_t(kernel::R16(rec)) < 0 && int16_t(kernel::R16(rec + 2)) <= 0) continue;
            std::snprintf(buf, sizeof buf, " %d:%X x%d", i, kernel::R16(rec), int16_t(kernel::R16(rec + 2)));
            s += buf;
            if (ammo >= ch && ammo < ch + 0x8000) {
                std::snprintf(buf, sizeof buf, " (%d/%d+%d/%d, %d/%d)", int16_t(kernel::R16(ammo + 2)), int16_t(kernel::R16(ammo)),
                              int16_t(kernel::R16(ammo + 6)), int16_t(kernel::R16(ammo + 4)), int16_t(kernel::R16(ammo + 0xA)),
                              int16_t(kernel::R16(ammo + 8)));
                s += buf;
            }
        }
        if (s != last) LOGR("breakdown: weapons frame %llu: %s", (unsigned long long)app::TestFrames(), s.c_str());
        last = s;
    }
    // breakdown-recomp patch (j: "a cheat where you have all weapons/items"): F1 > Cheats > All key items. The pause
    // menu's INVENTORY page knows seven key items, the list at 0x218AF8 it draws them from (Visitor Keycard 0x2A7,
    // Staff Keycard 0x86, T4 Staff Keycard, Master Keycard, Emergency Handle and two more); they go into the hero's key
    // item list +0x5550 (room for 10) and the sub-machine gun 0x5E into the weapon list +0x5634, each through the
    // game's own 0x51E30(list, id, player+0x168), which leaves an item the list already holds alone. Checked a few
    // times a second while on; a test run's "all_key_items 1" turns it on.
    static uint32_t repair_tick = 0;
    if (repair_tick++ % 15 == 0) RepairWeaponSlots(ctx, ch);
    static const bool test_items = app::Testing() && app::TestOption("all_key_items") == "1";
    // and "all_key_items_until F" turns it off again at test frame F
    static const uint64_t items_until = app::Testing() ? std::strtoull(app::TestOption("all_key_items_until").c_str(), nullptr, 10) : 0;
    static uint32_t item_tick = 0;
    if ((g_all_key_items || (test_items && !(items_until && app::TestFrames() >= items_until))) && item_tick++ % 15 == 0) {
        auto has = [&](uint32_t list, int id) {
            for (int i = 0; i < int16_t(kernel::R16(ch + list)); i++) {
                int slot = int16_t(kernel::R16(ch + list + 6 + 2 * uint32_t(i)));
                if (slot >= 0 && int16_t(kernel::R16(ch + list + 0x1C + 0x14 * uint32_t(slot))) == id) return true;
            }
            return false;
        };
        int added = 0;
        for (int id : {0x2A7, 0x86, 0x229, 0x1A9, 0x1D4, 0x252, 0x149})
            if (!has(0x5550, id)) kernel::CallGuest(ctx, 0x51E30, {ch + 0x5550, uint32_t(id), kernel::R32(ch + 0x168)}), added++;
        // every weapon at its own slot as its pickup gives it (kWeapons, GiveWeapon); a weapon given here starts full.
        // breakdown-recomp patch (j, 2026-11-24: "I couldn't fire them"): a weapon fires from its chamber, the ammunition
        // block's +6 (the shot 0x50C30 takes from it and tops it up from the magazine +2, up to +4 rounds); the give
        // route leaves it empty, and the game chambers a round only through 0x52570 (the weapon in hand), so the given
        // guns never fired (a story-given gun had +6 = 1). GiveWeapon fills the chamber as the pickups do; a weapon
        // held from an older build or kept in a save is chambered as 0x52570 does it, checked every time.
        // breakdown-recomp patch (issue #7): the slots are the story's (kWeapons). 109 and 131 took the HUD's table
        // at 0x3ECF7 (a style index, not a slot) for the slots and put the launcher 0x191 at 4, then at 6; 0x1BD is the
        // laser, slot 4 its own, and the launcher's is 3. RepairWeaponSlots moves weapons given by the older cheats to
        // their own slots before this gives anything.
        for (const Weapon& w : kWeapons) {
            uint32_t rec = WeaponRecord(ch, w.slot);
            bool held = int16_t(kernel::R16(rec)) == w.id && int16_t(kernel::R16(rec + 2)) > 0;
            if (held) {
                if (uint32_t ammo = WeaponAmmo(ch, w.slot)) Chamber(ammo);
            } else if (GiveWeapon(ctx, ch, w)) {
                added++;
            }
        }
        // breakdown-recomp patch (j, 2026-11-24: "all guns and ammo doesn't include max health bars and any kind of
        // energy arm, or acceleration ... I was unable to energy jump high ... when selecting later levels"): the
        // hero's powers are one level, the status block's +0x22 (the pause menu's SKILLS page lists level - 1 of
        // them, 0x3C170 / 0x123C90), which the story raises through 0x48E10(status, level); 0x48B40(status) then sets
        // the health and arm energy maxima from it (250 at level 0 up to 600 and 600) and fills both. The cheat
        // raises it to 8, the last, once.
        int16_t level = int16_t(kernel::R16(ch + kStatus + 0x22));
        if (level < 8) {
            kernel::CallGuest(ctx, 0x48E10, {ch + kStatus, 8u});
            kernel::CallGuest(ctx, 0x48B40, {ch + kStatus});
            LOGR("breakdown: all key items: powers raised from level %d to 8 (health %.0f, energy %.0f)", level,
                 F32cheat(ch + kMost), F32cheat(ch + kStatus + 0x10));
            added++;
        }
        if (added) LOGR("breakdown: all key items: %d added (key items %d, weapons %d)", added,
                        int(int16_t(kernel::R16(ch + 0x5550))), int(int16_t(kernel::R16(ch + 0x5634))));
    }
    // breakdown-recomp patch (j: "Unlimited ammo may be something I'd like in cheats"): F1 > Cheats > Unlimited ammo.
    // The weapon list +0x5634 (room at +0x5636) has a record of 0x14 bytes per slot from +0x5650, whose +0x10 points
    // at the slot's ammunition (0x51A60 sets them up, 0x48 bytes apart from player+0x5718): magazine size +0, rounds in
    // the magazine +2, reserve size +8, reserve +0xA (0x52520, the reload, moves the reserve into the magazine). With
    // the cheat on, every weapon the hero holds has both kept full each frame. Test runs: "unlimited_ammo 1".
    // breakdown-recomp patch (j, 2026-11-26: "I am running out of energy when I hold left click ... Can you give me
    // infinite energy?"): F1 > Cheats > Infinite energy. The arm energy is the status block's +0xC, its most +0x10
    // (0x48B40 sets the most from the power level and fills it: 0 below level 2, up to 600); each frame it is put back
    // to the most. Test runs: "infinite_energy 1".
    static const bool test_energy = app::Testing() && app::TestOption("infinite_energy") == "1";
    if (g_infinite_energy || test_energy) {
        uint32_t most = kernel::R32(ch + kStatus + 0x10);
        if (F32cheat(ch + kStatus + 0x10) > 0 && kernel::R32(ch + kStatus + 0xC) != most) kernel::W32(ch + kStatus + 0xC, most);
    }
    static const bool test_ammo = app::Testing() && app::TestOption("unlimited_ammo") == "1";
    if (g_unlimited_ammo || test_ammo) {
        int slots = int16_t(kernel::R16(ch + 0x5636));
        for (int i = 0; i < slots && i < 16; i++) {
            uint32_t rec = ch + 0x5650 + 0x14 * uint32_t(i);
            if (int16_t(kernel::R16(rec)) < 0 || int16_t(kernel::R16(rec + 2)) <= 0) continue;  // no weapon here
            uint32_t ammo = kernel::R32(rec + 0x10);
            if (ammo < ch || ammo >= ch + 0x8000) continue;
            Chamber(ammo);
            if (int16_t(kernel::R16(ammo)) > 0) kernel::W16(ammo + 2, kernel::R16(ammo));
            if (int16_t(kernel::R16(ammo + 8)) > 0) kernel::W16(ammo + 0xA, kernel::R16(ammo + 8));
        }
    }
    auto rf = [](uint32_t a) { uint32_t u = kernel::R32(a); float f; std::memcpy(&f, &u, 4); return f; };
    auto wf = [](uint32_t a, float f) { uint32_t u; std::memcpy(&u, &f, 4); kernel::W32(a, u); };
    if (!on) {
        if (active) LOGR("breakdown: no-clip off at %.1f, %.1f, %.1f", pos[0], pos[1], pos[2]);
        active = false;
        return;
    }
    if (!active) {
        for (int i = 0; i < 3; i++) pos[i] = rf(pl + uint32_t(i) * 4);
        // breakdown-recomp patch (modern combat tests): a test run's "no_clip_spot x,y,z" puts the hero there when
        // no-clip comes on (with no_clip_from and no_clip_until: a fight set up at a chosen spot)
        static bool spot_used = false;
        if (!spot_used && app::Testing() && !app::TestOption("no_clip_spot").empty()) {
            spot_used = true;
            std::sscanf(app::TestOption("no_clip_spot").c_str(), "%f,%f,%f", &pos[0], &pos[1], &pos[2]);
        }
        active = true;
        LOGR("breakdown: no-clip on at %.1f, %.1f, %.1f", pos[0], pos[1], pos[2]);
    }
    float p[3], yaw = 0, pitch = 0;
    PlayerPose(p, yaw, pitch);
    input::Pad pad = LastPad();
    if (app::Testing()) app::TestPad(0, pad);  // a test run's pad file (it never reaches the keyboard pad)
    float fwd = pad.ly / 32767.0f, side = pad.lx / 32767.0f;
    if (std::fabs(fwd) < 0.2f) fwd = 0;
    if (std::fabs(side) < 0.2f) side = 0;
    float speed = (pad.buttons & 0x40) ? 24.0f : 6.0f;  // per game frame; Shift (L3) four times
    float ya = yaw / 57.29578f, pa = pitch / 57.29578f;  // pitch > 0 looks down; y is down in the world
    // the view's forward and right on the ground: ViewAngles gives yaw from the camera's right row (atan2(-rz, rx))
    float fx = -std::sin(ya), fz = -std::cos(ya), rx = -std::cos(ya), rz = std::sin(ya);
    (void)pa;
    pos[0] += (fx * fwd + rx * side) * speed;
    pos[2] += (fz * fwd + rz * side) * speed;
    // breakdown-recomp patch: a test run's "no_clip_goto x,y,z[;x,y,z...]": with no-clip on, the hero flies straight
    // to each point in turn (24 a game frame), for places a teleport cannot reach (the game sweeps a teleport from the
    // old place and stops it at the first wall)
    static std::vector<std::array<float, 3>> go = [] {
        std::vector<std::array<float, 3>> v;
        std::string t = app::Testing() ? app::TestOption("no_clip_goto") : std::string();
        for (size_t at = 0; at < t.size();) {
            size_t end = t.find(';', at);
            std::array<float, 3> g{};
            if (std::sscanf(t.substr(at, end - at).c_str(), "%f,%f,%f", &g[0], &g[1], &g[2]) == 3) v.push_back(g);
            at = end == std::string::npos ? t.size() : end + 1;
        }
        return v;
    }();
    static size_t go_at = 0;
    if (!go.empty()) {
        const auto& g = go[(std::min)(go_at, go.size() - 1)];
        float d[3] = {g[0] - pos[0], g[1] - pos[1], g[2] - pos[2]};
        float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), step = (std::min)(len, 24.0f);
        if (len > 0.01f)
            for (int i = 0; i < 3; i++) pos[i] += d[i] / len * step;
        else if (go_at + 1 < go.size()) go_at++;
        if (kernel::R32(pl + 0x5FB8) == 5) {
            kernel::W32(pl + 0x5FB8, 0);
            for (uint32_t o : {0x314u, 0x320u, 0x5B48u, 0x5D94u, 0x5D98u, 0x5DA4u, 0x5DA8u, 0x5DACu, 0x5DB0u}) wf(pl + o, 0);
        }
        for (int i = 0; i < 3; i++) {
            wf(pl + uint32_t(i) * 4, pos[i]);
            wf(pl + 0xA0 + uint32_t(i) * 4, pos[i]);
        }
        return;
    }
    // height: the game's own (gravity puts the hero on the floor of whatever room they are in) unless Space or C
    // moves them; held up in the air the game counts a fall and ends it ("You died!" in a hon_under test)
    bool up = pad.analog[4] > 0x40, down = (pad.buttons & 0x80) != 0;
    // breakdown-recomp patch: y grows upward (a fall makes it smaller, faster each frame); Space and C were the
    // wrong way round, so Space drove the hero down through the floor
    // a test's no_clip_spot keeps the hero at the spot's height (the room behind a wall has no floor for them: its
    // collision belongs to a room they never walked into)
    static const bool spot_hold = app::Testing() && !app::TestOption("no_clip_spot").empty();
    static float spot_y = 0;
    static bool spot_y_set = false;
    if (spot_hold && !spot_y_set) spot_y = pos[1], spot_y_set = true;
    if (spot_hold) pos[1] = spot_y;
    else if (up) pos[1] += speed;   // Space: up
    else if (down) pos[1] -= speed;  // C: down
    // the game's height where it does not drop (a floor or stairs going up); never down by itself: off a floor the game
    // lowers the hero a little each frame before it calls it a fall, and the hero sank (C goes down)
    else if (kernel::R32(pl + 0x5FB8) != 5 && rf(pl + 4) >= pos[1]) pos[1] = rf(pl + 4);
    // breakdown-recomp patch (j: "no clip on made me go through the floor and die"): off any floor the game falls
    // (movement mode +0x5FB8 5, vertical speed +0x314 and +0x320, the fall's distance and drop +0x5D94 to +0x5DB0,
    // its blend +0x5B48, found by diffing the player standing and falling) and a long fall kills. With no-clip the
    // fall is called off every frame and the hero keeps the height they had, until Space or C moves them or a floor
    // takes them again.
    if (kernel::R32(pl + 0x5FB8) == 5) {
        kernel::W32(pl + 0x5FB8, 0);
        for (uint32_t o : {0x314u, 0x320u, 0x5B48u, 0x5D94u, 0x5D98u, 0x5DA4u, 0x5DA8u, 0x5DACu, 0x5DB0u}) wf(pl + o, 0);
    }
    // a test's no_clip_spot also moves the position the game's collision starts from (+0x20), or the hero is put back
    // on the far side of the wall the spot is behind once no-clip goes off
    static const bool spot_test = app::Testing() && !app::TestOption("no_clip_spot").empty();
    for (int i = 0; i < 3; i++) {
        wf(pl + uint32_t(i) * 4, pos[i]);
        wf(pl + 0xA0 + uint32_t(i) * 4, pos[i]);
        if (spot_test) wf(pl + 0x20 + uint32_t(i) * 4, pos[i]);
    }
}
#endif
