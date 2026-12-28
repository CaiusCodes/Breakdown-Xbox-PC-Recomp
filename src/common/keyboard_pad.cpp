// breakdown-recomp: keyboard and mouse buttons as controller port 1, and the controller's own buttons, rebindable in the
// F1 menu's Controls section. Each control of the Xbox pad (buttons, triggers, d-pad, stick directions) takes up to two
// keys or mouse buttons, merged with a real pad on that port; each of the pad's sixteen buttons (A B X Y, Black and
// White, the triggers, Start, Back, the stick clicks and the d-pad) is pressed by one button of the controller, by
// default its own. The defaults follow the game's own Buttons type A layout (pause > Options > Controller Settings,
// read in the harness 2026-11-02): RT Attack 1, LT Attack 2, X Access, Y Change Weapon, B Cancel, A Lock-on, Black
// Jump, White Grenade, left stick click Guard, right stick click Crouch, d-pad Change Weapon. Mouse look is
// src/game/mouse_look.cpp. Settings: the [bindings] table of settings.toml, by control name, each an array of key
// names ("W", "Mouse1", "LShift", ...), and the [controller] table, by control name, the controller button that
// presses it ("a", "right_trigger", ...).
//
// breakdown-recomp patch (GitHub issue #4, remappable controls with the right icons, 2026-12-08): the controller
// column, a key or button bound where another action had it moves that action to the old one (so nothing is bound
// twice and, on the controller, nothing is left without a button), and the prompts follow the device last used
// (src/game/prompt_icons.cpp asks PromptsForKeyboard and ControllerButton).
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"  // before windows.h (its min and max macros)

#ifdef BREAKDOWN_APP
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imgui.h>
#include <toml++/toml.hpp>
#include "app/app.h"
#endif

namespace breakdown {

bool MenuPointer();                                // src/game/menu_mouse.cpp: the mouse points in the game's menus
void MenuPointerPad(int port, input::Pad& pad);    // and its START on the title screen
uint32_t HeroObject();                             // src/game/mouse_look.cpp: the hero, whatever the camera does
bool PhotoPad(int port, input::Pad& pad);          // src/game/photo_mode.cpp: photo mode keeps the game from the pad
bool PhotoWheel(int delta);                        // and zooms with the wheel
// settings.toml: matching_punches; on by default (F1 > Controls > Punch with the matching hand)
bool g_matching_punches = true;
// the keyboard and mouse's two triggers trade places right now (bare-handed with the setting on): the prompts' key
// caps follow (src/game/prompt_icons.cpp)
std::atomic<bool> g_triggers_swapped{false};
// a weapon in hand and no target locked: the aim key (LT) locks on, and the prompts' lock-on (A) shows it
std::atomic<bool> g_aim_locks_on{false};
// settings.toml button_prompts: which buttons the prompts show, 0 the device last used, 1 keyboard and mouse, 2 the
// controller's; controller_icons: 0 the controller's own kind, 1 the original Xbox's (the game's own icons, Black and
// White), 2 Xbox (LB and RB), 3 PlayStation, 4 Nintendo, 5 Steam Deck (F1 > Controls)
uint32_t g_button_prompts = 0;
uint32_t g_controller_icons = 0;

std::string KeyCapLabel(const std::string& name);  // below: what the player's layout prints on a key
#ifdef BREAKDOWN_APP
// src/game/prompt_icons.cpp: F1 > Controls' icon of a binding or a controller button (breakdown-recomp patch)
void DrawMenuIcon(ImDrawList* dl, const std::string& binding, int pad, int style, float x, float y, float w);
#endif

namespace {

enum Control : int {
    kA, kB, kX, kY, kBlack, kWhite, kLT, kRT,  // pad.analog order
    kStart, kBack, kL3, kR3,
    kDUp, kDDown, kDLeft, kDRight,
    kMoveUp, kMoveDown, kMoveLeft, kMoveRight,
    kLookUp, kLookDown, kLookLeft, kLookRight,
    kControls
};
constexpr int kPadButtons = kMoveUp;  // the controls a controller button presses: the first sixteen

struct ControlInfo {
    const char* key;    // settings name
    const char* label;  // F1 menu, the game's action for Buttons type A
};
constexpr ControlInfo kInfo[kControls] = {
    {"a", "Lock on"},
    {"b", "Cancel"},
    {"x", "Access"},
    {"y", "Change weapon"},
    {"black", "Jump"},
    {"white", "Grenade"},
    {"left_trigger", "Attack 2"},
    {"right_trigger", "Attack 1"},
    {"start", "Pause"},
    {"back", "Back"},
    {"left_thumb", "Guard"},
    {"right_thumb", "Crouch"},
    {"dpad_up", "D-pad up"},
    {"dpad_down", "D-pad down"},
    {"dpad_left", "D-pad left"},
    {"dpad_right", "D-pad right"},
    {"move_forward", "Move forward"},
    {"move_back", "Move back"},
    {"move_left", "Move left"},
    {"move_right", "Move right"},
    {"look_up", "Look up"},
    {"look_down", "Look down"},
    {"look_left", "Look left"},
    {"look_right", "Look right"},
};
// the F1 list's order, in groups: moving, fighting, the rest, the d-pad (-1 starts a group, its name in kGroups)
constexpr int kMenuOrder[] = {
    -1, kMoveUp, kMoveDown, kMoveLeft, kMoveRight, kLookUp, kLookDown, kLookLeft, kLookRight, kBlack, kR3,
    -1, kRT, kLT, kL3, kA, kY, kWhite,
    -1, kX, kB, kStart, kBack,
    -1, kDUp, kDDown, kDLeft, kDRight};
constexpr const char* kGroups[] = {"MOVING", "FIGHTING", "ACTIONS AND MENUS", "D-PAD"};

constexpr int kSlots = 2;

// the controller's buttons by kind (controller_icons 1 to 4, Family): what each of the sixteen is called in the menu
constexpr const char* kPadNames[6][kPadButtons] = {
    // the game's own (original Xbox)
    {"A", "B", "X", "Y", "Black", "White", "Left trigger", "Right trigger", "Start", "Back", "Left stick click",
     "Right stick click", "D-pad up", "D-pad down", "D-pad left", "D-pad right"},
    {"A", "B", "X", "Y", "Black", "White", "Left trigger", "Right trigger", "Start", "Back", "Left stick click",
     "Right stick click", "D-pad up", "D-pad down", "D-pad left", "D-pad right"},
    // Xbox 360, One and Series, and the Steam Deck: Black and White are the bumpers
    {"A", "B", "X", "Y", "RB", "LB", "LT", "RT", "Menu", "View", "LS click", "RS click", "D-pad up", "D-pad down",
     "D-pad left", "D-pad right"},
    {"Cross", "Circle", "Square", "Triangle", "R1", "L1", "L2", "R2", "Options", "Create", "L3", "R3", "D-pad up",
     "D-pad down", "D-pad left", "D-pad right"},
    // SDL names a Nintendo pad's buttons by place: the bottom one (A's) is labelled B, and so on
    {"B", "A", "Y", "X", "R", "L", "ZL", "ZR", "+", "-", "LS click", "RS click", "D-pad up", "D-pad down",
     "D-pad left", "D-pad right"},
    // breakdown-recomp patch (j, 2026-12-09, Kenney's Steam Deck icons): the Steam Deck's own controls
    {"A", "B", "X", "Y", "R1", "L1", "L2", "R2", "Menu", "View", "L3", "R3", "D-pad up", "D-pad down", "D-pad left",
     "D-pad right"},
};

// the controller: which of its buttons presses each of the pad's sixteen (by default its own; -1 none)
std::atomic<int8_t> g_pad[kPadButtons];
void ResetController() {
    for (int c = 0; c < kPadButtons; c++) g_pad[c] = int8_t(c);
}
bool ControllerIsDefault() {
    for (int c = 0; c < kPadButtons; c++)
        if (g_pad[c] != c) return false;
    return true;
}

// each of the sixteen as a value 0 to 255 in a report (the buttons word's bits as 0 or 255)
constexpr int kButtonBit[kPadButtons] = {-1, -1, -1, -1, -1, -1, -1, -1, 4, 5, 6, 7, 0, 1, 2, 3};
uint8_t PadValue(const input::Pad& p, int b) {
    if (kButtonBit[b] >= 0) return (p.buttons >> kButtonBit[b] & 1) ? 0xFF : 0;
    return p.analog[b];
}

// the device the player used last, for the prompts: keyboard and mouse or a controller (steady-clock ms), and which
// port that controller is on
std::atomic<int64_t> g_keyboard_ms{0}, g_pad_ms{0};
std::atomic<int> g_pad_port{0};
std::atomic<uint8_t> g_real_pads{0};  // controllers plugged in, a bit a port
int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
// a press, or a stick pushed well past its rest, on a controller's own report
bool PadActive(const input::Pad& p) {
    if (p.buttons) return true;
    for (uint8_t a : p.analog)
        if (a > 0x40) return true;
    for (int16_t v : {p.lx, p.ly, p.rx, p.ry})
        if (v > 12000 || v < -12000) return true;
    return false;
}

// a change to the bindings: the prompts draw their icons again (prompt_icons.cpp reads it)
std::atomic<uint32_t> g_generation{1};

#ifdef BREAKDOWN_APP
// Windows virtual-key codes; the mouse buttons are VK_LBUTTON (1), VK_RBUTTON (2), VK_MBUTTON (4), VK_XBUTTON1/2 (5, 6)
// the mouse wheel as two keys on codes Windows leaves unassigned: each notch is a short press
constexpr uint8_t kWheelUp = 0x0E, kWheelDown = 0x0F;
constexpr uint8_t kDefaults[kControls][kSlots] = {
    {VK_MBUTTON, VK_RETURN},  // A: lock-on, and Enter to confirm in menus
    {VK_BACK, 0},             // B
    {'E', 0},                 // X
    {'Q', 0},                 // Y
    {VK_SPACE, 0},            // Black
    {'G', 0},                 // White
    {VK_RBUTTON, 0},          // LT
    {VK_LBUTTON, 0},          // RT
    {VK_ESCAPE, 0},           // Start
    {VK_TAB, 0},              // Back
    {VK_LSHIFT, 0},           // L3
    {'C', VK_LCONTROL},       // R3
    {VK_UP, kWheelUp},        // d-pad: change weapon in play, and the wheel moves through menus and weapons
    {VK_DOWN, kWheelDown},
    {VK_LEFT, 0},
    {VK_RIGHT, 0},
    {'W', 0},
    {'S', 0},
    {'A', 0},
    {'D', 0},
    {'I', 0},
    {'K', 0},
    {'J', 0},
    {'L', 0},
};

std::atomic<uint8_t> g_bind[kControls][kSlots];

void ResetBindings() {
    for (int c = 0; c < kControls; c++)
        for (int s = 0; s < kSlots; s++) g_bind[c][s] = kDefaults[c][s];
}
const bool g_reset = (ResetBindings(), ResetController(), true);

// names in the settings file and the menu
struct KeyName {
    uint8_t vk;
    const char* name;
};
constexpr KeyName kNames[] = {
    {VK_LBUTTON, "Mouse1"},  {VK_RBUTTON, "Mouse2"},  {VK_MBUTTON, "Mouse3"},     {VK_XBUTTON1, "Mouse4"},
    {VK_XBUTTON2, "Mouse5"}, {VK_BACK, "Backspace"},  {VK_TAB, "Tab"},            {VK_RETURN, "Enter"},
    {VK_PAUSE, "Pause"},     {VK_CAPITAL, "CapsLock"}, {VK_ESCAPE, "Escape"},     {VK_SPACE, "Space"},
    {VK_PRIOR, "PageUp"},    {VK_NEXT, "PageDown"},   {VK_END, "End"},            {VK_HOME, "Home"},
    {VK_LEFT, "Left"},       {VK_UP, "Up"},           {VK_RIGHT, "Right"},        {VK_DOWN, "Down"},
    {VK_INSERT, "Insert"},   {VK_DELETE, "Delete"},   {VK_NUMPAD0, "Num0"},       {VK_NUMPAD1, "Num1"},
    {VK_NUMPAD2, "Num2"},    {VK_NUMPAD3, "Num3"},    {VK_NUMPAD4, "Num4"},       {VK_NUMPAD5, "Num5"},
    {VK_NUMPAD6, "Num6"},    {VK_NUMPAD7, "Num7"},    {VK_NUMPAD8, "Num8"},       {VK_NUMPAD9, "Num9"},
    {VK_MULTIPLY, "Num*"},   {VK_ADD, "Num+"},        {VK_SUBTRACT, "Num-"},      {VK_DECIMAL, "Num."},
    {VK_DIVIDE, "Num/"},     {VK_F4, "F4"},           {VK_F5, "F5"},              {VK_F6, "F6"},
    {VK_F7, "F7"},           {VK_F8, "F8"},           {VK_F9, "F9"},              {VK_F10, "F10"},
    {VK_F11, "F11"},         {VK_F12, "F12"},         {VK_LSHIFT, "LShift"},      {VK_RSHIFT, "RShift"},
    {VK_LCONTROL, "LCtrl"},  {VK_RCONTROL, "RCtrl"},  {VK_LMENU, "LAlt"},         {VK_RMENU, "RAlt"},
    {VK_OEM_1, ";"},         {VK_OEM_PLUS, "="},      {VK_OEM_COMMA, ","},        {VK_OEM_MINUS, "-"},
    {VK_OEM_PERIOD, "."},    {VK_OEM_2, "/"},         {VK_OEM_3, "`"},            {VK_OEM_4, "["},
    {VK_OEM_5, "\\"},        {VK_OEM_6, "]"},         {VK_OEM_7, "'"},
    {kWheelUp, "WheelUp"},   {kWheelDown, "WheelDown"},
    // breakdown-recomp patch (GitHub issue #4, j: "I would also expect people to remap to any key on the keyboard"):
    // the rest of a full keyboard, the ISO key beside left Shift and the UK key left of 1 named by their codes
    {VK_CLEAR, "Clear"},     {VK_SNAPSHOT, "PrintScreen"}, {VK_APPS, "Menu"},     {VK_NUMLOCK, "NumLock"},
    {VK_SCROLL, "ScrollLock"}, {VK_OEM_102, "Oem102"},  {VK_OEM_8, "Oem8"},         {VK_F13, "F13"},
    {VK_F14, "F14"},         {VK_F15, "F15"},         {VK_F16, "F16"},            {VK_F17, "F17"},
    {VK_F18, "F18"},         {VK_F19, "F19"},         {VK_F20, "F20"},            {VK_F21, "F21"},
    {VK_F22, "F22"},         {VK_F23, "F23"},         {VK_F24, "F24"},
};

// F1 to F3 belong to the settings menu, the FPS counter and frame capture, F8 marks a bug and F11 switches between a
// window and full screen; the plain Shift, Ctrl and Alt codes stand for either side, and their sided codes are offered
// instead. breakdown-recomp patch (GitHub issue #4): nor the keys the system acts on itself (the Windows keys, Sleep,
// the browser, volume, media and launch keys) or that are not keys (an input method's own codes)
bool Bindable(int vk) {
    if (vk <= 0 || vk > 0xFE || vk == VK_F1 || vk == VK_F2 || vk == VK_F3 || vk == VK_F8 || vk == VK_F11) return false;
    if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN || vk == VK_CANCEL)
        return false;
    if (vk == VK_SLEEP || (vk >= 0xA6 && vk <= 0xB7) || vk == 0xE5 || vk == 0xE7) return false;
    return true;
}

std::string Name(uint8_t vk) {
    if (!vk) return "";
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return std::string(1, char(vk));
    for (const KeyName& k : kNames)
        if (k.vk == vk) return k.name;
    char s[8];
    std::snprintf(s, sizeof(s), "VK%02X", vk);
    return s;
}

uint8_t Parse(const std::string& s) {
    if (s.size() == 1 && ((s[0] >= '0' && s[0] <= '9') || (s[0] >= 'A' && s[0] <= 'Z'))) return uint8_t(s[0]);
    if (s.size() == 1 && s[0] >= 'a' && s[0] <= 'z') return uint8_t(s[0] - 'a' + 'A');
    for (const KeyName& k : kNames)
        if (_stricmp(s.c_str(), k.name) == 0) return Bindable(k.vk) ? k.vk : 0;
    unsigned v = 0;
    if (std::sscanf(s.c_str(), "VK%2X", &v) == 1 && Bindable(int(v))) return uint8_t(v);
    return 0;
}

// breakdown-recomp patch (GitHub issue #4): a key as the player's keyboard prints it (";" is "Ö" on a German one), for
// the menu; the settings file keeps Name
std::string Shown(uint8_t vk) {
    std::string name = Name(vk), own = KeyCapLabel(name);
    return own.empty() ? name : own;
}

// a key as a sentence names it ("Mouse1" as left click)
std::string Spoken(uint8_t vk) {
    switch (vk) {
        case VK_LBUTTON: return "left click";
        case VK_RBUTTON: return "right click";
        case VK_MBUTTON: return "middle click";
        case VK_XBUTTON1: return "mouse button 4";
        case VK_XBUTTON2: return "mouse button 5";
        case 0: return "nothing";
        default: return Shown(vk);
    }
}

bool IsMouseButton(int vk) {
    return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2;
}

// wheel notches waiting (+ up, - down), each played as a press of kHold ms and a gap of kGap ms, so that a game
// polling once a frame sees every one; the window thread adds them, the game's and the menu's threads read
std::mutex g_wheel_lock;
int g_wheel_queue = 0, g_wheel_rest = 0, g_wheel_dir = 0, g_wheel_seen = 0;
ULONGLONG g_wheel_until = 0;
constexpr ULONGLONG kHold = 80, kGap = 50;
constexpr int kMaxQueued = 3;

// the press playing now: 1 up, -1 down, 0 none
int WheelNow() {
    std::lock_guard l(g_wheel_lock);
    ULONGLONG now = GetTickCount64();
    if (g_wheel_dir && now < g_wheel_until) return g_wheel_dir;
    if (g_wheel_dir && now < g_wheel_until + kGap) return 0;
    g_wheel_dir = 0;
    if (g_wheel_queue) {
        g_wheel_dir = g_wheel_queue > 0 ? 1 : -1;
        g_wheel_queue -= g_wheel_dir;
        g_wheel_until = now + kHold;
    }
    return g_wheel_dir;
}

void ClearWheel() {
    std::lock_guard l(g_wheel_lock);
    g_wheel_queue = g_wheel_rest = 0;
}

// the last direction turned since the binding list began listening, once
int TakeWheelSeen() {
    std::lock_guard l(g_wheel_lock);
    int d = g_wheel_seen;
    g_wheel_seen = 0;
    return d;
}

bool Down(int vk) {
    if (vk == kWheelUp) return WheelNow() > 0;
    if (vk == kWheelDown) return WheelNow() < 0;
    // in the game's menus the mouse buttons point and click (menu_mouse.cpp), not their bindings
    if (IsMouseButton(vk) && MenuPointer()) return false;
    // breakdown-recomp patch (overnight audit, 2026-12-07): Alt+Enter switches window and full screen
    // (app::ToggleFullscreen), so Enter with Alt held is not the game's A (it confirmed in menus as the screen changed)
    if (vk == VK_RETURN && (GetAsyncKeyState(VK_MENU) & 0x8000)) return false;
    return vk && (GetAsyncKeyState(vk) & 0x8000) != 0;
}
bool Held(int c) {
    for (int s = 0; s < kSlots; s++)
        if (Down(g_bind[c][s])) return true;
    return false;
}

// breakdown-recomp patch (GitHub issue #4): a key or mouse button bound where another action already has it. The
// other action gets the key this slot had (or nothing), so no key ever presses two of the pad's controls; the change
// is said in words under the list. Returns that sentence ("" when nothing else changed).
std::string AssignKey(int c, int slot, uint8_t vk) {
    uint8_t old = g_bind[c][slot];
    if (old == vk) return {};
    std::string said;
    if (vk && g_bind[c][1 - slot] == vk) {  // the action's other slot had it: the two trade places
        g_bind[c][1 - slot] = old;
        g_bind[c][slot] = vk;
        return {};
    }
    for (int o = 0; o < kControls && vk; o++) {
        if (o == c) continue;
        for (int s = 0; s < kSlots; s++) {
            if (g_bind[o][s] != vk) continue;
            uint8_t give = old;
            if (give && g_bind[o][1 - s] == give) give = 0;  // it had that one already
            g_bind[o][s] = give;
            bool none = !g_bind[o][0] && !g_bind[o][1];
            said = Spoken(vk) + " was " + kInfo[o].label + "'s key. " + kInfo[o].label +
                   (give ? " is now on " + Spoken(give) + "." : none ? " has no key now." : " keeps " +
                    Spoken(g_bind[o][0] ? g_bind[o][0] : g_bind[o][1]) + ".");
        }
    }
    g_bind[c][slot] = vk;
    return said;
}
#endif

// the controller: button p presses control c; the control that had p gets c's old button, so each button still
// presses one control and each control has one (the list's sentence, "" when nothing else changed)
std::string AssignPad(int c, int p, int style) {
    int old = g_pad[c];
    if (old == p) return {};
    std::string said;
    for (int o = 0; o < kPadButtons; o++) {
        if (o == c || g_pad[o] != p) continue;
        g_pad[o] = int8_t(old);
        said = std::string(kPadNames[style][p]) + " was " + kInfo[o].label + "'s button. " + kInfo[o].label +
               (old >= 0 ? std::string(" is now on ") + kPadNames[style][old] + "." : " has no button now.");
    }
    g_pad[c] = int8_t(p);
    return said;
}

// the kind of icons and names the controller gets: controller_icons, or the kind of the controller last used
int PadStyle() {
    if (g_controller_icons >= 1 && g_controller_icons <= 5) return int(g_controller_icons);
#ifdef BREAKDOWN_APP
    switch (input::PadFamily(g_pad_port.load())) {
        case input::Family::PlayStation: return 3;
        case input::Family::Nintendo: return 4;
        case input::Family::SteamDeck: return 5;  // breakdown-recomp patch (j, 2026-12-09)
        default: return 2;
    }
#else
    return 2;
#endif
}

}  // namespace

// WM_MOUSEWHEEL (mouse_look.cpp passes it on): whole notches are queued, turning back drops the other way's
void OnWheel(int delta) {
#ifdef BREAKDOWN_APP
    if (PhotoWheel(delta)) return;  // breakdown-recomp patch: photo mode zooms with it
    std::lock_guard l(g_wheel_lock);
    g_wheel_rest += delta;
    int notches = g_wheel_rest / WHEEL_DELTA;
    g_wheel_rest -= notches * WHEEL_DELTA;
    if (!notches) return;
    g_wheel_seen = notches > 0 ? 1 : -1;
    if (app::MenuOpen()) return;  // the wheel scrolls the menu; nothing waits for the game once it closes
    if ((notches > 0) != (g_wheel_queue > 0)) g_wheel_queue = 0;
    g_wheel_queue = std::clamp(g_wheel_queue + notches, -kMaxQueued, kMaxQueued);
#else
    (void)delta;
#endif
}

void RecordPad(const input::Pad& pad);  // src/game/bug_state.cpp: pad 1's last seconds, for F8's bug marks
bool IronSightsTakeAim(bool held);       // src/game/iron_sights.cpp (test): the aim is the sights', not the game's

// breakdown-recomp patch (GitHub issue #4): a controller's buttons as the player bound them (F1 > Controls,
// Controller), before anything else reads its report. The triggers keep their pressure wherever they go; a trigger
// bound to a plain button counts as pressed past an eighth of its travel, as the game counts its own.
void ApplyControllerBindings(input::Pad& pad) {
    if (ControllerIsDefault()) return;
    const input::Pad own = pad;
    pad.buttons &= 0xFF00;  // the eight the game reads are rebuilt below
    for (int i = 0; i < 8; i++) pad.analog[i] = 0;
    for (int c = 0; c < kPadButtons; c++) {
        int p = g_pad[c];
        if (p < 0) continue;
        uint8_t v = PadValue(own, p);
        if (kButtonBit[c] >= 0) {
            if (v > 0x20) pad.buttons |= uint16_t(1u << kButtonBit[c]);
        } else {
            pad.analog[c] = (std::max)(pad.analog[c], v);
        }
    }
}

void KeyboardPad(int port, input::Pad& pad) {
    // breakdown-recomp patch (GitHub issue #4): a real controller on this port (a test run's pad 1 with pad_hook):
    // its buttons as bound, and its use noted for the prompts
    if (port >= 0 && port < 4) {
        uint8_t bit = uint8_t(1u << port);
        if (pad.connected) {
            g_real_pads |= bit;
            if (PadActive(pad)) {
                g_pad_ms = NowMs();
                g_pad_port = port;
            }
        } else {
            g_real_pads &= uint8_t(~bit);
        }
    }
    if (PhotoPad(port, pad)) return;  // breakdown-recomp patch: photo mode (src/game/photo_mode.cpp), its own buttons
    if (port >= 0 && port < 4 && pad.connected) ApplyControllerBindings(pad);
    MenuPointerPad(port, pad);
    struct Record {  // pad 1 as the game gets it, whichever way this returns
        int port;
        input::Pad& pad;
        ~Record() {
            if (port != 0) return;
            // iron sights (test): with a gun up the aim trigger raises the sights and never reaches the game, whose
            // own aim (a lock-on with no target) kept the trigger's shots from firing
            if (IronSightsTakeAim(pad.analog[6] > 0x40)) pad.analog[6] = 0;
            RecordPad(pad);
        }
    } record{port, pad};
#ifdef BREAKDOWN_APP
    if (port != 0) return;
    if (app::MenuOpen()) ClearWheel();  // the wheel scrolls the menu, not the game behind it
    // the keyboard stays plugged in while another window has focus: no "reconnect the controller" pause on alt-tab
    pad.connected = true;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (!fg || !GetWindowThreadProcessId(fg, &pid) || pid != GetCurrentProcessId()) return;
    // the keyboard and mouse in use: a bound key held, or any mouse button (in the game's menus too, where the mouse
    // points and clicks); not while the F1 menu is open, which has its own
    if (!app::MenuOpen()) {
        bool used = false;
        for (int c = 0; c < kControls && !used; c++) used = Held(c);
        for (int vk : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON}) used = used || (GetAsyncKeyState(vk) & 0x8000);
        if (used) g_keyboard_ms = NowMs();
    }
    // buttons: dpad up/down/left/right, start, back, left thumb, right thumb
    const int kButtons[] = {kDUp, kDDown, kDLeft, kDRight, kStart, kBack, kL3, kR3};
    for (int i = 0; i < 8; i++)
        if (Held(kButtons[i])) pad.buttons |= uint16_t(1u << i);
    // analog: A B X Y black white left trigger right trigger
    // breakdown-recomp patch (j, 2026-11-26: "While using hand to hand combat or holding no weapon I want right click to
    // right punch and left click to left punch"): bare-handed, RT (left click) throws the right fist and LT (right
    // click) the left; with F1 > Controls > Punch with the matching hand the two triggers' keys trade places while the
    // hero holds no weapon (on foot, the fire state's slot player+0x5A44 is 0, the hands). Decided when neither is
    // held, so a press keeps its trigger until let go; guns keep left click to fire and right click to aim.
    static bool swap = false;
    bool lt = Held(kLT), rt = Held(kRT);
    // breakdown-recomp patch (j, 2026-11-29: "when i right click to lock onto a target with a gun i cant rightclick
    // again to un select them or deselect the target, I need to press E"). With a weapon, LT locks onto a target and X
    // lets go of it (the game's own pad layout). The player's +0x4F58 is 1 while locked (j's F8 dumps: 1 in the five
    // locked marks, 0 in the three free ones, gun or fists). So a press of LT's key that starts while locked with a
    // weapon in hand is X for a tap instead (the length of j's own E taps), and LT stays up until that key is let go:
    // the same click locks and lets go. A real controller is unchanged.
    static bool lt_before = false, letting_go = false;
    static ULONGLONG letting_go_at = 0;
    if (lt && !lt_before) {
        uint32_t pl = HeroObject();
        letting_go = pl && int16_t(kernel::R16(pl + 0x5A44)) != 0 && kernel::R32(pl + 0x4F58) == 1;
        letting_go_at = GetTickCount64();
        if (letting_go) LOGR("keyboard: lock-on let go with the aim key (X)");
    }
    lt_before = lt;
    if (!lt) letting_go = false;
    if (letting_go) {
        lt = false;
        if (GetTickCount64() - letting_go_at < 150) pad.analog[2] = 0xFF;
    }
    if (!lt && !rt) {
        uint32_t pl = g_matching_punches ? HeroObject() : 0;
        swap = pl && int16_t(kernel::R16(pl + 0x5A44)) == 0;
        g_triggers_swapped = swap;
    }
    if (swap) std::swap(lt, rt);
    if (uint32_t pl = HeroObject())
        g_aim_locks_on = int16_t(kernel::R16(pl + 0x5A44)) != 0 && kernel::R32(pl + 0x4F58) == 0;
    else
        g_aim_locks_on = false;
    for (int i = 0; i < 6; i++)
        if (Held(kA + i)) pad.analog[i] = 0xFF;
    if (lt) pad.analog[6] = 0xFF;
    if (rt) pad.analog[7] = 0xFF;
    // sticks: full deflection, only where the real pad is centred
    auto axis = [](int minus, int plus) { return int16_t((Held(plus) ? 32767 : 0) - (Held(minus) ? 32767 : 0)); };
    if (int16_t v = axis(kMoveLeft, kMoveRight)) pad.lx = v;
    if (int16_t v = axis(kMoveDown, kMoveUp)) pad.ly = v;
    if (int16_t v = axis(kLookLeft, kLookRight)) pad.rx = v;
    if (int16_t v = axis(kLookDown, kLookUp)) pad.ry = v;
#else
    (void)port;
    (void)pad;
#endif
}

// settings.toml [bindings] (keys and mouse buttons) and [controller]: a control missing there keeps its default; an
// empty array leaves it unbound. A controller button named twice keeps its first control; the one left without a
// button gets one left over, so the controller can always press every control.
// A key named for two actions (a file from before, or edited by hand) stays on both, and the list marks it.
void LoadBindings(const void* table) {
#ifdef BREAKDOWN_APP
    const toml::table& t = *static_cast<const toml::table*>(table);
    if (const toml::table* b = t["bindings"].as_table()) {
        for (int c = 0; c < kControls; c++) {
            const toml::array* keys = (*b)[kInfo[c].key].as_array();
            if (!keys) continue;
            for (int s = 0; s < kSlots; s++) {
                uint8_t vk = 0;
                if (s < int(keys->size()))
                    if (auto name = (*keys)[size_t(s)].value<std::string>()) vk = Parse(*name);
                g_bind[c][s] = vk;
            }
        }
    }
    if (const toml::table* pad = t["controller"].as_table()) {
        bool taken[kPadButtons] = {};
        int8_t got[kPadButtons];
        for (int c = 0; c < kPadButtons; c++) {
            got[c] = -1;
            std::string name = (*pad)[kInfo[c].key].value_or(std::string(kInfo[c].key));
            for (int p = 0; p < kPadButtons; p++)
                if (name == kInfo[p].key && !taken[p]) got[c] = int8_t(p), taken[p] = true;
        }
        for (int c = 0; c < kPadButtons; c++) {
            if (got[c] >= 0) continue;
            for (int p = 0; p < kPadButtons && got[c] < 0; p++)
                if (!taken[p]) got[c] = int8_t(p), taken[p] = true;
        }
        for (int c = 0; c < kPadButtons; c++) g_pad[c] = got[c];
    }
    // a test run: "key_bindings black=E,x=Space" and "controller_bindings a=x,x=a" (control=key or button, in
    // order, each moved as the menu moves them)
    if (app::Testing()) {
        auto pairs = [](const std::string& list, auto each) {
            size_t at = 0;
            while (at < list.size()) {
                size_t end = list.find(',', at);
                if (end == std::string::npos) end = list.size();
                std::string item = list.substr(at, end - at);
                size_t eq = item.find('=');
                if (eq != std::string::npos) each(item.substr(0, eq), item.substr(eq + 1));
                at = end + 1;
            }
        };
        auto control = [](const std::string& name) {
            for (int c = 0; c < kControls; c++)
                if (name == kInfo[c].key) return c;
            return -1;
        };
        pairs(app::TestOption("key_bindings"), [&](const std::string& c, const std::string& key) {
            int i = control(c);
            if (i >= 0) LOGR("test: key binding %s = %s (%s)", c.c_str(), key.c_str(), AssignKey(i, 0, Parse(key)).c_str());
        });
        pairs(app::TestOption("controller_bindings"), [&](const std::string& c, const std::string& button) {
            int i = control(c), p = control(button);
            if (i >= 0 && i < kPadButtons && p >= 0 && p < kPadButtons)
                LOGR("test: controller binding %s = %s (%s)", c.c_str(), button.c_str(), AssignPad(i, p, 2).c_str());
        });
        if (std::string v = app::TestOption("controller_icons"); !v.empty()) g_controller_icons = uint32_t(std::atoi(v.c_str()));
        if (std::string v = app::TestOption("button_prompts"); !v.empty()) g_button_prompts = uint32_t(std::atoi(v.c_str()));
    }
    g_generation++;
#else
    (void)table;
#endif
}

void SaveBindings(void* table) {
#ifdef BREAKDOWN_APP
    toml::table b;
    for (int c = 0; c < kControls; c++) {
        toml::array keys;
        for (int s = 0; s < kSlots; s++)
            if (uint8_t vk = g_bind[c][s]) keys.push_back(Name(vk));
        b.insert(kInfo[c].key, std::move(keys));
    }
    static_cast<toml::table*>(table)->insert_or_assign("bindings", std::move(b));
    toml::table pad;
    for (int c = 0; c < kPadButtons; c++) pad.insert(kInfo[c].key, g_pad[c] >= 0 ? kInfo[int(g_pad[c])].key : "");
    static_cast<toml::table*>(table)->insert_or_assign("controller", std::move(pad));
#else
    (void)table;
#endif
}

// the name of what a pad control is bound to for the menus' button prompts (src/game/prompt_icons.cpp): its first
// key, else its first mouse button ("Mouse1".."Mouse5"), else "" (control: 0 A, 1 B, ...). mouse_first: its first
// mouse button, else its first key (the in-play prompts, where the hand is on the mouse)
std::string PromptBinding(int control, bool mouse_first) {
#ifdef BREAKDOWN_APP
    if (control < 0 || control >= kControls) return "";
    std::string mouse, key;
    for (int s = 0; s < kSlots; s++) {
        uint8_t vk = g_bind[control][s];
        if (!vk) continue;
        std::string& slot = IsMouseButton(vk) ? mouse : key;
        if (slot.empty()) slot = Name(vk);
    }
    if (mouse_first) return mouse.empty() ? key : mouse;
    return key.empty() ? mouse : key;
#else
    (void)control;
    (void)mouse_first;
    return "";
#endif
}

// breakdown-recomp patch (GitHub issue #4): for the prompts (src/game/prompt_icons.cpp)
// the controller button that presses one of the pad's sixteen controls (the same numbers), -1 none
int ControllerButton(int control) { return control >= 0 && control < kPadButtons ? g_pad[control].load() : -1; }
// the kind of controller icons the prompts draw: 1 the game's own (original Xbox), 2 Xbox, 3 PlayStation, 4 Nintendo
int ControllerIconStyle() { return PadStyle(); }
// whether the prompts show keys and the mouse rather than the controller's buttons: F1 > Controls > Button prompts,
// or the device used last (keys and the mouse with no controller plugged in, or until a controller's button is pressed)
// breakdown-recomp patch (GitHub issue #4): the character a bound key is labelled with on the player's own layout
// (";" is "ö" on a German keyboard, and on Linux, where codes follow the key's place, "Q" is "A" on a French one), for
// the prompts' key caps; "" when it is the name's own or no font here would have it (Latin-1 only, as the menu font)
std::string KeyCapLabel(const std::string& name) {
#ifdef BREAKDOWN_APP
    uint8_t vk = Parse(name);
    if (!vk || IsMouseButton(vk) || vk == kWheelUp || vk == kWheelDown || (vk >= '0' && vk <= '9')) return {};
    uint32_t ch = 0;
#ifdef _WIN32
    // letters and digits are named by the layout's own codes already; the punctuation keys print what the layout says
    if ((vk >= VK_OEM_1 && vk <= VK_OEM_3) || (vk >= VK_OEM_4 && vk <= VK_OEM_8) || vk == VK_OEM_102)
        ch = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0x7FFFFFFFu;  // a dead key has the top bit set
#else
    ch = win32compat::KeyChar(vk);
#endif
    if (ch < 0x21 || ch > 0xFF || ch == 0x7F || (ch >= 0x80 && ch < 0xA1)) return {};
    if ((ch >= 'a' && ch <= 'z') || (ch >= 0xE0 && ch <= 0xFE && ch != 0xF7)) ch -= 0x20;  // caps are in capitals
    std::string out;
    if (ch < 0x80) {
        out += char(ch);
    } else {
        out += char(0xC0 | (ch >> 6));
        out += char(0x80 | (ch & 0x3F));
    }
    return out == name ? std::string() : out;
#else
    (void)name;
    return {};
#endif
}

bool PromptsForKeyboard() {
    if (g_button_prompts == 1) return true;
    if (g_button_prompts == 2) return false;
    if (!g_real_pads.load()) return true;
    return g_keyboard_ms.load() > g_pad_ms.load();
}
// breakdown-recomp patch (photo mode, src/game/photo_mode.cpp): photo mode has the keys and the mouse to itself while
// it is on, so it notes their use here, and its help follows the device used last as the prompts do
void NoteKeyboardUse() { g_keyboard_ms = NowMs(); }
// changes with every binding (and these settings), so that the prompts draw their icons again
uint32_t BindingsGeneration() { return g_generation.load() + g_button_prompts * 7919u + g_controller_icons * 104729u; }

// the F1 menu's Controls section, under the mouse settings: the prompts' two settings, then every action with its two
// keys and its controller button. Click one (A on a controller), then press the key, mouse button or controller button
// for it; right-click (X) clears a key. A key or button taken from another action moves that action to the old one.
void BindingsMenu() {
#ifdef BREAKDOWN_APP
    // prompts: which device, and which controller's icons
    {
        app::Heading("Prompts");  // breakdown-recomp patch (j, 2026-12-27): the Controls page in headed groups
        app::Row("Button prompts");
        const char* modes[] = {"Automatic", "Keyboard and mouse", "Controller"};
        int v = g_button_prompts < 3 ? int(g_button_prompts) : 0;
        ImGui::PushID("prompts");
        if (ImGui::Combo("##v", &v, modes, 3)) {
            g_button_prompts = uint32_t(v);
            LOGR("settings menu: button prompts %s", modes[v]);
            app::Save();
        }
        ImGui::PopID();
        app::Hint("Which buttons the game's prompts show. Automatic: keys and the mouse after you press a key or click, "
                  "the controller's buttons after you press one of them.");
        app::Row("Controller icons");
        const char* kinds[] = {"Automatic", "Original Xbox", "Xbox", "PlayStation", "Nintendo", "Steam Deck"};
        v = g_controller_icons < 6 ? int(g_controller_icons) : 0;
        ImGui::PushID("icons");
        if (ImGui::Combo("##v", &v, kinds, 6)) {
            g_controller_icons = uint32_t(v);
            LOGR("settings menu: controller icons %s", kinds[v]);
            app::Save();
        }
        ImGui::PopID();
        app::Hint("Automatic matches your controller: Xbox, PlayStation, Nintendo or Steam Deck buttons (Kenney's "
                  "icons). Original Xbox keeps the game's own, with Black and White.");
    }

    // what is waiting for a key or button: a key slot (0, 1) or the controller column (2)
    static int listen_control = -1, listen_slot = 0;
    static bool released = false;  // every key and button up since listening began, so the press that started it is not taken
    static double listen_start = 0;
    static int last_frame = -1;    // a page or menu closed while listening stops it
    static std::string notice;     // the last binding's effect on another action
    static double notice_time = -100;
    constexpr double kListenSeconds = 5;
    auto stop = [&] {
        listen_control = -1;
        app::CaptureMenuInput(false);
    };
    if (ImGui::GetFrameCount() != last_frame + 1 && listen_control >= 0) stop();
    last_frame = ImGui::GetFrameCount();
    const int style = PadStyle();
    auto changed = [&](const std::string& said) {
        g_generation++;
        if (!said.empty()) {
            notice = said;
            notice_time = ImGui::GetTime();
            LOGR("settings menu: %s", said.c_str());
        }
        app::Save();
    };
    // listening: the first key, mouse button or controller button pressed after all were released; nothing for five
    // seconds cancels, and so does a press on the other device (a key while waiting for the controller, a controller
    // button while waiting for a key)
    bool just_bound = false;  // a right-click that was just bound is not also a clear
    if (listen_control >= 0) {
        int key = 0;
        bool any_key = false;
        if (int wheel = TakeWheelSeen(); wheel && released) key = wheel > 0 ? kWheelUp : kWheelDown;
        for (int vk = 1; vk <= 0xFE; vk++) {
            if (vk == kWheelUp || vk == kWheelDown || !Bindable(vk) || !(GetAsyncKeyState(vk) & 0x8000)) continue;
            if (vk == VK_RETURN && (GetAsyncKeyState(VK_MENU) & 0x8000)) continue;  // Alt+Enter is full screen
            any_key = true;
            if (!key) key = vk;
        }
        int button = -1;
        bool any_button = false;
        for (int port = 0; port < 4; port++) {
            input::Pad p = input::ReadController(port);
            if (!p.connected) continue;
            for (int b = 0; b < kPadButtons; b++) {
                if (PadValue(p, b) <= (b == kLT || b == kRT ? 0x60 : 0x20)) continue;
                any_button = true;
                if (button < 0) button = b;
            }
        }
        const bool want_pad = listen_slot == 2;
        if (!released) {
            released = !any_key && !any_button;
        } else if (want_pad && button >= 0) {
            changed(AssignPad(listen_control, button, style));
            LOGR("settings menu: %s on the controller's %s", kInfo[listen_control].label, kPadNames[style][button]);
            stop();
        } else if (!want_pad && key) {
            changed(AssignKey(listen_control, listen_slot, uint8_t(key)));
            LOGR("settings menu: %s on %s", kInfo[listen_control].label, Name(uint8_t(key)).c_str());
            just_bound = true;
            stop();
        } else if (want_pad ? key != 0 : button >= 0) {
            stop();
        }
        if (listen_control >= 0 && ImGui::GetTime() - listen_start > kListenSeconds) stop();
    }

    app::Heading("Bindings");
    app::Rows(false);
    const ImVec4 warn = ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab);
    if (ImGui::BeginTable("##bindings", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 1.7f);
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Second key", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Controller", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        int group = 0;
        for (int c : kMenuOrder) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (c < 0) {  // a group's name, small and spaced, in the menu's headings' grey
                ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y * 0.5f));
                ImGui::TextDisabled("%s", kGroups[group]);
                if (group == 0) {
                    const char* heads[] = {"KEY", "SECOND KEY", "CONTROLLER"};
                    for (const char* h : heads) {
                        ImGui::TableNextColumn();
                        ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y * 0.5f));
                        // smaller where the column is narrower than the word (a 4:3 or Deck window)
                        float room = ImGui::GetContentRegionAvail().x, wide = ImGui::CalcTextSize(h).x;
                        if (wide > room && room > 0) ImGui::SetWindowFontScale((std::max)(0.6f, room / wide));
                        ImGui::TextDisabled("%s", h);
                        ImGui::SetWindowFontScale(1.0f);
                    }
                }
                group++;
                continue;
            }
            ImGui::AlignTextToFramePadding();
            const bool no_key = !g_bind[c][0] && !g_bind[c][1];
            if (no_key) ImGui::TextColored(warn, "%s", kInfo[c].label);
            else ImGui::TextUnformatted(kInfo[c].label);
            for (int s = 0; s < 3; s++) {
                ImGui::TableNextColumn();
                ImGui::PushID(c * 3 + s);
                const bool listening = listen_control == c && listen_slot == s;
                std::string text;
                bool twice = false;  // the same key on another action too (an older or hand-edited file)
                if (s < 2) {
                    text = Shown(g_bind[c][s]);
                    if (text.empty()) text = "-";
                    for (int o = 0; o < kControls && g_bind[c][s]; o++)
                        for (int r = 0; r < kSlots; r++)
                            if ((o != c || r != s) && g_bind[o][r] == g_bind[c][s]) twice = true;
                } else if (c < kPadButtons) {
                    text = g_pad[c] >= 0 ? kPadNames[style][int(g_pad[c])] : "-";
                } else {
                    text = c < kLookUp ? "Left stick" : "Right stick";
                }
                if (s == 2 && c >= kPadButtons) {  // the sticks move and look; the game's own Stick type swaps them
                    ImGui::BeginDisabled();
                    ImGui::Button(text.c_str(), ImVec2(-FLT_MIN, 0));
                    ImGui::EndDisabled();
                    app::Hint("The sticks stay as they are here. The game's own Options > Controller Settings has "
                              "stick layouts.");
                    ImGui::PopID();
                    continue;
                }
                if (twice) ImGui::PushStyleColor(ImGuiCol_Text, warn);
                // a long name (WheelDown, Backspace) smaller rather than cut off in a narrow column
                const float tall = ImGui::GetFrameHeight();
                const float room = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().FramePadding.x * 2;
                const float wide = ImGui::CalcTextSize(text.c_str()).x;
                // breakdown-recomp patch (j, 2026-12-09: "Kenney icons everywhere"): the key's or button's icon before
                // its name, as the prompts show it, in the room spaces leave at the label's start
                const bool icon = !listening && (s < 2 ? g_bind[c][s] != 0 : g_pad[c] >= 0);
                const float icon_w = tall * 0.84f, gap = icon ? icon_w + tall * 0.2f : 0;
                if (wide + gap > room && room > 0) ImGui::SetWindowFontScale((std::max)(0.5f, (room - gap) / wide));
                std::string label = text;
                if (icon) label = std::string(size_t(std::ceil(gap / ImGui::CalcTextSize(" ").x)), ' ') + text;
                const float label_w = ImGui::CalcTextSize(label.c_str()).x;
                bool clicked = ImGui::Button((label + "###slot").c_str(), ImVec2(-FLT_MIN, tall));
                ImGui::SetWindowFontScale(1.0f);
                if (icon) {
                    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                    float x = (std::max)((a.x + b.x - label_w + icon_w) / 2, a.x + icon_w / 2 + 2);
                    DrawMenuIcon(ImGui::GetWindowDrawList(), s < 2 ? Name(g_bind[c][s]) : std::string(),
                                 s < 2 ? -1 : int(g_pad[c]), style, x, (a.y + b.y) / 2, icon_w);
                }
                if (twice) ImGui::PopStyleColor();
                if (clicked && !listening) {
                    listen_control = c;
                    listen_slot = s;
                    released = false;
                    listen_start = ImGui::GetTime();
                    TakeWheelSeen();  // only a turn from now on
                    app::CaptureMenuInput(true);
                }
                if (s < 2) {
                    app::Hint(twice ? "This key presses another action too. Click to choose another, or right-click "
                                      "(X on a controller) to clear it."
                                    : "Click (A on a controller), then press a key or mouse button or turn the wheel. "
                                      "Right-click (X on a controller) clears it.");
                    bool clear = !just_bound && ImGui::IsItemClicked(ImGuiMouseButton_Right);
                    clear |= ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false);
                    if (clear && g_bind[c][s]) {
                        g_bind[c][s] = 0;
                        if (listening) stop();
                        LOGR("settings menu: %s's key %d cleared", kInfo[c].label, s + 1);
                        changed(!g_bind[c][1 - s] ? std::string(kInfo[c].label) + " has no key now." : std::string());
                    }
                } else {
                    app::Hint("Select it, then press the controller button for this action. The action that had "
                              "that button takes this one's old button. The F1 menu keeps the controller's own.");
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    // the last change to another action, for a few seconds
    if (!notice.empty() && ImGui::GetTime() - notice_time < 10) {
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(warn, "%s", notice.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::Spacing();
    if (ImGui::Button("Reset keys and mouse")) {
        ResetBindings();
        stop();
        LOGR("settings menu: keys reset");
        changed({});
    }
    app::Hint("Back to the default keys and mouse buttons.");
    ImGui::SameLine();
    if (ImGui::Button("Reset controller")) {
        ResetController();
        stop();
        LOGR("settings menu: controller reset");
        changed({});
    }
    app::Hint("Back to the controller's own buttons for every action.");

    // waiting: a box over the menu says what for (the menu takes no other input meanwhile)
    constexpr const char* kPopup = "##listening";
    if (listen_control >= 0 && !ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal(kPopup, nullptr,
                               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav)) {
        if (listen_control < 0) {
            ImGui::CloseCurrentPopup();
        } else {
            const float em = ImGui::GetFontSize();
            ImGui::Dummy(ImVec2(22 * em, 0));
            ImGui::TextDisabled("%s", listen_slot == 2 ? "PRESS A CONTROLLER BUTTON" : "PRESS A KEY");
            ImGui::Spacing();
            ImGui::Text("%s", kInfo[listen_control].label);
            ImGui::Spacing();
            ImGui::PushTextWrapPos(22 * em);
            ImGui::TextDisabled("%s", listen_slot == 2
                                          ? "Any button, trigger or d-pad direction. A key cancels."
                                          : "Any key or mouse button, or turn the wheel. A controller button cancels.");
            ImGui::PopTextWrapPos();
            float left = float((std::max)(0.0, kListenSeconds - (ImGui::GetTime() - listen_start)) / kListenSeconds);
            ImGui::ProgressBar(left, ImVec2(-FLT_MIN, 0.25f * em), "");
        }
        ImGui::EndPopup();
    }
#endif
}

}  // namespace breakdown
