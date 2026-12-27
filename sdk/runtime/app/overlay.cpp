// breakdown-recomp patch: the PC overlay every title gets: FPS counter, frame timing diagnostics and the settings
// menu (F1). Only settings the runtime applies are offered; each applies at once and is saved to the settings file.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef _WIN32
#include <psapi.h>
#include <shellapi.h>  // breakdown-recomp patch: OpenFolder
#else
#include <sys/resource.h>
#include <filesystem>
#include <thread>
#include "platform/linux/linux_host.h"  // breakdown-recomp patch (native Linux build)
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>  // NavDisableMouseHover: a pad or the keys drive the menu, not the mouse

#include "app/app.h"
#include "app/overlay.h"
#include "app/pack_import.h"  // breakdown-recomp patch
#include "app/update.h"
#include "core/frame_stats.h"
#include "core/input.h"
#include "core/log.h"

#pragma comment(lib, "psapi.lib")

namespace app {

namespace {

std::atomic<bool> g_menu{false};
std::atomic<int> g_open_page{-1};  // breakdown-recomp patch: OpenMenuPage's page, taken by the next Menu()
bool g_menu_drawn = false;  // the menu window was up last frame (render thread)
// breakdown-recomp patch (j, 2026-11-29, Steam Deck: "the f1 menu works up and down but not once I select a submenu to
// enable or disable things"): on a controller, Right or A on a page in the list moves into that page's settings (the
// list and the page are side by side, and the pad's Right never left the list)
bool g_focus_page = false;
bool g_focus_list = false;  // breakdown-recomp patch: left out of a page lands on that page's own name
uint32_t g_pad_pressed = 0;  // MenuPad buttons that went down this frame (ImGui's navigation keeps the d-pad to itself)
std::atomic<bool> g_capture{false};  // breakdown-recomp patch: CaptureMenuInput

struct Resolution {
    uint32_t w, h;
    bool operator==(const Resolution&) const = default;
};

#ifndef _WIN32
// breakdown-recomp patch (native Linux build): the display's modes, refresh rates and the process's use through SDL and
// /proc. Linux keeps the desktop's mode (a window cannot change it), so the sizes are render sizes.
SDL_DisplayID GameDisplay() {
    SDL_Window* w = static_cast<SDL_Window*>(Window());
    SDL_DisplayID d = w ? SDL_GetDisplayForWindow(w) : 0;
    return d ? d : SDL_GetPrimaryDisplay();
}
std::vector<Resolution> Resolutions() {
    std::vector<Resolution> out;
    int n = 0;
    if (SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(GameDisplay(), &n)) {
        for (int i = 0; i < n; i++) {
            Resolution r{uint32_t(modes[i]->w * modes[i]->pixel_density), uint32_t(modes[i]->h * modes[i]->pixel_density)};
            if (r.w >= 640 && r.h >= 480 && std::find(out.begin(), out.end(), r) == out.end()) out.push_back(r);
        }
        SDL_free(modes);
    }
    std::sort(out.begin(), out.end(), [](const Resolution& a, const Resolution& b) {
        return a.w != b.w ? a.w > b.w : a.h > b.h;
    });
    return out;
}
std::vector<uint32_t> RefreshRates(uint32_t, uint32_t) {
    std::vector<uint32_t> out;
    if (uint32_t hz = uint32_t(linuxhost::RefreshRate() + 0.5)) out.push_back(hz);
    return out;
}
bool EvenFor60(uint32_t hz) {
    for (uint32_t k = 1; k <= 4; k++)
        if (hz + 1 >= 60 * k && hz <= 60 * k + 1) return true;
    return false;
}
uint32_t RefreshHz() { return uint32_t(linuxhost::RefreshRate() + 0.5); }
struct ProcessUse {
    double cpu_percent = 0;
    double cpu_cores = 0;
    double working_mb = 0, private_mb = 0;
};
ProcessUse SampleProcess() {
    static ProcessUse use;
    static double last_wall = 0, last_cpu = 0;
    static auto next = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (now < next) return use;
    next = now + std::chrono::milliseconds(500);
    rusage ru{};
    getrusage(RUSAGE_SELF, &ru);
    double cpu = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6 + ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
    double wall = std::chrono::duration<double>(now.time_since_epoch()).count();
    if (last_wall && wall > last_wall) {
        use.cpu_cores = (cpu - last_cpu) / (wall - last_wall);
        use.cpu_percent = 100.0 * use.cpu_cores / std::max(1u, std::thread::hardware_concurrency());
    }
    last_wall = wall;
    last_cpu = cpu;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        unsigned long size = 0, resident = 0, shared = 0;
        if (std::fscanf(f, "%lu %lu %lu", &size, &resident, &shared) == 3) {
            double page = double(sysconf(_SC_PAGESIZE)) / 1048576.0;
            use.working_mb = resident * page;
            use.private_mb = (resident - shared) * page;
        }
        std::fclose(f);
    }
    return use;
}
#else
// the window's monitor's modes, largest first, 640x480 and up
std::vector<Resolution> Resolutions() {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY), &mi);
    std::vector<Resolution> out;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsW(mi.szDevice, i, &dm); i++) {
        Resolution r{dm.dmPelsWidth, dm.dmPelsHeight};
        if (r.w >= 640 && r.h >= 480 && std::find(out.begin(), out.end(), r) == out.end()) out.push_back(r);
    }
    std::sort(out.begin(), out.end(), [](const Resolution& a, const Resolution& b) {
        return a.w != b.w ? a.w > b.w : a.h > b.h;
    });
    return out;
}

// breakdown-recomp patch: the refresh rates the monitor has at this size, highest first
std::vector<uint32_t> RefreshRates(uint32_t w, uint32_t h) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY), &mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (!w || !h) {
        EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm);
        w = dm.dmPelsWidth;
        h = dm.dmPelsHeight;
    }
    std::vector<uint32_t> out;
    for (DWORD i = 0; EnumDisplaySettingsW(mi.szDevice, i, &dm); i++)
        if (dm.dmPelsWidth == w && dm.dmPelsHeight == h && dm.dmDisplayFrequency > 1 &&
            std::find(out.begin(), out.end(), dm.dmDisplayFrequency) == out.end())
            out.push_back(dm.dmDisplayFrequency);
    std::sort(out.rbegin(), out.rend());
    return out;
}

// a whole multiple of 60 Hz (59 and 119 Hz modes too): every 60 fps frame shows for the same time
bool EvenFor60(uint32_t hz) {
    for (uint32_t k = 1; k <= 4; k++)
        if (hz + 1 >= 60 * k && hz <= 60 * k + 1) return true;
    return false;
}

uint32_t RefreshHz() {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY), &mi) &&
        EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm))
        return dm.dmDisplayFrequency;
    return 0;
}

// process CPU use as a share of the whole machine, and memory, sampled twice a second
struct ProcessUse {
    double cpu_percent = 0;  // of all logical processors
    double cpu_cores = 0;    // the same as busy cores
    double working_mb = 0, private_mb = 0;
};
ProcessUse SampleProcess() {
    static ProcessUse use;
    static ULONGLONG last_wall = 0, last_cpu = 0;
    static auto next = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (now < next) return use;
    next = now + std::chrono::milliseconds(500);
    FILETIME c, e, k, u, wall;
    GetSystemTimeAsFileTime(&wall);
    if (GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) {
        auto q = [](FILETIME f) { return (ULONGLONG(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
        ULONGLONG cpu = q(k) + q(u), w = q(wall);
        if (last_wall && w > last_wall) {
            SYSTEM_INFO si;
            GetSystemInfo(&si);
            use.cpu_cores = double(cpu - last_cpu) / double(w - last_wall);
            use.cpu_percent = 100.0 * use.cpu_cores / std::max<DWORD>(si.dwNumberOfProcessors, 1);
        }
        last_wall = w;
        last_cpu = cpu;
    }
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof(pm);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof(pm))) {
        use.working_mb = pm.WorkingSetSize / 1048576.0;
        use.private_mb = pm.PrivateUsage / 1048576.0;
    }
    return use;
}
#endif

void Changed(bool display = false) {
    Save();
    if (display) ApplyDisplay();
}

// the menu font: Segoe UI from Windows' fonts at a large size, drawn smaller (FontGlobalScale) so it stays sharp up
// to 4K; ImGui's own font when it is missing
constexpr float kFontLoadPx = 34.0f;
constexpr float kFontPx = 17.0f;  // at 720p, scaled with the display's height up to 3x
bool g_font_loaded = false;
ImFont* g_cap_font = nullptr;  // breakdown-recomp patch (GitHub issue #4): KeyCapFont
// breakdown-recomp patch (GitHub issue #4): the game's own fonts to load with the menu's (AddOverlayFont)
struct ExtraFont {
    const void* ttf;
    size_t bytes;
    float px;
    std::vector<uint32_t> codes;
    std::vector<ImWchar> ranges;  // kept while the atlas lives
    ImFont** out;
};
std::vector<ExtraFont>& ExtraFonts() {
    static std::vector<ExtraFont> fonts;
    return fonts;
}

// ---- the menu's rows (app.h): a page is a table of names and controls; Hint fills the foot line ----
bool g_rows = false;     // a rows table is open
int g_rows_id = 0;       // tables this frame
float g_row_top = 0;     // the current row's top, screen y
std::string g_hint;      // the hovered or selected row's description, this frame
bool g_slider_hovered = false;  // Slider's handle is under the mouse or selected (its value text is the last item)

bool MouseMode() { return !ImGui::GetCurrentContext()->NavDisableMouseHover; }

// breakdown-recomp patch: the menu's look, after Breakdown's own menus and its icon: black with the icon's red,
// spaced capitals, hexagon page markers, a red band for the open page and a faint honeycomb behind
struct Look {
    ImVec4 bg, text, muted, accent, accent_hi, band;  // band: the open page's stripe
};
const Look& CurrentLook() {
    auto rgb = [](int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); };
    static const Look kHive = {rgb(13, 9, 10), rgb(238, 232, 230), rgb(140, 120, 118),
                               rgb(196, 30, 38),      rgb(236, 74, 60),   rgb(196, 30, 38)};
    return kHive;
}

void Style(float scale) {
    const Look& L = CurrentLook();
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    st.WindowRounding = 6;
    st.ChildRounding = 0;
    st.FrameRounding = 3;
    st.PopupRounding = 3;
    st.GrabRounding = 3;
    st.TabRounding = 3;
    st.ScrollbarRounding = 3;
    st.WindowBorderSize = 0;
    st.ChildBorderSize = 0;
    st.PopupBorderSize = 1;
    st.FrameBorderSize = 0;
    st.TabBorderSize = 0;
    st.TabBarBorderSize = 1;
    st.TabBarOverlineSize = 0;
    st.WindowPadding = ImVec2(18, 14);
    st.FramePadding = ImVec2(8, 4);
    st.ItemSpacing = ImVec2(8, 6);
    st.ItemInnerSpacing = ImVec2(6, 4);
    st.CellPadding = ImVec2(4, 5);
    st.ScrollbarSize = 8;
    st.GrabMinSize = 10;
    st.WindowTitleAlign = ImVec2(0.0f, 0.5f);
    st.SelectableTextAlign = ImVec2(0.0f, 0.5f);
    st.ScaleAllSizes(scale);
    auto ink = [](float a) { return ImVec4(1, 1, 1, a); };  // the foreground, faint
    const ImVec4 none = ImVec4(0, 0, 0, 0), opaque_bg = ImVec4(L.bg.x, L.bg.y, L.bg.z, 1);
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = L.text;
    c[ImGuiCol_TextDisabled] = L.muted;
    c[ImGuiCol_WindowBg] = L.bg;
    c[ImGuiCol_ChildBg] = none;
    c[ImGuiCol_PopupBg] = ImVec4(opaque_bg.x * 1.4f, opaque_bg.y * 1.4f, opaque_bg.z * 1.4f, 1);
    c[ImGuiCol_Border] = ink(0.10f);
    c[ImGuiCol_BorderShadow] = none;
    c[ImGuiCol_FrameBg] = ink(0.07f);
    c[ImGuiCol_FrameBgHovered] = ink(0.11f);
    c[ImGuiCol_FrameBgActive] = ink(0.15f);
    c[ImGuiCol_TitleBg] = opaque_bg;
    c[ImGuiCol_TitleBgActive] = opaque_bg;
    c[ImGuiCol_TitleBgCollapsed] = opaque_bg;
    c[ImGuiCol_ScrollbarBg] = none;
    c[ImGuiCol_ScrollbarGrab] = ink(0.14f);
    c[ImGuiCol_ScrollbarGrabHovered] = ink(0.22f);
    c[ImGuiCol_ScrollbarGrabActive] = ink(0.30f);
    c[ImGuiCol_CheckMark] = L.accent_hi;
    c[ImGuiCol_SliderGrab] = L.accent;
    c[ImGuiCol_SliderGrabActive] = L.accent_hi;
    c[ImGuiCol_Button] = ink(0.07f);
    c[ImGuiCol_ButtonHovered] = ink(0.13f);
    c[ImGuiCol_ButtonActive] = ink(0.19f);
    c[ImGuiCol_Header] = ink(0.09f);
    c[ImGuiCol_HeaderHovered] = ink(0.13f);
    c[ImGuiCol_HeaderActive] = ink(0.17f);
    c[ImGuiCol_Separator] = ink(0.10f);
    c[ImGuiCol_SeparatorHovered] = ink(0.10f);
    c[ImGuiCol_SeparatorActive] = ink(0.10f);
    c[ImGuiCol_ResizeGrip] = none;
    c[ImGuiCol_ResizeGripHovered] = none;
    c[ImGuiCol_ResizeGripActive] = none;
    c[ImGuiCol_Tab] = none;
    c[ImGuiCol_TabHovered] = ink(0.08f);
    c[ImGuiCol_TabSelected] = ink(0.05f);
    c[ImGuiCol_TabSelectedOverline] = L.accent;
    c[ImGuiCol_TabDimmed] = none;
    c[ImGuiCol_TabDimmedSelected] = ink(0.05f);
    c[ImGuiCol_TabDimmedSelectedOverline] = L.accent;
    c[ImGuiCol_TableHeaderBg] = none;
    c[ImGuiCol_TableBorderStrong] = ink(0.08f);
    c[ImGuiCol_TableBorderLight] = ink(0.05f);
    c[ImGuiCol_TableRowBg] = none;
    c[ImGuiCol_TableRowBgAlt] = ink(0.03f);
    c[ImGuiCol_PlotLines] = L.accent_hi;
    c[ImGuiCol_PlotLinesHovered] = L.accent_hi;
    c[ImGuiCol_TextSelectedBg] = ImVec4(L.accent.x, L.accent.y, L.accent.z, 0.45f);
    c[ImGuiCol_NavHighlight] = L.accent_hi;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.5f);
}

// text drawn letter by letter with extra space between, as Breakdown's menu titles are set
float TrackedWidth(const char* text, float size, float tracking) {
    float w = 0;
    ImFont* f = ImGui::GetFont();
    for (const char* p = text; *p; p++) w += f->CalcTextSizeA(size, FLT_MAX, 0, p, p + 1).x + tracking;
    return w > 0 ? w - tracking : 0;
}
void DrawTracked(ImDrawList* d, ImVec2 at, float size, ImU32 col, const char* text, float tracking) {
    ImFont* f = ImGui::GetFont();
    for (const char* p = text; *p; p++) {
        d->AddText(f, size, at, col, p, p + 1);
        at.x += f->CalcTextSizeA(size, FLT_MAX, 0, p, p + 1).x + tracking;
    }
}

// a flat-topped hexagon, Breakdown's shape (its menus mark each item with one)
void Hexagon(ImDrawList* d, ImVec2 c, float r, ImU32 col, bool filled, float thickness = 1.0f) {
    ImVec2 pts[6];
    for (int i = 0; i < 6; i++) {
        float a = 3.14159265f / 3.0f * float(i);
        pts[i] = ImVec2(c.x + r * std::cos(a), c.y + r * std::sin(a));
    }
    if (filled) d->AddConvexPolyFilled(pts, 6, col);
    else d->AddPolyline(pts, 6, col, ImDrawFlags_Closed, thickness);
}

// the panel's honeycomb, faint, fading out toward its right edge
void Honeycomb(ImDrawList* d, ImVec2 lo, ImVec2 hi, float r, ImVec4 ink) {
    const float w = r * 1.5f, h = r * 1.7320508f;
    d->PushClipRect(lo, hi, true);
    int col = 0;
    for (float x = lo.x; x < hi.x + r; x += w, col++) {
        float fade = 1.0f - std::clamp((x - lo.x) / (hi.x - lo.x), 0.0f, 1.0f);
        ImU32 c = ImGui::GetColorU32(ImVec4(ink.x, ink.y, ink.z, ink.w * (0.35f + 0.65f * fade)));
        for (float y = lo.y + (col & 1 ? h * 0.5f : 0.0f); y < hi.y + h; y += h) Hexagon(d, ImVec2(x, y), r * 0.94f, c, false);
    }
    d->PopClipRect();
}

// a combo over (label, value) pairs in the current row; true when the value changed
template <typename T>
bool Choice(const char* id, T& value, const std::vector<std::pair<std::string, T>>& items) {
    std::string preview = "Custom";
    for (auto& [name, v] : items)
        if (v == value) preview = name;
    bool changed = false;
    if (ImGui::BeginCombo(id, preview.c_str())) {
        for (auto& [name, v] : items) {
            bool sel = v == value;
            if (ImGui::Selectable(name.c_str(), sel) && !sel) {
                value = v;
                changed = true;
            }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}

// a row with a choice, a tick or a slider, and its description
template <typename T>
bool RowChoice(const char* label, T& value, const std::vector<std::pair<std::string, T>>& items, const char* hint) {
    Row(label);
    ImGui::PushID(label);
    bool changed = Choice<T>("##v", value, items);
    ImGui::PopID();
    Hint(hint);
    return changed;
}
bool RowCheck(const char* label, bool& value, const char* hint) {
    Row(label);
    ImGui::PushID(label);
    bool changed = Toggle("##v", value);
    ImGui::PopID();
    Hint(hint);
    return changed;
}
bool RowSlider(const char* label, uint32_t& value, int lo, int hi, const char* format, const char* hint) {
    Row(label);
    ImGui::PushID(label);
    bool changed = Slider("##v", value, lo, hi, format);
    ImGui::PopID();
    Hint(hint);
    return changed;
}

namespace {
float g_top_right_x = 0, g_top_right_bottom = 0;
int g_top_right_frame = -10;
}  // namespace

void FpsCounter(bool detailed) {
    framestats::Summary s = framestats::Title().Summarize(120);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    float em = ImGui::GetFontSize();
    // breakdown-recomp patch (j's v0.8.2 play test: "my health bar looks weird ... like it has some overlap", then
    // "Fps counter can just be a little smaller, can be top right maybe too"): the counter sat in the window's top
    // left corner, over the game's health display (top left of the picture, and at the window's edge in 21:9 with the
    // black bars hidden). It sits in the picture's top right corner now, a little smaller (0.78), and under the
    // speedrun timer's panel when that is shown (photo mode's camera button is in the bottom right).
    constexpr float kSize = 0.78f;
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x, h = io.DisplaySize.y, aspect = PictureAspect();
    float pw = aspect > 0 ? std::min(w, h * aspect) : w, ph = aspect > 0 ? pw / aspect : h;
    float gap = 0.5f * em;
    ImVec2 corner((w + pw) / 2 - gap, (h - ph) / 2 + gap);
    if (ImGui::GetFrameCount() - g_top_right_frame <= 1) corner = ImVec2(g_top_right_x, g_top_right_bottom + 0.35f * em);
    ImGui::SetNextWindowPos(corner, ImGuiCond_Always, ImVec2(1, 0));
    ImGui::SetNextWindowBgAlpha(0.45f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.4f * em, 0.25f * em));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
    bool open = ImGui::Begin("##fps", nullptr, flags);
    ImGui::PopStyleVar(2);
    if (!open) {
        ImGui::End();
        return;
    }
    ImGui::SetWindowFontScale(kSize);
    // breakdown-recomp patch (j, 2026-12-07): the frame time only in the detailed counter
    if (detailed) ImGui::Text("%.0f FPS  %.1f ms", s.avg_fps, s.avg_ms);
    else ImGui::Text("%.0f FPS", s.avg_fps);
    if (detailed) {
        framestats::Summary l = framestats::Title().Summarize();  // the whole history, about 17-34 s
        ProcessUse p = SampleProcess();
        ImGui::Separator();
        ImGui::Text("1%% low %.1f FPS   p99 %.1f ms   max %.1f ms", l.low1_fps, l.p99_ms, l.max_ms);
        ImGui::Text("stalls %u of %u frames   jitter %.2f ms", l.stalls, l.frames, l.jitter_ms);
        ImGui::Text("present %.2f ms   limiter %.2f ms", s.present_ms, s.pace_ms);
        static float graph[240];
        size_t n = framestats::Title().Intervals(graph, 240);
        float top = 50.0f;  // ms; taller when a frame took longer
        for (size_t i = 0; i < n; i++) top = std::max(top, graph[i] * 1.1f);
        char label[64];
        std::snprintf(label, sizeof(label), "frame time, last %zu frames (0-%.0f ms)", n, top);
        ImGui::PlotLines("##ft", graph, int(n), 0, label, 0.0f, top, ImVec2(24 * em, 4.5f * em));
        ImGui::Text("CPU %.1f%% (%.2f cores)   memory %.0f MB (private %.0f MB)", p.cpu_percent, p.cpu_cores,
                    p.working_mb, p.private_mb);
        Mode out = Output();
        float scale = RenderScale(480);
        ImGui::Text("output %ux%u @ %u Hz  vsync %s  render %.0fx%.0f", out.width, out.height, RefreshHz(),
                    Get().vsync ? "on" : "off", 640 * scale, 480 * scale);
    }
    ImGui::End();
}

// breakdown-recomp patch: every controller drives the menu (SDL, so PlayStation and Switch pads too; the Win32
// backend's own XInput reading is compiled out)
void FeedControllers(input::MenuPad m) {
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    // breakdown-recomp patch (remappable controls): a binding waiting for a button takes the controllers' presses
    if (g_capture.load()) m = input::MenuPad{};
    constexpr std::pair<ImGuiKey, uint32_t> kKeys[] = {
        {ImGuiKey_GamepadFaceDown, input::kMenuA},  {ImGuiKey_GamepadFaceRight, input::kMenuB},
        {ImGuiKey_GamepadFaceLeft, input::kMenuX},  {ImGuiKey_GamepadFaceUp, input::kMenuY},
        {ImGuiKey_GamepadDpadUp, input::kMenuUp},   {ImGuiKey_GamepadDpadDown, input::kMenuDown},
        {ImGuiKey_GamepadDpadLeft, input::kMenuLeft}, {ImGuiKey_GamepadDpadRight, input::kMenuRight},
        {ImGuiKey_GamepadL1, input::kMenuLB},       {ImGuiKey_GamepadR1, input::kMenuRB}};
    for (auto [key, bit] : kKeys) io.AddKeyEvent(key, (m.buttons & bit) != 0);
    static uint32_t held = 0;  // breakdown-recomp patch: g_pad_pressed, the stick pushed right counting as Right
    uint32_t now = m.buttons | (m.lx > 0.5f ? input::kMenuRight : 0u);
    g_pad_pressed = now & ~held;
    held = now;
    auto stick = [&](ImGuiKey key, float v) { io.AddKeyAnalogEvent(key, v > 0.3f, std::clamp(v, 0.0f, 1.0f)); };
    stick(ImGuiKey_GamepadLStickLeft, -m.lx);
    stick(ImGuiKey_GamepadLStickRight, m.lx);
    stick(ImGuiKey_GamepadLStickUp, m.ly);
    stick(ImGuiKey_GamepadLStickDown, -m.ly);
}

void DisplayPage(Settings& s) {
    // breakdown-recomp patch (j, 2026-12-27: the menu's seven page layout): Screen, Frame rate and Picture headings
    Heading("Screen");
    if (RowChoice<DisplayMode>("Window mode", s.display_mode,
                               {{"Fullscreen", DisplayMode::Fullscreen},
                                {"Borderless", DisplayMode::Borderless},
                                {"Windowed", DisplayMode::Windowed}},
                               "Fullscreen switches the display's mode. Borderless is a window covering the screen."))
        Changed(true);
    static std::vector<Resolution> modes;
    if (ImGui::IsWindowAppearing() || modes.empty()) modes = Resolutions();
    // breakdown-recomp patch (j, 2026-12-07): a window without a resolution of its own opens at 640 x 480
    const char* own = s.display_mode == DisplayMode::Windowed ? "Original (640 x 480)" : "Desktop";
    std::vector<std::pair<std::string, Resolution>> res{{own, {0, 0}}};
    for (auto& m : modes) res.push_back({std::to_string(m.w) + " x " + std::to_string(m.h), m});
    Resolution cur{s.width, s.height};
    if (RowChoice<Resolution>("Resolution", cur, res,
                              "The size of the window or screen. How sharp the game is drawn is Render resolution, "
                              "under Graphics.")) {
        s.width = cur.w;
        s.height = cur.h;
        Changed(true);
    }
    // the display's rate and whether 60 fps divides it evenly: the refresh rate's and V-Sync's description
    char pacing[200] = "";
    if (uint32_t now_hz = RefreshHz(); now_hz > 1) {
        if (VBlankEvery() > 0)
            std::snprintf(pacing, sizeof(pacing), " 60 fps is locked to your display's %u Hz, so every frame shows "
                          "for the same time.", now_hz);
        else if (!EvenFor60(now_hz))
            std::snprintf(pacing, sizeof(pacing), " Your display runs at %u Hz, which 60 fps doesn't divide evenly: "
                          "use G-Sync or FreeSync, or 60 or 120 Hz, for the smoothest motion.", now_hz);
    }
    // breakdown-recomp patch: Fullscreen can switch the display to a rate 60 fps divides evenly
    if (s.display_mode == DisplayMode::Fullscreen) {
        static std::vector<uint32_t> rates;
        static uint64_t rates_for = ~0ull;
        uint64_t key = uint64_t(s.width) << 32 | s.height;
        if (ImGui::IsWindowAppearing() || key != rates_for) {
            rates = RefreshRates(s.width, s.height);
            rates_for = key;
        }
        std::vector<std::pair<std::string, uint32_t>> hz{{"Desktop", 0}};
        for (uint32_t r : rates) hz.push_back({std::to_string(r) + " Hz" + (EvenFor60(r) ? "  (smooth 60)" : ""), r});
        std::string hint = std::string("Rates marked smooth 60 show every 60 fps frame for the same time.") + pacing;
        if (RowChoice<uint32_t>("Refresh rate", s.refresh_hz, hz, hint.c_str())) Changed(true);
    }
    std::string vsync = std::string("Frames wait for the display, so the picture never tears.") + pacing;
    if (RowCheck("V-Sync", s.vsync, vsync.c_str())) Changed();
    Heading("Frame rate");
    if (kGame.menu) kGame.menu(MenuTab::Display);  // breakdown-recomp patch: the game's Frame rate row
    // breakdown-recomp patch (j, 2026-12-07: "shouldn't it just be Frame rate?"): the game's Frame rate row above
    // sets the rate, so the FPS limit row is gone; fps_cap stays in the file and the game's rate lifts it (Pace).
    // The FPS counter comes here from Graphics, beside the frame rate.
    if (RowChoice<uint32_t>("FPS counter", s.perf_overlay, {{"Off", 0}, {"On", 1}, {"Detailed", 2}},
                            "Top left corner. F2 turns it on and off. Detailed adds frame times, CPU and memory."))
        Changed();
    Heading("Picture");
    // breakdown-recomp patch: Breakdown draws 4:3 whatever the console reports: Widescreen widens its camera
    // (src/game/widescreen.cpp), Stretch stretches the 4:3 picture
    // breakdown-recomp patch (j, 2026-12-07): 21:9 and 32:9 too, in this order
    if (RowChoice<uint32_t>("Aspect ratio", s.aspect_ratio,
                            {{"4:3 (original)", kAspect43},
                             {"16:9", kAspect169},
                             {"21:9", kAspect219},
                             {"32:9", kAspect329},
                             {"Fit screen", kAspectWide},
                             {"Stretch", kAspectFill}},
                            "16:9, 21:9 and 32:9 show more of the scene at the sides, in that shape. Fit screen does "
                            "it in your screen's own shape, up to 32:9. Stretch stretches the 4:3 picture. Menus and "
                            "movies stay 4:3."))
        Changed();
    if (kGame.menu) kGame.menu(MenuTab::DisplayPicture);  // the game's Black bars, HUD position and Brightness
}

void GraphicsPage(Settings& s) {
    Heading("Image quality");  // breakdown-recomp patch (j, 2026-12-27): the game's Effects rows follow
    std::vector<std::pair<std::string, float>> scales{
        {"1x (original)", 1.0f}, {"1.5x", 1.5f}, {"2x", 2.0f}, {"3x", 3.0f}, {"Auto", 0.0f}};
    char hint[160];
    float now = RenderScale(480);
    std::snprintf(hint, sizeof(hint), "How sharp the game is drawn: 1x is the Xbox's 640 x 480, now %.0f x %.0f. Auto "
                  "matches your screen.", 640 * now, 480 * now);
    if (RowChoice<float>("Render resolution", s.render_scale, scales, hint)) {
        if (!s.render_scale) s.render_percent = 100;
        Changed();
    }
    // breakdown-recomp patch (advanced graphics, 2026-12-20): the stretch from the render resolution up to the window
    if (RowChoice<uint32_t>("Upscaling", s.upscaling, {{"Original", 0}, {"FSR 1", 1}},
                            "How the picture is stretched to your screen when the render resolution is below it. "
                            "Original blends pixels and looks soft. FSR 1 (AMD FidelityFX Super Resolution) keeps "
                            "edges crisp without inventing detail. No effect at Auto or above your screen."))
        Changed();
    if (RowChoice<uint32_t>("Anti-aliasing", s.anti_aliasing, {{"Off", 0}, {"FXAA", 1}, {"SMAA", 2}},
                            "Smooths jagged edges. SMAA is sharper than FXAA."))
        Changed();
    // breakdown-recomp patch (j, 2026-12-07): multisampling, which the console never had
    if (RowChoice<uint32_t>("MSAA", s.msaa, {{"Off", 0}, {"2x", 2}, {"4x", 4}, {"8x", 8}},
                            "Multisampling: smooths the jagged edges of 3D objects as they are drawn, without blurring "
                            "textures or text. Costs GPU time, more at higher render resolutions."))
        Changed();
    if (RowChoice<uint32_t>("Texture filtering", s.aniso,
                            {{"Original", 0}, {"2x", 2}, {"4x", 4}, {"8x", 8}, {"16x", 16}},
                            "Anisotropic filtering: keeps floors and walls sharp at an angle, and stops distant "
                            "textures shimmering as you move. Original keeps the Xbox's look."))
        Changed();
    if (RowSlider("Distant texture sharpness", s.texture_detail, 0, 15, s.texture_detail ? "+%d" : "Original",
                  "Sharper textures in the distance. High values can shimmer while moving; texture filtering helps."))
        Changed();
    if (RowSlider("Sharpening", s.sharpen, 0, 20, s.sharpen ? "%d" : "Off",
                  "Sharpens the finished picture (AMD contrast-adaptive sharpening)."))
        Changed();
}

void ResetVideo(Settings& s) {
    Settings d;
    s.display_mode = d.display_mode;
    s.width = d.width;
    s.height = d.height;
    s.render_percent = d.render_percent;
    s.render_scale = d.render_scale;
    s.fps_cap = d.fps_cap;
    s.vsync = d.vsync;
    s.aniso = d.aniso;
    s.perf_overlay = d.perf_overlay;
    s.diagnostics_log = d.diagnostics_log;
    s.anti_aliasing = d.anti_aliasing;
    s.msaa = d.msaa;
    s.sharpen = d.sharpen;
    s.upscaling = d.upscaling;
    s.texture_detail = d.texture_detail;
    s.refresh_hz = d.refresh_hz;
    s.aspect_ratio = d.aspect_ratio;
    Changed(true);
}

// breakdown-recomp patch (j, 2026-12-10: "a menu called Texture Packs"): TEXTURES, every texture option together: the
// AI upscaling, the texture pack in use, and dumping the game's textures to make one
std::string Utf8Name(const std::filesystem::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

// the folders in textures\replacement, each a pack, by name
std::vector<std::string> TexturePacks() {
    std::vector<std::string> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(Paths().textures / "replacement", ec), end; !ec && it != end;
         it.increment(ec)) {
        std::string name = Utf8Name(it->path().filename());
        if (it->is_directory(ec) && !name.empty() && name[0] != '.') out.push_back(name);
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
            return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
        });
    });
    return out;
}

// a folder in the system's file manager, made first when missing
void OpenFolder(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    LOGR("settings menu: opening %s", Utf8Name(dir).c_str());
#ifdef _WIN32
    ShellExecuteW(nullptr, L"open", dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    std::string url = "file://";
    for (unsigned char c : Utf8Name(dir)) {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~') {
            url += char(c);
        } else {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            url += hex;
        }
    }
    if (!SDL_OpenURL(url.c_str())) LOGR("settings menu: no file manager opened (%s)", SDL_GetError());
#endif
}

// a button filling the control column
bool RowButton(const char* label, const char* button, const char* hint) {
    Row(label);
    ImGui::PushID(label);
    bool pressed = ImGui::Button(button, ImVec2(-FLT_MIN, 0));
    ImGui::PopID();
    Hint(hint);
    return pressed;
}

void TexturesPage(Settings& s) {
    const std::filesystem::path root = Paths().textures;
    Heading("AI upscaling");
    if (RowChoice<uint32_t>("AI textures", s.ai_textures, {{"Off", 0}, {"AI 2x", 2}, {"AI 4x", 4}},
                            "Experimental. Sharper textures, upscaled by AI on this PC from your own game files. A "
                            "few signs stay original so their wording stays readable."))
        Changed();

    Heading("Texture packs");
    static std::vector<std::string> packs;
    static uint32_t frames = 0;
    if (ImGui::IsWindowAppearing() || frames++ % 120 == 0) packs = TexturePacks();  // packs added while it is open
    const std::string off = "\x01off";
    std::vector<std::pair<std::string, std::string>> items{{"Off", off}, {"All", ""}};
    for (const std::string& p : packs) items.push_back({p, p});
    if (!s.texture_pack.empty() && std::find(packs.begin(), packs.end(), s.texture_pack) == packs.end())
        items.push_back({s.texture_pack + " (missing)", s.texture_pack});
    std::string pack = s.custom_textures ? s.texture_pack : off;
    if (RowChoice<std::string>("Texture pack", pack, items,
                               "Images that replace the game's textures. All uses the whole texture pack folder; a "
                               "pack's name uses only its own folder.")) {
        s.custom_textures = pack != off;
        if (s.custom_textures) s.texture_pack = pack;
        Changed();
    }
    // breakdown-recomp patch (j, 2026-12-10): a pack from a .zip, picked once it is in
    packimport::Status import = packimport::Get();
    ImGui::BeginDisabled(import.busy);
    if (RowButton("Import texture pack", import.busy ? "Importing..." : "Choose a .zip...",
                  "Copies a texture pack's images from a .zip into a new folder named after it, then picks it. A pack "
                  "that is a folder goes in with Open below."))
        packimport::Start();
    ImGui::EndDisabled();
    if (!import.line.empty()) {
        Row("");
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("%s", import.line.c_str());
        ImGui::PopTextWrapPos();
    }
    if (std::string added = packimport::TakeImported(); !added.empty()) {
        packs = TexturePacks();
        s.custom_textures = true;
        s.texture_pack = added;
        Changed();
    }
    std::filesystem::path pack_dir = root / "replacement";
    if (s.custom_textures && !s.texture_pack.empty())
        pack_dir /= std::filesystem::path(std::u8string(s.texture_pack.begin(), s.texture_pack.end()));
    if (RowButton("Texture pack folder", "Open",
                  "Opens the texture pack folder (the pack's own when one is picked). Put each pack in a folder of "
                  "its own here."))
        OpenFolder(pack_dir);

    Heading("Make your own");
    if (RowCheck("Dump textures", s.dump_textures,
                 "Saves each texture the game shows, once. An edited copy with the same name in a texture pack "
                 "replaces it. Slows the game while on."))
        Changed();
    if (RowChoice<uint32_t>("Dump format", s.texture_dump_format, {{"PNG", 0}, {"DDS", 1}},
                            "PNG opens in any paint program. DDS keeps the console's own compression."))
        Changed();
    if (RowButton("Dumps folder", "Open", "Opens the folder the dumped textures go to."))
        OpenFolder(root / "dumps");
}

// breakdown-recomp patch (j, 2026-12-09/10): the pages in the list's order, by MenuTab (TEXTURES after GRAPHICS,
// SPEEDRUN last: the timer and its times)
// breakdown-recomp patch (j, 2026-12-27: the menu's seven page layout): CAMERA after TEXTURES, GAME named GAMEPLAY
constexpr int kPages = 7;
constexpr MenuTab kPageOrder[kPages] = {MenuTab::Display, MenuTab::Graphics, MenuTab::Textures, MenuTab::Camera,
                                        MenuTab::Game,    MenuTab::Controls, MenuTab::Speedrun};
constexpr const char* kPageNames[kPages] = {"DISPLAY",  "GRAPHICS", "GAMEPLAY", "CONTROLS",
                                            "SPEEDRUN", "TEXTURES", "CAMERA"};  // by MenuTab
int PageAt(int tab) {  // the list position of a MenuTab
    for (int i = 0; i < kPages; i++)
        if (int(kPageOrder[i]) == tab) return i;
    return 0;
}

void Page(Settings& s, int i) {
    Rows(true);
    MenuTab page = MenuTab(i);
    if (page == MenuTab::Display) DisplayPage(s);
    if (page == MenuTab::Graphics) GraphicsPage(s);
    if (page == MenuTab::Textures) TexturesPage(s);
    if (kGame.menu && page != MenuTab::Display) kGame.menu(page);  // the game's rows (Display: inside)
    Rows(false);
}

void HintText(float height) {
    ImGui::BeginChild("##hint", ImVec2(0, height), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);
    ImGui::PushTextWrapPos(0);
    if (!g_hint.empty())
        ImGui::TextUnformatted(g_hint.c_str());
    else
        ImGui::TextDisabled("Point at a setting to see what it does. On a controller: A changes, B closes, LB "
                            "and RB change the page.");
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
}

// a text button without a frame, muted until hovered
bool QuietButton(const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    bool pressed = ImGui::Button(label);
    ImGui::PopStyleColor(2);
    return pressed;
}

// the update's line under Check for updates, and the button that installs it (empty when there is none)
std::string UpdateLine(const UpdateState& u) {
    std::string latest = u.latest.size() > 1 && (u.latest[0] == 'v' || u.latest[0] == 'V') ? u.latest.substr(1) : u.latest;
    char text[96];
    switch (u.stage) {
        case UpdateStage::Idle: return {};
        case UpdateStage::Checking: return "Checking...";
        case UpdateStage::UpToDate: return u.message.empty() ? "Up to date" : u.message;
        case UpdateStage::NoReleases: return "No releases yet";
        case UpdateStage::Failed: return "Could not check for updates";
        case UpdateStage::Available:
            std::snprintf(text, sizeof(text), "Version %s is available%s%s", latest.c_str(), u.message.empty() ? "" : ". ",
                          u.message.c_str());
            return text;
        case UpdateStage::Downloading:
            if (u.progress < 0) return "Downloading...";
            std::snprintf(text, sizeof(text), "Downloading %d%%", int(u.progress * 100 + 0.5f));
            return text;
        case UpdateStage::Installing: return "Installing...";
        case UpdateStage::Restarting: return u.message.empty() ? "Starting the new version..." : u.message;
    }
    return {};
}

// breakdown-recomp patch: the foot of the page list, bottom up: Exit game, Close, Reset (Display and Graphics) and Check for
// updates. A task's state is a line of muted text under its button while it has one.
void NavFoot(Settings& s, bool video, float w, float body_h, bool& open) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const float button = ImGui::GetFrameHeight(), gap = st.ItemSpacing.y;
    UpdateState u = Update();
    std::string update_line = UpdateLine(u);
    const bool offer = u.stage == UpdateStage::Available;
    auto lines = [&](const std::string& t) { return t.empty() ? 0.0f : ImGui::CalcTextSize(t.c_str(), nullptr, false, w).y + gap; };
    float h = button * (3 + (video ? 1 : 0) + (offer ? 1 : 0)) + gap * (2 + (video ? 1 : 0) + (offer ? 1 : 0)) +
              lines(update_line);
    ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), body_h - h));
    auto status = [&](const std::string& t) {
        if (t.empty()) return;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        ImGui::TextDisabled("%s", t.c_str());
        ImGui::PopTextWrapPos();
    };
    if (QuietButton("Check for updates")) CheckForUpdates();
    Hint("Looks for a newer version and installs it through the setup. Your saves, settings and game stay as they are.");
    status(update_line);
    if (offer) {
        std::string latest = u.latest.size() > 1 && (u.latest[0] == 'v' || u.latest[0] == 'V') ? u.latest.substr(1) : u.latest;
        if (CanInstallUpdates()) {
            std::string label = "Update to " + latest;
            if (QuietButton(label.c_str())) InstallUpdate();
#ifdef XBE_NATIVE_LINUX
            Hint("Downloads the new version, closes the game and starts the new one, which gets itself ready for your "
                 "PC first. Your saves, settings and game stay as they are.");
#else
            Hint("Downloads the new version, closes the game and opens the setup, which gets it ready for your PC. Your "
                 "saves, settings and game stay as they are.");
#endif
        } else if (Paths().portable) {  // breakdown-recomp patch: Proton (no tar.exe), or Linux without curl or wget
            std::string label = "Download " + latest;
            if (QuietButton(label.c_str())) OpenUpdatePage();
#ifdef XBE_NATIVE_LINUX
            Hint("Opens the release page in your browser. Unpack its Linux tar.gz over this folder; your saves, "
                 "settings and game stay as they are.");
#else
            Hint("Opens the release page in your browser. Unpack its Windows zip over this folder; your saves, "
                 "settings and game stay as they are.");
#endif
        } else {
            QuietButton("Updates through git");
            Hint("This is a build folder, not a release: update it with git pull and build.bat.");
        }
    }
    // breakdown-recomp patch (j, 2026-11-22): no "What happened?" box or Report a problem in the menu; "Make a
    // problem report.bat" still makes the zip
    if (video) {
        if (QuietButton("Reset")) ResetVideo(s);
        Hint("Puts every Display and Graphics setting back to its default.");
    }
    if (QuietButton("Close  F1")) open = false;
    Hint("Closes the menu. On a controller: B, or View (Back) and Menu (Start) together.");
    // breakdown-recomp patch (j, 2026-11-29: "there is no Exit game in the main menu"): the console game has no way
    // out, which on a Steam Deck or a controller only PC left the Steam menu or a keyboard
    if (QuietButton("Exit game")) PostMessageW(static_cast<HWND>(Window()), WM_CLOSE, 0, 0);
    Hint("Closes Breakdown. Anything since your last save in the game is lost.");
}

// breakdown-recomp patch: the version, small, spaced and faint, in the panel's bottom left corner below the page list
void VersionTag(ImDrawList* d, ImVec2 wpos, float panel_w, float x, float H, float em) {
    if (!kGame.version || !*kGame.version) return;
    std::string text;
    for (const wchar_t* p = kGame.version; *p; p++)
        text += *p >= L'a' && *p <= L'z' ? char(*p - L'a' + 'A') : *p < 0x80 ? char(*p) : '?';
    const Look& L = CurrentLook();
    float size = 0.78f * em;  // breakdown-recomp patch (j, 2026-12-07): was 0.62, slightly larger
    d->PushClipRect(wpos, ImVec2(wpos.x + panel_w, wpos.y + H), false);
    DrawTracked(d, ImVec2(x, wpos.y + H - 1.5f * em), size, ImGui::GetColorU32(ImVec4(L.accent.x, L.accent.y, L.accent.z, 0.55f)),
                text.c_str(), 0.14f * em);
    d->PopClipRect();
}

void Menu() {
    Settings& s = Get();
    ImGuiIO& io = ImGui::GetIO();
    const float em = ImGui::GetFontSize();
    const ImGuiStyle& st = ImGui::GetStyle();
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    // breakdown-recomp patch (j, 2026-12-07: a line at the menu's right edge): whole pixels, as ImGui truncates the
    // window's size; a fraction left a sliver of the game unshaded between the panel and its fade
    float panel_w = std::floor(std::min(std::max(46.0f * em, W * 0.4f), W));
    // a panel down the left of the screen
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(panel_w, H), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(3.0f * em, 2.5f * em));
    if (!g_menu_drawn) ImGui::SetNextWindowFocus();  // a controller can move in it at once
    g_menu_drawn = true;
    static bool popup_before = false;  // B that closed a list this frame must not close the menu too
    static int tab = 0, want_tab = -1;  // the page shown, kept while the menu is closed
    if (int p = g_open_page.exchange(-1); p >= 0) want_tab = p;
    bool open = true;
    g_hint.clear();
    g_rows_id = 0;
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    {  // the panel fades into the game on its right
        ImU32 bg = ImGui::GetColorU32(ImGuiCol_WindowBg), clear = ImGui::GetColorU32(ImGuiCol_WindowBg, 0.0f);
        ImGui::GetBackgroundDrawList()->AddRectFilledMultiColor(ImVec2(panel_w, 0), ImVec2(panel_w + 8 * em, H), bg,
                                                                 clear, clear, bg);
    }
    bool began = ImGui::Begin("Settings##breakdown-recomp", nullptr, flags);
    ImGui::PopStyleVar(2);
    if (began) {
        const bool video = tab == int(MenuTab::Display) || tab == int(MenuTab::Graphics);
        // LB and RB change the page
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && !g_capture.load()) {
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false))
                want_tab = int(kPageOrder[(PageAt(tab) + kPages - 1) % kPages]);
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) want_tab = int(kPageOrder[(PageAt(tab) + 1) % kPages]);
            if (want_tab >= 0) LOGR("settings menu: LB or RB on a controller, page %d", want_tab);
        }
        const float hint_h = ImGui::GetTextLineHeight() * 3 + st.ItemSpacing.y;  // three lines of description
        const float foot_h = hint_h + st.ItemSpacing.y * 3;

        {
            // the title, the pages down the left with Close and Reset under them, the page's rows on the right
            const Look& L = CurrentLook();
            ImDrawList* d = ImGui::GetWindowDrawList();
            ImVec2 wpos = ImGui::GetWindowPos();
            Honeycomb(d, wpos, ImVec2(wpos.x + panel_w, wpos.y + H), 1.6f * em,
                      ImVec4(1, 1, 1, 0.035f));
            ImVec2 at = ImGui::GetCursorScreenPos();
            float title = 1.7f * em, sub = 0.85f * em;
            DrawTracked(d, at, title, ImGui::GetColorU32(ImGuiCol_Text), "BREAKDOWN", 0.32f * em);
            DrawTracked(d, ImVec2(at.x + 0.05f * em, at.y + title * 1.1f), sub, ImGui::GetColorU32(ImGuiCol_TextDisabled),
                        "SETTINGS", 0.5f * em);
            float rule_y = at.y + title * 1.1f + sub + 1.0f * em;
            ImVec4 ink(1, 1, 1, 0.22f);
            d->AddRectFilledMultiColor(ImVec2(wpos.x, rule_y), ImVec2(wpos.x + panel_w - 2 * em, rule_y + 1.0f),
                                       ImGui::GetColorU32(ink), ImGui::GetColorU32(ImVec4(ink.x, ink.y, ink.z, 0)),
                                       ImGui::GetColorU32(ImVec4(ink.x, ink.y, ink.z, 0)), ImGui::GetColorU32(ink));
            ImGui::SetCursorScreenPos(ImVec2(at.x, rule_y + 1.8f * em));
            const float nav_w = 11.0f * em;
            const float body_h = ImGui::GetContentRegionAvail().y;
            ImGui::BeginChild("##nav", ImVec2(nav_w, body_h), ImGuiChildFlags_NavFlattened);
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
            ImDrawList* nd = ImGui::GetWindowDrawList();
            const float item_h = 2.4f * em, hex_r = 0.55f * em, label = 0.95f * em;
            for (int at = 0; at < kPages; at++) {
                const int i = int(kPageOrder[at]);  // breakdown-recomp patch: the MenuTab at this place in the list
                if (want_tab == i) tab = i;
                ImVec2 p = ImGui::GetCursorScreenPos();
                char id[16];
                std::snprintf(id, sizeof(id), "##page%d", i);
                if (ImGui::Selectable(id, tab == i, 0, ImVec2(nav_w, item_h))) {
                    tab = i;
                    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) g_focus_page = true;
                }
                if (tab == i) ImGui::SetItemDefaultFocus();  // the controller starts on the page shown
                if (tab == i && g_focus_list) {  // left from the page: its own name, not the one level with the row
                    ImGuiContext& g = *ImGui::GetCurrentContext();
                    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());  // no activation, unlike
                    g.NavDisableHighlight = false;                                     // SetKeyboardFocusHere
                    g.NavDisableMouseHover = true;
                    g_focus_list = false;
                }
                if (ImGui::IsItemFocused() && (g_pad_pressed & input::kMenuRight)) {
                    tab = i;
                    g_focus_page = true;
                }
                bool sel = tab == i, hov = ImGui::IsItemHovered();
                float cy = p.y + item_h * 0.5f;
                if (sel) {  // the band runs in from the panel's edge, as the game's menu highlight does
                    ImU32 band = ImGui::GetColorU32(ImVec4(L.band.x, L.band.y, L.band.z, 0.55f));
                    ImU32 clear = ImGui::GetColorU32(ImVec4(L.band.x, L.band.y, L.band.z, 0));
                    ImGui::GetWindowDrawList()->PushClipRect(ImVec2(wpos.x, p.y), ImVec2(p.x + nav_w, p.y + item_h), false);
                    nd->AddRectFilledMultiColor(ImVec2(wpos.x, p.y + 0.25f * em), ImVec2(p.x + nav_w, p.y + item_h - 0.25f * em),
                                                band, clear, clear, band);
                    nd->PopClipRect();
                }
                ImU32 hex = sel ? ImGui::GetColorU32(L.accent)
                                : ImGui::GetColorU32(hov ? ImGuiCol_Text : ImGuiCol_TextDisabled);
                Hexagon(nd, ImVec2(p.x + hex_r + 0.1f * em, cy), hex_r, hex, sel, std::max(1.0f, 0.08f * em));
                ImU32 text = ImGui::GetColorU32(sel || hov ? ImGuiCol_Text : ImGuiCol_TextDisabled);
                DrawTracked(nd, ImVec2(p.x + hex_r * 2 + 0.9f * em, cy - label * 0.55f), label, text, kPageNames[i], 0.28f * em);
            }
            ImGui::PopStyleColor(3);
            NavFoot(s, video, nav_w, body_h, open);
            ImGui::EndChild();
            VersionTag(d, wpos, panel_w, at.x, H, em);
            ImGui::SameLine(0, 1.5f * em);
            ImGui::BeginChild("##body", ImVec2(0, body_h), ImGuiChildFlags_NavFlattened,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::BeginChild("##page", ImVec2(0, -foot_h), ImGuiChildFlags_NavFlattened);
            if (g_focus_page) {  // the page's first setting takes the controller's focus
                ImGui::SetKeyboardFocusHere();
                g_focus_page = false;
            }
            Page(s, tab);
            // breakdown-recomp patch (j, 2026-12-27): up or down past a page's first or last setting stays on that
            // setting. The page list beside it is flattened into the same controller moves (so right goes from a page
            // name into its page), which sent a down press at the foot of a page to the list's foot, onto Exit game.
            // Every row of the page has been scored by here: with none above or below, the move is dropped. Left
            // still goes to the page list, onto the shown page's name.
            {
                ImGuiContext& g = *ImGui::GetCurrentContext();
                if (g.NavMoveScoringItems && g.NavWindow == ImGui::GetCurrentWindow() && g.NavMoveResultLocal.ID == 0 &&
                    !(g.NavMoveFlags & ImGuiNavMoveFlags_IsTabbing)) {
                    if (g.NavMoveDir == ImGuiDir_Down || g.NavMoveDir == ImGuiDir_Up) ImGui::NavMoveRequestCancel();
                    // left into the page list goes to the page shown, whose name the list then selects
                    if (g.NavMoveDir == ImGuiDir_Left) {
                        ImGui::NavMoveRequestCancel();
                        g_focus_list = true;
                    }
                }
            }
            ImGui::EndChild();
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, st.ItemSpacing.y * 0.5f));
            HintText(hint_h);
            ImGui::EndChild();
        }
        want_tab = -1;

        // B closes the menu once nothing inside it (an open list, an item being edited) takes it
        bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !popup && !popup_before &&
            !g_capture.load() && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) && !ImGui::IsAnyItemActive()) {
            open = false;
            LOGR("settings menu: B on a controller closes it");
        }
        popup_before = popup;
    }
    ImGui::End();
    if (!open) {
        g_menu = false;
        LOGR("settings menu closed");
    }
}

}  // namespace

void ReserveTopRight(float right, float bottom) {
    g_top_right_x = right, g_top_right_bottom = bottom, g_top_right_frame = ImGui::GetFrameCount();
}

void Rows(bool on) {
    if (on == g_rows) return;
    if (!on) {
        ImGui::EndTable();
        g_rows = false;
        return;
    }
    char id[16];
    std::snprintf(id, sizeof(id), "##rows%d", g_rows_id++);
    // as wide on a page without a scrollbar as on one with it, so the controls line up from page to page
    float w = ImGui::GetContentRegionAvail().x;
    if (!ImGui::GetCurrentWindow()->ScrollbarY) w -= ImGui::GetStyle().ScrollbarSize;
    g_rows = ImGui::BeginTable(id, 2, ImGuiTableFlags_None, ImVec2(std::max(w, 1.0f), 0));
    if (g_rows) {
        ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##control", ImGuiTableColumnFlags_WidthFixed, 14.0f * ImGui::GetFontSize());
    }
}

bool Toggle(const char* id, bool& value) {
    float h = ImGui::GetFrameHeight() * 0.8f, w = h * 1.8f;
    ImVec2 at = ImGui::GetCursorScreenPos();
    at.y += (ImGui::GetFrameHeight() - h) * 0.5f;
    ImGui::SetCursorScreenPos(at);
    bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h));
    if (pressed) value = !value;
    ImGuiID iid = ImGui::GetItemID();
    ImRect bb(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImGui::RenderNavHighlight(bb, iid);
    bool hovered = ImGui::IsItemHovered();
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImU32 track = value ? ImGui::GetColorU32(ImGuiCol_SliderGrab)
                        : ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    d->AddRectFilled(bb.Min, bb.Max, track, h * 0.5f);
    float r = h * 0.5f - std::max(2.0f, h * 0.12f);
    ImVec2 knob(value ? bb.Max.x - h * 0.5f : bb.Min.x + h * 0.5f, bb.Min.y + h * 0.5f);
    d->AddCircleFilled(knob, r, ImGui::GetColorU32(value ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    return pressed;
}

bool Slider(const char* id, uint32_t& value, int lo, int hi, const char* format) {
    char text[32];
    std::snprintf(text, sizeof(text), format, int(value));
    const ImGuiStyle& st = ImGui::GetStyle();
    float text_w = 5.5f * ImGui::GetFontSize();  // "Game default" fits
    ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - text_w - st.ItemInnerSpacing.x, 1.0f));
    int v = int(value);
    bool changed = ImGui::SliderInt(id, &v, lo, hi, "", ImGuiSliderFlags_AlwaysClamp);
    if (changed) value = uint32_t(v);
    g_slider_hovered = ImGui::IsItemHovered();
    ImGui::SameLine(0, st.ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    return changed;
}

void Row(const char* label) {
    Rows(true);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    g_row_top = ImGui::GetCursorScreenPos().y;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-FLT_MIN);
}

void Hint(const char* text) {
    // the control under the mouse or selected with a pad or keys (IsItemHovered follows the selection while they
    // drive), or with the mouse anywhere along its row
    bool row = false;
    if (g_rows && MouseMode() && ImGui::IsWindowHovered()) {
        float y = ImGui::GetIO().MousePos.y;
        row = y >= g_row_top && y < ImGui::GetItemRectMax().y + ImGui::GetStyle().ItemSpacing.y;
    }
    if (row || ImGui::IsItemHovered() || g_slider_hovered) g_hint = text;
    g_slider_hovered = false;
}

void Heading(const char* text) {
    Rows(true);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y));
    ImGui::TextDisabled("%s", text);
    ImGui::TableNextColumn();
}

bool MenuOpen() { return g_menu.load(std::memory_order_relaxed); }
// breakdown-recomp patch (remappable controls): the keys stop moving through the menu too (the setting is read at the
// next frame's start, so a key pressed to bind is never also a move)
void CaptureMenuInput(bool on) {
    if (g_capture.exchange(on) == on) return;
    ImGuiIO& io = ImGui::GetIO();
    if (on) io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    else io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
}
void OpenMenuPage(int page) {
    if (page >= 0) g_open_page = page;
    g_menu = page >= 0;
    LOGR("settings menu %s by the test run", page >= 0 ? "opened" : "closed");
}
void ToggleMenu() {
    g_menu = !g_menu;
    LOGR("settings menu %s", g_menu ? "opened" : "closed");
}

void LoadMenuFont() {
    ImGuiIO& io = ImGui::GetIO();
    std::string path;
#ifdef _WIN32
    char dir[MAX_PATH];
    UINT n = GetWindowsDirectoryA(dir, MAX_PATH);
    if (n && n < MAX_PATH) path = std::string(dir) + "\\Fonts\\segoeui.ttf";
#else
    // breakdown-recomp patch (native Linux build): a sans serif the system has (the release may ship its own)
    for (const char* f : {"resources/menu.ttf", "/usr/share/fonts/noto/NotoSans-Regular.ttf",
                          "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
                          "/usr/share/fonts/google-noto/NotoSans-Regular.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf",
                          "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"}) {
        std::filesystem::path p = f[0] == '/' ? std::filesystem::path(f) : ExeDir() / f;
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            path = p.string();
            break;
        }
    }
#endif
    if (const char* f = std::getenv("BD_MENU_FONT")) path = f;  // another font, or a preview off Windows
    if (path.empty() || GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    static const ImWchar kRanges[] = {0x0020, 0x00FF, 0x2013, 0x2014, 0x2018, 0x201D, 0x2026, 0x2026, 0};
    g_font_loaded = io.Fonts->AddFontFromFileTTF(path.c_str(), kFontLoadPx, &cfg, kRanges) != nullptr;
    if (!g_font_loaded) io.Fonts->AddFontDefault();
    // breakdown-recomp patch (GitHub issue #4): the key caps' bold face, as the caps in the menus' icon textures use
    // (game/prompt_canvas.cpp), loaded at about the size a cap's letter has at 4K; the menu's font stays the first
    // (ImGui's default)
    std::vector<std::string> bold;
#ifdef _WIN32
    if (n && n < MAX_PATH) bold = {std::string(dir) + "\\Fonts\\segoeuib.ttf", std::string(dir) + "\\Fonts\\arialbd.ttf"};
#else
    for (const char* f : {"/usr/share/fonts/noto/NotoSans-Bold.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
                          "/usr/share/fonts/google-noto/NotoSans-Bold.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
                          "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                          "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf",
                          "/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
                          "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"})
        bold.push_back(f);
#endif
    for (const std::string& f : bold) {
        if (GetFileAttributesA(f.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        ImFontConfig caps;
        caps.OversampleH = 1;
        caps.OversampleV = 1;
        if ((g_cap_font = io.Fonts->AddFontFromFileTTF(f.c_str(), 64.0f, &caps, kRanges))) break;
    }
    // breakdown-recomp patch (GitHub issue #4): the game's own fonts (AddOverlayFont)
    for (ExtraFont& e : ExtraFonts()) {
        e.ranges.clear();
        std::sort(e.codes.begin(), e.codes.end());
        e.codes.erase(std::unique(e.codes.begin(), e.codes.end()), e.codes.end());
        for (uint32_t c : e.codes) {
            if (!c || c > 0xFFFF) continue;  // ImWchar is 16 bits here
            if (e.ranges.size() >= 2 && e.ranges.back() + 1 == c) e.ranges.back() = ImWchar(c);
            else e.ranges.insert(e.ranges.end(), {ImWchar(c), ImWchar(c)});
        }
        if (e.ranges.empty()) continue;
        e.ranges.push_back(0);
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;  // the caller's bytes
        cfg.OversampleH = 1;
        cfg.OversampleV = 1;
        cfg.PixelSnapH = true;
        ImFont* f = io.Fonts->AddFontFromMemoryTTF(const_cast<void*>(e.ttf), int(e.bytes), e.px, &cfg, e.ranges.data());
        if (e.out) *e.out = f;
        LOGR("overlay: game font of %zu bytes, %zu code points at %.0f px %s", e.bytes, e.codes.size(), e.px,
             f ? "loaded" : "not loaded");
    }
}
ImFont* KeyCapFont() { return g_cap_font; }
void AddOverlayFont(const void* ttf, size_t bytes, float px, std::vector<uint32_t> codes, ImFont** out) {
    if (out) *out = nullptr;
    if (ttf && bytes) ExtraFonts().push_back({ttf, bytes, px, std::move(codes), {}, out});
}

void DrawOverlay() {
    ImGuiIO& io = ImGui::GetIO();
    input::MenuPad pad = input::ReadMenuPad();
    if (pad.toggle) ToggleMenu();
    // which controller buttons reach the open menu (B closes it, LB and RB change the page)
    static uint32_t logged_buttons = 0;
    if (g_menu && pad.buttons != logged_buttons) LOGR("settings menu: controller buttons %03X", pad.buttons);
    logged_buttons = g_menu ? pad.buttons : 0;
    FeedControllers(pad);
    // readable from 720p to 4K: the font at kFontPx a 720-line display, the menu's sizes with it
    float scale = std::clamp(io.DisplaySize.y / 720.0f, 1.0f, 3.0f);
    io.FontGlobalScale = g_font_loaded ? scale * kFontPx / kFontLoadPx : scale;
    static float styled = 0;
    if (styled != scale) {
        Style(g_font_loaded ? scale * kFontPx / 13.0f : scale);
        styled = scale;
    }
    io.MouseDrawCursor = false;
    if (uint32_t o = Get().perf_overlay) FpsCounter(o >= 2);
    if (g_menu) Menu();
    else g_menu_drawn = false;
    if (!g_menu) CaptureMenuInput(false);  // breakdown-recomp patch: a binding still waiting is given up
}

}  // namespace app
