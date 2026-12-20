// the settings file beside the exe
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef _WIN32
#include "platform/linux/linux_host.h"
#endif

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "core/log.h"

namespace app {

namespace {

const char* kModes[] = {"fullscreen", "borderless", "windowed"};

std::filesystem::path File() { return Paths().settings / kGame.settings; }  // breakdown-recomp patch: Paths()

}  // namespace

Settings& Get() {
    static Settings s;
    return s;
}

void Load() {
    Settings& s = Get();
    toml::table t;
    if (Testing()) {
        // breakdown-recomp patch: a test run keeps the defaults (test_mode.cpp), but for the picture options its file
        // sets, to compare them
        for (const char* key : {"render_scale", "anisotropic_filtering", "anti_aliasing", "sharpening", "texture_detail",
                                "aspect_ratio", "msaa", "ai_textures", "perf_overlay", "upscaling"}) {
            std::string v = TestOption(key);
            if (v.empty()) continue;
            if (std::string(key) == "render_scale") t.insert(key, std::strtod(v.c_str(), nullptr));  // 1.5 too
            else t.insert(key, int64_t(std::strtoll(v.c_str(), nullptr, 10)));
        }
        if (TestOption("dump_textures") == "1") t.insert("dump_textures", true);  // to look at the game's own textures
        // breakdown-recomp patch: "texture_pack NAME" (a folder in textures\replacement) to check a pack
        if (std::string v = TestOption("texture_pack"); !v.empty()) t.insert("texture_pack", v);
        // breakdown-recomp patch (overnight audit): "vsync 0" to measure frame rates above the display's
        if (std::string v = TestOption("vsync"); !v.empty()) t.insert("vsync", v != "0");
        // and the title's own on/off settings a test file names (e.g. hide_black_bars 1)
        for (const Option& o : kGame.options)
            if (o.flag && !TestOption(o.key).empty()) t.insert(o.key, TestOption(o.key) == "1");
    } else {
        try {
            t = toml::parse_file(File().string());
        } catch (...) {
            return;
        }
    }
    std::string mode = t["display_mode"].value_or(std::string(kModes[uint32_t(s.display_mode)]));
    for (uint32_t i = 0; i < 3; i++)
        if (mode == kModes[i]) s.display_mode = DisplayMode(i);
    s.width = t["width"].value_or(s.width);
    s.height = t["height"].value_or(s.height);
    s.render_percent = t["render_percent"].value_or(s.render_percent);
    s.fps_cap = t["fps_cap"].value_or(s.fps_cap);
    s.vsync = t["vsync"].value_or(s.vsync);
    s.aniso = t["anisotropic_filtering"].value_or(s.aniso);
    s.custom_textures = t["custom_textures"].value_or(s.custom_textures);
    // breakdown-recomp patch: a folder's own name, never a path out of textures\replacement
    s.texture_pack = t["texture_pack"].value_or(s.texture_pack);
    if (s.texture_pack.find_first_of("/\\:") != std::string::npos || s.texture_pack == "." || s.texture_pack == "..")
        s.texture_pack.clear();
    s.dump_textures = t["dump_textures"].value_or(s.dump_textures);
    s.texture_dump_format = std::min(t["texture_dump_format"].value_or(s.texture_dump_format), 1u);
    s.join_ip = t["join_ip"].value_or(s.join_ip);
    // breakdown-recomp patch
    // a whole number in older files, 1.5 too since the F1 menu offers it
    s.render_scale = std::clamp(float(t["render_scale"].value_or(double(s.render_scale))), 0.0f, kMaxRenderScale);
    if (s.render_scale > 0 && s.render_scale < 1) s.render_scale = 1;
    s.perf_overlay = std::min(t["perf_overlay"].value_or(s.perf_overlay), 2u);
    s.diagnostics_log = t["diagnostics_log"].value_or(s.diagnostics_log);
    s.vblank_sync = std::min(t["vblank_sync"].value_or(s.vblank_sync), 1u);
    s.anti_aliasing = std::min(t["anti_aliasing"].value_or(s.anti_aliasing), 2u);
    s.sharpen = std::min(t["sharpening"].value_or(s.sharpen), 20u);
    s.upscaling = std::min(t["upscaling"].value_or(s.upscaling), 1u);  // breakdown-recomp patch (advanced graphics)
    s.texture_detail = std::min(t["texture_detail"].value_or(s.texture_detail), 15u);
    s.msaa = t["msaa"].value_or(s.msaa);  // breakdown-recomp patch: 2, 4 or 8, else off
    if (s.msaa != 2 && s.msaa != 4 && s.msaa != 8) s.msaa = 0;
    s.ai_textures = t["ai_textures"].value_or(s.ai_textures);  // breakdown-recomp patch: 2 or 4, else off
    // breakdown-recomp patch (j, 2026-12-12: "remove the 8x ai textures option now"): a test build's AI 8x is 4x
    if (s.ai_textures == 8) s.ai_textures = 4;
    if (s.ai_textures != 2 && s.ai_textures != 4) s.ai_textures = 0;
    s.refresh_hz = std::min(t["refresh_rate"].value_or(s.refresh_hz), 1000u);
    s.aspect_ratio = t["aspect_ratio"].value_or(s.aspect_ratio);
    if (s.aspect_ratio > kAspectLast) s.aspect_ratio = kAspectFill;  // as before 21:9 and 32:9 came
    for (const Option& o : kGame.options) {
        if (o.flag) *o.flag = t[o.key].value_or(*o.flag);
        else *o.value = t[o.key].value_or(*o.value);
    }
    if (kGame.load) kGame.load(&t);
}

namespace {

toml::table Table() {
    const Settings& s = Get();
    toml::table t{{"display_mode", kModes[uint32_t(s.display_mode)]},
                  {"width", int64_t(s.width)},
                  {"height", int64_t(s.height)},
                  {"render_percent", int64_t(s.render_percent)},
                  {"fps_cap", int64_t(s.fps_cap)},
                  {"vsync", s.vsync},
                  {"anisotropic_filtering", int64_t(s.aniso)},
                  {"custom_textures", s.custom_textures},
                  {"texture_pack", s.texture_pack},
                  {"dump_textures", s.dump_textures},
                  {"texture_dump_format", int64_t(s.texture_dump_format)},
                  {"join_ip", s.join_ip},
                  // breakdown-recomp patch
                  {"render_scale", double(s.render_scale)},
                  {"perf_overlay", int64_t(s.perf_overlay)},
                  {"diagnostics_log", s.diagnostics_log},
                  {"vblank_sync", int64_t(s.vblank_sync)},
                  {"anti_aliasing", int64_t(s.anti_aliasing)},
                  {"sharpening", int64_t(s.sharpen)},
                  {"upscaling", int64_t(s.upscaling)},
                  {"texture_detail", int64_t(s.texture_detail)},
                  {"msaa", int64_t(s.msaa)},
                  {"ai_textures", int64_t(s.ai_textures)},
                  {"refresh_rate", int64_t(s.refresh_hz)},
                  {"aspect_ratio", int64_t(s.aspect_ratio)}};
    for (const Option& o : kGame.options) {
        if (o.flag) t.insert(o.key, *o.flag);
        else t.insert(o.key, int64_t(*o.value));
    }
    if (kGame.save) kGame.save(&t);
    return t;
}

}  // namespace

void Save() {
    if (Testing()) return;  // breakdown-recomp patch: a test run leaves the player's settings alone
    // breakdown-recomp patch (overnight audit, after upstream b848b1b): written beside the real file and renamed over
    // it, so a crash or power cut mid save keeps the old settings instead of an empty file
    std::filesystem::path tmp = File();
    tmp += ".tmp";
    {
        std::ofstream f(tmp);
        f << Table() << "\n";
        f.close();
        if (!f) return;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, File(), ec);
    if (ec) LOGR("settings: could not save (%s)", ec.message().c_str());
}

// breakdown-recomp patch (overnight audit, 2026-12-06; j's wishlist): Alt+Enter and F11 switch between a window and
// the full screen mode last used (borderless until one was), saved like the menu's own change
void ToggleFullscreen() {
    Settings& s = Get();
    static DisplayMode last_full = DisplayMode::Borderless;
    if (s.display_mode == DisplayMode::Windowed) {
        s.display_mode = last_full;
    } else {
        last_full = s.display_mode;
        s.display_mode = DisplayMode::Windowed;
    }
    LOGR("display: %s (Alt+Enter or F11)", kModes[uint32_t(s.display_mode)]);
    Save();
    ApplyDisplay();
}

void LogSettings() {
    std::ostringstream text;
    text << Table();
    std::istringstream lines(text.str());
    LOGR("Settings:");
    for (std::string line; std::getline(lines, line);)
        if (!line.empty()) LOGR("  %s", line.c_str());
}

Mode Desktop() {
#ifndef _WIN32
    return linuxhost::DesktopMode();  // breakdown-recomp patch (native Linux build)
#else
    HMONITOR mon = MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(mon, &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm))
        return {dm.dmPelsWidth, dm.dmPelsHeight};
    return {uint32_t(GetSystemMetrics(SM_CXSCREEN)), uint32_t(GetSystemMetrics(SM_CYSCREEN))};
#endif
}

Mode Output() {
    const Settings& s = Get();
    if (s.width && s.height) return {s.width, s.height};
    // breakdown-recomp patch (j, 2026-12-07): a window at the Desktop size covered the whole screen; without a
    // resolution of its own it opens at the game's own 640 x 480
    if (s.display_mode == DisplayMode::Windowed) return {640, 480};
    return Desktop();
}

float FixedAspect(uint32_t aspect_ratio) {
    switch (aspect_ratio) {
        case kAspect169: return 16.0f / 9.0f;
        case kAspect219: return 21.0f / 9.0f;
        case kAspect329: return 32.0f / 9.0f;
        default: return 0;
    }
}

bool Widescreen() {
    const Settings& s = Get();
    if (s.aspect_ratio != kAspectFill) return FixedAspect(s.aspect_ratio) > 0;
    // asked per frame: the desktop mode lookup only runs when the resolution setting changes
    static std::atomic<uint64_t> key{~0ull};
    static std::atomic<bool> wide{true};
    uint64_t k = uint64_t(s.width) << 32 | s.height | uint64_t(s.display_mode) << 62;  // Output depends on the mode
    if (key.exchange(k) != k) {
        Mode m = Output();
        wide = m.width * 2 >= m.height * 3;  // 3:2 or wider
    }
    return wide;
}

float FrameCrop() {
    float c = kGame.frame_crop ? kGame.frame_crop() : 0;
    return std::clamp(c, 0.0f, 0.25f);
}

// how many times taller the frame's shown part is drawn than the whole frame would be: 1 without a crop
static float CropGrow() { return 1.0f / (1.0f - 2 * FrameCrop()); }

float PictureAspect() {
    if (float fixed = FixedAspect(Get().aspect_ratio)) return fixed;  // 16:9, 21:9, 32:9
    switch (Get().aspect_ratio) {
        case kAspectWide: return 4.0f / 3.0f * CropGrow() * WideView();
        case kAspectFill: return 0;
        default: return 4.0f / 3.0f * CropGrow();
    }
}

// Output for every frame: the desktop mode lookup reads the registry, so it runs again only when the resolution
// setting or the window's monitor changes
Mode CachedOutput() {
    struct Key {
        uint32_t width;
        uint32_t height;
        HMONITOR monitor;
        DisplayMode display_mode;  // breakdown-recomp patch: a window without a resolution is 640 x 480 (Output)
        bool operator==(const Key&) const = default;
    };
    static std::mutex lock;
    static Key key{};
    static Mode mode{};
    const Settings& s = Get();
#ifdef _WIN32
    Key now{s.width, s.height, MonitorFromWindow(static_cast<HWND>(Window()), MONITOR_DEFAULTTOPRIMARY), s.display_mode};
#else
    Key now{s.width, s.height, nullptr, s.display_mode};  // breakdown-recomp patch (native Linux build): the desktop mode is cheap here
#endif
    std::lock_guard<std::mutex> guard(lock);
    if (!(now == key) || !mode.height) {
        key = now;
        mode = Output();
    }
    return mode;
}

float WideView() {
    // breakdown-recomp patch: 16:9 is the same true widescreen at a fixed shape (bars on a display of another shape)
    // with part of the frame's height left off (FrameCrop) the rest fills the picture's height, so the 4:3 frame is
    // that much wider on screen and the view needs that much less widening
    // (21:9 and 32:9 the same way, j 2026-12-07)
    if (float fixed = FixedAspect(Get().aspect_ratio)) return std::max(1.0f, fixed / (4.0f / 3.0f) / CropGrow());
    if (Get().aspect_ratio != kAspectWide) return 1;
    Mode m = CachedOutput();
    if (!m.width || !m.height) return 1;
    // up to 32:9; a display narrower than 4:3 (5:4) keeps the 4:3 view
    return std::clamp(float(m.width) / float(m.height) / (4.0f / 3.0f) / CropGrow(), 1.0f, 8.0f / 3.0f);
}

float RenderScale(uint32_t guest_height) {
    // breakdown-recomp patch: a multiple of the title's own resolution (1, 1.5, 2, 3 in the menu)
    if (float n = Get().render_scale; n > 0) return std::min(n, kMaxRenderScale);
    // Auto: as many pixels as the picture gets on screen. The widescreen modes and Fill show the 4:3 render
    // wider than tall, so the shown width decides (3440x1440 renders 3440x2580 and is shrunk to the height)
    Mode m = CachedOutput();
    float aspect = PictureAspect();
    float shown_w = aspect > 0 ? std::min(float(m.width), m.height * aspect) : float(m.width);
    float h = std::max(float(m.height), shown_w * 0.75f) * (Get().render_percent / 100.0f);
    return guest_height ? std::max(h / guest_height, 0.1f) : 1.0f;
}

}  // namespace app
