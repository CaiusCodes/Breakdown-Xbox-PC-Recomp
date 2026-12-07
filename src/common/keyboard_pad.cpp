// breakdown-recomp: keyboard and mouse buttons as controller port 1, rebindable in the F1 menu's Controls section.
// Each control of the Xbox pad (buttons, triggers, d-pad, stick directions) takes up to two keys or mouse buttons,
// merged with a real pad on that port. The defaults follow the game's own Buttons type A layout (pause > Options >
// Controller Settings, read in the harness 2026-11-02): RT Attack 1, LT Attack 2, X Access, Y Change Weapon,
// B Cancel, A Lock-on, Black Jump, White Grenade, left stick click Guard, right stick click Crouch, d-pad Change
// Weapon. Mouse look is src/game/mouse_look.cpp. Settings: the [bindings] table of settings.toml, by control name,
// each an array of key names ("W", "Mouse1", "LShift", ...).
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstdint>
#include <cstdio>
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
// settings.toml: matching_punches; on by default (F1 > Controls > Punch with the matching hand)
bool g_matching_punches = true;
// the keyboard and mouse's two triggers trade places right now (bare-handed with the setting on): the prompts' key
// caps follow (src/game/prompt_icons.cpp)
std::atomic<bool> g_triggers_swapped{false};
// a weapon in hand and no target locked: the aim key (LT) locks on, and the prompts' lock-on (A) shows it
std::atomic<bool> g_aim_locks_on{false};

namespace {

enum Control : int {
    kA, kB, kX, kY, kBlack, kWhite, kLT, kRT,  // pad.analog order
    kStart, kBack, kL3, kR3,
    kDUp, kDDown, kDLeft, kDRight,
    kMoveUp, kMoveDown, kMoveLeft, kMoveRight,
    kLookUp, kLookDown, kLookLeft, kLookRight,
    kControls
};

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
// the F1 list's order: moving first, then fighting, then the rest
constexpr Control kMenuOrder[kControls] = {
    kMoveUp, kMoveDown, kMoveLeft, kMoveRight, kLookUp, kLookDown, kLookLeft, kLookRight,
    kRT, kLT, kL3, kBlack, kR3, kA, kX, kY, kWhite, kB, kStart, kBack, kDUp, kDDown, kDLeft, kDRight};

constexpr int kSlots = 2;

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
const bool g_reset = (ResetBindings(), true);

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
};

// F1 to F3 belong to the settings menu, the FPS counter and frame capture; the plain Shift, Ctrl and Alt codes
// stand for either side, and their sided codes are offered instead
bool Bindable(int vk) {
    if (vk <= 0 || vk > 0xFE || vk == VK_F1 || vk == VK_F2 || vk == VK_F3 || vk == VK_F8) return false;  // F8 marks a bug
    if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN || vk == VK_CANCEL)
        return false;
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
        if (_stricmp(s.c_str(), k.name) == 0) return k.vk;
    unsigned v = 0;
    if (std::sscanf(s.c_str(), "VK%2X", &v) == 1 && Bindable(int(v))) return uint8_t(v);
    return 0;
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
    if ((vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2) &&
        MenuPointer())
        return false;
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
#endif

}  // namespace

// WM_MOUSEWHEEL (mouse_look.cpp passes it on): whole notches are queued, turning back drops the other way's
void OnWheel(int delta) {
#ifdef BREAKDOWN_APP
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

void KeyboardPad(int port, input::Pad& pad) {
    MenuPointerPad(port, pad);
    struct Record {  // pad 1 as the game gets it, whichever way this returns
        int port;
        input::Pad& pad;
        ~Record() {
            if (port == 0) RecordPad(pad);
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

// settings.toml [bindings]: a control missing there keeps its default; an empty array leaves it unbound
void LoadBindings(const void* table) {
#ifdef BREAKDOWN_APP
    const toml::table& t = *static_cast<const toml::table*>(table);
    const toml::table* b = t["bindings"].as_table();
    if (!b) return;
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
        bool button = vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2;
        std::string& slot = button ? mouse : key;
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

// the F1 menu's Controls section, under the mouse settings: click a binding, then press a key or mouse button
void BindingsMenu() {
#ifdef BREAKDOWN_APP
    static int listen_control = -1, listen_slot = 0;
    static bool released = false;  // every key up since listening began, so the click that started it is not taken
    static double listen_start = 0;
    static int last_frame = -1;  // a page or menu closed while listening stops it
    if (ImGui::GetFrameCount() != last_frame + 1) listen_control = -1;
    last_frame = ImGui::GetFrameCount();
    // listening: the first key or mouse button pressed after all were released; nothing for 5 seconds cancels
    bool just_bound = false;  // a right-click that was just bound is not also a clear
    if (listen_control >= 0) {
        int pressed = 0;
        bool any = false;
        if (int wheel = TakeWheelSeen(); wheel && released) pressed = wheel > 0 ? kWheelUp : kWheelDown;
        for (int vk = 1; vk <= 0xFE; vk++) {
            if (vk == kWheelUp || vk == kWheelDown || !Bindable(vk) || !Down(vk)) continue;
            any = true;
            if (!pressed) pressed = vk;
        }
        if (!released) {
            released = !any;
        } else if (pressed) {
            g_bind[listen_control][listen_slot] = uint8_t(pressed);
            listen_control = -1;
            just_bound = true;
            app::Save();
        }
        if (listen_control >= 0 && ImGui::GetTime() - listen_start > 5) listen_control = -1;
    }
    app::Heading("Keys and mouse");
    app::Rows(false);
    constexpr const char* kHint = "Click, then press a key or mouse button or turn the wheel. Right-click clears it.";
    if (ImGui::BeginTable("##bindings", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Second key", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        for (int row = 0; row < kControls; row++) {
            const int c = kMenuOrder[row];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(kInfo[c].label);
            for (int s = 0; s < kSlots; s++) {
                ImGui::TableNextColumn();
                ImGui::PushID(c * kSlots + s);
                bool listening = listen_control == c && listen_slot == s;
                std::string text = listening ? "press a key..." : Name(g_bind[c][s]);
                if (text.empty()) text = "-";
                if (ImGui::Button(text.c_str(), ImVec2(-FLT_MIN, 0)) && !listening) {
                    listen_control = c;
                    listen_slot = s;
                    released = false;
                    listen_start = ImGui::GetTime();
                    TakeWheelSeen();  // only a turn from now on
                }
                app::Hint(kHint);
                if (!just_bound && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    g_bind[c][s] = 0;
                    if (listening) listen_control = -1;
                    app::Save();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    if (ImGui::Button("Reset keys")) {
        ResetBindings();
        listen_control = -1;
        app::Save();
    }
    app::Hint("Back to the default keys and mouse buttons.");
#endif
}

}  // namespace breakdown
