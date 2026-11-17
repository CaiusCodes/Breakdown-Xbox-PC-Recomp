#pragma once
#include <cstdlib>
#include <filesystem>
#include <string>

// diagnostics switched on by environment variables, read once
namespace diag {

// XBE_PERF set: perf log lines once a second and the read-backs named
inline bool Perf() {
    static const bool on = std::getenv("XBE_PERF") != nullptr;
    return on;
}

// breakdown-recomp patch (j, 2026-11-17): F1 > Report a problem > Detailed captures: F8 (and F3) also save the frame's
// draws, every draw's constants and the picture after each see-through draw into the logs folder's captures, as the
// XBE_CAPTURE_* variables below do; set by the runtime from the setting, read live
inline bool g_detailed = false;
inline std::filesystem::path g_detailed_dir;  // <logs>/captures

// XBE_CAPTURE_DIR: where F3 saves a frame, empty: F3 does not capture
inline const std::filesystem::path& CaptureDir() {
    static const std::filesystem::path dir = [] {
#ifdef _WIN32
        const wchar_t* v = _wgetenv(L"XBE_CAPTURE_DIR");
#else
        const char* v = std::getenv("XBE_CAPTURE_DIR");
#endif
        return v ? std::filesystem::path(v) : std::filesystem::path();
    }();
    if (dir.empty() && g_detailed) return g_detailed_dir;
    return dir;
}

// every draw's constants in a capture (XBE_CAPTURE_CONSTANTS, or detailed captures)
inline bool CaptureConstants() {
    static const bool env = std::getenv("XBE_CAPTURE_CONSTANTS") != nullptr;
    return env || g_detailed;
}

// the target after each blended draw (XBE_CAPTURE_STEPS; "all": after every draw), or detailed captures
inline int CaptureSteps() {
    static const int env = [] {
        const char* v = std::getenv("XBE_CAPTURE_STEPS");
        return !v ? 0 : std::string(v) == "all" ? 2 : 1;
    }();
    return env ? env : g_detailed ? 1 : 0;
}

}  // namespace diag
