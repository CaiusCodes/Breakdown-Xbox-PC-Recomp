// breakdown-recomp patch: the PC overlay every title gets: FPS counter, frame timing diagnostics and the settings
// menu (F1). Only settings the runtime applies are offered; each applies at once and is saved to the settings file.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>  // NavDisableMouseHover: a pad or the keys drive the menu, not the mouse

#include "app/app.h"
#include "app/overlay.h"
#include "core/frame_stats.h"
#include "core/input.h"
#include "core/log.h"

#pragma comment(lib, "psapi.lib")

namespace app {

namespace {

std::atomic<bool> g_menu{false};
bool g_menu_drawn = false;  // the menu window was up last frame (render thread)

struct Resolution {
    uint32_t w, h;
    bool operator==(const Resolution&) const = default;
};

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

void Changed(bool display = false) {
    Save();
    if (display) ApplyDisplay();
}

// the menu font: Segoe UI from Windows' fonts at a large size, drawn smaller (FontGlobalScale) so it stays sharp up
// to 4K; ImGui's own font when it is missing
constexpr float kFontLoadPx = 34.0f;
constexpr float kFontPx = 17.0f;  // at 720p, scaled with the display's height up to 3x
bool g_font_loaded = false;

// ---- the menu's rows (app.h): a page is a table of names and controls; Hint fills the foot line ----
bool g_rows = false;     // a rows table is open
int g_rows_id = 0;       // tables this frame
float g_row_top = 0;     // the current row's top, screen y
std::string g_hint;      // the hovered or selected row's description, this frame
bool g_slider_hovered = false;  // Slider's handle is under the mouse or selected (its value text is the last item)

bool MouseMode() { return !ImGui::GetCurrentContext()->NavDisableMouseHover; }

// breakdown-recomp patch: a minimal look, neutral greys on near black with Breakdown's red as the one accent; sizes
// scaled with the font
void Style(float scale) {
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    st.WindowRounding = 6;
    st.ChildRounding = 0;
    st.FrameRounding = 4;
    st.PopupRounding = 4;
    st.GrabRounding = 4;
    st.TabRounding = 4;
    st.ScrollbarRounding = 4;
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
    st.CellPadding = ImVec2(4, 3);
    st.ScrollbarSize = 10;
    st.GrabMinSize = 10;
    st.WindowTitleAlign = ImVec2(0.0f, 0.5f);
    st.SelectableTextAlign = ImVec2(0.0f, 0.5f);
    st.ScaleAllSizes(scale);
    auto rgb = [](int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); };
    auto white = [](float a) { return ImVec4(1, 1, 1, a); };
    const ImVec4 accent = rgb(196, 30, 38), accent_hi = rgb(226, 58, 62), none = ImVec4(0, 0, 0, 0);
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = rgb(236, 236, 236);
    c[ImGuiCol_TextDisabled] = rgb(138, 138, 142);
    c[ImGuiCol_WindowBg] = rgb(15, 15, 17);
    c[ImGuiCol_ChildBg] = none;
    c[ImGuiCol_PopupBg] = rgb(24, 24, 27);
    c[ImGuiCol_Border] = white(0.08f);
    c[ImGuiCol_BorderShadow] = none;
    c[ImGuiCol_FrameBg] = white(0.06f);
    c[ImGuiCol_FrameBgHovered] = white(0.10f);
    c[ImGuiCol_FrameBgActive] = white(0.14f);
    c[ImGuiCol_TitleBg] = rgb(15, 15, 17);
    c[ImGuiCol_TitleBgActive] = rgb(15, 15, 17);
    c[ImGuiCol_TitleBgCollapsed] = rgb(15, 15, 17);
    c[ImGuiCol_ScrollbarBg] = none;
    c[ImGuiCol_ScrollbarGrab] = white(0.12f);
    c[ImGuiCol_ScrollbarGrabHovered] = white(0.20f);
    c[ImGuiCol_ScrollbarGrabActive] = white(0.28f);
    c[ImGuiCol_CheckMark] = accent_hi;
    c[ImGuiCol_SliderGrab] = accent;
    c[ImGuiCol_SliderGrabActive] = accent_hi;
    c[ImGuiCol_Button] = white(0.06f);
    c[ImGuiCol_ButtonHovered] = white(0.12f);
    c[ImGuiCol_ButtonActive] = white(0.18f);
    c[ImGuiCol_Header] = white(0.08f);
    c[ImGuiCol_HeaderHovered] = white(0.12f);
    c[ImGuiCol_HeaderActive] = white(0.16f);
    c[ImGuiCol_Separator] = white(0.08f);
    c[ImGuiCol_SeparatorHovered] = white(0.08f);
    c[ImGuiCol_SeparatorActive] = white(0.08f);
    c[ImGuiCol_ResizeGrip] = none;
    c[ImGuiCol_ResizeGripHovered] = none;
    c[ImGuiCol_ResizeGripActive] = none;
    c[ImGuiCol_Tab] = none;
    c[ImGuiCol_TabHovered] = white(0.08f);
    c[ImGuiCol_TabSelected] = white(0.05f);
    c[ImGuiCol_TabSelectedOverline] = accent;
    c[ImGuiCol_TabDimmed] = none;
    c[ImGuiCol_TabDimmedSelected] = white(0.05f);
    c[ImGuiCol_TabDimmedSelectedOverline] = accent;
    c[ImGuiCol_TableHeaderBg] = none;
    c[ImGuiCol_TableBorderStrong] = white(0.08f);
    c[ImGuiCol_TableBorderLight] = white(0.05f);
    c[ImGuiCol_TableRowBg] = none;
    c[ImGuiCol_TableRowBgAlt] = white(0.025f);
    c[ImGuiCol_PlotLines] = accent_hi;
    c[ImGuiCol_PlotLinesHovered] = rgb(255, 120, 100);
    c[ImGuiCol_TextSelectedBg] = rgb(196, 30, 38, 0.45f);
    c[ImGuiCol_NavHighlight] = accent_hi;
    c[ImGuiCol_ModalWindowDimBg] = rgb(0, 0, 0, 0.5f);
}

// the selected tab's line under the tab bar: drawn by hand, ImGui draws the bar's line in the tab colour
void TabUnderline() {
    ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    float t = std::max(2.0f, ImGui::GetFontSize() * 0.12f);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(lo.x, hi.y - t), ImVec2(hi.x, hi.y),
                                              ImGui::GetColorU32(ImGuiCol_TabSelectedOverline));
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
    bool changed = ImGui::Checkbox("##v", &value);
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

void FpsCounter(bool detailed) {
    framestats::Summary s = framestats::Title().Summarize(120);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    float em = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImVec2(0.6f * em, 0.6f * em), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.45f);
    if (!ImGui::Begin("##fps", nullptr, flags)) {
        ImGui::End();
        return;
    }
    ImGui::Text("%.0f FPS  %.1f ms", s.avg_fps, s.avg_ms);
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
void FeedControllers(const input::MenuPad& m) {
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    constexpr std::pair<ImGuiKey, uint32_t> kKeys[] = {
        {ImGuiKey_GamepadFaceDown, input::kMenuA},  {ImGuiKey_GamepadFaceRight, input::kMenuB},
        {ImGuiKey_GamepadFaceLeft, input::kMenuX},  {ImGuiKey_GamepadFaceUp, input::kMenuY},
        {ImGuiKey_GamepadDpadUp, input::kMenuUp},   {ImGuiKey_GamepadDpadDown, input::kMenuDown},
        {ImGuiKey_GamepadDpadLeft, input::kMenuLeft}, {ImGuiKey_GamepadDpadRight, input::kMenuRight},
        {ImGuiKey_GamepadL1, input::kMenuLB},       {ImGuiKey_GamepadR1, input::kMenuRB}};
    for (auto [key, bit] : kKeys) io.AddKeyEvent(key, (m.buttons & bit) != 0);
    auto stick = [&](ImGuiKey key, float v) { io.AddKeyAnalogEvent(key, v > 0.3f, std::clamp(v, 0.0f, 1.0f)); };
    stick(ImGuiKey_GamepadLStickLeft, -m.lx);
    stick(ImGuiKey_GamepadLStickRight, m.lx);
    stick(ImGuiKey_GamepadLStickUp, m.ly);
    stick(ImGuiKey_GamepadLStickDown, -m.ly);
}

void DisplayPage(Settings& s) {
    if (RowChoice<DisplayMode>("Display mode", s.display_mode,
                               {{"Fullscreen", DisplayMode::Fullscreen},
                                {"Borderless", DisplayMode::Borderless},
                                {"Windowed", DisplayMode::Windowed}},
                               "Fullscreen switches the display's mode; Borderless covers the screen with a window."))
        Changed(true);
    static std::vector<Resolution> modes;
    if (ImGui::IsWindowAppearing() || modes.empty()) modes = Resolutions();
    std::vector<std::pair<std::string, Resolution>> res{{"Desktop", {0, 0}}};
    for (auto& m : modes) res.push_back({std::to_string(m.w) + " x " + std::to_string(m.h), m});
    Resolution cur{s.width, s.height};
    if (RowChoice<Resolution>(s.display_mode == DisplayMode::Windowed ? "Window size" : "Resolution", cur, res,
                              "The output size. The game's own picture size is Render scale, under Graphics.")) {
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
        for (uint32_t r : rates) hz.push_back({std::to_string(r) + " Hz" + (EvenFor60(r) ? "  (even)" : ""), r});
        std::string hint = std::string("Rates marked even show every 60 fps frame for the same time.") + pacing;
        if (RowChoice<uint32_t>("Refresh rate", s.refresh_hz, hz, hint.c_str())) Changed(true);
    }
    // breakdown-recomp patch: Breakdown draws 4:3 whatever the console reports: Widescreen widens its camera
    // (src/game/widescreen.cpp), the stretched shapes stretch the 4:3 picture
    if (RowChoice<uint32_t>("Aspect ratio", s.aspect_ratio,
                            {{"Widescreen", kAspectWide},
                             {"4:3 (original)", kAspect43},
                             {"16:9", kAspect169},
                             {"Stretch to fill", kAspectFill}},
                            "Widescreen shows more of the scene at the sides in your screen's shape, up to 32:9; 16:9 "
                            "does the same at 16:9, with bars on other shapes. The HUD, menus and movies stay 4:3."))
        Changed();
    std::string vsync = std::string("Frames wait for the display, so the picture never tears.") + pacing;
    if (RowCheck("V-Sync", s.vsync, vsync.c_str())) Changed();
    if (RowChoice<uint32_t>("Frame-rate limit", s.fps_cap,
                            {{"Off", 0}, {"Display refresh rate", kFpsCapRefresh}, {"30", 30}, {"60", 60},
                             {"120", 120}, {"144", 144}},
                            "Only a cap: the game keeps its own speed at any frame rate, and a game frame rate above "
                            "the limit lifts it."))
        Changed();
}

void GraphicsPage(Settings& s) {
    std::vector<std::pair<std::string, uint32_t>> scales{{"Auto", 0}};
    for (uint32_t i = 1; i <= kMaxRenderScale; i++) {
        char name[48];
        std::snprintf(name, sizeof(name), "%ux  (%u x %u)", i, 640 * i, 480 * i);
        scales.push_back({name, i});
    }
    if (RowChoice<uint32_t>("Render scale", s.render_scale, scales,
                            "The size the game is drawn at. Auto follows the output resolution; above it, edges are "
                            "smoothed too (supersampling).")) {
        if (!s.render_scale) s.render_percent = 100;
        Changed();
    }
    if (RowChoice<uint32_t>("Anisotropic filtering", s.aniso,
                            {{"Game default", 0}, {"2x", 2}, {"4x", 4}, {"8x", 8}, {"16x", 16}},
                            "Keeps floors and walls sharp at a slant."))
        Changed();
    if (RowChoice<uint32_t>("Anti-aliasing", s.anti_aliasing, {{"Off", 0}, {"FXAA", 1}, {"SMAA", 2}},
                            "Smooths jagged edges on the finished picture. SMAA is sharper than FXAA."))
        Changed();
    if (RowSlider("Sharpening", s.sharpen, 0, 20, s.sharpen ? "%d" : "Off",
                  "AMD's contrast-adaptive sharpening (RCAS) on the finished picture."))
        Changed();
    if (RowSlider("Texture sharpness", s.texture_detail, 0, 15, s.texture_detail ? "+%d" : "Game default",
                  "Uses sharper texture levels at a distance (a mip bias up to -1.5). High values can shimmer while "
                  "moving; anisotropic filtering helps."))
        Changed();
    Heading("Performance");
    if (RowChoice<uint32_t>("Performance overlay", s.perf_overlay, {{"Off", 0}, {"FPS", 1}, {"FPS and timing", 2}},
                            "Shown in the top left corner. F2 turns the FPS counter on and off."))
        Changed();
    if (RowCheck("Frame timing in the log", s.diagnostics_log, "Writes frame timing to the log every 10 seconds."))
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
    s.sharpen = d.sharpen;
    s.texture_detail = d.texture_detail;
    s.refresh_hz = d.refresh_hz;
    s.aspect_ratio = d.aspect_ratio;
    Changed(true);
}

void Menu() {
    Settings& s = Get();
    ImGuiIO& io = ImGui::GetIO();
    const float em = ImGui::GetFontSize();
    const ImGuiStyle& st = ImGui::GetStyle();
    ImVec2 size(std::min(34.0f * em, io.DisplaySize.x - 2 * em), std::min(28.0f * em, io.DisplaySize.y - 2 * em));
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    if (!g_menu_drawn) ImGui::SetNextWindowFocus();  // a controller can move in it at once
    g_menu_drawn = true;
    static bool popup_before = false;  // B that closed a list this frame must not close the menu too
    static int tab = 0, want_tab = -1;  // the page shown, kept while the menu is closed
    bool open = true;
    g_hint.clear();
    g_rows_id = 0;
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (ImGui::Begin("Settings##breakdown-recomp", nullptr, flags)) {
        // the header: the name, and on the right the page's reset and the close
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Settings");
        const bool video = tab == int(MenuTab::Display) || tab == int(MenuTab::Graphics);
        const char* reset = "Reset";
        const char* close = "Close  F1";
        auto button_w = [&](const char* t) { return ImGui::CalcTextSize(t).x + st.FramePadding.x * 2; };
        float right = button_w(close) + (video ? button_w(reset) + st.ItemSpacing.x : 0);
        ImGui::SameLine(ImGui::GetContentRegionMax().x - right);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (video) {
            if (ImGui::Button(reset)) ResetVideo(s);
            Hint("Puts every Display and Graphics setting back to its default.");
            ImGui::SameLine();
        }
        if (ImGui::Button(close)) open = false;
        Hint("Closes the menu. On a controller: B, or Back and Start together.");
        ImGui::PopStyleColor(2);

        // LB and RB change the page
        constexpr int kTabs = 4;
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) want_tab = (tab + kTabs - 1) % kTabs;
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) want_tab = (tab + 1) % kTabs;
            if (want_tab >= 0) LOGR("settings menu: LB or RB on a controller, page %d", want_tab);
        }
        const float hint_h = ImGui::GetTextLineHeight() * 3 + st.ItemSpacing.y;  // three lines of description
        const float foot_h = hint_h + st.ItemSpacing.y * 3;
        if (ImGui::BeginTabBar("##pages", ImGuiTabBarFlags_NoTooltip | ImGuiTabBarFlags_FittingPolicyResizeDown)) {
            constexpr const char* kNames[kTabs] = {"Display", "Graphics", "Game", "Controls"};
            for (int i = 0; i < kTabs; i++) {
                ImGuiTabItemFlags tf = want_tab == i ? ImGuiTabItemFlags_SetSelected : 0;
                bool shown = ImGui::BeginTabItem(kNames[i], nullptr, tf);
                if (shown) TabUnderline();
                if (!shown) continue;
                tab = i;
                ImGui::Dummy(ImVec2(0, st.ItemSpacing.y * 0.5f));
                ImGui::BeginChild("##page", ImVec2(0, -foot_h), ImGuiChildFlags_NavFlattened);
                Rows(true);
                MenuTab page = MenuTab(i);
                if (page == MenuTab::Display) DisplayPage(s);
                if (page == MenuTab::Graphics) GraphicsPage(s);
                if (kGame.menu) kGame.menu(page);  // breakdown-recomp patch: the game's rows
                Rows(false);
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        want_tab = -1;

        // the foot: the description of the row under the mouse or selected
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - st.WindowPadding.y - foot_h);
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, st.ItemSpacing.y * 0.5f));
        ImGui::BeginChild("##hint", ImVec2(0, hint_h), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);
        ImGui::PushTextWrapPos(0);
        if (!g_hint.empty())
            ImGui::TextUnformatted(g_hint.c_str());
        else
            ImGui::TextDisabled("Point at a setting to see what it does. On a controller: A changes, B closes, LB "
                                "and RB change the page.");
        ImGui::PopTextWrapPos();
        ImGui::EndChild();

        // B closes the menu once nothing inside it (an open list, an item being edited) takes it
        bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !popup && !popup_before &&
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) && !ImGui::IsAnyItemActive()) {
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
#endif
    if (const char* f = std::getenv("BD_MENU_FONT")) path = f;  // another font, or a preview off Windows
    if (path.empty() || GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    static const ImWchar kRanges[] = {0x0020, 0x00FF, 0x2013, 0x2014, 0x2018, 0x201D, 0x2026, 0x2026, 0};
    g_font_loaded = io.Fonts->AddFontFromFileTTF(path.c_str(), kFontLoadPx, &cfg, kRanges) != nullptr;
    if (!g_font_loaded) io.Fonts->AddFontDefault();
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
}

}  // namespace app
