// Button prompts for keyboard and mouse: with no controller plugged in, the menus' A and B icons (the "A SELECT" and
// "B BACK" prompts of the front end and the pause menu) are drawn as the key or mouse button bound to A and B in
// the F1 menu's Controls (Enter and Backspace by default), and they turn back into the Xbox buttons as soon as a
// controller is plugged in.
//
// Both menus draw the icons from one 64x32 DXT5 texture each, A in the left half and B in the right (harness,
// 2026-11-03: romdata/common r_BD00 front end, r_PauseMain pause menu; the texture pack names them by the keys below).
// They are round grey metal buttons with the key's symbol or name in white (below). They are made here at 8 times the texture's size with
// GDI and handed to the renderer as its replacement (gpu/texturedumper.h Provide), so they are sharp at any
// resolution; the game's own draws place them.
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "core/log.h"
#include "kernel/kernel.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "app/app.h"
#include "gpu/texturedumper.h"
#include <imgui.h>
#endif

namespace breakdown {

std::string PromptBinding(int control, bool mouse_first = false);  // src/common/keyboard_pad.cpp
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

// the icon textures' keys (64x32, D3DFMT_DXT4/5, level 0's 2048 bytes)
constexpr uint64_t kFrontEndIcons = 0x8e7a4ccba9f7a60bull;
constexpr uint64_t kPauseIcons = 0xd58f79063ede2223ull;

std::atomic<uint8_t> g_ports{0};  // real controllers seen, a bit per port
std::atomic<bool> g_keyboard_caps{false};  // keyboard and mouse icons are in use (PromptPad)

#ifdef _WIN32

constexpr int kScale = 16;                 // drawing size over the texture's (supersampled 2x below the image)
constexpr int kW = 64 * kScale, kH = 32 * kScale;
constexpr int kOut = 2;                    // the image is drawn at kW / kOut

struct Canvas {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    uint32_t* px = nullptr;  // BGRA, top row first
    int w = kW, h = kH;
    explicit Canvas(int width = kW, int height = kH) : w(width), h(height) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        dc = CreateCompatibleDC(nullptr);
        void* bits = nullptr;
        bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        px = static_cast<uint32_t*>(bits);
        if (bmp) old = SelectObject(dc, bmp);
        SetBkMode(dc, TRANSPARENT);
    }
    ~Canvas() {
        if (old) SelectObject(dc, old);
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
    }
    bool ok() const { return px != nullptr; }
    void Clear(COLORREF c) {
        HBRUSH b = CreateSolidBrush(c);
        RECT r{0, 0, w, h};
        FillRect(dc, &r, b);
        DeleteObject(b);
    }
};

// GDI pen and brush of one colour, selected while it lives
struct Paint {
    HDC dc;
    HPEN pen;
    HBRUSH brush;
    HGDIOBJ old_pen, old_brush;
    Paint(HDC d, COLORREF fill, COLORREF line, int width) : dc(d) {
        pen = width > 0 ? CreatePen(PS_SOLID, width, line) : static_cast<HPEN>(GetStockObject(NULL_PEN));
        brush = CreateSolidBrush(fill);
        old_pen = SelectObject(dc, pen);
        old_brush = SelectObject(dc, brush);
    }
    ~Paint() {
        SelectObject(dc, old_pen);
        SelectObject(dc, old_brush);
        if (pen != GetStockObject(NULL_PEN)) DeleteObject(pen);
        DeleteObject(brush);
    }
};

// what a key shows: a symbol where one reads at a glance (Segoe UI Symbol), else a short name
struct Label {
    std::wstring text;
    bool symbol = false;
};

Label LabelFor(const std::string& name) {
    struct Short {
        const char* name;
        const wchar_t* text;
        bool symbol;
    };
    static const Short kShort[] = {
        {"Enter", L"⏎", true},    {"Backspace", L"⌫", true}, {"Tab", L"⇥", true},
        {"LShift", L"⇧", true},   {"RShift", L"⇧", true},    {"Up", L"↑", true},
        {"Down", L"↓", true},     {"Left", L"←", true},      {"Right", L"→", true},
        {"Escape", L"Esc", false},     {"Space", L"Spc", false},       {"LCtrl", L"Ctrl", false},
        {"RCtrl", L"Ctrl", false},     {"LAlt", L"Alt", false},        {"RAlt", L"Alt", false},
        {"CapsLock", L"Caps", false},  {"PageUp", L"PgUp", false},     {"PageDown", L"PgDn", false},
        {"Delete", L"Del", false},     {"Insert", L"Ins", false},      {"Pause", L"Pse", false},
    };
    for (const Short& s : kShort)
        if (name == s.name) return {s.text, s.symbol};
    return {std::wstring(name.begin(), name.end()), false};
}

// what one half shows: a key's label, or a mouse with one button lit
struct Glyph {
    bool mouse = false;
    int button = 0;  // mouse: 1 left, 2 right, 3 middle (and the wheel), 4 and 5 the side buttons
    Label label;
};

Glyph GlyphFor(const std::string& binding) {
    Glyph g;
    if (binding.size() == 6 && binding.compare(0, 5, "Mouse") == 0) {
        g.mouse = true;
        g.button = binding[5] - '0';
    } else if (binding == "WheelUp" || binding == "WheelDown") {
        g.mouse = true;
        g.button = 3;
    } else {
        g.label = LabelFor(binding);
    }
    return g;
}

// Round metal buttons in the menus' own style (j, 2026-11-08: the earlier key caps "look weird"; they were also cut
// off). The game draws only a 25 pixel circle of each icon: in the front end's texture A covers x 0-24 and B 26-49, in
// the pause menu's A 0-25 and B 27-52, rows 0-25 (both dumped with the test option dump_textures). So each icon is a
// disc that fits that circle: grey like the menus' hexagon buttons, lighter at the top, a pale rim and a dark outline
// so it reads on any background, and the key's symbol or name (or a mouse with its bound button lit) in white. No
// colour: the console's coloured buttons belong to the controller.
const COLORREF kTop = RGB(150, 150, 150), kBottom = RGB(34, 34, 34), kRim = RGB(214, 214, 214),
               kEdge = RGB(10, 10, 10), kInk = RGB(250, 250, 250), kShade = RGB(0, 0, 0);

// where the icons sit in one texture, in texture pixels
struct Layout {
    float ax, bx, cy, r;
};
constexpr Layout kFrontEndLayout{12.5f, 37.75f, 12.5f, 11.6f};
constexpr Layout kPauseLayout{13.0f, 40.0f, 13.0f, 12.1f};

// the disc: a vertical grey gradient clipped to a circle, a pale inner rim and a dark outline; returns the square
// inside the rim for the label
RECT Disc(HDC dc, int cx, int cy, int rad, int s, bool mask) {
    RECT whole{cx - rad, cy - rad, cx + rad, cy + rad};
    if (mask) {
        Paint p(dc, RGB(255, 255, 255), RGB(255, 255, 255), 0);
        Ellipse(dc, whole.left, whole.top, whole.right + 1, whole.bottom + 1);
        return whole;
    }
    {
        Paint p(dc, kEdge, kEdge, 0);
        Ellipse(dc, whole.left, whole.top, whole.right + 1, whole.bottom + 1);
    }
    int in = rad - s;  // inside the outline
    HRGN clip = CreateEllipticRgn(cx - in, cy - in, cx + in + 1, cy + in + 1);
    SelectClipRgn(dc, clip);
    TRIVERTEX v[2] = {{LONG(cx - in), LONG(cy - in), COLOR16(GetRValue(kTop) << 8), COLOR16(GetGValue(kTop) << 8),
                       COLOR16(GetBValue(kTop) << 8), 0xFF00},
                      {LONG(cx + in + 1), LONG(cy + in + 1), COLOR16(GetRValue(kBottom) << 8),
                       COLOR16(GetGValue(kBottom) << 8), COLOR16(GetBValue(kBottom) << 8), 0xFF00}};
    GRADIENT_RECT gr{0, 1};
    GradientFill(dc, v, 2, &gr, 1, GRADIENT_FILL_RECT_V);
    {  // a soft sheen across the upper half, as on the menus' metal
        Paint p(dc, RGB(170, 170, 170), RGB(170, 170, 170), 0);
        Ellipse(dc, cx - in * 3 / 4, cy - in + s, cx + in * 3 / 4, cy - in / 5);
    }
    SelectClipRgn(dc, nullptr);
    DeleteObject(clip);
    {
        HGDIOBJ hollow = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        HPEN pen = CreatePen(PS_SOLID, std::max(1, s), kRim);
        HGDIOBJ old = SelectObject(dc, pen);
        Ellipse(dc, cx - in + s / 2, cy - in + s / 2, cx + in - s / 2 + 1, cy + in - s / 2 + 1);
        SelectObject(dc, old);
        SelectObject(dc, hollow);
        DeleteObject(pen);
    }
    int f = in * 7 / 10;
    return RECT{cx - f, cy - f, cx + f, cy + f};
}

// text centred in the face, as large as fits, white with a dark shadow
void Text(HDC dc, RECT face, int h, const Label& label) {
    const wchar_t* fontname = label.symbol ? L"Segoe UI Symbol" : L"Segoe UI";
    const int w = face.right - face.left;
    HFONT font = nullptr;
    SIZE size{};
    for (int fh = h; fh >= h / 4; fh -= std::max(1, h / 24)) {
        if (font) DeleteObject(font);
        font = CreateFontW(-fh, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           ANTIALIASED_QUALITY, DEFAULT_PITCH, fontname);
        HGDIOBJ old = SelectObject(dc, font);
        GetTextExtentPoint32W(dc, label.text.c_str(), int(label.text.size()), &size);
        SelectObject(dc, old);
        if (size.cx <= w) break;
    }
    HGDIOBJ old = SelectObject(dc, font);
    int off = std::max(1, h / 14);
    RECT shadow{face.left + off, face.top + off, face.right + off, face.bottom + off};
    SetTextColor(dc, kShade);
    DrawTextW(dc, label.text.c_str(), int(label.text.size()), &shadow, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SetTextColor(dc, kInk);
    DrawTextW(dc, label.text.c_str(), int(label.text.size()), &face, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(font);
}

// a mouse inside the disc: a white outline, the bound button filled white
void Mouse(HDC dc, int cx, int cy, int u, int button) {
    int l = cx - 6 * u, t = cy - 9 * u, r = cx + 6 * u, b = cy + 9 * u, split = cy - 1 * u;
    auto fill = [&](int bl, int bt, int br, int bb) {
        HRGN whole = CreateRoundRectRgn(l, t, r + 1, b + 1, 12 * u, 14 * u);
        HRGN part = CreateRectRgn(bl, bt, br, bb);
        CombineRgn(part, part, whole, RGN_AND);
        HBRUSH brush = CreateSolidBrush(kInk);
        FillRgn(dc, part, brush);
        DeleteObject(brush);
        DeleteObject(part);
        DeleteObject(whole);
    };
    if (button == 1) fill(l, t, cx, split);
    if (button == 2) fill(cx, t, r + 1, split);
    HGDIOBJ hollow = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    HPEN p = CreatePen(PS_SOLID, std::max(1, u), kInk);
    HGDIOBJ old = SelectObject(dc, p);
    RoundRect(dc, l, t, r, b, 12 * u, 14 * u);
    MoveToEx(dc, l, split, nullptr);
    LineTo(dc, r, split);
    MoveToEx(dc, cx, t, nullptr);
    LineTo(dc, cx, split);
    if (button == 3) RoundRect(dc, cx - 1 * u, t + 2 * u, cx + 1 * u + 1, t + 6 * u, 2 * u, 2 * u);
    if (button == 4 || button == 5) {  // side buttons stick out of the left flank
        int y = button == 4 ? cy + 1 * u : cy - 4 * u;
        SelectObject(dc, GetStockObject(WHITE_BRUSH));
        RoundRect(dc, l - 3 * u, y, l + 1 * u, y + 3 * u, u, u);
    }
    SelectObject(dc, old);
    SelectObject(dc, hollow);
    DeleteObject(p);
}

void Glyph1(Canvas& colour, Canvas& mask, const Glyph& g, int cx, int cy, int rad) {
    const int s = kScale;
    Disc(mask.dc, cx, cy, rad, s, true);
    RECT face = Disc(colour.dc, cx, cy, rad, s, false);
    if (g.mouse) {
        Mouse(colour.dc, cx, cy, rad / 12, g.button);
        return;
    }
    int side = face.right - face.left;
    Text(colour.dc, face, g.label.symbol ? side : side * 7 / 10, g.label);
}

// the 64x32 icon texture's replacement: A then B where the game shows them, at 8 times the size, with mip levels
// down to 64x32
bool Make(const Glyph& a, const Glyph& b, const Layout& at, gpu::texturedumper::Image& out) {
    Canvas mask, colour;
    if (!mask.ok() || !colour.ok()) return false;
    mask.Clear(RGB(0, 0, 0));
    colour.Clear(kEdge);  // the edge's colour, so the soft rims do not lighten
    int cy = int(at.cy * kScale), rad = int(at.r * kScale);
    Glyph1(colour, mask, a, int(at.ax * kScale), cy, rad);
    Glyph1(colour, mask, b, int(at.bx * kScale), cy, rad);
    GdiFlush();
    out = {};
    out.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    out.width = kW / kOut;
    out.height = kH / kOut;
    // level 0: 2x2 boxes of the drawing, alpha from the coverage
    gpu::texturedumper::Level level;
    uint32_t w = out.width, h = out.height;
    level.pitch = w * 4;
    level.px.resize(size_t(w) * h * 4);
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            uint32_t sum[4] = {};
            for (int dy = 0; dy < kOut; dy++)
                for (int dx = 0; dx < kOut; dx++) {
                    size_t i = size_t(y * kOut + dy) * kW + x * kOut + dx;
                    uint32_t c = colour.px[i], m = mask.px[i];
                    sum[0] += c & 0xFF, sum[1] += c >> 8 & 0xFF, sum[2] += c >> 16 & 0xFF, sum[3] += m & 0xFF;
                }
            uint8_t* p = &level.px[(size_t(y) * w + x) * 4];
            for (int k = 0; k < 4; k++) p[k] = uint8_t(sum[k] / (kOut * kOut));
        }
    out.levels.push_back(std::move(level));
    // smaller levels down to the console texture's own size
    while (w > 64) {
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
constexpr uint64_t kPieceIcons = 0x7e39b494ab980b35ull;  // 64x128
enum CellMode { kKeyCap, kBlankCap, kClear, kInkMouse, kInkMove };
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
constexpr Cell kPieceCells[] = {{0, 0, 33, 18, 0, kClear},   {0, 19, 43, 51, 0, kBlankCap, 44.9f, 6.8f},
                                {0, 52, 22, 77, 0, kBlankCap}, {0, 96, 30, 127, 5}, {32, 96, 63, 127, 4}};

// the movement label: the forward key alone ("W" for the defaults). breakdown-recomp patch (j's 2026-11-13 play test:
// "this should just say W not wasd? its tiny"): the letter's piece is 11x12 texels, so four keys came out unreadable;
// the game's arrows round the stick already say which way, and its first prompt is the walk forward one.
std::string MoveKeys() {
    std::string k = PromptBinding(16);  // forward
    return k.empty() ? std::string("Move") : k;
}

// white ink only, on a transparent ground: a mouse with the bound button lit, or a short label
void Ink(Canvas& colour, Canvas& mask, const Glyph& g, int cx, int cy, int half) {
    RECT face{cx - half, cy - half, cx + half, cy + half};
    for (Canvas* c : {&colour, &mask}) {
        if (g.mouse) {
            Mouse(c->dc, cx, cy, std::max(1, half / 10), g.button);
        } else {
            Text(c->dc, face, half * 2, g.label);
        }
    }
}

// base (BGRA8, level 0) at 8 times its size, each cell with a bound key drawn as a key cap, then mip levels down to
// base's own size
bool PatchAtlas(const gpu::texturedumper::Image& base, const Cell* cells, size_t n, gpu::texturedumper::Image& out) {
    const uint32_t bw = base.width, bh = base.height;
    if (base.levels.empty() || bw > 256 || bh > 256) return false;
    const int cw = int(bw) * kScale, ch = int(bh) * kScale;
    Canvas mask(cw, ch), colour(cw, ch);
    if (!mask.ok() || !colour.ok()) return false;
    mask.Clear(RGB(0, 0, 0));
    colour.Clear(kEdge);
    std::vector<RECT> drawn;
    for (size_t i = 0; i < n; i++) {
        const Cell& c = cells[i];
        int cx = (c.x0 + c.x1 + 1) * kScale / 2, cy = (c.y0 + c.y1 + 1) * kScale / 2;
        int rad = std::min(c.x1 - c.x0 + 1, c.y1 - c.y0 + 1) * kScale / 2 - kScale / 2;
        if (c.cap_r > 0) cy = int(c.cap_y * kScale), rad = int(c.cap_r * kScale);
        switch (c.mode) {
            case kKeyCap: {
                std::string bound = AtlasBinding(c.control);
                if (bound.empty()) continue;
                Glyph1(colour, mask, GlyphFor(bound), cx, cy, rad);
                break;
            }
            case kBlankCap: Glyph1(colour, mask, Glyph{}, cx, cy, rad); break;
            case kClear: break;  // drawn as nothing: transparent
            case kInkMouse: {
                std::string bound = AtlasBinding(c.control);
                Glyph g = GlyphFor(bound.empty() ? std::string("Mouse1") : bound);
                if (!g.mouse) g = GlyphFor("Mouse1");
                Ink(colour, mask, g, cx, cy, (rad + kScale / 2) * 6 / 10);
                break;
            }
            case kInkMove: {
                Glyph g;
                g.label = LabelFor(MoveKeys());
                Ink(colour, mask, g, cx, cy, (rad + kScale / 2) * 6 / 10);
                break;
            }
        }
        drawn.push_back(RECT{c.x0, c.y0, c.x1 + 1, c.y1 + 1});
    }
    GdiFlush();
    const uint32_t ow = bw * kScale / kOut, oh = bh * kScale / kOut, up = uint32_t(kScale / kOut);
    const gpu::texturedumper::Level& src = base.levels[0];
    auto texel = [&](int x, int y, int k) {
        x = std::clamp(x, 0, int(bw) - 1), y = std::clamp(y, 0, int(bh) - 1);
        return float(src.px[size_t(y) * src.pitch + size_t(x) * 4 + k]);
    };
    out = {};
    out.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    out.width = ow;
    out.height = oh;
    gpu::texturedumper::Level level;
    level.pitch = ow * 4;
    level.px.resize(size_t(ow) * oh * 4);
    for (uint32_t y = 0; y < oh; y++)
        for (uint32_t x = 0; x < ow; x++) {
            uint8_t* p = &level.px[(size_t(y) * ow + x) * 4];
            bool cap = false;
            for (const RECT& r : drawn)
                if (int(x / up) >= r.left && int(x / up) < r.right && int(y / up) >= r.top && int(y / up) < r.bottom) cap = true;
            if (cap) {  // the key cap: 2x2 boxes of the drawing, alpha from the coverage
                uint32_t sum[4] = {};
                for (int dy = 0; dy < kOut; dy++)
                    for (int dx = 0; dx < kOut; dx++) {
                        size_t i = size_t(y * kOut + dy) * size_t(cw) + x * kOut + dx;
                        uint32_t c = colour.px[i], m = mask.px[i];
                        sum[0] += c & 0xFF, sum[1] += c >> 8 & 0xFF, sum[2] += c >> 16 & 0xFF, sum[3] += m & 0xFF;
                    }
                for (int k = 0; k < 4; k++) p[k] = uint8_t(sum[k] / (kOut * kOut));
                continue;
            }
            // the console's texels, filtered as the game's linear sampling would show them
            float fx = (x + 0.5f) / float(up) - 0.5f, fy = (y + 0.5f) / float(up) - 0.5f;
            int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
            float tx = fx - float(x0), ty = fy - float(y0);
            for (int k = 0; k < 4; k++) {
                float v = (texel(x0, y0, k) * (1 - tx) + texel(x0 + 1, y0, k) * tx) * (1 - ty) +
                          (texel(x0, y0 + 1, k) * (1 - tx) + texel(x0 + 1, y0 + 1, k) * tx) * ty;
                p[k] = uint8_t(std::clamp(v + 0.5f, 0.0f, 255.0f));
            }
        }
    out.levels.push_back(std::move(level));
    uint32_t w = ow, h = oh;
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
    return !drawn.empty();
}

// the in-play atlases' patches, made from the bindings when a prompt is next keyed
void ProvideInPlay() {
    gpu::texturedumper::ProvidePatch(kStickTriggerIcons, [](const gpu::texturedumper::Image& base, gpu::texturedumper::Image& out) {
        return PatchAtlas(base, kStickTriggerCells, std::size(kStickTriggerCells), out);
    });
    gpu::texturedumper::ProvidePatch(kFaceButtonIcons, [](const gpu::texturedumper::Image& base, gpu::texturedumper::Image& out) {
        return PatchAtlas(base, kFaceButtonCells, std::size(kFaceButtonCells), out);
    });
    gpu::texturedumper::ProvidePatch(kPieceIcons, [](const gpu::texturedumper::Image& base, gpu::texturedumper::Image& out) {
        return PatchAtlas(base, kPieceCells, std::size(kPieceCells), out);
    });
}

#endif

}  // namespace

// pad polling (menu_mouse.cpp, before the keyboard joins in): whether a real controller is on this port. A quarter
// second after the last change the icons follow: keyboard and mouse ones with none plugged in, the console's with one.
void PromptPad(int port, bool connected) {
    if (port < 0 || port > 3) return;
    uint8_t bit = uint8_t(1u << port);
    if (connected) g_ports |= bit;
    else g_ports &= uint8_t(~bit);
#ifdef _WIN32
    using Clock = std::chrono::steady_clock;
    static std::mutex lock;
    static Clock::time_point next;
    static int applied = -1;  // 0 console icons, 1 keyboard and mouse
    static std::string applied_a, applied_b;
    std::unique_lock l(lock, std::try_to_lock);
    if (!l.owns_lock()) return;
    Clock::time_point now = Clock::now();
    if (now < next) return;
    next = now + std::chrono::milliseconds(250);
    // a test run draws the console's, unless its file asks for the keyboard's (prompt_icons 1, to look at them)
    static const bool test_keys = app::Testing() && app::TestOption("prompt_icons") == "1";
    if (app::Testing() && !test_keys) return;
    int want = g_ports.load() == 0 || test_keys ? 1 : 0;
    g_keyboard_caps = want == 1;
    std::string a = PromptBinding(0), b = PromptBinding(1);
    // every control an in-play prompt shows: a change of any binding draws the key caps again
    std::string all;
    for (int c : {0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 16, 17, 18, 19}) all += AtlasBinding(c) + "|";
    static std::string applied_all;
    if (want == applied && (!want || (a == applied_a && b == applied_b && all == applied_all))) return;
    applied = want, applied_a = a, applied_b = b, applied_all = all;
    if (!want || (a.empty() && b.empty())) {
        gpu::texturedumper::Withdraw(kFrontEndIcons);
        gpu::texturedumper::Withdraw(kPauseIcons);
        gpu::texturedumper::Withdraw(kStickTriggerIcons);
        gpu::texturedumper::Withdraw(kFaceButtonIcons);
        gpu::texturedumper::Withdraw(kPieceIcons);
        LOGR("prompts: controller icons");
        return;
    }
    ProvideInPlay();
    gpu::texturedumper::Image front, pause;
    if (!Make(GlyphFor(a), GlyphFor(b), kFrontEndLayout, front) || !Make(GlyphFor(a), GlyphFor(b), kPauseLayout, pause)) {
        LOGR("prompts: keyboard icons could not be drawn");
        return;
    }
    gpu::texturedumper::Provide(kFrontEndIcons, std::move(front));
    gpu::texturedumper::Provide(kPauseIcons, std::move(pause));
    LOGR("prompts: keyboard and mouse icons (select %s, back %s)", a.c_str(), b.c_str());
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
namespace {

struct Cap {
    float cx, cy, r;  // frame pixels (640 x 480, the 2D frame's 448 lines from row 16)
    float alpha;
    int control;      // PromptBinding's, or -1 moving and -2 looking, or kOwnA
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
#ifdef _WIN32
    if (!g_keyboard_caps.load()) return;
    std::vector<Cap> caps;
    uint32_t n = 0;
    for (uint32_t g = kernel::R32(display + 0x38); g && n < 1024; g = kernel::R32(g + 0x10), n++) {
        if (!kernel::R32(g + 0x40)) continue;
        uint32_t base = 0, trigger = 0, outline = 0, top = 0, letter = 0, face_a = 0, arrow[4] = {};
        int side = 0, arrows = 0;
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
                    ax += F32(p) + w * std::abs(F32(p + 0x20)) / 2;
                    ay += F32(p + 4) + h * std::abs(F32(p + 0x24)) / 2;
                }
            }
            e += 4 + (tag == 0x54455854 ? 0x50 : tag == 0x47544558 ? 0x80 : tag == 0x42524452 ? 0x30 : 0);
        }
        // breakdown-recomp patch (j, 2026-11-29, the shooting range's targets: the lock-on prompt, A, "should of been
        // right click"): what answers A changes with the moment (the aim key with a weapon out and nothing locked, A's
        // own key otherwise; InPlayBinding), so A is drawn as a key cap over the picture like the triggers, which
        // follows at once; the face atlas's A cell stays for prompts drawn elsewhere.
        if (face_a) {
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
        uint32_t at = base ? base : outline ? outline : trigger;
        float sx = std::abs(F32(at + 0x20)), sy = std::abs(F32(at + 0x24));
        c.cx = F32(at) + F32(at + 0x18) * sx / 2;
        c.cy = F32(at + 4) + F32(at + 0x1C) * sy / 2 + 16;
        if (base && arrows) c.cx = ax / float(arrows), c.cy = ay / float(arrows) + 16;
        // j, 2026-11-29 (mark 110236, the Shift prompt: "make sure it's centered on the green glow"): a stick's click
        // (no arrows) is the stick drawn whole, its top above its base; the cap sits in the middle of both (321,333.6
        // there, the glow's centre 320.5,332.5) rather than on the base alone, 6 pixels low.
        if (base && !arrows && top) {
            float y0 = std::min(F32(base + 4), F32(top + 4));
            float y1 = std::max(F32(base + 4) + F32(base + 0x1C) * sy, F32(top + 4) + F32(top + 0x1C) * std::abs(F32(top + 0x24)));
            c.cy = (y0 + y1) / 2 + 16;
        }
        c.r = 15.5f * std::abs(F32((base ? base : trigger) + 0x20));
        float alpha = 0;
        for (uint32_t p : {base, trigger, outline, letter})
            if (p) alpha = std::max(alpha, F32(p + 0x3C));
        c.alpha = std::clamp(alpha, 0.0f, 1.0f);
        c.control = base ? (arrows ? (side < 0 ? -1 : -2) : (side < 0 ? 10 : 11)) : (side < 0 ? 6 : 7);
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
            float qx = F32(q) + F32(q + 0x18) * std::abs(F32(q + 0x20)) / 2 - c.cx;
            float qy = F32(q + 4) + F32(q + 0x1C) * std::abs(F32(q + 0x24)) / 2 + 16 - c.cy;
            float dx = std::abs(qx) > std::abs(qy) ? (qx > 0 ? 6.0f : -6.0f) : 0;
            float dy = dx == 0 ? (qy > 0 ? 6.0f : -6.0f) : 0;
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
            LOGR("prompts: group %08X drawn as a key cap for control %d (%s) at %.1f,%.1f radius %.1f alpha %.2f", g,
                 c.control, c.control < 0 ? "stick" : CapBinding(c.control).c_str(), c.cx, c.cy, c.r, c.alpha);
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

#ifdef _WIN32
// GameInfo::ui (build_tag.cpp), inside the ImGui frame: the prompts' key caps over the picture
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
    ImFont* font = ImGui::GetFont();
    for (const Cap& c : caps) {
        if (c.alpha <= 0.01f || c.r <= 0) continue;
        auto A = [&](int v) { return int(float(v) * c.alpha); };
        ImVec2 o(left + c.cx * sx, top + c.cy * sy);
        float r = c.r * sy;
        dl->AddCircleFilled(o, r, IM_COL32(10, 10, 10, A(255)), 48);
        float in = r * 0.88f;
        dl->AddCircleFilled(o, in, IM_COL32(58, 58, 58, A(255)), 48);
        dl->AddCircleFilled(ImVec2(o.x, o.y - in * 0.18f), in * 0.80f, IM_COL32(92, 92, 92, A(255)), 48);
        dl->AddCircleFilled(ImVec2(o.x, o.y - in * 0.45f), in * 0.48f, IM_COL32(128, 128, 128, A(170)), 48);
        dl->AddCircle(o, in, IM_COL32(214, 214, 214, A(255)), 48, std::max(1.0f, r * 0.07f));
        std::string bound = c.control == -1 ? MoveKeys() : c.control == -2 ? std::string() : CapBinding(c.control);
        Glyph g = c.control == -2 ? Glyph{true, 0, {}} : GlyphFor(bound);
        const ImU32 ink = IM_COL32(250, 250, 250, A(255)), shade = IM_COL32(0, 0, 0, A(200));
        if (g.mouse) {  // a mouse, the bound button lit (none lit: the mouse itself, for looking)
            float mw = in * 0.42f, mh = in * 0.62f, rr = mw * 0.9f, th = std::max(1.0f, r * 0.07f);
            ImVec2 a(o.x - mw, o.y - mh), b(o.x + mw, o.y + mh);
            float split = o.y - mh * 0.15f;
            if (g.button == 1) dl->AddRectFilled(a, ImVec2(o.x, split), ink, rr, ImDrawFlags_RoundCornersTopLeft);
            if (g.button == 2) dl->AddRectFilled(ImVec2(o.x, a.y), ImVec2(b.x, split), ink, rr, ImDrawFlags_RoundCornersTopRight);
            dl->AddRect(a, b, ink, rr, 0, th);
            dl->AddLine(ImVec2(a.x, split), ImVec2(b.x, split), ink, th);
            dl->AddLine(ImVec2(o.x, a.y), ImVec2(o.x, split), ink, th);
            if (g.button == 3) dl->AddRectFilled(ImVec2(o.x - th * 1.5f, a.y + mh * 0.25f), ImVec2(o.x + th * 1.5f, a.y + mh * 0.65f), ink, th);
            continue;
        }
        std::string text;
        // breakdown-recomp patch (j, 2026-11-29: "Maybe the Shift icon text could of been bigger or just say SHFT"):
        // longer names are cut to four capitals or fewer and drawn larger, filling the cap's width
        static const std::pair<const char*, const char*> kNames[] = {
            {"LShift", "SHFT"}, {"RShift", "SHFT"}, {"LCtrl", "CTRL"}, {"RCtrl", "CTRL"}, {"LAlt", "ALT"},
            {"RAlt", "ALT"},    {"Escape", "ESC"},  {"Backspace", "BKSP"}, {"CapsLock", "CAPS"},
            {"PageUp", "PGUP"}, {"PageDown", "PGDN"}, {"Delete", "DEL"}, {"Insert", "INS"}, {"Space", "SPC"},
            {"Enter", "ENT"},   {"Tab", "TAB"}};
        text = bound.empty() ? "?" : bound;
        for (const auto& [from, to] : kNames)
            if (bound == from) text = to;
        float size = in * (text.size() == 1 ? 1.15f : 0.9f);
        ImVec2 ts = font->CalcTextSizeA(size, 1e9f, 0, text.c_str());
        if (ts.x > in * 1.7f) {
            size *= in * 1.7f / ts.x;
            ts = font->CalcTextSizeA(size, 1e9f, 0, text.c_str());
        }
        ImVec2 at(o.x - ts.x / 2, o.y - ts.y / 2);
        float off = std::max(1.0f, size / 14);
        dl->AddText(font, size, ImVec2(at.x + off, at.y + off), shade, text.c_str());
        dl->AddText(font, size, at, ink, text.c_str());
    }
}
#endif

}  // namespace breakdown
