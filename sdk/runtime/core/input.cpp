// controllers through SDL: Xbox, PlayStation and Switch pads read into the console controller's report
#include "core/input.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>  // breakdown-recomp patch: getenv (the Steam Deck)
#include <cstring>
#include <iterator>
#include <mutex>
#include <utility>

#ifdef _WIN32  // breakdown-recomp patch: SteamVirtualGamepadInfo dropped under Wine
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdlib.h>
#endif

#include <SDL3/SDL.h>

#include "app/app.h"
#include "core/log.h"

namespace input {

namespace {

// a controller takes the lowest free port when it is plugged in and keeps it until it is unplugged
std::mutex g_lock;
bool g_sdl = false;
SDL_Gamepad* g_pads[4] = {};

void AddPad(SDL_JoystickID id) {
    for (SDL_Gamepad* pad : g_pads)
        if (pad && SDL_GetGamepadID(pad) == id) return;
    SDL_Gamepad** slot = std::find(std::begin(g_pads), std::end(g_pads), nullptr);
    if (slot == std::end(g_pads)) return;
    *slot = SDL_OpenGamepad(id);
    const char* name = *slot ? SDL_GetGamepadName(*slot) : SDL_GetError();
    // breakdown-recomp patch: at Report level, with the USB ids and SDL's type, so a player's log says which pad it was
    if (*slot) {
        const char* type = SDL_GetGamepadStringForType(SDL_GetGamepadType(*slot));
        LOGR("input: controller %d plugged in: %s (vendor %04X product %04X, %s)", int(slot - g_pads) + 1,
             name ? name : "", SDL_GetGamepadVendor(*slot), SDL_GetGamepadProduct(*slot), type ? type : "unknown type");
    } else {
        LOGR("input: controller %d failed to open: %s", int(slot - g_pads) + 1, name ? name : "");
    }
}

void RemovePad(SDL_JoystickID id) {
    for (int i = 0; i < 4; i++) {
        if (!g_pads[i] || SDL_GetGamepadID(g_pads[i]) != id) continue;
        SDL_CloseGamepad(g_pads[i]);
        g_pads[i] = nullptr;
        LOGR("input: controller %d unplugged", i + 1);  // breakdown-recomp patch: Report level
    }
}

// once a millisecond at most, however many ports and threads read
void UpdatePads() {
    static uint64_t last = 0;
    uint64_t now = SDL_GetTicks();
    if (!g_sdl || now == last) return;
    last = now;
#ifndef _WIN32
    // breakdown-recomp patch (native Linux build): SDL owns the window here too, so the main thread pumps the events
    // (and passes the controllers' comings and goings on, DeviceEvent); the pads' state is read fresh here
    SDL_UpdateGamepads();
#else
    SDL_PumpEvents();
    SDL_Event e;
    while (SDL_PeepEvents(&e, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1) {
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) AddPad(e.gdevice.which);
        else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) RemovePad(e.gdevice.which);
    }
#endif
}

// breakdown-recomp patch: Back and Start together open the PC menu. Read under g_lock by the game's polls and the
// menu's, whichever comes first, so the game never sees that Start.
bool g_combo_down = false;     // Back and Start both held on some controller
bool g_combo_pending = false;  // pressed, not yet read by the menu
bool g_combo_latch = false;    // kept from the game until Back and Start are both let go
bool g_menu_was_open = false;  // the menu closed: buttons kept from the game until all are let go

// breakdown-recomp patch (j, 2026-12-04, Steam Deck: View and Menu should open the menu, there are no F keys): pressed
// alone, Start or Back reaches the game kComboWaitMs late, so the other one pressed a moment after still makes the
// combo and the game never sees the first (Start first used to open the pause menu under the PC menu). A tap shorter
// than the wait still reaches the game, held for kTapMs.
constexpr uint64_t kComboWaitMs = 80, kTapMs = 50;
enum class Held : uint8_t { Up, Waiting, Passed, Tap, Combo };
struct HeldBack {
    Held state = Held::Up;
    uint64_t until = 0;  // Waiting: when it reaches the game; Tap: when the made-up press ends
};
HeldBack g_held_back[4][2];     // per port: Start, Back
uint16_t g_hide[4], g_show[4];  // for Poll: report bits to clear and to set (Start 0x10, Back 0x20)

void UpdateCombo() {
    bool both = false, either = false;
    uint64_t now = SDL_GetTicks();
    for (int i = 0; i < 4; i++) {
        SDL_Gamepad* pad = g_pads[i];
        bool down[2] = {pad && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START),
                        pad && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK)};
        bool pair = down[0] && down[1];
        both |= pair;
        either |= down[0] || down[1];
        g_hide[i] = g_show[i] = 0;
        for (int b = 0; b < 2; b++) {
            HeldBack& h = g_held_back[i][b];
            const uint16_t bit = uint16_t(0x10 << b);
            switch (h.state) {
                case Held::Up:
                    if (down[b]) h = {Held::Waiting, now + kComboWaitMs};
                    break;
                case Held::Waiting:
                    if (!down[b]) h = {Held::Tap, now + kTapMs};
                    else if (now >= h.until) h.state = Held::Passed;
                    break;
                case Held::Passed:
                case Held::Combo:
                    if (!down[b]) h.state = Held::Up;
                    break;
                case Held::Tap:
                    if (now >= h.until) h.state = down[b] ? Held::Passed : Held::Up;
                    break;
            }
            if (pair) h.state = Held::Combo;
            if (h.state == Held::Waiting || h.state == Held::Combo) g_hide[i] |= bit;
            if (h.state == Held::Tap) g_show[i] |= bit;
        }
    }
    if (both && !g_combo_down) {
        g_combo_pending = true;
        g_combo_latch = true;
    }
    g_combo_down = both;
    if (!either) g_combo_latch = false;
}

bool ReadLocked(int port, Pad& p);

}  // namespace

void Init() {
    if (g_sdl) return;  // started already for the game code window
    // WGI reads the triggers apart and HIDAPI takes PlayStation and Switch pads. Reads come from the guest's threads,
    // so SDL's own thread takes the device notices.
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    // breakdown-recomp patch (j, 2026-11-29, Steam Deck Game Mode: "the left stick up moves my character left ... the
    // right thumbstick punches"): started by Steam, the game gets Steam Input's virtual Xbox 360 pad (28DE:11FF), and
    // SteamVirtualGamepadInfo, a file that tells SDL to present that pad as the real controller (a "Steam Deck
    // Controller", 28DE:1205). The Linux SDL skips the file under Wine, but this Windows SDL reads it (the Unix path
    // works from Z:), and the Deck's mapping applied to the 360 pad's report crossed the sticks and buttons. Under
    // Wine the file is dropped, so the pad stays an Xbox 360 pad, read through XInput as Proton games do (WGI off).
    // Without Steam, HIDAPI still reads the Deck's own controls directly.
#ifdef _WIN32
    if (app::OnWine()) {
        SetEnvironmentVariableA("SteamVirtualGamepadInfo", nullptr);
        _putenv_s("SteamVirtualGamepadInfo", "");
        SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "0");
        SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "1");
    }
#endif
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        LOGE("input: SDL failed to start, no controllers: %s", SDL_GetError());
        return;
    }
    int v = SDL_GetVersion();
    LOGI("input: SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
    std::lock_guard lock(g_lock);
    g_sdl = true;
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; i++) AddPad(ids[i]);
        SDL_free(ids);
    }
}

#ifndef _WIN32
// breakdown-recomp patch (native Linux build): the main thread's event loop passes these on
void DeviceEvent(uint32_t id, bool added) {
    std::lock_guard lock(g_lock);
    if (!g_sdl) return;
    if (added) AddPad(SDL_JoystickID(id));
    else RemovePad(SDL_JoystickID(id));
}
#endif

namespace {

// the controller on that port into the console controller's report, under g_lock (false: none there)
bool ReadLocked(int port, Pad& p) {
    SDL_Gamepad* pad = port >= 0 && port < 4 ? g_pads[port] : nullptr;
    if (!pad) return false;
    p.connected = true;
    constexpr SDL_GamepadButton kButtons[] = {
        SDL_GAMEPAD_BUTTON_DPAD_UP,   SDL_GAMEPAD_BUTTON_DPAD_DOWN,  SDL_GAMEPAD_BUTTON_DPAD_LEFT,
        SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_START,     SDL_GAMEPAD_BUTTON_BACK,
        SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK};
    for (int i = 0; i < 8; i++) p.buttons |= uint16_t(SDL_GetGamepadButton(pad, kButtons[i]) << i);
    // A B X Y black white
    constexpr SDL_GamepadButton kAnalog[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
                                             SDL_GAMEPAD_BUTTON_WEST,  SDL_GAMEPAD_BUTTON_NORTH,
                                             SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER};
    for (int i = 0; i < 6; i++) p.analog[i] = SDL_GetGamepadButton(pad, kAnalog[i]) ? 0xFF : 0;
    auto axis = [&](SDL_GamepadAxis a) { return int(SDL_GetGamepadAxis(pad, a)); };
    // 0 to 32767 into 0 to 255
    p.analog[6] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0) >> 7);
    p.analog[7] = uint8_t(std::max(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 0) >> 7);
    // SDL's sticks have y down
    // not plain negation: -32768 has no positive
    p.lx = int16_t(axis(SDL_GAMEPAD_AXIS_LEFTX));
    p.ly = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_LEFTY));
    p.rx = int16_t(axis(SDL_GAMEPAD_AXIS_RIGHTX));
    p.ry = int16_t(-1 - axis(SDL_GAMEPAD_AXIS_RIGHTY));
    return true;
}

std::mutex g_override_lock;
bool g_overridden[4] = {};
Pad g_override[4];

}  // namespace

void Override(int port, const Pad* pad) {
    if (port < 0 || port >= 4) return;
    std::lock_guard lock(g_override_lock);
    g_overridden[port] = pad != nullptr;
    if (pad) g_override[port] = *pad;
}

Pad Poll(int port) {
    if (port >= 0 && port < 4) {
        std::lock_guard lock(g_override_lock);
        if (g_overridden[port]) return g_override[port];
    }
    Pad p;
    // breakdown-recomp patch: a test run plays its file on pad 1; no controller or keyboard reaches the game
    if (app::Testing()) {
        app::TestPad(port, p);
        // breakdown-recomp patch (remappable controls): "pad_hook 1" hands the file's pad 1 to the title as a real
        // controller's, so its remapping can be tested
        static const bool hook = app::TestOption("pad_hook") == "1";
        if (hook && app::kGame.pad) app::kGame.pad(port, p);
        return p;
    }
    {
        std::lock_guard lock(g_lock);
        UpdatePads();
        UpdateCombo();
        if (ReadLocked(port, p)) {
            p.buttons = uint16_t((p.buttons & ~g_hide[port]) | g_show[port]);
            if (g_combo_latch) p.buttons &= uint16_t(~0x30);  // Start and Back
        }
    }
    if (app::kGame.pad) app::kGame.pad(port, p);
    // breakdown-recomp patch: the PC settings menu has the controls; the pad stays connected, idle. Once it closes,
    // the buttons that were held for it (B, Start, Enter) stay away from the game until they are let go.
    bool open = app::MenuOpen();
    bool held = (p.buttons & 0xF0) ||  // Start, Back, the stick clicks; A B X Y black white
                std::any_of(std::begin(p.analog), std::begin(p.analog) + 6, [](uint8_t a) { return a > 0x20; });
    {
        std::lock_guard lock(g_lock);
        if (open) g_menu_was_open = true;
        else if (g_menu_was_open && !held) g_menu_was_open = false;
        open = open || g_menu_was_open;
    }
    if (open) {
        Pad idle;
        idle.connected = p.connected;
        if (!app::MenuOpen()) {  // just closed: the sticks and d-pad go through, the buttons wait
            idle.lx = p.lx, idle.ly = p.ly, idle.rx = p.rx, idle.ry = p.ry;
            idle.buttons = p.buttons & 0x0F;
        }
        p = idle;
    }
    return p;
}

MenuPad ReadMenuPad() {
    MenuPad m;
    // breakdown-recomp patch: in a test run the file's pad 1 presses drive the menu too (the menu only opens there with
    // the test option "menu"), so the menu's controller navigation can be tested; no real controller reaches it
    if (app::Testing()) {
        if (!app::MenuOpen()) return m;  // the presses are the game's otherwise
        Pad p;
        app::TestPad(0, p);
        constexpr uint32_t kDpad[] = {kMenuUp, kMenuDown, kMenuLeft, kMenuRight};
        for (int i = 0; i < 4; i++)
            if (p.buttons >> i & 1) m.buttons |= kDpad[i];
        constexpr uint32_t kFaces[] = {kMenuA, kMenuB, kMenuX, kMenuY, kMenuRB, kMenuLB};  // A B X Y black white
        for (int i = 0; i < 6; i++)
            if (p.analog[i]) m.buttons |= kFaces[i];
        return m;
    }
    std::lock_guard lock(g_lock);
    UpdatePads();
    UpdateCombo();
    m.toggle = g_combo_pending;
    g_combo_pending = false;
    constexpr std::pair<SDL_GamepadButton, uint32_t> kButtons[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, kMenuA},         {SDL_GAMEPAD_BUTTON_EAST, kMenuB},
        {SDL_GAMEPAD_BUTTON_WEST, kMenuX},          {SDL_GAMEPAD_BUTTON_NORTH, kMenuY},
        {SDL_GAMEPAD_BUTTON_DPAD_UP, kMenuUp},      {SDL_GAMEPAD_BUTTON_DPAD_DOWN, kMenuDown},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, kMenuLeft},  {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, kMenuRight},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, kMenuLB}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, kMenuRB}};
    for (SDL_Gamepad* pad : g_pads) {
        if (!pad) continue;
        for (auto [button, bit] : kButtons)
            if (SDL_GetGamepadButton(pad, button)) m.buttons |= bit;
        float lx = float(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX)) / 32767.0f;
        float ly = -float(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY)) / 32767.0f;
        if (std::fabs(lx) > std::fabs(m.lx)) m.lx = std::clamp(lx, -1.0f, 1.0f);
        if (std::fabs(ly) > std::fabs(m.ly)) m.ly = std::clamp(ly, -1.0f, 1.0f);
    }
    return m;
}

// breakdown-recomp patch (remappable controls)
Pad ReadController(int port) {
    Pad p;
    if (app::Testing()) {
        app::TestPad(port, p);
        return p;
    }
    std::lock_guard lock(g_lock);
    UpdatePads();
    ReadLocked(port, p);
    return p;
}

Family PadFamily(int port) {
    if (app::Testing()) return port == 0 ? Family::Xbox : Family::None;
    std::lock_guard lock(g_lock);
    SDL_Gamepad* pad = port >= 0 && port < 4 ? g_pads[port] : nullptr;
    if (!pad) return Family::None;
    // breakdown-recomp patch (GitHub issue #4, j, 2026-12-09): the Steam Deck's controls, read directly (Valve's
    // 28DE:1205) or through Steam Input, whose virtual pad (Valve's too) Steam's SteamDeck=1 marks as on a Deck
    const char* name = SDL_GetGamepadName(pad);
    const char* deck = std::getenv("SteamDeck");
    bool valve = SDL_GetGamepadVendor(pad) == 0x28DE;
    if ((valve && SDL_GetGamepadProduct(pad) == 0x1205) || (name && std::strstr(name, "Steam Deck")) ||
        (valve && deck && std::strcmp(deck, "1") == 0)) {
        switch (SDL_GetGamepadType(pad)) {  // a PlayStation or Nintendo pad through Steam Input keeps its own kind
            case SDL_GAMEPAD_TYPE_PS3:
            case SDL_GAMEPAD_TYPE_PS4:
            case SDL_GAMEPAD_TYPE_PS5:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
            case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
            case SDL_GAMEPAD_TYPE_GAMECUBE: break;
            default: return Family::SteamDeck;
        }
    }
    switch (SDL_GetGamepadType(pad)) {
        case SDL_GAMEPAD_TYPE_XBOX360:
        case SDL_GAMEPAD_TYPE_XBOXONE: return Family::Xbox;
        case SDL_GAMEPAD_TYPE_PS3:
        case SDL_GAMEPAD_TYPE_PS4:
        case SDL_GAMEPAD_TYPE_PS5: return Family::PlayStation;
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        case SDL_GAMEPAD_TYPE_GAMECUBE: return Family::Nintendo;
        default: return Family::Other;
    }
}

uint16_t HeldOnAnyController() {
    if (app::Testing()) return 0;  // breakdown-recomp patch
    constexpr std::pair<SDL_GamepadButton, uint16_t> kFaceButtons[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, 0x1000}, {SDL_GAMEPAD_BUTTON_EAST, 0x2000},
        {SDL_GAMEPAD_BUTTON_WEST, 0x4000},  {SDL_GAMEPAD_BUTTON_NORTH, 0x8000}};
    std::lock_guard lock(g_lock);
    UpdatePads();
    uint16_t held = 0;
    for (SDL_Gamepad* pad : g_pads)
        for (auto [button, mask] : kFaceButtons)
            if (pad && SDL_GetGamepadButton(pad, button)) held |= mask;
    return held;
}

// the motors run until set again
void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::Testing()) return;  // breakdown-recomp patch: a test run leaves the player's controllers still
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    std::lock_guard lock(g_lock);
    if (port >= 0 && port < 4 && g_pads[port]) SDL_RumbleGamepad(g_pads[port], left, right, 0);
}

}  // namespace input
