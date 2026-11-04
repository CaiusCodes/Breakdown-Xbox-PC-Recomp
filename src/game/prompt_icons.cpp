// Button prompts for keyboard and mouse: with no controller plugged in, the menus' A and B icons (the "A SELECT" and
// "B BACK" prompts of the front end and the pause menu) are drawn as the key or mouse button bound to A and B in
// the F1 menu's Controls (Enter and Backspace by default), and they turn back into the Xbox buttons as soon as a
// controller is plugged in.
//
// Both menus draw the icons from one 64x32 DXT5 texture each, A in the left half and B in the right (harness,
// 2026-11-03: romdata/common r_BD00 front end, r_PauseMain pause menu; the texture pack names them by the keys below).
// They are drawn in the game's own button look: a glossy disc, green for A and red for B, with the key's symbol or
// name pale on it, or a small mouse with the bound button lit. They are made here at 8 times the texture's size with
// GDI and handed to the renderer as its replacement (gpu/texturedumper.h Provide), so they are sharp at any
// resolution; the game's own draws place them.
#include <algorithm>
#include <cmath>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "core/log.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "app/app.h"
#include "gpu/texturedumper.h"
#endif

namespace breakdown {

std::string PromptBinding(int control);  // src/common/keyboard_pad.cpp

namespace {

// the icon textures' keys (64x32, D3DFMT_DXT4/5, level 0's 2048 bytes)
constexpr uint64_t kFrontEndIcons = 0x8e7a4ccba9f7a60bull;
constexpr uint64_t kPauseIcons = 0xd58f79063ede2223ull;

std::atomic<uint8_t> g_ports{0};  // real controllers seen, a bit per port

#ifdef _WIN32

constexpr int kScale = 16;                 // drawing size over the texture's (supersampled 2x below the image)
constexpr int kW = 64 * kScale, kH = 32 * kScale;
constexpr int kOut = 2;                    // the image is drawn at kW / kOut

struct Canvas {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    uint32_t* px = nullptr;  // BGRA, top row first
    Canvas() {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = kW;
        bi.bmiHeader.biHeight = -kH;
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
        RECT r{0, 0, kW, kH};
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

struct Rgb {
    float r, g, b;
};

// the game's button look (its A and B icons): a glossy disc in the button's colour with a darker rim, light from the
// top left and a soft shine across the top, the letter pale on it. cx, cy, rad in canvas pixels.
void Disc(Canvas& colour, Canvas& mask, int cx, int cy, int rad, Rgb base) {
    const float r = float(rad);
    for (int y = cy - rad - 2; y <= cy + rad + 2; y++)
        for (int x = cx - rad - 2; x <= cx + rad + 2; x++) {
            if (x < 0 || y < 0 || x >= kW || y >= kH) continue;
            float dx = (x + 0.5f - cx) / r, dy = (y + 0.5f - cy) / r, d = std::sqrt(dx * dx + dy * dy);
            float cover = std::clamp((1.0f - d) * r + 0.5f, 0.0f, 1.0f);
            if (cover <= 0) continue;
            // body: lighter toward the top left, darker toward the bottom right and at the rim
            float light = 1.0f + 0.35f * (-dx * 0.6f - dy * 0.8f);
            float rim = d > 0.86f ? 0.62f : (d > 0.80f ? 0.62f + (0.86f - d) / 0.06f * 0.38f : 1.0f);
            float k = light * rim;
            float cr = base.r * k, cg = base.g * k, cb = base.b * k;
            // shine: a soft ellipse over the upper half
            float sx = dx / 0.72f, sy = (dy + 0.38f) / 0.42f, sd = sx * sx + sy * sy;
            if (sd < 1.0f && d < 0.84f) {
                float w = 0.45f * (1.0f - sd) * std::clamp((-dy + 0.05f) * 2.0f, 0.0f, 1.0f);
                cr += (255 - cr) * w, cg += (255 - cg) * w, cb += (255 - cb) * w;
            }
            auto c8 = [](float v) { return uint32_t(std::clamp(v, 0.0f, 255.0f)); };
            colour.px[size_t(y) * kW + x] = c8(cb) | c8(cg) << 8 | c8(cr) << 16;
            uint32_t m = uint32_t(cover * 255.0f + 0.5f);
            mask.px[size_t(y) * kW + x] = m | m << 8 | m << 16;
        }
}

// text centred on (cx, cy), as large as fits w x h, pale with a dark edge below like the game's embossed letters
void Text(HDC dc, int cx, int cy, int w, int h, const Label& label) {
    const wchar_t* face = label.symbol ? L"Segoe UI Symbol" : L"Segoe UI";
    HFONT font = nullptr;
    SIZE size{};
    for (int fh = h; fh >= h / 4; fh -= std::max(1, h / 24)) {
        if (font) DeleteObject(font);
        font = CreateFontW(-fh, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
        HGDIOBJ old = SelectObject(dc, font);
        GetTextExtentPoint32W(dc, label.text.c_str(), int(label.text.size()), &size);
        SelectObject(dc, old);
        if (size.cx <= w) break;
    }
    HGDIOBJ old = SelectObject(dc, font);
    const int off = std::max(2, h / 14);
    RECT r{cx - w, cy - h, cx + w, cy + h};
    UINT flags = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;
    RECT shadow = r;
    OffsetRect(&shadow, off / 2, off);
    SetTextColor(dc, RGB(40, 40, 40));
    DrawTextW(dc, label.text.c_str(), int(label.text.size()), &shadow, flags);
    SetTextColor(dc, RGB(244, 248, 240));
    DrawTextW(dc, label.text.c_str(), int(label.text.size()), &r, flags);
    SelectObject(dc, old);
    DeleteObject(font);
}

// a small pale mouse on the disc, the bound button in the disc's own colour, darker
void Mouse(HDC dc, int cx, int cy, int s, int button, Rgb base) {
    const COLORREF pale = RGB(244, 248, 240), edge = RGB(40, 40, 40);
    const COLORREF lit = RGB(int(base.r * 0.55f), int(base.g * 0.55f), int(base.b * 0.55f));
    int l = cx - 6 * s, t = cy - 9 * s, r = cx + 6 * s, b = cy + 9 * s, split = cy - 2 * s;
    {
        Paint p(dc, pale, edge, s);
        RoundRect(dc, l, t, r, b, 11 * s, 12 * s);
    }
    auto fill = [&](int bl, int bt, int br, int bb) {
        HRGN body = CreateRoundRectRgn(l + s, t + s, r - s + 1, b - s + 1, 10 * s, 11 * s);
        HRGN part = CreateRectRgn(bl, bt, br, bb);
        CombineRgn(part, part, body, RGN_AND);
        HBRUSH brush = CreateSolidBrush(lit);
        FillRgn(dc, part, brush);
        DeleteObject(brush);
        DeleteObject(part);
        DeleteObject(body);
    };
    if (button == 1) fill(l, t, cx, split);
    if (button == 2) fill(cx, t, r, split);
    {
        Paint p(dc, pale, edge, s);
        MoveToEx(dc, l, split, nullptr);
        LineTo(dc, r, split);
        MoveToEx(dc, cx, t, nullptr);
        LineTo(dc, cx, split);
    }
    if (button == 3) {
        Paint p(dc, lit, edge, std::max(1, s / 2));
        RoundRect(dc, cx - 2 * s, t + 2 * s, cx + 2 * s, t + 7 * s, 3 * s, 3 * s);
    } else if (button == 4 || button == 5) {
        Paint p(dc, lit, edge, std::max(1, s / 2));
        int y = button == 4 ? cy + 1 * s : cy - 3 * s;  // side buttons: back lower, forward higher
        RoundRect(dc, l - 2 * s, y, l + 2 * s, y + 4 * s, 2 * s, 2 * s);
    }
}

// the 64x32 icon texture's replacement: A's half then B's, at 8 times the size, with mip levels down to 64x32
bool Make(const Glyph& a, const Glyph& b, gpu::texturedumper::Image& out) {
    Canvas mask, colour;
    if (!mask.ok() || !colour.ok()) return false;
    mask.Clear(RGB(0, 0, 0));
    colour.Clear(RGB(40, 40, 40));
    GdiFlush();  // the discs are written straight into the bitmaps
    // the console icons' colours, sampled from the texture
    const Rgb green{112, 178, 70}, red{196, 52, 52};
    const int s = kScale, rad = 27 * s / 2;
    const Glyph* glyphs[2] = {&a, &b};
    const Rgb bases[2] = {green, red};
    for (int i = 0; i < 2; i++) {
        int cx = (16 + 32 * i) * s, cy = 16 * s;
        Disc(colour, mask, cx, cy, rad, bases[i]);
        GdiFlush();
        if (glyphs[i]->mouse) Mouse(colour.dc, cx, cy, s, glyphs[i]->button, bases[i]);
        else Text(colour.dc, cx, cy, 19 * s, glyphs[i]->label.symbol ? 15 * s : 13 * s, glyphs[i]->label);
    }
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
    if (app::Testing()) return;  // a test run draws the console's
    int want = g_ports.load() == 0 ? 1 : 0;
    std::string a = PromptBinding(0), b = PromptBinding(1);
    if (want == applied && (!want || (a == applied_a && b == applied_b))) return;
    applied = want, applied_a = a, applied_b = b;
    if (!want || (a.empty() && b.empty())) {
        gpu::texturedumper::Withdraw(kFrontEndIcons);
        gpu::texturedumper::Withdraw(kPauseIcons);
        LOGR("prompts: controller icons");
        return;
    }
    gpu::texturedumper::Image img;
    if (!Make(GlyphFor(a), GlyphFor(b), img)) {
        LOGR("prompts: keyboard icons could not be drawn");
        return;
    }
    gpu::texturedumper::Provide(kFrontEndIcons, img);
    gpu::texturedumper::Provide(kPauseIcons, std::move(img));
    LOGR("prompts: keyboard and mouse icons (select %s, back %s)", a.c_str(), b.c_str());
#endif
}

}  // namespace breakdown
