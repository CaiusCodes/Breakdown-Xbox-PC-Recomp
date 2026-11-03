// Button prompts for keyboard and mouse: with no controller plugged in, the menus' A and B icons (the "A SELECT" and
// "B BACK" prompts of the front end and the pause menu) are drawn as the key or mouse button bound to A and B in
// the F1 menu's Controls (Enter and Backspace by default), and they turn back into the Xbox buttons as soon as a
// controller is plugged in.
//
// Both menus draw the icons from one 64x32 DXT5 texture each, A in the left half and B in the right (harness,
// 2026-11-03: romdata/common r_BD00 front end, r_PauseMain pause menu; the texture pack names them by the keys below).
// The icons are made here at 8 times that size with GDI and handed to the renderer as that texture's replacement
// (gpu/texturedumper.h Provide), so they are sharp at any resolution; the game's own draws place them.
#include <algorithm>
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

// short labels for the cap
std::wstring Label(const std::string& name) {
    struct Short {
        const char* name;
        const wchar_t* label;
    };
    static const Short kShort[] = {
        {"Backspace", L"Bksp"}, {"Enter", L"Enter"},  {"Escape", L"Esc"},   {"Space", L"Space"}, {"Tab", L"Tab"},
        {"LShift", L"Shift"},   {"RShift", L"Shift"}, {"LCtrl", L"Ctrl"},   {"RCtrl", L"Ctrl"},  {"LAlt", L"Alt"},
        {"RAlt", L"Alt"},       {"CapsLock", L"Caps"}, {"PageUp", L"PgUp"}, {"PageDown", L"PgDn"},
        {"Delete", L"Del"},     {"Insert", L"Ins"},   {"Home", L"Home"},    {"End", L"End"},     {"Pause", L"Pause"},
        {"Up", L"↑"},      {"Down", L"↓"},  {"Left", L"←"},  {"Right", L"→"},
    };
    for (const Short& s : kShort)
        if (name == s.name) return s.label;
    return std::wstring(name.begin(), name.end());
}

// what one half shows: a key cap with its label, or a mouse with one button lit
struct Glyph {
    bool mouse = false;
    int button = 0;  // mouse: 1 left, 2 right, 3 middle (and the wheel), 4 and 5 the side buttons
    std::wstring label;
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
        g.label = Label(binding);
    }
    return g;
}

// one half (x0: its left edge), drawn twice: as coverage (white on black, for the alpha) and in colour
void Draw(HDC dc, int x0, const Glyph& g, COLORREF accent, bool mask) {
    const int s = kScale;
    const COLORREF line = mask ? RGB(255, 255, 255) : RGB(28, 28, 30);
    const COLORREF face = mask ? RGB(255, 255, 255) : RGB(242, 242, 244);
    const COLORREF side = mask ? RGB(255, 255, 255) : RGB(176, 178, 184);
    if (!g.mouse) {
        // a key cap: dark outline, a grey lower edge and a light top face with the label
        int l = x0 + 3 * s, t = 5 * s, r = x0 + 29 * s, b = 28 * s, rad = 6 * s;
        {
            Paint p(dc, side, line, s);
            RoundRect(dc, l, t, r, b, rad, rad);
        }
        {
            Paint p(dc, face, face, 0);
            RoundRect(dc, l + s, t + s, r - s, b - 4 * s, rad - s, rad - s);
        }
        if (mask) return;
        // the label as large as fits the face
        int maxw = r - l - 5 * s, maxh = b - t - 9 * s;
        HFONT font = nullptr;
        for (int h = maxh; h >= 3 * s; h -= s / 2) {
            if (font) DeleteObject(font);
            font = CreateFontW(-h, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                               ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            HGDIOBJ old = SelectObject(dc, font);
            SIZE size{};
            GetTextExtentPoint32W(dc, g.label.c_str(), int(g.label.size()), &size);
            SelectObject(dc, old);
            if (size.cx <= maxw) break;
        }
        HGDIOBJ old = SelectObject(dc, font);
        SetTextColor(dc, RGB(24, 24, 28));
        RECT tr{l + s, t + s, r - s, b - 4 * s};
        DrawTextW(dc, g.label.c_str(), int(g.label.size()), &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        DeleteObject(font);
        return;
    }
    // a mouse: a rounded body, the buttons' split, the lit button in the prompt's colour
    int l = x0 + 8 * s, t = 3 * s, r = x0 + 24 * s, b = 29 * s, mid = (l + r) / 2, split = 13 * s;
    {
        Paint p(dc, face, line, s);
        RoundRect(dc, l, t, r, b, 14 * s, 16 * s);
    }
    if (mask) return;
    auto lit = [&](int bl, int bt, int br, int bb) {
        HRGN body = CreateRoundRectRgn(l + s, t + s, r - s + 1, b - s + 1, 12 * s, 14 * s);
        HRGN part = CreateRectRgn(bl, bt, br, bb);
        CombineRgn(part, part, body, RGN_AND);
        HBRUSH br_ = CreateSolidBrush(accent);
        FillRgn(dc, part, br_);
        DeleteObject(br_);
        DeleteObject(part);
        DeleteObject(body);
    };
    if (g.button == 1) lit(l, t, mid, split);
    if (g.button == 2) lit(mid, t, r, split);
    {
        Paint p(dc, face, line, s);
        MoveToEx(dc, l, split, nullptr);
        LineTo(dc, r, split);
        MoveToEx(dc, mid, t, nullptr);
        LineTo(dc, mid, split);
    }
    // the wheel (middle button) or a side button
    if (g.button == 3) {
        Paint p(dc, accent, line, s / 2);
        RoundRect(dc, mid - 2 * s, 6 * s, mid + 2 * s, 11 * s, 3 * s, 3 * s);
    } else if (g.button == 4 || g.button == 5) {
        Paint p(dc, accent, line, s / 2);
        int y = g.button == 4 ? 18 * s : 14 * s;
        RoundRect(dc, l - s, y, l + 2 * s, y + 4 * s, 2 * s, 2 * s);
    }
}

// the 64x32 icon texture's replacement: A's half then B's, at 8 times the size, with mip levels down to 64x32
bool Make(const Glyph& a, const Glyph& b, gpu::texturedumper::Image& out) {
    Canvas mask, colour;
    if (!mask.ok() || !colour.ok()) return false;
    mask.Clear(RGB(0, 0, 0));
    colour.Clear(RGB(28, 28, 30));  // the outline's colour, so the soft edges do not darken
    const COLORREF green = RGB(124, 194, 66), red = RGB(214, 64, 56);  // the Xbox A and B colours
    Draw(mask.dc, 0, a, green, true);
    Draw(mask.dc, 32 * kScale, b, red, true);
    Draw(colour.dc, 0, a, green, false);
    Draw(colour.dc, 32 * kScale, b, red, false);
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
                    sum[0] += c & 0xFF, sum[1] += c >> 8 & 0xFF, sum[2] += c >> 16 & 0xFF, sum[3] += m >> 16 & 0xFF;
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
