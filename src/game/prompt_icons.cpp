// Button prompts that follow the player's controls. With keys and the mouse in use, the menus' A and B icons (the "A
// SELECT" and "B BACK" prompts of the front end and the pause menu) are drawn as the key or mouse button bound to A and
// B in the F1 menu's Controls (Enter and Backspace by default), and the in-play prompts as key caps; with a controller
// in use they show the controller's own buttons: the console's icons while its buttons are the game's own, else the
// button bound in F1 > Controls, in the controller's kind (Xbox, PlayStation, Nintendo). Which device: the one used
// last (keyboard_pad.cpp, PromptsForKeyboard), or F1 > Controls > Button prompts.
//
// Both menus draw the icons from one 64x32 DXT5 texture each, A in the left half and B in the right (harness,
// 2026-11-03: romdata/common r_BD00 front end, r_PauseMain pause menu; the texture pack names them by the keys below).
// They are round grey metal buttons with the key's symbol or name in white (below). They are made here at 8 times the
// texture's size and handed to the renderer as its replacement (gpu/texturedumper.h Provide), so they are sharp at
// any resolution; the game's own draws place them.
//
// breakdown-recomp patch (GitHub issue #4, 2026-12-08): drawn with prompt_canvas.h rather than GDI, so the Linux build
// and the Steam Deck have them too; the controller's icons for a remapped or non-Xbox controller; the device used last
// rather than whether a controller is plugged in.
// breakdown-recomp patch (GitHub issue #4, j, 2026-12-09, from the pack j sent: "Kenney icons everywhere"): keys, the
// mouse and the Xbox Series, PlayStation, Switch and Steam Deck buttons are Kenney's Input Prompts icons
// (kenney_icons.h, CC0), white on a dark backing that fills their cut-out letters; a key the pack has no icon for is a
// key cap of the same look with its name. Original Xbox (F1 > Controls > Controller icons) keeps the console's own
// icons and the round metal buttons below.
#include "common/app_build.h"  // breakdown-recomp patch: BREAKDOWN_APP
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/log.h"
#include "kernel/kernel.h"

#ifdef BREAKDOWN_APP
#include "app/app.h"
#include "app/overlay.h"  // KeyCapFont
#include "gpu/texturedumper.h"
#include <imgui.h>
#include <imgui_internal.h>  // ShadeVertsLinearColorGradientKeepAlpha, ImTextCharToUtf8
#include "kenney_icons.h"
#include "prompt_canvas.h"
#endif

namespace breakdown {

std::string PromptBinding(int control, bool mouse_first = false);  // src/common/keyboard_pad.cpp
int ControllerButton(int control);                                 // the controller button that presses it, -1 none
int ControllerIconStyle();  // 1 original Xbox, 2 Xbox, 3 PlayStation, 4 Nintendo, 5 Steam Deck
bool PromptsForKeyboard();                                         // keys and the mouse in use (else a controller)
std::string KeyCapLabel(const std::string& name);                  // what the player's layout prints on that key
extern std::atomic<bool> g_triggers_swapped;                       // the punches' triggers trade places now
extern std::atomic<bool> g_aim_locks_on;                           // a weapon out, nothing locked

namespace {

// breakdown-recomp patch (j, 2026-11-29, the training's prompts: "it shows a right click icon when you're meant to press
// left click ... when you're meant to press right click in hand to hand combat it's blank ... with a gun it's the enter
// icon"). What an in-play prompt's control is pressed with: its mouse button first (the hand is on the mouse; A, lock-on,
// shows the middle button rather than Enter), and bare-handed with F1 > Controls > Punch with the matching hand the two
// triggers' keys traded, as the keyboard pad trades them (left click then throws the left fist, LT).
// The atlases' key caps (AtlasBinding) are drawn again when it changes (a weapon drawn or put away); the caps over the
// picture (InPlayBinding) follow each frame, so they also take what changes from moment to moment.
std::string AtlasBinding(int control) {
    if ((control == 6 || control == 7) && g_triggers_swapped.load()) control = 13 - control;
    return PromptBinding(control, true);
}
// j, 2026-11-29 (marks 103853, 103955, 104006 at the shooting range's targets: "a mouse icon ... which should of been
// right click"): with a weapon out and nothing locked, the game's lock-on prompt (A) is answered with the aim key, LT,
// which locks on as well (j's marks: locked after LT alone). Once locked the prompt is A's own again.
std::string InPlayBinding(int control) {
    if (control == 0 && g_aim_locks_on.load()) control = 6;
    return AtlasBinding(control);
}
// a key cap's control: kOwnA is A's own key whatever the moment (a lock-on prompt settled when it appeared)
constexpr int kOwnA = 100;
std::string CapBinding(int control) { return control == kOwnA ? AtlasBinding(0) : InPlayBinding(control); }

// breakdown-recomp patch (GitHub issue #4): the controller's icon for one of the pad's sixteen controls. -1: the
// console's own icon is right (the control's own button with the original Xbox's icons); else the button to draw.
// j, 2026-12-09 ("Kenney icons everywhere"): every other kind of icons is Kenney's, so each button is drawn, and the
// sticks a prompt shows (-1 moving, -2 looking) are Kenney's sticks (17 left, 18 right).
constexpr int kNoButton = 16, kLeftStick = 17, kRightStick = 18;
// j, 2026-12-09 ("thumbstick up down left and right icons ... we needed this in the training room"): a stick pushed one
// way, Kenney's stick with its arrow: 19 + dir the left stick, 25 + dir the right (dir 0 up, 1 down, 2 left, 3 right,
// 4 left and right, 5 up and down)
constexpr int kStickWays = 19;
const char* const kWaySuffix[6] = {"_up", "_down", "_left", "_right", "_horizontal", "_vertical"};
int PadIconFor(int control, int style) {
    if (control == -1 || control == -2) return style >= 2 ? (control == -1 ? kLeftStick : kRightStick) : -1;
    if (control < 0 || control >= 16) return -1;
    int p = ControllerButton(control);
    if (p == control && style == 1) return -1;
    return p < 0 ? kNoButton : p;  // no button: drawn as a blank
}

// the icon textures' keys (64x32, D3DFMT_DXT4/5, level 0's 2048 bytes)
constexpr uint64_t kFrontEndIcons = 0x8e7a4ccba9f7a60bull;
constexpr uint64_t kPauseIcons = 0xd58f79063ede2223ull;

// what the prompts show now (PromptPad): 0 the console's icons, 1 keys and the mouse, 2 the controller's where they
// differ from the console's
std::atomic<int> g_mode{0};
std::atomic<int> g_style{2};  // the controller's kind of icons while g_mode is 2

#ifdef BREAKDOWN_APP

using canvas::Canvas;
using canvas::Grey;
using canvas::Rgb;
using canvas::Rgba;

constexpr int kScale = 8;  // drawing size over the texture's

// breakdown-recomp patch (GitHub issue #4, j: "I would also expect people to remap to any key on the keyboard, so
// having neat icons ... for most keyboard keys will be needed"). What a key cap shows: its character, or a short word
// in capitals (four letters at most, as j asked for SHFT on 2026-11-29), a smaller word above it where the place
// matters (the keypad's NUM, a right-hand modifier's R), or an arrow; punctuation as the player's layout prints it
// (KeyCapLabel). Every bindable key has one (keyboard_pad.cpp's names).
struct CapText {
    std::string main, sub;
    int arrow = -1;  // 0 up, 1 down, 2 left, 3 right
};

CapText CapTextFor(const std::string& name) {
    CapText t;
    if (name.empty()) return t;
    struct Word {
        const char* name;
        const char* main;
        const char* sub;
    };
    static const Word kWords[] = {
        {"Enter", "ENT", ""},       {"Backspace", "BKSP", ""}, {"Tab", "TAB", ""},          {"Escape", "ESC", ""},
        {"Space", "SPC", ""},       {"CapsLock", "CAPS", ""},  {"LShift", "SHFT", ""},      {"RShift", "SHFT", "R"},
        {"LCtrl", "CTRL", ""},      {"RCtrl", "CTRL", "R"},    {"LAlt", "ALT", ""},         {"RAlt", "ALT", "R"},
        {"PageUp", "PGUP", ""},     {"PageDown", "PGDN", ""},  {"Home", "HOME", ""},        {"End", "END", ""},
        {"Insert", "INS", ""},      {"Delete", "DEL", ""},     {"Pause", "PAUS", ""},       {"PrintScreen", "PRSC", ""},
        {"ScrollLock", "SCRL", ""}, {"NumLock", "NUML", ""},   {"Menu", "MENU", ""},        {"Clear", "CLR", ""},
        {"Oem102", "\\", ""},       {"Oem8", "`", ""},
    };
    for (const Word& w : kWords)
        if (name == w.name) {
            t.main = w.main, t.sub = w.sub;
            break;
        }
    static const char* const kArrows[] = {"Up", "Down", "Left", "Right"};
    for (int a = 0; a < 4; a++)
        if (name == kArrows[a]) t.arrow = a;
    if (t.main.empty() && t.arrow < 0) {
        if (name.size() > 3 && name.compare(0, 3, "Num") == 0) {
            t.main = name.substr(3), t.sub = "NUM";
        } else if (name.size() == 4 && name.compare(0, 2, "VK") == 0) {  // a key with no name: its code
            t.main = name.substr(2), t.sub = "KEY";
        } else {
            t.main = name;
        }
    }
    if (t.sub.empty() && t.arrow < 0)
        if (std::string own = KeyCapLabel(name); !own.empty()) t.main = own;
    return t;
}

// breakdown-recomp patch (j, 2026-12-09: "Kenney icons everywhere"): Kenney's icon for a key or mouse button bound
// (keyboard_pad.cpp's names), a character key's by the character the player's layout prints on it; null where the pack
// has none (the keypad but for + and Enter, the right-hand modifiers, F13 to F24, Menu, Clear, other characters): those
// are key caps of the same look with the key's name.
struct KeyIcon {
    const char* key;
    const char* icon;
};
// The mouse's buttons are its outline icons, which fill the button meant (the filled icons mark it by colour alone);
constexpr KeyIcon kKeyIcons[] = {
    {"Mouse1", "mouse_left_outline"},  {"Mouse2", "mouse_right_outline"},  {"Mouse3", "mouse_scroll_outline"},
    {"Mouse4", "mouse_side_back_outline"}, {"Mouse5", "mouse_side_forward_outline"},
    {"WheelUp", "mouse_scroll_up_outline"}, {"WheelDown", "mouse_scroll_down_outline"},
    {"Enter", "keyboard_enter"},       {"Backspace", "keyboard_backspace"},
    {"Tab", "keyboard_tab"},          {"Escape", "keyboard_escape"},       {"Space", "keyboard_space"},
    {"CapsLock", "keyboard_capslock"}, {"LShift", "keyboard_shift"},       {"LCtrl", "keyboard_ctrl"},
    {"LAlt", "keyboard_alt"},         {"PageUp", "keyboard_page_up"},      {"PageDown", "keyboard_page_down"},
    {"Home", "keyboard_home"},        {"End", "keyboard_end"},             {"Insert", "keyboard_insert"},
    {"Delete", "keyboard_delete"},    {"Pause", "keyboard_pause"},         {"PrintScreen", "keyboard_printscreen"},
    {"ScrollLock", "keyboard_scroll_lock"}, {"NumLock", "keyboard_numlock"}, {"Num+", "keyboard_numpad_plus"},
    {"Up", "keyboard_arrow_up"},      {"Down", "keyboard_arrow_down"},     {"Left", "keyboard_arrow_left"},
    {"Right", "keyboard_arrow_right"}, {"F1", "keyboard_f1"},             {"F2", "keyboard_f2"},
    {"F3", "keyboard_f3"},            {"F4", "keyboard_f4"},               {"F5", "keyboard_f5"},
    {"F6", "keyboard_f6"},            {"F7", "keyboard_f7"},               {"F8", "keyboard_f8"},
    {"F9", "keyboard_f9"},            {"F10", "keyboard_f10"},             {"F11", "keyboard_f11"},
    {"F12", "keyboard_f12"},
};
// by the character printed on the key (letters and digits are keyboard_a, keyboard_0 and so on)
constexpr KeyIcon kCharIcons[] = {
    {",", "keyboard_comma"},         {".", "keyboard_period"},        {";", "keyboard_semicolon"},
    {":", "keyboard_colon"},         {"'", "keyboard_apostrophe"},    {"\"", "keyboard_quote"},
    {"/", "keyboard_slash_forward"}, {"\\", "keyboard_slash_back"},   {"[", "keyboard_bracket_open"},
    {"]", "keyboard_bracket_close"}, {"<", "keyboard_bracket_less"},  {">", "keyboard_bracket_greater"},
    {"-", "keyboard_minus"},         {"=", "keyboard_equals"},        {"+", "keyboard_plus"},
    {"*", "keyboard_asterisk"},      {"^", "keyboard_caret"},         {"~", "keyboard_tilde"},
    {"!", "keyboard_exclamation"},   {"?", "keyboard_question"},      {"_", "keyboard_underscore"},
};
// the looking mouse, and a letter's or digit's icon names
constexpr const char* kMouseIcon = "mouse_outline";
std::string KeyIconName(const std::string& binding, const CapText& t) {
    for (const KeyIcon& k : kKeyIcons)
        if (binding == k.key) return k.icon;
    if (!t.sub.empty() || t.arrow >= 0) return {};
    if (t.main.size() == 1) {
        char c = t.main[0];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
            return std::string("keyboard_") + char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    for (const KeyIcon& k : kCharIcons)
        if (t.main == k.key) return k.icon;
    return {};
}

// what one icon shows: a key, a mouse with one button lit, or a controller's button
struct Glyph {
    enum Kind : uint8_t { kBlank, kKey, kMouse, kPad };
    Kind kind = kBlank;
    int button = 0;  // kMouse: 1 left, 2 right, 3 middle, 4 and 5 the side buttons, 6 and 7 the wheel up and down;
                     // kPad: 0 to 16, 17 and 18 the left and right sticks
    int style = 2;   // kPad: 1 original Xbox, 2 Xbox, 3 PlayStation, 4 Nintendo, 5 Steam Deck
    CapText text;
    std::string icon;  // Kenney's icon (kKeys for a key or the mouse), empty for none
};

Glyph GlyphFor(const std::string& binding) {
    Glyph g;
    if (binding.size() == 6 && binding.compare(0, 5, "Mouse") == 0) {
        g.kind = Glyph::kMouse;
        g.button = binding[5] - '0';
    } else if (binding == "WheelUp" || binding == "WheelDown") {
        g.kind = Glyph::kMouse;
        g.button = binding == "WheelUp" ? 6 : 7;
    } else if (!binding.empty()) {
        g.kind = Glyph::kKey;
        g.text = CapTextFor(binding);
    }
    if (!binding.empty()) g.icon = KeyIconName(binding, g.text);
    return g;
}
Glyph PadGlyph(int button, int style) {
    Glyph g;
    g.kind = Glyph::kPad;
    g.button = button;
    g.style = style;
    return g;
}

// Round metal buttons in the menus' own style (j, 2026-11-08: the earlier key caps "look weird"; they were also cut
// off). The game draws only a 25 pixel circle of each icon: in the front end's texture A covers x 0-24 and B 26-49, in
// the pause menu's A 0-25 and B 27-52, rows 0-25 (both dumped with the test option dump_textures). So each icon is a
// disc that fits that circle: grey like the menus' hexagon buttons, lighter at the top, a pale rim and a dark outline
// so it reads on any background, and the key's name (or a mouse with its bound button lit) in white. No colour: the
// console's coloured buttons belong to the controller. breakdown-recomp patch (GitHub issue #4): the same caps in the
// textures and over the picture, through one painter (DrawCap), so a key looks alike in the menus and in play.
const Rgba kTop = Grey(150), kBottom = Grey(34), kRim = Grey(214), kEdge = Grey(10), kInk = Grey(250),
           kShade = Grey(0, 0.8f);

// where the icons sit in one texture, in texture pixels
struct Layout {
    float ax, bx, cy, r;
};
constexpr Layout kFrontEndLayout{12.5f, 37.75f, 12.5f, 11.6f};
constexpr Layout kPauseLayout{13.0f, 40.0f, 13.0f, 12.1f};

// breakdown-recomp patch (GitHub issue #4): the icons are drawn through a painter, so that the icon textures (a
// canvas, here) and the prompts over the picture (ImGui, DrawPromptCaps) look the same.
struct Painter {
    enum Corner { kTopLeft = 1, kTopRight = 2, kBottomLeft = 4, kBottomRight = 8, kAll = 15 };
    virtual ~Painter() = default;
    virtual void Circle(float x, float y, float r, Rgba c) = 0;
    virtual void Gradient(float x, float y, float r, Rgba top, Rgba bottom) = 0;
    virtual void Ring(float x, float y, float r, float t, Rgba c) = 0;
    // corners: which are rounded
    virtual void Rect(float x0, float y0, float x1, float y1, float round, Rgba c, int corners = kAll) = 0;
    virtual void Tri(float x0, float y0, float x1, float y1, float x2, float y2, Rgba c) = 0;
    virtual void RectLine(float x0, float y0, float x1, float y1, float round, float t, Rgba c) = 0;
    virtual void Line(float x0, float y0, float x1, float y1, float t, Rgba c) = 0;
    // text with its ink centred on (x, y), at the pixel height em or smaller to fit width
    virtual void Words(const std::string& s, float x, float y, float em, float width, Rgba c) = 0;
    // the larger side of the text's ink at the pixel height em (0 for none)
    virtual float InkSize(const std::string& s, float em) = 0;
    // breakdown-recomp patch (j, 2026-12-09): one of Kenney's icons, its ink fitted into w x h centred on (x, y);
    // false when there is none to draw
    virtual bool Icon(kenney::Set set, uint32_t code, float x, float y, float w, float h, Rgba c) = 0;
    virtual bool HasIcons(kenney::Set set) = 0;  // the set's font is there to draw with
};

struct CanvasPainter : Painter {
    Canvas& c;
    explicit CanvasPainter(Canvas& canvas) : c(canvas) {}
    void Circle(float x, float y, float r, Rgba col) override { canvas::Circle(c, x, y, r, col); }
    void Gradient(float x, float y, float r, Rgba top, Rgba bottom) override { canvas::GradientCircle(c, x, y, r, top, bottom); }
    void Ring(float x, float y, float r, float t, Rgba col) override { canvas::Ring(c, x, y, r, t, col); }
    void Rect(float x0, float y0, float x1, float y1, float round, Rgba col, int corners) override {
        if (corners == kAll) return canvas::RoundRect(c, x0, y0, x1, y1, round, col);
        canvas::Shape(c, x0, y0, x1, y1, col, [=](float px, float py) {
            bool left = px < (x0 + x1) / 2, top = py < (y0 + y1) / 2;
            int corner = top ? (left ? kTopLeft : kTopRight) : (left ? kBottomLeft : kBottomRight);
            return canvas::RoundRectDistance(px, py, x0, y0, x1, y1, (corners & corner) ? round : 0.0f);
        });
    }
    void Tri(float x0, float y0, float x1, float y1, float x2, float y2, Rgba col) override {
        const float xy[6] = {x0, y0, x1, y1, x2, y2};
        canvas::Triangle(c, xy, col);
    }
    void RectLine(float x0, float y0, float x1, float y1, float round, float t, Rgba col) override {
        canvas::RoundRectLine(c, x0, y0, x1, y1, round, t, col);
    }
    void Line(float x0, float y0, float x1, float y1, float t, Rgba col) override { canvas::Line(c, x0, y0, x1, y1, t, col); }
    void Words(const std::string& s, float x, float y, float em, float width, Rgba col) override {
        canvas::Text(c, s, x, y, em, width, col, true);
    }
    float InkSize(const std::string& s, float em) override { return canvas::InkSize(s, em, true); }
    bool Icon(kenney::Set set, uint32_t code, float x, float y, float w, float h, Rgba col) override {
        return canvas::Icon(c, kenney::FontOf(set).ttf, code, x, y, w, h, col);
    }
    bool HasIcons(kenney::Set) override { return true; }  // built in
};

// breakdown-recomp patch (j, 2026-12-09: "Kenney icons everywhere"). Kenney's icon for each of the controller's buttons
// by kind (2 Xbox, 3 PlayStation, 4 Nintendo by place: SDL's bottom button, A's, is labelled B; 5 Steam Deck), Black
// and White being the right and left bumpers, then the left and right sticks (kLeftStick, kRightStick). The d-pad's
// ways are outline icons, which fill the way meant; PlayStation's Options and Create are the labelled ones.
constexpr kenney::Set kPadSets[6] = {kenney::kXbox, kenney::kXbox, kenney::kXbox, kenney::kPlayStation, kenney::kSwitch,
                                     kenney::kDeck};
constexpr const char* kPadIcons[6][19] = {
    {},
    {},
    {"xbox_button_a", "xbox_button_b", "xbox_button_x", "xbox_button_y", "xbox_rb", "xbox_lb", "xbox_lt", "xbox_rt",
     "xbox_button_menu", "xbox_button_view", "xbox_ls", "xbox_rs", "xbox_dpad_up_outline", "xbox_dpad_down_outline",
     "xbox_dpad_left_outline", "xbox_dpad_right_outline", nullptr, "xbox_stick_l", "xbox_stick_r"},
    {"playstation_button_cross_outline", "playstation_button_circle_outline", "playstation_button_square_outline",
     "playstation_button_triangle_outline",
     "playstation_trigger_r1", "playstation_trigger_l1", "playstation_trigger_l2", "playstation_trigger_r2",
     "playstation5_button_options", "playstation5_button_create", "playstation_button_l3", "playstation_button_r3",
     "playstation_dpad_up_outline", "playstation_dpad_down_outline", "playstation_dpad_left_outline",
     "playstation_dpad_right_outline", nullptr, "playstation_stick_l", "playstation_stick_r"},
    {"switch_button_b", "switch_button_a", "switch_button_y", "switch_button_x", "switch_button_r", "switch_button_l",
     "switch_button_zl", "switch_button_zr", "switch_button_plus", "switch_button_minus", "switch_stick_l_press",
     "switch_stick_r_press", "switch_dpad_up_outline", "switch_dpad_down_outline", "switch_dpad_left_outline",
     "switch_dpad_right_outline", nullptr, "switch_stick_l", "switch_stick_r"},
    {"steamdeck_button_a", "steamdeck_button_b", "steamdeck_button_x", "steamdeck_button_y", "steamdeck_button_r1",
     "steamdeck_button_l1", "steamdeck_button_l2", "steamdeck_button_r2", "steamdeck_button_options",
     "steamdeck_button_view", "steamdeck_stick_l_press", "steamdeck_stick_r_press", "steamdeck_dpad_up_outline",
     "steamdeck_dpad_down_outline", "steamdeck_dpad_left_outline", "steamdeck_dpad_right_outline", nullptr,
     "steamdeck_stick_l", "steamdeck_stick_r"},
};

// how much of a cap's width (2R) an icon fills, its look: white on a dark backing that fills the cut-out letters, so
// they read on any picture, over a soft shadow
constexpr float kIconFill = 0.94f;
const Rgba kIconInk = Grey(250), kIconBack = Grey(22, 0.94f), kIconShade = Grey(0, 0.7f);

// an outline icon's filled twin, the same shape whole (the d-pad's plain cross, the mouse without a button marked),
// drawn dark under it as its backing; empty for an icon that is filled itself
std::string SolidOf(const std::string& name) {
    constexpr const char kOutline[] = "_outline";
    if (name.size() < 8 || name.compare(name.size() - 8, 8, kOutline) != 0) return {};
    if (size_t d = name.find("_dpad_"); d != std::string::npos) return name.substr(0, d) + "_dpad";
    return name.substr(0, name.size() - 8);
}

// the d-pad's outline-only cross under a direction's outline icon ("xbox_dpad_up_outline" -> "xbox_dpad_none"); empty
// for any other icon
std::string DpadNoneOf(const std::string& name) {
    size_t d = name.find("_dpad_");
    if (d == std::string::npos || SolidOf(name).empty()) return {};
    return name.substr(0, d) + "_dpad_none";
}

// Kenney's colours (j, 2026-12-09: "in the kenney icons pack we had colored ones"): an Xbox or PlayStation face button
// in its own colour, as Kenney's _color icons draw it (the letter or symbol cut out, so dark on the backing); white for
// the rest, keys and the mouse included (plain silhouettes)
Rgba InkOf(const char* name) {
    static const struct {
        const char* name;
        Rgba ink;
    } kColours[] = {
        {"xbox_button_a", Rgb(0x7D, 0xB7, 0x00)},
        {"xbox_button_b", Rgb(0xEF, 0x4E, 0x29)},
        {"xbox_button_x", Rgb(0x00, 0x9F, 0xEB)},
        {"xbox_button_y", Rgb(0xFE, 0xB5, 0x04)},
        // j, 2026-12-09 ("were there darker playstation icons"): the PlayStation's as Kenney's coloured outline icons,
        // the ring and symbol in colour on a dark button, as on the controller
        {"playstation_button_cross_outline", Rgb(0x7C, 0x66, 0xE8)},
        {"playstation_button_circle_outline", Rgb(0xFF, 0x66, 0x66)},
        {"playstation_button_square_outline", Rgb(0xFF, 0x69, 0xF8)},
        {"playstation_button_triangle_outline", Rgb(0x40, 0xE2, 0xA0)},
    };
    for (const auto& c : kColours)
        if (std::strcmp(name, c.name) == 0) return c.ink;
    return kIconInk;
}
const Rgba kDpadInk = Rgb(0xE7, 0x32, 0x46);  // Kenney's red for the d-pad's direction

// Kenney's icon centred on (x, y) in a cap of radius R; a: how opaque. false when there is none (then the caller draws
// its own)
bool DrawKenney(Painter& p, kenney::Set set, const char* name, float x, float y, float R, float a = 1) {
    uint32_t code = name ? kenney::Code(set, name) : 0;
    float aspect = 1;
    if (!code || !canvas::IconAspect(kenney::FontOf(set).ttf, code, aspect)) return false;
    auto A = [&](Rgba c) { return Rgba{c.r, c.g, c.b, c.a * a}; };
    float side = 2 * R * kIconFill, w = aspect >= 1 ? side : side * aspect, h = aspect >= 1 ? side / aspect : side;
    float off = std::max(1.0f, R * 0.07f);
    uint32_t solid = kenney::Code(set, SolidOf(name).c_str());
    if (!p.Icon(set, solid ? solid : code, x + off, y + off, w, h, A(kIconShade))) return false;
    // the backing: the middle of the icon, inside its edge; the ENTER key is L-shaped, its top left corner open, so
    // there its column and its bottom row
    auto back = [&](float fx0, float fy0, float fx1, float fy1) {
        float x0 = x - w / 2 + w * fx0, y0 = y - h / 2 + h * fy0, x1 = x - w / 2 + w * fx1, y1 = y - h / 2 + h * fy1;
        p.Rect(x0, y0, x1, y1, std::min(x1 - x0, y1 - y0) * 0.25f, A(kIconBack));
    };
    if (std::strcmp(name, "keyboard_enter") == 0) {
        back(0.54f, 0.12f, 0.88f, 0.88f);
        back(0.12f, 0.55f, 0.88f, 0.88f);
    } else {
        back(0.12f, 0.12f, 0.88f, 0.88f);
    }
    // a d-pad direction as Kenney's coloured d-pad draws it: the cross white, the direction red (its outline icon in
    // red, the outline-only cross white over it to keep the rim)
    if (uint32_t none = solid ? kenney::Code(set, DpadNoneOf(name).c_str()) : 0) {
        p.Icon(set, solid, x, y, w, h, A(kIconInk));
        p.Icon(set, code, x, y, w, h, A(kDpadInk));
        p.Icon(set, none, x, y, w, h, A(kIconInk));
        return true;
    }
    if (solid) p.Icon(set, solid, x, y, w, h, A(kIconBack));
    p.Icon(set, code, x, y, w, h, A(InkOf(name)));
    return true;
}

// a mouse in ink, its bound button filled (1 left, 2 right, 3 the wheel, 4 and 5 the side buttons, 6 and 7 the wheel
// turned up or down: the wheel and an arrow beside it; 0 none, the mouse itself), about R tall
void DrawMouse(Painter& p, float cx, float cy, float R, int button, Rgba ink) {
    float u = R / 16;
    if (button >= 6) cx -= 2 * u;  // room for the arrow
    float l = cx - 6 * u, t = cy - 9 * u, r = cx + 6 * u, b = cy + 9 * u, split = cy - u, round = 6 * u;
    float th = std::max(1.0f, 1.2f * u);
    if (button == 1) p.Rect(l, t, cx, split, round, ink, Painter::kTopLeft);
    if (button == 2) p.Rect(cx, t, r, split, round, ink, Painter::kTopRight);
    p.RectLine(l, t, r, b, round, th, ink);
    p.Line(l, split, r, split, th, ink);
    p.Line(cx, t, cx, split, th, ink);
    if (button == 3 || button >= 6) p.Rect(cx - 1.4f * u, t + 2 * u, cx + 1.4f * u, t + 6.5f * u, 1.4f * u, ink);
    if (button == 4 || button == 5) {  // the side buttons stick out of the left flank
        float y = button == 4 ? cy + 1.5f * u : cy - 3.5f * u;
        p.Rect(l - 3 * u, y, l + th, y + 3 * u, u, ink);
    }
    if (button >= 6) {
        float ax = r + 4 * u, ay = t + 4.25f * u, k = 2.6f * u, d = button == 6 ? -1.0f : 1.0f;
        p.Tri(ax, ay + d * k, ax - k, ay - d * k * 0.4f, ax + k, ay - d * k * 0.4f, ink);
    }
}

// an arrow (0 up, 1 down, 2 left, 3 right), about R long
void DrawArrow(Painter& p, float cx, float cy, float R, int dir, Rgba ink) {
    float dx = dir == 2 ? -1.0f : dir == 3 ? 1.0f : 0.0f, dy = dir == 0 ? -1.0f : dir == 1 ? 1.0f : 0.0f;
    float nx = -dy, ny = dx, len = R * 0.5f, head = R * 0.42f, wide = R * 0.34f;
    float tipx = cx + dx * len, tipy = cy + dy * len, basex = tipx - dx * head, basey = tipy - dy * head;
    p.Line(cx - dx * len, cy - dy * len, basex + dx * R * 0.05f, basey + dy * R * 0.05f, R * 0.17f, ink);
    p.Tri(tipx, tipy, basex + nx * wide, basey + ny * wide, basex - nx * wide, basey - ny * wide, ink);
}

// what is on a key cap of radius R, in one colour (drawn twice by DrawCap: a shadow, then white)
void DrawCapInk(Painter& p, const Glyph& g, float x, float y, float R, Rgba ink) {
    if (g.kind == Glyph::kMouse) return DrawMouse(p, x, y, R * 1.2f, g.button, ink);
    if (g.kind != Glyph::kKey) return;
    const CapText& t = g.text;
    if (t.arrow >= 0) return DrawArrow(p, x, y, R * 1.25f, t.arrow, ink);
    bool one = t.main.size() == 1 || (t.main.size() == 2 && uint8_t(t.main[0]) >= 0xC0);  // a character
    // a small mark (. , ' ` - ° and the like) larger, up to half the letters' height, so that it reads on a small cap
    auto size = [&](float em) {
        float has = one ? p.InkSize(t.main, em) : 0, want = em * 0.5f;
        return has > 0 && has < want ? em * std::min(1.8f, want / has) : em;
    };
    if (t.sub.empty()) {
        p.Words(t.main, x, y, size(R * (one ? 1.05f : 0.8f)), R * 1.48f, ink);
        return;
    }
    p.Words(t.sub, x, y - R * 0.44f, R * (t.sub.size() == 1 ? 0.48f : 0.4f), R * 1.1f, ink);
    p.Words(t.main, x, y + R * 0.18f, size(R * (one ? 0.78f : 0.6f)), R * 1.3f, ink);
}

// breakdown-recomp patch (j, 2026-12-09): a key the pack has no icon for (or nothing bound, a blank): a key cap in
// Kenney's look, a white rounded square with its name cut in dark
void DrawPlainKey(Painter& p, const Glyph& g, float x, float y, float R, float a) {
    auto A = [&](Rgba c) { return Rgba{c.r, c.g, c.b, c.a * a}; };
    float h = 2 * R * kIconFill * 0.98f, round = h * 0.17f, off = std::max(1.0f, R * 0.07f);
    p.Rect(x - h / 2 + off, y - h / 2 + off, x + h / 2 + off, y + h / 2 + off, round, A(kIconShade));
    p.Rect(x - h / 2, y - h / 2, x + h / 2, y + h / 2, round, A(kIconInk));
    DrawCapInk(p, g, x, y, R * 0.98f, A(kIconBack));
}

// a key cap: Kenney's icon of the key or mouse button; else in the original Xbox's look (no Kenney font in the
// overlay) a dark outline, grey metal lighter at the top with a soft sheen, a pale rim, and its key (a blank one for
// nothing bound); a: how opaque
void DrawCap(Painter& p, const Glyph& g, float x, float y, float R, float a = 1) {
    if (g.kind == Glyph::kMouse || g.kind == Glyph::kKey || g.kind == Glyph::kBlank) {
        if (!g.icon.empty() && DrawKenney(p, kenney::kKeys, g.icon.c_str(), x, y, R, a)) return;
        if (p.HasIcons(kenney::kKeys)) return DrawPlainKey(p, g, x, y, R, a);  // the pack lacks this one
    }
    auto A = [&](Rgba c) { return Rgba{c.r, c.g, c.b, c.a * a}; };
    p.Circle(x, y, R, A(kEdge));
    float in = R * 0.9f;
    p.Gradient(x, y, in, A(kTop), A(kBottom));
    p.Circle(x, y - in * 0.42f, in * 0.52f, A(Grey(255, 0.13f)));
    float rim = std::max(1.0f, R * 0.075f);
    p.Ring(x, y, in - rim / 2, rim, A(kRim));
    float off = std::max(1.0f, R * 0.05f);
    DrawCapInk(p, g, x + off, y + off, R, A(kShade));
    DrawCapInk(p, g, x, y, R, A(kInk));
}

// the label on a controller button, by kind (1 original Xbox, 2 Xbox, 3 PlayStation, 4 Nintendo); null for a shape.
// The round buttons' look has no Steam Deck of its own: it draws an Xbox pad's.
const char* PadText(int b, int style) {
    if (style == 5) style = 2;
    static const char* const kText[5][16] = {
        {},
        {"A", "B", "X", "Y", "", "", "L", "R", "START", "BACK", "L", "R", "", "", "", ""},
        {"A", "B", "X", "Y", "RB", "LB", "LT", "RT", "", "", "LS", "RS", "", "", "", ""},
        {"", "", "", "", "R1", "L1", "L2", "R2", "OPTIONS", "CREATE", "L3", "R3", "", "", "", ""},
        {"B", "A", "Y", "X", "R", "L", "ZL", "ZR", "+", "-", "LS", "RS", "", "", "", ""},
    };
    if (style < 1 || style > 4 || b < 0 || b >= 16) return "";
    return kText[style][b];
}

// one controller button centred on (x, y), inside radius R; a sets how opaque. breakdown-recomp patch (j, 2026-12-09):
// Kenney's for every kind but the original Xbox; else (and with no Kenney font in the overlay) the round buttons below
void DrawPad(Painter& p, float x, float y, float R, int b, int style, float a = 1) {
    auto A = [&](Rgba c) { return Rgba{c.r, c.g, c.b, c.a * a}; };
    if (style >= 2 && style <= 5 && b >= kStickWays && b < kStickWays + 12) {  // a stick pushed one way
        int stick = b < kStickWays + 6 ? kLeftStick : kRightStick;
        std::string name = std::string(kPadIcons[style][stick]) + kWaySuffix[(b - kStickWays) % 6];
        if (DrawKenney(p, kPadSets[style], name.c_str(), x, y, R, a)) return;
        b = stick;
    }
    if (b >= kStickWays) b = b < kStickWays + 6 ? kLeftStick : kRightStick;
    if (style >= 2 && style <= 5 && b >= 0 && b <= kRightStick) {
        if (DrawKenney(p, kPadSets[style], kPadIcons[style][b], x, y, R, a)) return;
        if (b == kNoButton && p.HasIcons(kPadSets[style])) {  // nothing bound: a blank white button
            float r = R * kIconFill, off = std::max(1.0f, R * 0.07f);
            p.Circle(x + off, y + off, r, A(kIconShade));
            p.Circle(x, y, r, A(kIconInk));
            p.Circle(x, y, r * 0.62f, A(kIconBack));
            return;
        }
    }
    if (style == 5) style = 2;
    const Rgba edge = A(Grey(12)), ink = A(Grey(250)), shade = A(Grey(0, 0.8f)), dim = A(Grey(140));
    auto words = [&](const char* s, float em, float width) {
        float off = std::max(1.0f, em / 14);
        p.Words(s, x + off, y + off, em, width, shade);
        p.Words(s, x, y, em, width, ink);
    };
    // a dark round button with a grey face (PlayStation and Nintendo faces, stick clicks)
    auto dark_disc = [&] {
        p.Circle(x, y, R, edge);
        p.Gradient(x, y, R * 0.86f, A(Grey(84)), A(Grey(26)));
        p.Ring(x, y, R * 0.86f, std::max(1.0f, R * 0.05f), A(Grey(150)));
    };
    if (b >= 16) {  // nothing bound: a blank grey button; a stick: L or R on it
        dark_disc();
        if (b > kNoButton) words(b == kLeftStick ? "L" : "R", R * 0.8f, R * 1.2f);
        return;
    }
    if (b <= 3) {  // A B X Y
        if (style == 3) {
            dark_disc();
            const Rgba cols[4] = {A(Rgb(130, 180, 240)), A(Rgb(240, 100, 100)), A(Rgb(230, 150, 210)), A(Rgb(90, 210, 180))};
            float t = R * 0.12f, k = R * 0.36f;
            if (b == 0) {
                p.Line(x - k, y - k, x + k, y + k, t, cols[0]);
                p.Line(x - k, y + k, x + k, y - k, t, cols[0]);
            } else if (b == 1) {
                p.Ring(x, y, R * 0.4f, t, cols[1]);
            } else if (b == 2) {
                p.RectLine(x - k, y - k, x + k, y + k, R * 0.04f, t, cols[2]);
            } else {
                float ty = y - R * 0.42f, by = y + R * 0.3f, hx = R * 0.44f;
                p.Line(x, ty, x - hx, by, t, cols[3]);
                p.Line(x - hx, by, x + hx, by, t, cols[3]);
                p.Line(x + hx, by, x, ty, t, cols[3]);
            }
            return;
        }
        if (style == 4) {
            dark_disc();
            words(PadText(b, style), R * 0.9f, R * 1.3f);
            return;
        }
        // Xbox: the glossy coloured buttons, a white letter
        const Rgba tops[4] = {Rgb(120, 205, 95), Rgb(240, 90, 80), Rgb(90, 150, 245), Rgb(250, 215, 80)};
        const Rgba bottoms[4] = {Rgb(25, 115, 30), Rgb(150, 20, 20), Rgb(20, 60, 165), Rgb(185, 140, 10)};
        p.Circle(x, y, R, edge);
        p.Gradient(x, y, R * 0.86f, A(tops[b]), A(bottoms[b]));
        p.Ring(x, y, R * 0.86f, std::max(1.0f, R * 0.05f), A(Grey(255, 0.35f)));
        words(PadText(b, style), R * 0.9f, R * 1.3f);
        return;
    }
    if (b == 4 || b == 5) {
        if (style == 1) {  // the original's Black and White: plain glossy discs
            p.Circle(x, y, R, edge);
            if (b == 4) p.Gradient(x, y, R * 0.86f, A(Grey(80)), A(Grey(4)));
            else p.Gradient(x, y, R * 0.86f, A(Grey(255)), A(Grey(170)));
            p.Ring(x, y, R * 0.86f, std::max(1.0f, R * 0.05f), A(Grey(b == 4 ? 150 : 255, 0.6f)));
            return;
        }
        // a bumper: a wide rounded bar
        float w = R * 0.96f, h = R * 0.58f;
        p.Rect(x - w, y - h, x + w, y + h, h * 0.7f, edge);
        p.Rect(x - w + R * 0.08f, y - h + R * 0.08f, x + w - R * 0.08f, y + h - R * 0.08f, h * 0.6f, A(Grey(70)));
        p.RectLine(x - w + R * 0.08f, y - h + R * 0.08f, x + w - R * 0.08f, y + h - R * 0.08f, h * 0.6f,
                   std::max(1.0f, R * 0.04f), dim);
        words(PadText(b, style), R * 0.6f, w * 1.6f);
        return;
    }
    if (b == 6 || b == 7) {  // a trigger: a tall rounded bar, rounder at the top
        float w = R * 0.74f, h = R * 0.96f;
        p.Rect(x - w, y - h, x + w, y + h, w * 0.6f, edge);
        p.Rect(x - w + R * 0.08f, y - h + R * 0.08f, x + w - R * 0.08f, y + h - R * 0.08f, w * 0.5f, A(Grey(70)));
        p.RectLine(x - w + R * 0.08f, y - h + R * 0.08f, x + w - R * 0.08f, y + h - R * 0.08f, w * 0.5f,
                   std::max(1.0f, R * 0.04f), dim);
        words(PadText(b, style), R * 0.7f, w * 1.7f);
        return;
    }
    if (b == 8 || b == 9) {  // Start and Back: a small pill, or a round button on a Nintendo pad
        if (style == 4) {
            dark_disc();
            float k = R * 0.36f, t = R * 0.13f;
            p.Line(x - k, y, x + k, y, t, ink);
            if (b == 8) p.Line(x, y - k, x, y + k, t, ink);
            return;
        }
        float w = R * 0.98f, h = R * 0.56f;
        p.Rect(x - w, y - h, x + w, y + h, h, edge);
        p.Rect(x - w + R * 0.08f, y - h + R * 0.08f, x + w - R * 0.08f, y + h - R * 0.08f, h, A(Grey(70)));
        if (style == 2) {  // Menu: three lines; View: two overlapping squares
            float t = std::max(1.0f, R * 0.07f), k = R * 0.24f;
            if (b == 8) {
                for (float dy : {-k * 0.75f, 0.0f, k * 0.75f}) p.Line(x - k, y + dy, x + k, y + dy, t, ink);
            } else {
                float s = R * 0.17f, o = R * 0.07f;
                p.RectLine(x - s - o, y - s - o, x + s - o, y + s - o, R * 0.03f, t, ink);
                p.RectLine(x - s + o, y - s + o, x + s + o, y + s + o, R * 0.03f, t, ink);
            }
            return;
        }
        words(PadText(b, style), R * 0.5f, w * 1.7f);
        return;
    }
    if (b == 10 || b == 11) {  // a stick pressed in
        dark_disc();
        p.Ring(x, y, R * 0.6f, std::max(1.0f, R * 0.05f), dim);
        words(PadText(b, style), R * 0.55f, R * 1.0f);
        return;
    }
    // the d-pad, the pressed way white
    p.Circle(x, y, R, edge);
    float arm = R * 0.7f, half = R * 0.22f;
    const Rgba grey = A(Grey(78));
    p.Rect(x - arm, y - half, x + arm, y + half, R * 0.06f, grey);
    p.Rect(x - half, y - arm, x + half, y + arm, R * 0.06f, grey);
    switch (b) {
        case 12: p.Rect(x - half, y - arm, x + half, y - half * 0.6f, R * 0.06f, ink); break;
        case 13: p.Rect(x - half, y + half * 0.6f, x + half, y + arm, R * 0.06f, ink); break;
        case 14: p.Rect(x - arm, y - half, x - half * 0.6f, y + half, R * 0.06f, ink); break;
        default: p.Rect(x + half * 0.6f, y - half, x + arm, y + half, R * 0.06f, ink); break;
    }
}

// one icon on the canvas at (cx, cy), radius rad (canvas pixels)
void DrawGlyph(Canvas& c, const Glyph& g, float cx, float cy, float rad) {
    CanvasPainter p(c);
    if (g.kind == Glyph::kPad) DrawPad(p, cx, cy, rad, g.button, g.style);
    else DrawCap(p, g, cx, cy, rad);
}

// white ink only, on a transparent ground (the atlases' L and R letters' cells): a key cap's content for radius R;
// breakdown-recomp patch (j, 2026-12-09): Kenney's icon where the pack has one
void Ink(Canvas& c, const Glyph& g, float cx, float cy, float R) {
    CanvasPainter p(c);
    if (!g.icon.empty() && DrawKenney(p, kenney::kKeys, g.icon.c_str(), cx, cy, R)) return;
    float off = std::max(1.0f, R * 0.05f);
    DrawCapInk(p, g, cx + off, cy + off, R, kShade);
    DrawCapInk(p, g, cx, cy, R, kInk);
}

// level 0 from the canvas, then mip levels down to the size given
void Finish(const Canvas& c, uint32_t down_to, gpu::texturedumper::Image& out) {
    out = {};
    out.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    out.width = uint32_t(c.w);
    out.height = uint32_t(c.h);
    gpu::texturedumper::Level level;
    level.pitch = out.width * 4;
    level.px.resize(size_t(c.w) * c.h * 4);
    for (int y = 0; y < c.h; y++)
        for (int x = 0; x < c.w; x++) c.Bgra(x, y, &level.px[(size_t(y) * c.w + x) * 4]);
    out.levels.push_back(std::move(level));
    uint32_t w = out.width, h = out.height;
    while (w > down_to && h > 1) {
        const gpu::texturedumper::Level& big = out.levels.back();
        gpu::texturedumper::Level small;
        uint32_t sw = w / 2, sh = h / 2;
        small.pitch = sw * 4;
        small.px.resize(size_t(sw) * sh * 4);
        for (uint32_t y = 0; y < sh; y++)
            for (uint32_t x = 0; x < sw; x++)
                for (int k = 0; k < 4; k++) {
                    auto at = [&](uint32_t xx, uint32_t yy) { return uint32_t(big.px[(size_t(yy) * w + xx) * 4 + k]); };
                    small.px[(size_t(y) * sw + x) * 4 + k] =
                        uint8_t((at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1)) / 4);
                }
        out.levels.push_back(std::move(small));
        w = sw, h = sh;
    }
}

// the 64x32 icon texture's replacement: A then B where the game shows them, at 8 times the size, with mip levels
// down to 64x32
bool Make(const Glyph& a, const Glyph& b, const Layout& at, gpu::texturedumper::Image& out) {
    Canvas c(64 * kScale, 32 * kScale);
    float cy = at.cy * kScale, rad = at.r * kScale;
    DrawGlyph(c, a, at.ax * kScale, cy, rad);
    DrawGlyph(c, b, at.bx * kScale, cy, rad);
    Finish(c, 64, out);
    return true;
}

// breakdown-recomp patch (j, 2026-11-11: the gamepad buttons still showed in play). The in-play prompts draw their
// buttons from two P8 atlases (found with the test option dump_all_textures from j's 7F save): one of 128x64 with the
// left and right sticks, the triggers, then A, B, Black and Y; one of 64x128 with A, Y, B and X above the d-pad arrows
// and the "RL" mark. Each named control's cell gets the same grey key cap as the menus' A and B, the rest of the atlas
// stays the console's (patched over its own decoded image, texturedumper::ProvidePatch). The atlases are P8, so they
// are named by their bytes alone: the palette they are drawn with is not known until a prompt shows.
constexpr uint64_t kStickTriggerIcons = 0xdb6592833413ac1cull;  // 128x64
constexpr uint64_t kFaceButtonIcons = 0x1be93e6ca461420bull;    // 64x128
// breakdown-recomp patch (j's 2026-11-12 play test: the in-play prompts still showed pad pieces). Most in-play prompts
// are put together from pieces (j's F3 captures 195750, 200230, 200307, 195836, 195849): from a third P8 atlas of 64x128
// the stick's base (0..43, 19..52) and top (0..33, 0..19), the trigger (0..22, 52..77), White (0..29, 96..126) and
// Black (32..64, 96..128); from the 64x128 face atlas the trigger's outline (23..64, 82..111), the arrows and "+", and
// the letters "R" (0..10, 101..112) and "L" (13..23, 101..112) laid over a stick or a trigger. The letter is what tells
// left from right, and the same letter serves a stick and a trigger, so the letters carry the meaning: R a mouse
// (looking, and the right trigger's left click), L the movement keys (the left stick; the left trigger, right click
// by default, then reads as movement too); the stick's base and the trigger become a plain key cap under them, the
// stick's top and the trigger's outline go, and Black and White show their keys.
// With a controller (issue #4) only the cells of A, B, X, Y, Black and White change, to the button bound to each; the
// sticks and triggers are told apart over the picture instead (DrawPromptCaps).
constexpr uint64_t kPieceIcons = 0x7e39b494ab980b35ull;  // 64x128
// kOverCap: a key cap over the console's texels round it (a button printed on a bar, as the gallery's and the music
// player's "A SELECT B BACK"), the rest replace their cell whole
enum CellMode { kKeyCap, kBlankCap, kClear, kInkMouse, kInkMove, kOverCap };
struct Cell {
    int x0, y0, x1, y1;  // texels, inclusive
    int control;         // keyboard_pad.cpp's: 0 A, 1 B, 2 X, 3 Y, 4 Black, 5 White, 6 LT, 7 RT, 10 L3, 11 R3
    CellMode mode = kKeyCap;
    float cap_y = 0, cap_r = 0;  // a cap centred elsewhere in the cell (texels; 0: the cell's middle)
};
constexpr Cell kStickTriggerCells[] = {{0, 0, 26, 26, 10}, {28, 0, 54, 26, 11}, {57, 1, 82, 25, 6},  {85, 1, 110, 25, 7},
                                       {0, 29, 25, 54, 0}, {28, 29, 53, 54, 1}, {57, 29, 82, 54, 4}, {84, 29, 109, 54, 3}};
constexpr Cell kFaceButtonCells[] = {{0, 0, 29, 29, 0},   {31, 0, 60, 29, 3},   {0, 31, 29, 60, 1},
                                     {31, 31, 60, 60, 2}, {23, 81, 63, 111, 0, kClear},
                                     {0, 101, 10, 112, 7, kInkMouse}, {12, 101, 23, 112, 0, kInkMove}};
// breakdown-recomp patch (j, 2026-11-17: "key cap icons don't sit well in the black circle"): the game lays the stick's
// letter (W, or the mouse) on the base's lower part, measured in j's marks 113553 and 113639 at texel row 44.9 of the
// base (19..51), centred across it; a cap filling the base left the letter on its bottom rim. The cap is drawn round
// that point now, as large as the base's bottom edge allows, and the letters are drawn smaller to sit inside it.
// breakdown-recomp patch (j, 2026-11-29: "some combo's have a + so make sure it's right"): the small mark at 48..57,
// 16..27 (drawn as the piece 43,0 21x31) is the console's own separator between the steps of a combo (the training's
// R R L at 289 and 353, j's capture 095615; RT then LT in 182912), not part of a stick: it was cleared, so combos
// showed their key caps with nothing between them. It is left as the console draws it now (the "+" of keys pressed
// together is on the face atlas and always stayed).
// breakdown-recomp patch (j's v0.8.2 play test: "Down the bottom it has gamepad icons even though no gamepad is
// connected"). Extras' GALLERY and MUSIC PLAYER print their "A SELECT B BACK" on their own textures (dump_textures in
// the gallery and the music player): the gallery's title and bar, 256x64 DXT5, A at 33.5,40 and B at 151,40 (radius
// about 8); the music player's whole panel, 512x512 DXT5, A at 279,264 and B at 369,264 (radius 7). Their A and B get
// the menus' caps, over the bar.
constexpr uint64_t kGalleryBar = 0x2ee1c3562940a668ull;   // 256x64
constexpr uint64_t kMusicPlayer = 0x3997195ca5f46b5eull;  // 512x512
constexpr Cell kGalleryBarCells[] = {{24, 30, 43, 49, 0, kOverCap}, {141, 30, 160, 49, 1, kOverCap}};
constexpr Cell kMusicPlayerCells[] = {{270, 255, 287, 272, 0, kOverCap}, {360, 255, 377, 272, 1, kOverCap}};
constexpr Cell kPieceCells[] = {{0, 0, 33, 18, 0, kClear},   {0, 19, 43, 51, 0, kBlankCap, 44.9f, 6.8f},
                                {0, 52, 22, 77, 0, kBlankCap}, {0, 96, 30, 127, 5}, {32, 96, 63, 127, 4}};

// the movement label: the forward key alone ("W" for the defaults). breakdown-recomp patch (j's 2026-11-13 play test:
// "this should just say W not wasd? its tiny"): the letter's piece is 11x12 texels, so four keys came out unreadable;
// the game's arrows round the stick already say which way, and its first prompt is the walk forward one.
std::string MoveKeys() {
    std::string k = PromptBinding(16);  // forward
    return k.empty() ? std::string("Move") : k;
}

// base (BGRA8, level 0) at 8 times its size, each cell with a bound key drawn as a key cap (pad: with the controller's
// button where it differs from the console's), then mip levels down to base's own size
bool PatchAtlas(const gpu::texturedumper::Image& base, const Cell* cells, size_t n, bool pad, int style,
                gpu::texturedumper::Image& out) {
    const uint32_t bw = base.width, bh = base.height;
    if (base.levels.empty() || bw > 512 || bh > 512) return false;
    // breakdown-recomp patch (j's v0.8.2 play test): the music player's 512x512 texture at 4 times its size (a 2048
    // square, already finer than the screen shows it), not 8
    const int kScale = bw > 256 || bh > 256 ? 4 : breakdown::kScale;
    const int cw = int(bw) * kScale, ch = int(bh) * kScale;
    Canvas c(cw, ch);
    std::vector<int> drawn;  // texel rectangles (x0, y0, x1, y1) the drawing replaces
    const gpu::texturedumper::Level& src = base.levels[0];
    auto texel = [&](int x, int y, int k) {
        x = std::clamp(x, 0, int(bw) - 1), y = std::clamp(y, 0, int(bh) - 1);
        return float(src.px[size_t(y) * src.pitch + size_t(x) * 4 + k]);
    };
    // the console's texels at (x, y) of the canvas, filtered as the game's linear sampling would show them (BGRA)
    auto filtered = [&](int x, int y, float v[4]) {
        float fx = (x + 0.5f) / kScale - 0.5f, fy = (y + 0.5f) / kScale - 0.5f;
        int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
        float tx = fx - float(x0), ty = fy - float(y0);
        for (int k = 0; k < 4; k++)
            v[k] = (texel(x0, y0, k) * (1 - tx) + texel(x0 + 1, y0, k) * tx) * (1 - ty) +
                   (texel(x0, y0 + 1, k) * (1 - tx) + texel(x0 + 1, y0 + 1, k) * tx) * ty;
    };
    for (size_t i = 0; i < n; i++) {
        const Cell& cell = cells[i];
        if (cell.mode == kOverCap && (!pad || PadIconFor(cell.control, style) >= 0)) {
            // the cell's console texels first (premultiplied, as the canvas keeps them), the cap over them
            for (int y = cell.y0 * kScale; y < (cell.y1 + 1) * kScale; y++)
                for (int x = cell.x0 * kScale; x < (cell.x1 + 1) * kScale; x++) {
                    float v[4];
                    filtered(x, y, v);
                    float a = v[3] / 255, *q = &c.px[(size_t(y) * cw + x) * 4];
                    q[0] = v[2] / 255 * a, q[1] = v[1] / 255 * a, q[2] = v[0] / 255 * a, q[3] = a;
                }
        }
        float cx = (cell.x0 + cell.x1 + 1) * kScale / 2.0f, cy = (cell.y0 + cell.y1 + 1) * kScale / 2.0f;
        float rad = std::min(cell.x1 - cell.x0 + 1, cell.y1 - cell.y0 + 1) * kScale / 2.0f - kScale / 2.0f;
        if (cell.cap_r > 0) cy = cell.cap_y * kScale, rad = cell.cap_r * kScale;
        if (pad) {
            if (cell.mode != kKeyCap && cell.mode != kOverCap) continue;
            int b = PadIconFor(cell.control, style);
            if (b < 0) continue;
            DrawGlyph(c, PadGlyph(b, style), cx, cy, rad);
        } else {
            switch (cell.mode) {
                case kKeyCap:  // an unbound control shows a blank cap, not the console's button
                case kOverCap:
                    DrawGlyph(c, GlyphFor(AtlasBinding(cell.control)), cx, cy, rad);
                    break;
                case kBlankCap: DrawGlyph(c, Glyph{}, cx, cy, rad); break;
                case kClear: break;  // drawn as nothing: transparent
                case kInkMouse: {
                    std::string bound = AtlasBinding(cell.control);
                    Glyph g = GlyphFor(bound.empty() ? std::string("Mouse1") : bound);
                    if (g.kind != Glyph::kMouse) g = GlyphFor("Mouse1");
                    Ink(c, g, cx, cy, (rad + kScale / 2.0f) * 0.95f);
                    break;
                }
                case kInkMove: {
                    Ink(c, GlyphFor(MoveKeys()), cx, cy, (rad + kScale / 2.0f) * 0.95f);
                    break;
                }
            }
        }
        drawn.insert(drawn.end(), {cell.x0, cell.y0, cell.x1 + 1, cell.y1 + 1});
    }
    if (drawn.empty()) return false;
    gpu::texturedumper::Image img;
    Finish(c, uint32_t(cw), img);  // level 0 only; the console's texels go in below
    std::vector<uint8_t>& px = img.levels[0].px;
    for (int y = 0; y < ch; y++)
        for (int x = 0; x < cw; x++) {
            bool cap = false;
            for (size_t r = 0; r < drawn.size(); r += 4)
                if (x / kScale >= drawn[r] && x / kScale < drawn[r + 2] && y / kScale >= drawn[r + 1] &&
                    y / kScale < drawn[r + 3])
                    cap = true;
            if (cap) continue;
            // the console's texels, filtered as the game's linear sampling would show them
            uint8_t* p = &px[(size_t(y) * cw + x) * 4];
            float v[4];
            filtered(x, y, v);
            for (int k = 0; k < 4; k++) p[k] = uint8_t(std::clamp(v[k] + 0.5f, 0.0f, 255.0f));
        }
    // mip levels down to the console texture's own size
    out = std::move(img);
    uint32_t w = out.width, h = out.height;
    while (w > bw) {
        const gpu::texturedumper::Level& big = out.levels.back();
        gpu::texturedumper::Level small;
        uint32_t sw = w / 2, sh = h / 2;
        small.pitch = sw * 4;
        small.px.resize(size_t(sw) * sh * 4);
        for (uint32_t y = 0; y < sh; y++)
            for (uint32_t x = 0; x < sw; x++)
                for (int k = 0; k < 4; k++) {
                    auto at = [&](uint32_t xx, uint32_t yy) { return uint32_t(big.px[(size_t(yy) * w + xx) * 4 + k]); };
                    small.px[(size_t(y) * sw + x) * 4 + k] =
                        uint8_t((at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1)) / 4);
                }
        out.levels.push_back(std::move(small));
        w = sw, h = sh;
    }
    return true;
}

// the in-play atlases' patches, made from the bindings when a prompt is next keyed; with a controller only those whose
// cells change (the rest are withdrawn, the console's)
void ProvideInPlay(bool pad, int style) {
    struct Atlas {
        uint64_t key;
        const Cell* cells;
        size_t n;
    };
    const Atlas atlases[] = {{kStickTriggerIcons, kStickTriggerCells, std::size(kStickTriggerCells)},
                             {kFaceButtonIcons, kFaceButtonCells, std::size(kFaceButtonCells)},
                             {kPieceIcons, kPieceCells, std::size(kPieceCells)},
                             {kGalleryBar, kGalleryBarCells, std::size(kGalleryBarCells)},
                             {kMusicPlayer, kMusicPlayerCells, std::size(kMusicPlayerCells)}};
    for (const Atlas& a : atlases) {
        bool any = !pad;
        for (size_t i = 0; i < a.n && !any; i++)
            any = (a.cells[i].mode == kKeyCap || a.cells[i].mode == kOverCap) && PadIconFor(a.cells[i].control, style) >= 0;
        if (!any) {
            gpu::texturedumper::Withdraw(a.key);
            continue;
        }
        gpu::texturedumper::ProvidePatch(a.key, [a, pad, style](const gpu::texturedumper::Image& base, gpu::texturedumper::Image& out) {
            return PatchAtlas(base, a.cells, a.n, pad, style, out);
        });
    }
}

void WithdrawAll() {
    for (uint64_t k : {kFrontEndIcons, kPauseIcons, kStickTriggerIcons, kFaceButtonIcons, kPieceIcons, kGalleryBar, kMusicPlayer})
        gpu::texturedumper::Withdraw(k);
}

#endif

}  // namespace

// pad polling (menu_mouse.cpp, before the keyboard joins in), at most every quarter second: the icons follow the device
// in use (keyboard_pad.cpp's PromptsForKeyboard) and the bindings. Keys and the mouse: key caps everywhere. A
// controller: the console's icons, but for a remapped button or another kind of controller (PlayStation, Nintendo, or
// an Xbox pad's LB and RB for Black and White), which are drawn.
void PromptPad(int port, bool connected) {
    (void)port;
    (void)connected;
#ifdef BREAKDOWN_APP
    using Clock = std::chrono::steady_clock;
    static std::mutex lock;
    static Clock::time_point next;
    static std::string applied = "-";
    std::unique_lock l(lock, std::try_to_lock);
    if (!l.owns_lock()) return;
    Clock::time_point now = Clock::now();
    if (now < next) return;
    next = now + std::chrono::milliseconds(250);
    // a test run draws the console's, unless its file asks for the keyboard's (prompt_icons 1, to look at them) or the
    // controller's as bound (prompt_icons 2, with controller_bindings and controller_icons)
    static const std::string test = app::Testing() ? app::TestOption("prompt_icons") : std::string();
    if (app::Testing() && test != "1" && test != "2") return;
    bool keys = app::Testing() ? test == "1" : PromptsForKeyboard();
    int style = ControllerIconStyle();
    std::string want;
    int mode = 0;
    if (keys) {
        mode = 1;
        want = "keys|" + PromptBinding(0) + "|" + PromptBinding(1) + "|";
        // every control an in-play prompt shows: a change of any binding draws the key caps again
        for (int c : {0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 16, 17, 18, 19}) want += AtlasBinding(c) + "|";
    } else {
        want = "pad|" + std::to_string(style) + "|";
        for (int c = 0; c < 16; c++) {
            int b = PadIconFor(c, style);
            want += std::to_string(b) + ",";
            if (b >= 0) mode = 2;
        }
        if (mode == 0) want = "console";
    }
    if (want == applied) return;
    applied = want;
    g_style = style;
    g_mode = mode;
    if (mode == 0) {
        WithdrawAll();
        LOGR("prompts: controller icons (the console's)");
        return;
    }
    ProvideInPlay(mode == 2, style);
    Glyph a, b;
    if (mode == 1) {
        a = GlyphFor(PromptBinding(0)), b = GlyphFor(PromptBinding(1));
    } else {
        int pa = PadIconFor(0, style), pb = PadIconFor(1, style);
        if (pa < 0 && pb < 0) {  // the menus' A and B are the console's own
            gpu::texturedumper::Withdraw(kFrontEndIcons);
            gpu::texturedumper::Withdraw(kPauseIcons);
            LOGR("prompts: controller icons, kind %d, bindings %s", style, want.c_str());
            return;
        }
        // one drawn means both drawn: the console's half cannot be kept in a whole new texture
        a = PadGlyph(pa < 0 ? 0 : pa, style), b = PadGlyph(pb < 0 ? 1 : pb, style);
    }
    gpu::texturedumper::Image front, pause;
    Make(a, b, kFrontEndLayout, front);
    Make(a, b, kPauseLayout, pause);
    gpu::texturedumper::Provide(kFrontEndIcons, std::move(front));
    gpu::texturedumper::Provide(kPauseIcons, std::move(pause));
    if (mode == 1) LOGR("prompts: keyboard and mouse icons (select %s, back %s)", PromptBinding(0).c_str(), PromptBinding(1).c_str());
    else LOGR("prompts: controller icons, kind %d, bindings %s", style, want.c_str());
#endif
}

// breakdown-recomp patch (j, 2026-11-17: "the key cap icons still look very odd ... one even said W when it should
// have said Shift ... I'd like all the icons to be large and the same size, E before going on the ladder is the
// perfect size"). The in-play prompts are 2D display groups from romdata/common/d2d.bin, 'TEXT' sprites in 640 x 448
// frame pixels on two atlases (the pieces, the face buttons): a stick (base 0,19 43x33 and top 0,0 33x19) or a
// trigger (0,52 22x25 with its outline 23,82 41x29 on the face atlas), and the letter L (13,101) or R (0,101) that
// tells left from right, the stick's four arrows when it is pushed. One letter stands for three controls, so a key
// cap on it can only be right for one of them: L is moving, the left trigger (left punch, right click by default) and
// the left stick's click (guard, Shift); R looking, the right trigger (right punch and firing, left click) and the
// right stick's click (crouch, C). Each such group is read here as it is drawn (the 2D manager's callback, in
// widescreen.cpp), its pieces are drawn at no size for that draw, and a key cap the size of a face button (radius
// 15.5 frame pixels, like the ladder's E) with the bound key is drawn over the picture at the stick's or trigger's
// place by the overlay (DrawPromptCaps), sharp at any resolution. The arrows stay round a pushed stick.
// breakdown-recomp patch (GitHub issue #4): with a controller, a trigger or a stick's click whose button is remapped,
// or of another kind of controller (PlayStation, Nintendo, an Xbox pad's own names), is drawn over the same way as
// that button; the rest stays the console's (a stick's movement cannot be remapped).
namespace {

struct Cap {
    float cx, cy, r;  // frame pixels (640 x 480, the 2D frame's 448 lines from row 16)
    float alpha;
    int control;      // PromptBinding's, or -1 moving and -2 looking, or kOwnA
    int pad = -1;     // a controller button to draw instead of a key (PadIconFor), -1 a key
    int way = -1;     // a stick's: which way the game's lit arrow points (kWaySuffix), -1 none or any
    int style = 2;    // its kind of controller
};
std::mutex g_caps_lock;
std::vector<Cap> g_caps;
int64_t g_caps_ms = 0;
struct Hidden {
    uint32_t addr, bits;
};
std::vector<Hidden> g_hidden;

int64_t CapsNowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

float F32(uint32_t a) { return std::bit_cast<float>(kernel::R32(a)); }

}  // namespace

// the 2D manager's draw of one display (widescreen.cpp's hook, before the draw): read its prompt groups
void PromptGroupsBegin(uint32_t display) {
#ifdef BREAKDOWN_APP
    const int mode = g_mode.load(), style = g_style.load();
    if (mode == 0) return;
    std::vector<Cap> caps;
    uint32_t n = 0;
    for (uint32_t g = kernel::R32(display + 0x38); g && n < 1024; g = kernel::R32(g + 0x10), n++) {
        if (!kernel::R32(g + 0x40)) continue;
        uint32_t base = 0, trigger = 0, outline = 0, top = 0, letter = 0, face_a = 0, arrow[4] = {};
        int side = 0, arrows = 0, lit = 0;  // lit: the arrows drawn white (bit 0 up, 1 down, 2 left, 3 right)
        float ax = 0, ay = 0;
        uint32_t end = kernel::R32(g + 0x0C), k = 0;
        for (uint32_t e = kernel::R32(g + 0x08); e && e < end && k < 256; k++) {
            uint32_t tag = kernel::R32(e), p = e + 4;
            if (tag == 0x54455854 && (kernel::R32(p + 0x44) >> 24) == 0x30) {  // 'TEXT' on a 2D atlas
                float u = F32(p + 0x10), v = F32(p + 0x14), w = F32(p + 0x18), h = F32(p + 0x1C);
                if (u == 0 && v == 19 && w == 43 && h == 33) base = p;
                else if (u == 0 && v == 0 && w == 33 && h == 19) top = p;
                else if (u == 0 && v == 52 && w == 22 && h == 25) trigger = p;
                else if (u == 23 && v == 82 && w == 41 && h == 29) outline = p;
                else if (u == 13 && v == 101 && w == 10 && h == 11) letter = p, side = -1;
                else if (u == 0 && v == 101 && w == 10 && h == 11) letter = p, side = 1;
                else if (u == 0 && v == 0 && w == 31 && h == 31 && kernel::R32(p + 0x44) == 0x30000017) face_a = p;
                else if ((u == 0 && (v == 62 || v == 72) && w == 23 && h == 10) ||
                         ((u == 23 || u == 33) && v == 62 && w == 10 && h == 15)) {
                    if (arrows < 4) arrow[arrows] = p;
                    arrows++;
                    // j, 2026-12-09: a stick prompt draws all four arrows, grey (0.36), the way to push white (and
                    // blinking): up 0,62, down 0,72, left 23,62, right 33,62 (the opening's walk prompt: up)
                    if (F32(p + 0x30) > 0.6f) lit |= 1 << (v == 72 ? 1 : u == 23 ? 2 : u == 33 ? 3 : 0);
                    ax += F32(p) + w * std::abs(F32(p + 0x20)) / 2;
                    ay += F32(p + 4) + h * std::abs(F32(p + 0x24)) / 2;
                }
            }
            e += 4 + (tag == 0x54455854 ? 0x50 : tag == 0x47544558 ? 0x80 : tag == 0x42524452 ? 0x30 : 0);
        }
        // breakdown-recomp patch (j, 2026-11-29, the shooting range's targets: the lock-on prompt, A, "should of been
        // right click"): what answers A changes with the moment (the aim key with a weapon out and nothing locked, A's
        // own key otherwise; InPlayBinding), so A is drawn as a key cap over the picture like the triggers, which
        // follows at once; the face atlas's A cell stays for prompts drawn elsewhere. With a controller A is the
        // atlas's cell (the button bound to A), as the game draws it.
        if (face_a && mode == 1) {
            Cap c{};
            float sx = std::abs(F32(face_a + 0x20)), sy = std::abs(F32(face_a + 0x24));
            c.cx = F32(face_a) + 31 * sx / 2;
            c.cy = F32(face_a + 4) + 31 * sy / 2 + 16;
            c.r = 15.5f * sx;
            c.alpha = std::clamp(F32(face_a + 0x3C), 0.0f, 1.0f);
            // j, 2026-11-29 (marks 105929, 105931: "when i press it the other icon of just the mouse briefly shows
            // up"): the right click locks at once, and the game takes about half a second to change its prompt to the
            // fire one, so the cap went to A's own key (the middle button) meanwhile. Which key a lock-on prompt shows
            // is now settled when it appears and kept while it stays up (a prompt that appears while locked keeps
            // A's own key).
            static int64_t a_seen = 0, a_seen_logged = 0;
            static int a_control = 0;
            int64_t now = CapsNowMs();
            if (now - a_seen > 250) a_control = g_aim_locks_on.load() ? 6 : kOwnA;
            a_seen = now;
            c.control = a_control;
            caps.push_back(c);
            for (uint32_t a : {face_a + 0x20, face_a + 0x24}) {
                g_hidden.push_back({a, kernel::R32(a)});
                kernel::W32(a, 0);
            }
            static int logged_a = 0;
            if (logged_a < 12 && now - a_seen_logged > 1000) {
                logged_a++;
                LOGR("prompts: group %08X's A drawn as a key cap (%s) at %.1f,%.1f", g, CapBinding(c.control).c_str(), c.cx, c.cy);
            }
            a_seen_logged = now;
        }
        if (!letter || (!base && !trigger)) continue;
        Cap c{};
        // breakdown-recomp patch (j's 2026-11-29 training marks 095117, 095615, 102057, 102245; drawn sizes from j's
        // 2026-11-17 captures 182723, 182759, 182912, before the caps hid the pieces). The right trigger is the left one
        // mirrored: its trigger and outline have a negative width scale, which flips the picture only. A sprite still
        // covers x .. x + width * |scale| (the single prompt's outline: x 301.5, drawn centred at 322 either way), so
        // the old cap, sized by the signed scale, had no radius on a right trigger (blank) and a centre 41 pixels off.
        // The cap sits on the outline, the frame the game draws round the trigger (322,335 alone; 292 and 352 in a
        // pair), else on the trigger or the stick's base; it is as opaque as the prompt's most opaque piece.
        c.control = base ? (arrows ? (side < 0 ? -1 : -2) : (side < 0 ? 10 : 11)) : (side < 0 ? 6 : 7);
        if (base && arrows) {
            static const int kWayOf[16] = {-1, 0, 1, 5, 2, -1, -1, -1, 3, -1, -1, -1, 4, -1, -1, -1};
            c.way = kWayOf[lit & 15];
        }
        if (mode == 2) {  // a controller: only a button drawn otherwise than the console's
            c.pad = PadIconFor(c.control, style);
            c.style = style;
            if (c.pad < 0) continue;
            if (c.way >= 0 && (c.pad == kLeftStick || c.pad == kRightStick))
                c.pad = kStickWays + (c.pad == kRightStick ? 6 : 0) + c.way;
        }
        // an icon with its own arrows (Kenney's stick pushed one way; the mouse moved one way) replaces the game's
        const bool own_arrows = c.pad >= kStickWays || (mode == 1 && c.control == -2 && c.way >= 0);
        uint32_t at = base ? base : outline ? outline : trigger;
        float sx = std::abs(F32(at + 0x20)), sy = std::abs(F32(at + 0x24));
        c.cx = F32(at) + F32(at + 0x18) * sx / 2;
        c.cy = F32(at + 4) + F32(at + 0x1C) * sy / 2 + 16;
        const float arrows_cx = arrows ? ax / float(arrows) : 0, arrows_cy = arrows ? ay / float(arrows) + 16 : 0;
        if (base && arrows) c.cx = arrows_cx, c.cy = arrows_cy;
        // j, 2026-11-29 (mark 110236, the Shift prompt: "make sure it's centered on the green glow"): a stick's click
        // (no arrows) is the stick drawn whole, its top above its base; the cap sits in the middle of both (321,333.6
        // there, the glow's centre 320.5,332.5) rather than on the base alone, 6 pixels low. j, 2026-12-09 (the walk
        // prompt: "make sure that the icons are centered ... in their green glow"): a pushed stick too, whose arrows'
        // centre (321.5,321.5) is 12 pixels above its glow; its arrows move down with it (top 297..316 and base 306..339
        // there: 334)
        if (base && top) {
            float y0 = std::min(F32(base + 4), F32(top + 4));
            float y1 = std::max(F32(base + 4) + F32(base + 0x1C) * sy, F32(top + 4) + F32(top + 0x1C) * std::abs(F32(top + 0x24)));
            c.cy = (y0 + y1) / 2 + 16;
        }
        c.r = 15.5f * std::abs(F32((base ? base : trigger) + 0x20));
        float alpha = 0;
        for (uint32_t p : {base, trigger, outline, letter})
            if (p) alpha = std::max(alpha, F32(p + 0x3C));
        c.alpha = std::clamp(alpha, 0.0f, 1.0f);
        caps.push_back(c);
        for (uint32_t p : {base, top, trigger, outline, letter})
            if (p)
                for (uint32_t a : {p + 0x20, p + 0x24}) {
                    g_hidden.push_back({a, kernel::R32(a)});
                    kernel::W32(a, 0);
                }
        // the arrows step out a little round the cap, which is wider than the stick's top they hugged
        for (int i = 0; i < arrows && i < 4; i++) {
            uint32_t q = arrow[i];
            if (own_arrows) {
                for (uint32_t a : {q + 0x20, q + 0x24}) {
                    g_hidden.push_back({a, kernel::R32(a)});
                    kernel::W32(a, 0);
                }
                continue;
            }
            float qx = F32(q) + F32(q + 0x18) * std::abs(F32(q + 0x20)) / 2 - arrows_cx;
            float qy = F32(q + 4) + F32(q + 0x1C) * std::abs(F32(q + 0x24)) / 2 + 16 - arrows_cy;
            float dx = std::abs(qx) > std::abs(qy) ? (qx > 0 ? 6.0f : -6.0f) : 0;
            float dy = dx == 0 ? (qy > 0 ? 6.0f : -6.0f) : 0;
            dx += c.cx - arrows_cx, dy += c.cy - arrows_cy;  // round the cap where it sits
            for (auto [a, d] : {std::pair{q, dx}, std::pair{q + 4, dy}}) {
                g_hidden.push_back({a, kernel::R32(a)});
                kernel::W32(a, std::bit_cast<uint32_t>(F32(a) + d));
            }
        }
        // each new prompt once (group, control, place), the first 60
        static std::vector<uint64_t> logged;
        uint64_t key = uint64_t(g) << 32 ^ uint64_t(uint32_t(c.control + 8)) << 24 ^ uint64_t(uint32_t(c.cx * 2) & 0xFFFFFF);
        if (logged.size() < 60 && std::find(logged.begin(), logged.end(), key) == logged.end()) {
            logged.push_back(key);
            if (c.pad >= 0)
                LOGR("prompts: group %08X drawn as controller button %d (kind %d) for control %d at %.1f,%.1f radius %.1f",
                     g, c.pad, c.style, c.control, c.cx, c.cy, c.r);
            else
                LOGR("prompts: group %08X drawn as a key cap for control %d (%s) at %.1f,%.1f radius %.1f alpha %.2f", g,
                     c.control, c.control < 0 ? "stick" : CapBinding(c.control).c_str(), c.cx, c.cy, c.r, c.alpha);
        }
    }
    // breakdown-recomp patch (j's v0.8.2 play test: "some of the icons need just a little more space between when
    // there is a +"). Caps side by side on one row (two keys pressed together with the console's "+" between them, 60
    // frame pixels apart from centre to centre; a combo's steps 64 apart) step out from the row's middle, 4 pixels each
    // side of every gap: the "+" and the glow stay where the game draws them, the row stays centred on its glow. A cap
    // whose stick arrows were placed round it stays.
    std::vector<size_t> order(caps.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return caps[a].cx < caps[b].cx; });
    std::vector<bool> taken(caps.size(), false);
    for (size_t i = 0; i < order.size(); i++) {
        if (taken[order[i]]) continue;
        std::vector<size_t> row{order[i]};
        for (size_t j = i + 1; j < order.size(); j++) {
            const Cap &last = caps[row.back()], &next = caps[order[j]];
            if (!taken[order[j]] && std::abs(next.cy - last.cy) < 6 && next.cx - last.cx < 80 && next.cx - last.cx > 20)
                row.push_back(order[j]);
        }
        if (row.size() < 2) continue;
        bool fixed = false;
        for (size_t k : row) fixed = fixed || caps[k].way >= 0;
        for (size_t k = 0; k < row.size(); k++) {
            taken[row[k]] = true;
            if (!fixed) caps[row[k]].cx += (float(k) - float(row.size() - 1) / 2) * 8;
        }
    }
    std::lock_guard lock(g_caps_lock);
    if (!caps.empty() || CapsNowMs() - g_caps_ms > 100) g_caps = std::move(caps);
    if (!g_caps.empty()) g_caps_ms = CapsNowMs();
#else
    (void)display;
#endif
}

// after the draw: the pieces' sizes back
void PromptGroupsEnd() {
    while (!g_hidden.empty()) {
        kernel::W32(g_hidden.back().addr, g_hidden.back().bits);
        g_hidden.pop_back();
    }
}

#ifdef BREAKDOWN_APP
namespace {

// breakdown-recomp patch (j, 2026-12-09): Kenney's fonts in the overlay, each with the icons the prompts use
// (LoadPromptIcons); null until loaded
ImFont* g_kenney_fonts[kenney::kSets] = {};
constexpr float kKenneyPx = 160.0f;  // an icon's ink is about half that: sharp to about a 1440p picture

// the controller's buttons over the picture: DrawPad through ImGui's draw list, in screen pixels
struct ImGuiPainter : Painter {
    ImDrawList* dl;
    ImFont* font;
    ImGuiPainter(ImDrawList* list, ImFont* f) : dl(list), font(f) {}
    static ImU32 Col(const Rgba& c) {
        auto b = [](float v) { return int(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); };
        return IM_COL32(b(c.r), b(c.g), b(c.b), b(c.a));
    }
    void Circle(float x, float y, float r, Rgba c) override { dl->AddCircleFilled(ImVec2(x, y), r, Col(c)); }
    void Gradient(float x, float y, float r, Rgba top, Rgba bottom) override {
        int from = dl->VtxBuffer.Size;
        dl->AddCircleFilled(ImVec2(x, y), r, Col(Rgba{1, 1, 1, top.a}));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, from, dl->VtxBuffer.Size, ImVec2(x, y - r), ImVec2(x, y + r),
                                                      Col(top), Col(bottom));
    }
    void Ring(float x, float y, float r, float t, Rgba c) override { dl->AddCircle(ImVec2(x, y), r, Col(c), 0, t); }
    void Rect(float x0, float y0, float x1, float y1, float round, Rgba c, int corners) override {
        ImDrawFlags f = 0;
        if (corners & kTopLeft) f |= ImDrawFlags_RoundCornersTopLeft;
        if (corners & kTopRight) f |= ImDrawFlags_RoundCornersTopRight;
        if (corners & kBottomLeft) f |= ImDrawFlags_RoundCornersBottomLeft;
        if (corners & kBottomRight) f |= ImDrawFlags_RoundCornersBottomRight;
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), Col(c), f ? round : 0.0f, f);
    }
    void Tri(float x0, float y0, float x1, float y1, float x2, float y2, Rgba c) override {
        dl->AddTriangleFilled(ImVec2(x0, y0), ImVec2(x1, y1), ImVec2(x2, y2), Col(c));
    }
    void RectLine(float x0, float y0, float x1, float y1, float round, float t, Rgba c) override {
        dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), Col(c), round, 0, t);
    }
    void Line(float x0, float y0, float x1, float y1, float t, Rgba c) override {
        dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), Col(c), t);
    }
    // the box the text's ink covers at size, from where AddText starts it (x0, y0, x1, y1); false for none
    bool InkBox(const std::string& s, float size, ImVec4& box) const {
        float k = size / font->FontSize, pen = 0;
        box = ImVec4(1e9f, 1e9f, -1e9f, -1e9f);
        for (const char* at = s.c_str(); *at;) {
            unsigned int ch = 0;
            at += ImTextCharFromUtf8(&ch, at, nullptr);
            const ImFontGlyph* g = font->FindGlyph(ImWchar(ch));
            if (!g) continue;
            if (g->Visible) {
                box.x = std::min(box.x, pen + g->X0 * k), box.y = std::min(box.y, g->Y0 * k);
                box.z = std::max(box.z, pen + g->X1 * k), box.w = std::max(box.w, g->Y1 * k);
            }
            pen += g->AdvanceX * k;
        }
        return box.x <= box.z;
    }
    // breakdown-recomp patch (GitHub issue #4): the ink centred, as canvas::Text places it, so a key's mark (a dot,
    // a dash, an accented capital) sits where it does in the menus' icons
    void Words(const std::string& s, float x, float y, float em, float width, Rgba c) override {
        if (s.empty() || !font || font->FontSize <= 0) return;
        float size = em, line = font->CalcTextSizeA(size, 1e9f, 0, s.c_str()).x;
        if (line > width && line > 0) size *= width / line;
        ImVec4 b;
        if (!InkBox(s, size, b)) return;
        dl->AddText(font, size, ImVec2(x - (b.x + b.z) / 2, y - (b.y + b.w) / 2), Col(c), s.c_str());
    }
    float InkSize(const std::string& s, float em) override {
        ImVec4 b;
        if (s.empty() || !font || font->FontSize <= 0 || !InkBox(s, em, b)) return 0;
        return std::max(b.z - b.x, b.w - b.y);
    }
    bool Icon(kenney::Set set, uint32_t code, float x, float y, float w, float h, Rgba c) override {
        ImFont* f = set >= 0 && set < kenney::kSets ? g_kenney_fonts[set] : nullptr;
        const ImFontGlyph* g = f && code <= 0xFFFF ? f->FindGlyphNoFallback(ImWchar(code)) : nullptr;
        if (!g || !g->Visible || g->X1 <= g->X0 || g->Y1 <= g->Y0) return false;
        float k = std::min(w / (g->X1 - g->X0), h / (g->Y1 - g->Y0));
        char utf8[5] = {};
        ImTextCharToUtf8(utf8, code);
        dl->AddText(f, f->FontSize * k, ImVec2(x - (g->X0 + g->X1) / 2 * k, y - (g->Y0 + g->Y1) / 2 * k), Col(c), utf8);
        return true;
    }
    bool HasIcons(kenney::Set set) override { return set >= 0 && set < kenney::kSets && g_kenney_fonts[set]; }
};

}  // namespace

// GameInfo::ui (build_tag.cpp), inside the ImGui frame: the prompts' key caps (or remapped controller buttons) over the
// picture
void DrawPromptCaps() {
    std::vector<Cap> caps;
    {
        std::lock_guard lock(g_caps_lock);
        if (CapsNowMs() - g_caps_ms > 100) return;  // no prompt drawn lately (paused, a menu, a cutscene)
        caps = g_caps;
    }
    if (caps.empty() || app::MenuOpen()) return;
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x, h = io.DisplaySize.y, aspect = app::PictureAspect();
    float pw = aspect > 0 ? std::min(w, h * aspect) : w, ph = aspect > 0 ? pw / aspect : h;
    // with the black bars hidden the shown part of the frame fills the picture: the whole 480 lines are taller
    float crop = app::FrameCrop(), fh = ph / (1 - 2 * crop);
    float mid = std::min(pw, fh * 4 / 3);  // flat draws sit in the 4:3 middle of a wide picture
    float left = (w - mid) / 2, top = (h - ph) / 2 - crop * fh, sx = mid / 640, sy = fh / 480;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = app::KeyCapFont();  // bold, as the menus' icons; else the menu's font
    if (!font) font = ImGui::GetFont();
    for (const Cap& c : caps) {
        if (c.alpha <= 0.01f || c.r <= 0) continue;
        ImVec2 o(left + c.cx * sx, top + c.cy * sy);
        float r = c.r * sy;
        if (c.pad >= 0) {
            ImGuiPainter p(dl, font);
            DrawPad(p, o.x, o.y, r, c.pad, c.style, c.alpha);
            continue;
        }
        // j, 2026-12-09 (the training room's stick prompts): a stick pushed one way shows that way's move key (A for
        // left), and looking the mouse moved that way
        std::string bound = c.control == -2 ? std::string() : c.control != -1 ? CapBinding(c.control)
                            : c.way >= 0 && c.way < 4 ? PromptBinding(16 + c.way) : std::string();
        if (c.control == -1 && bound.empty()) bound = MoveKeys();
        Glyph g = GlyphFor(bound);
        if (c.control == -2) {  // looking: the mouse
            g.kind = Glyph::kMouse, g.button = 0;
            g.icon = c.way == 0 || c.way == 1 || c.way == 5 ? "mouse_vertical"
                     : c.way == 2 || c.way == 3 || c.way == 4 ? "mouse_horizontal" : kMouseIcon;
        }
        ImGuiPainter p(dl, font);
        DrawCap(p, g, o.x, o.y, r, c.alpha);
    }
}

// breakdown-recomp patch (j, 2026-12-09: "Kenney icons everywhere"): F1 > Controls' icon of a key or mouse button
// bound (binding: keyboard_pad.cpp's name), or of a controller button (pad 0 to 15, in the kind of icons style), its
// width w centred on (x, y) in the menu's draw list
void DrawMenuIcon(ImDrawList* dl, const std::string& binding, int pad, int style, float x, float y, float w) {
    ImFont* font = app::KeyCapFont();
    if (!font) font = ImGui::GetFont();
    ImGuiPainter p(dl, font);
    float r = w / (2 * kIconFill);
    if (pad >= 0) DrawPad(p, x, y, r, pad, style);
    else DrawCap(p, GlyphFor(binding), x, y, r);
}

// breakdown-recomp patch (j, 2026-12-09): Kenney's fonts for the overlay, before its fonts load (GameInfo::init), with
// only the icons the prompts use
void LoadPromptIcons() {
    std::vector<uint32_t> codes[kenney::kSets];
    auto add = [&](kenney::Set set, const char* name) {
        if (uint32_t c = name ? kenney::Code(set, name) : 0) codes[set].push_back(c);
        if (uint32_t c = name ? kenney::Code(set, SolidOf(name).c_str()) : 0) codes[set].push_back(c);  // its backing
        if (uint32_t c = name ? kenney::Code(set, DpadNoneOf(name).c_str()) : 0) codes[set].push_back(c);  // d-pad rim
    };
    for (const KeyIcon& k : kKeyIcons) add(kenney::kKeys, k.icon);
    for (const KeyIcon& k : kCharIcons) add(kenney::kKeys, k.icon);
    for (char c = 'a'; c <= 'z'; c++) add(kenney::kKeys, (std::string("keyboard_") + c).c_str());
    for (char c = '0'; c <= '9'; c++) add(kenney::kKeys, (std::string("keyboard_") + c).c_str());
    add(kenney::kKeys, kMouseIcon);
    for (int style = 2; style <= 5; style++)
        for (const char* name : kPadIcons[style]) add(kPadSets[style], name);
    for (int style = 2; style <= 5; style++)
        for (int stick : {kLeftStick, kRightStick})
            for (const char* way : kWaySuffix) add(kPadSets[style], (std::string(kPadIcons[style][stick]) + way).c_str());
    add(kenney::kKeys, "mouse_horizontal");
    add(kenney::kKeys, "mouse_vertical");
    for (int set = 0; set < kenney::kSets; set++) {
        const kenney::Font& f = kenney::FontOf(kenney::Set(set));
        app::AddOverlayFont(f.ttf, f.size, kKenneyPx, codes[set], &g_kenney_fonts[set]);
    }
}
#endif

}  // namespace breakdown
