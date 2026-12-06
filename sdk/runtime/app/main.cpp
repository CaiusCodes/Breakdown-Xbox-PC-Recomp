// the host: window, message loop, crash dumps; the game is described by app::kGame
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <timeapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cwchar>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>
#include <backends/imgui_impl_win32.h>

#include "app/app.h"
#include "app/overlay.h"  // breakdown-recomp patch
#include "app/update.h"  // breakdown-recomp patch
#include "core/diag.h"  // breakdown-recomp patch: F8 takes the frame capture too
#include "core/game_import.h"  // breakdown-recomp patch
#include "core/input.h"
#include "core/log.h"
#include "core/precise_sleep.h"  // breakdown-recomp patch (perf pass)
#include "gpu/backend.h"
#include "image_symbols.h"
#include "kernel/kernel.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace app {

namespace {

HWND g_hwnd = nullptr;
constexpr UINT kApplyDisplay = WM_APP + 1, kOpenWindow = WM_APP + 2;
bool g_mode_changed = false;
bool g_apply_posted = false;  // a display apply is waiting in the queue or running

// breakdown-recomp patch: an address as module+offset, which places it in a local copy of the same build
std::string Where(uint64_t addr) {
    HMODULE mod = nullptr;
    wchar_t path[MAX_PATH] = L"?";
    char out[MAX_PATH + 32];
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(addr), &mod) &&
        GetModuleFileNameW(mod, path, MAX_PATH)) {
        const wchar_t* name = std::wcsrchr(path, L'\\');
        std::snprintf(out, sizeof(out), "%ls+%llX", name ? name + 1 : path,
                      (unsigned long long)(addr - reinterpret_cast<uintptr_t>(mod)));
    } else {
        std::snprintf(out, sizeof(out), "%016llX", (unsigned long long)addr);
    }
    return out;
}

// breakdown-recomp patch: the crash itself and the host thread's call stack in the log, unwound from the exception's
// context with the modules' unwind tables (no symbols needed on the player's PC)
void LogHostCrash(EXCEPTION_POINTERS* e) {
    if (!e) {
        LOGE("crash: abort() on thread %lu", GetCurrentThreadId());
        return;
    }
    auto* r = e->ExceptionRecord;
    LOGE("crash: exception %08lX at %s on thread %lu", r->ExceptionCode, Where(uintptr_t(r->ExceptionAddress)).c_str(),
         GetCurrentThreadId());
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
        LOGE("crash: %s of %016llX", r->ExceptionInformation[0] == 8 ? "execute" : r->ExceptionInformation[0] ? "write" : "read",
             (unsigned long long)r->ExceptionInformation[1]);
    CONTEXT c = *e->ContextRecord;
    LOGE("crash: rax %016llX rbx %016llX rcx %016llX rdx %016llX rsp %016llX rbp %016llX rsi %016llX rdi %016llX",
         c.Rax, c.Rbx, c.Rcx, c.Rdx, c.Rsp, c.Rbp, c.Rsi, c.Rdi);
    for (int i = 0; i < 48 && c.Rip; i++) {
        LOGE("crash:   #%02d %s", i, Where(c.Rip).c_str());
        DWORD64 image = 0;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &image, nullptr);
        if (!fn) {
            // no unwind data: a leaf function or a call through a bad pointer, whose return address is at rsp
            MEMORY_BASIC_INFORMATION mb{};
            // (only the first frame may be one; beyond it the walk stops rather than guess)
            if (i > 0 || !VirtualQuery(reinterpret_cast<void*>(c.Rsp), &mb, sizeof(mb)) || mb.State != MEM_COMMIT ||
                (mb.Protect & (PAGE_READWRITE | PAGE_READONLY | PAGE_EXECUTE_READWRITE)) == 0 ||
                (mb.Protect & PAGE_GUARD))
                break;
            c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
            c.Rsp += 8;
            continue;
        }
        void* handler = nullptr;
        DWORD64 frame = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, c.Rip, fn, &c, &handler, &frame, nullptr);
    }
}

// crash dump in CrashDumps beside the exe
LONG WINAPI WriteCrashDump(EXCEPTION_POINTERS* e) {
    // breakdown-recomp patch: once, a crash while writing the dump does not start another
    static std::atomic<bool> once{false};
    if (once.exchange(true)) return EXCEPTION_CONTINUE_SEARCH;
    LogHostCrash(e);
    logx::Flush();
    // the dump holds no guest memory: the guest registers and return addresses go to the log
    if (kernel::Thread* t = kernel::Current(); e && t && t->ctx) {
        auto* r = e->ExceptionRecord;
        LOGE("exception %08lX at %p on guest thread %X", r->ExceptionCode, r->ExceptionAddress, t->id);
        if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2) {
            uint64_t va = r->ExceptionInformation[1], g = uint64_t(reinterpret_cast<uintptr_t>(kernel::g_base));
            LOGE("  %s %llX, guest %08llX", r->ExceptionInformation[0] ? "write" : "read", (unsigned long long)va,
                 (unsigned long long)(va - g));
        }
        kernel::LogGuestStack(*t->ctx, 256);
    }
    TestEnd("crashed");  // breakdown-recomp patch: a test run's result (test_mode.cpp)
    auto dir = Paths().logs / "CrashDumps";  // breakdown-recomp patch: Paths()
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[64];
    swprintf(name, 64, L"%ls.%04u.%02u.%02u_%02u.%02u.%02u.dmp", kGame.name, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
             t.wSecond);
    HANDLE f = CreateFileW((dir / name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return EXCEPTION_CONTINUE_SEARCH;
    MINIDUMP_EXCEPTION_INFORMATION info{GetCurrentThreadId(), e, FALSE};
    MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f,
                      MINIDUMP_TYPE(MiniDumpWithDataSegs | MiniDumpWithHandleData | MiniDumpWithThreadInfo |
                                    MiniDumpWithUnloadedModules | MiniDumpWithIndirectlyReferencedMemory),
                      e ? &info : nullptr, nullptr, nullptr);
    CloseHandle(f);
    LOGE("crash: dump written to %ls", (dir / name).c_str());
    logx::Flush();
    // breakdown-recomp patch: tell the player what to send (not in a test run, which must never wait)
    if (!Testing()) {
        wchar_t text[768];
        swprintf(text, 768,
                 L"%ls has crashed, sorry.\n\nA log and a crash dump were saved in\n%ls\n\nTo report it, start "
                 L"\"Make a problem report.bat\" in the %ls folder: it saves a zip on your Desktop to send.",
                 kGame.title, Paths().logs.c_str(), kGame.title);
        MessageBoxW(nullptr, text, kGame.short_title, MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// breakdown-recomp patch: CrashDumps keeps the newest kKeepDumps, at each start
void PruneCrashDumps() {
    constexpr size_t kKeepDumps = 5;
    std::error_code ec;
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> dumps;
    for (const auto& e : std::filesystem::directory_iterator(Paths().logs / "CrashDumps", ec))
        if (e.path().extension() == L".dmp") dumps.emplace_back(e.last_write_time(ec), e.path());
    if (dumps.size() <= kKeepDumps) return;
    std::sort(dumps.begin(), dumps.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t i = kKeepDumps; i < dumps.size(); i++) std::filesystem::remove(dumps[i].second, ec);
}

void DumpThreads() {
    gpu::g_capture = true;
    gpu::g_capture_log = true;
    for (auto& t : kernel::Threads())
        if (t->ctx) {
            LOGI("thread %X", t->id);
            kernel::LogGuestStack(*t->ctx, 32);
        }
}

// window thread only
void ApplyNow() {
    // breakdown-recomp patch: a test run's window: 480 x 360 inside, in the bottom right corner of the main display's
    // work area, never activated, no display mode change
    if (Testing()) {
        HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(mon, &mi);
        DWORD style = (WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX) | (IsWindowVisible(g_hwnd) ? WS_VISIBLE : 0);
        RECT r{0, 0, 480, 360};
        // breakdown-recomp patch: "window WxH" for pictures of the whole window (TestScreenDue)
        if (std::string ws = TestOption("window"); !ws.empty()) {
            long tw = 0, th = 0;
            if (sscanf(ws.c_str(), "%ldx%ld", &tw, &th) == 2 && tw >= 160 && th >= 120) r = RECT{0, 0, tw, th};
        }
        AdjustWindowRectEx(&r, style, FALSE, WS_EX_NOACTIVATE | WS_EX_APPWINDOW);
        int w = r.right - r.left, h = r.bottom - r.top;
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, style);
        SetWindowPos(g_hwnd, HWND_BOTTOM, mi.rcWork.right - w - 16, mi.rcWork.bottom - h - 16, w, h,
                     SWP_NOACTIVATE | SWP_FRAMECHANGED);
        return;
    }
    const Settings& s = Get();
    HMONITOR mon = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    if (g_mode_changed) {
        ChangeDisplaySettingsExW(mi.szDevice, nullptr, nullptr, 0, nullptr);
        g_mode_changed = false;
    }
    Mode out = Output();
    LONG_PTR visible = IsWindowVisible(g_hwnd) ? WS_VISIBLE : 0;  // a window held back for a splash or handover stays so
    DEVMODEW desktop{};
    desktop.dmSize = sizeof(desktop);
    EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &desktop);
    // the desktop's own size is no mode change: switching to it anyway blanks the screen for nothing
    // breakdown-recomp patch: nor its own refresh rate; another (refresh_hz) is a mode change at any size
    uint32_t want_w = s.width && s.height ? s.width : desktop.dmPelsWidth;
    uint32_t want_h = s.width && s.height ? s.height : desktop.dmPelsHeight;
    bool other_hz = s.refresh_hz && s.refresh_hz != desktop.dmDisplayFrequency;
    if (s.display_mode == DisplayMode::Fullscreen &&
        (want_w != desktop.dmPelsWidth || want_h != desktop.dmPelsHeight || other_hz)) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        dm.dmPelsWidth = want_w;
        dm.dmPelsHeight = want_h;
        dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
        if (other_hz) {
            dm.dmDisplayFrequency = s.refresh_hz;
            dm.dmFields |= DM_DISPLAYFREQUENCY;
        }
        g_mode_changed = ChangeDisplaySettingsExW(mi.szDevice, &dm, nullptr, CDS_FULLSCREEN, nullptr) == DISP_CHANGE_SUCCESSFUL;
        if (!g_mode_changed && other_hz) {
            // breakdown-recomp patch: a rate this size doesn't have: the size alone, at the display's choice of rate
            LOGR("display: no %u Hz at %ux%u, keeping the display's rate", s.refresh_hz, want_w, want_h);
            dm.dmFields &= ~DWORD(DM_DISPLAYFREQUENCY);
            if (want_w != desktop.dmPelsWidth || want_h != desktop.dmPelsHeight)
                g_mode_changed =
                    ChangeDisplaySettingsExW(mi.szDevice, &dm, nullptr, CDS_FULLSCREEN, nullptr) == DISP_CHANGE_SUCCESSFUL;
        }
        GetMonitorInfoW(mon, &mi);
    }
    if (s.display_mode == DisplayMode::Windowed) {
        RECT r{0, 0, LONG(out.width), LONG(out.height)};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        int w = r.right - r.left, h = r.bottom - r.top;
        const RECT& a = mi.rcWork;
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | visible);
        SetWindowPos(g_hwnd, HWND_NOTOPMOST, a.left + (a.right - a.left - w) / 2, a.top + (a.bottom - a.top - h) / 2, w, h,
                     SWP_FRAMECHANGED);
    } else {
        const RECT& m = mi.rcMonitor;
        SetWindowLongPtrW(g_hwnd, GWL_STYLE, WS_POPUP | visible);
        SetWindowPos(g_hwnd, HWND_NOTOPMOST, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_FRAMECHANGED);
    }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    {
        std::lock_guard lock(UiLock());
        if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    }
    if (intptr_t result = 0; kGame.message && kGame.message(hwnd, msg, wp, lp, &result)) return result;
    switch (msg) {
        case WM_KEYDOWN:
            if (wp == VK_F3) DumpThreads();
            if (wp == VK_F8 && !(lp & 0x40000000)) {  // breakdown-recomp patch: a play tester marks a bug
                MarkBug();
                // and, with a capture folder set (XBE_CAPTURE_DIR), the frame capture F3 takes: one key for both (j)
                if (!diag::CaptureDir().empty()) {
                    gpu::g_capture = true;
                    gpu::g_capture_log = true;
                    LOGR("bug mark: frame capture too (%s)", diag::CaptureDir().string().c_str());
                }
            }
            if (wp == VK_F1 && !(lp & 0x40000000)) ToggleMenu();  // breakdown-recomp patch: settings menu, not on repeats
            if (wp == VK_F11 && !(lp & 0x40000000) && !Testing()) ToggleFullscreen();  // breakdown-recomp patch
            // breakdown-recomp patch: F2 steps the performance overlay: off, FPS counter, counter and diagnostics
            if (wp == VK_F2 && !(lp & 0x40000000)) {
                Get().perf_overlay = (Get().perf_overlay + 1) % 3;
                Save();
            }
            return 0;
        case WM_SYSKEYDOWN:
            // breakdown-recomp patch (overnight audit): Alt+Enter, window <-> full screen (DXGI's own is off)
            if (wp == VK_RETURN && (lp & (1 << 29))) {
                if (!(lp & 0x40000000) && !Testing()) ToggleFullscreen();
                return 0;
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                // a changed display mode steps aside for the desktop, minimized, and comes back on return; not while
                // handing over to the next instance, which runs in the same mode
                if (g_mode_changed && !kernel::g_relaunching) {
                    MONITORINFOEXW mi{};
                    mi.cbSize = sizeof(mi);
                    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
                    ChangeDisplaySettingsExW(mi.szDevice, nullptr, nullptr, 0, nullptr);
                    g_mode_changed = false;
                    ShowWindow(hwnd, SW_MINIMIZE);
                }
            } else if (Get().display_mode == DisplayMode::Fullscreen &&
                       ((Get().width && Get().height) || Get().refresh_hz) && !g_mode_changed &&
                       IsWindowVisible(hwnd) && !g_apply_posted) {
                // once: restoring the window activates it again from inside the apply, and a second apply switched
                // the mode back and forth, after which presents were not taken for a while (the game stood still
                // until the next alt-tab)
                g_apply_posted = true;
                PostMessageW(hwnd, kApplyDisplay, 0, 0);
            }
            break;
        case kApplyDisplay:
            if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            ApplyNow();
            g_apply_posted = false;
            return 0;
        case kOpenWindow:
            CloseSplash();
            if (wp) ApplyNow();
            if (Testing()) {  // breakdown-recomp patch: a test run never takes the focus
                ShowWindow(hwnd, SW_SHOWNOACTIVATE);
                return 0;
            }
            ShowWindow(hwnd, SW_SHOW);
            SetForegroundWindow(hwnd);
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

std::filesystem::path ExeDir() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    return std::filesystem::path(p).parent_path();
}

int Instance() {
    static const int n = [] {
        const wchar_t* p = std::wcsstr(GetCommandLineW(), L"--instance");
        return p ? std::max(0, std::min(8, _wtoi(p + 10))) : 0;
    }();
    return n;
}

void* Window() { return g_hwnd; }

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

void ApplyDisplay() { PostMessageW(g_hwnd, kApplyDisplay, 0, 0); }
void OpenGameWindow(bool apply) { SendMessageW(g_hwnd, kOpenWindow, apply, 0); }

namespace {

// the game window's monitor's refresh rate, read again each second (a mode change, a move to another monitor); 0
// when unreadable
uint32_t RefreshRate() {
    static uint32_t rate = 0;
    static ULONGLONG next = 0;
    if (ULONGLONG now = GetTickCount64(); now >= next) {
        next = now + 1000;
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        rate = GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi) &&
                       EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1
                   ? mode.dmDisplayFrequency
                   : 0;
    }
    return rate;
}

}  // namespace

namespace {
std::atomic<uint32_t> g_title_fps{0};
}  // namespace

void SetTitleFps(uint32_t fps) { g_title_fps.store(fps, std::memory_order_relaxed); }

void Pace() {
    using clock = std::chrono::steady_clock;
    static clock::time_point next = clock::now();
    uint32_t cap = Get().fps_cap;
    if (cap == kFpsCapRefresh) cap = RefreshRate();
    if (uint32_t title = g_title_fps.load(std::memory_order_relaxed); cap && title > cap) cap = title;
    auto now = clock::now();
    if (!cap) {
        next = now;
        return;
    }
    auto period = std::chrono::nanoseconds(1000000000ull / cap);
    next += period;
    if (next < now - period) next = now;
    timing::SleepUntil(next);  // breakdown-recomp patch (perf pass): was 1 ms sleeps, then a 2 ms yield spin
}

}  // namespace app

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetUnhandledExceptionFilter(app::WriteCrashDump);
    std::signal(SIGABRT, [](int) { app::WriteCrashDump(nullptr); });
    timeBeginPeriod(1);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // one log a session: a relaunch into another image carries on its predecessor's
    bool relaunched = std::wcsstr(GetCommandLineW(), L"--relaunched") != nullptr;
    // breakdown-recomp patch: what an update left is removed first (update.cpp); --check-updates checks without a
    // window and exits, and --save-report writes a problem report and exits, both into their own log so the player's
    // is not rotated
    bool updated = std::wcsstr(GetCommandLineW(), L"--updated") != nullptr;
    bool check_updates = std::wcsstr(GetCommandLineW(), L"--check-updates") != nullptr;
    bool save_report = std::wcsstr(GetCommandLineW(), L"--save-report") != nullptr;
    bool check_copy = std::wcsstr(GetCommandLineW(), L"--check-copy") != nullptr;  // copy_check.cpp
    // breakdown-recomp patch: RecompLauncher's setup step (prepare.cpp), without a window, into its own log
    bool prepare = std::wcsstr(GetCommandLineW(), L"--prepare") != nullptr;
    if (!relaunched) app::CleanUpAfterUpdate(updated);
    std::string log = app::kGame.log;
    if (app::Instance() > 1) log += "-" + std::to_string(app::Instance());
    // breakdown-recomp patch: Paths(); a test run's log goes into its own folder (test_mode.cpp)
    if (app::Testing()) log += "-test";
    if (check_updates || save_report || check_copy) log += "-update";  // breakdown-recomp patch
    else if (prepare) log += "-prepare";                 // breakdown-recomp patch
    logx::Init((app::Testing() ? app::TestOut() : app::Paths().logs).string(), log, relaunched);
    if (!relaunched && !app::Testing()) app::PruneCrashDumps();  // breakdown-recomp patch
    if (save_report) return app::ReportCommand();  // breakdown-recomp patch
    if (check_copy) return app::CopyCheckCommand();  // breakdown-recomp patch
    if (prepare) return app::PrepareCommand();     // breakdown-recomp patch
    if (check_updates) {  // breakdown-recomp patch
        for (const std::string& l : app::SystemSummary()) LOGR("%s", l.c_str());
        return app::UpdateCommand(std::wcsstr(GetCommandLineW(), L"--install-update") != nullptr);
    }
    app::Load();
    if (app::kGame.init) app::kGame.init();
    if (relaunched && !logx::kVerbose) LOGR("Relaunched: %s", IMAGE_XBE);
    else app::LogSystem();
    if (updated) LOGR("Started by an update");  // breakdown-recomp patch

    // breakdown-recomp patch: a portable release opens its installer while the game is not imported or its code not
    // built for this exe (the first start, an update)
    app::GameFiles game;
    bool have_game = false;
    if (const gameimport::Profile* profile = app::kGame.profile; profile && app::Paths().portable) {
        bool imported = gameimport::Imported(app::Paths().game, *profile);
        if (imported) {
            if (!app::FindGame(game)) return 1;
            have_game = true;
        }
        // breakdown-recomp patch: a test run never opens the installer: the game must be imported beforehand; game code
        // out of date is built without a window (PrepareGameCode)
        if (app::Testing() && !imported) {
            LOGR("test: the game is not imported: start Breakdown normally once first");
            app::TestEnd("not set up: start the game normally once first");
            return 2;
        }
        // breakdown-recomp patch: the player can open it again on a set-up game (Shift held at start, or --setup)
        bool stale = imported && app::GameCodeStale(game);
        bool again = !relaunched && (std::wcsstr(GetCommandLineW(), L"--setup") || (GetAsyncKeyState(VK_SHIFT) & 0x8000));
        if (!app::Testing() && (!imported || stale || again)) {
            if (!app::RunSetup(*profile, game, have_game, imported && !stale)) return 0;
            have_game = true;
        }
    }
    if (!have_game && !app::FindGame(game)) return 1;
    if (!app::PrepareGameCode(game)) return 1;

    // breakdown-recomp patch: a test run has no splash (the window stays out of the way)
    bool splash = !app::Testing() && app::OpenSplash(), handover = app::StartHandover();

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = app::WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    // breakdown-recomp patch: the title bar takes the icon's own small image, not the large one shrunk
    wc.hIconSm = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                                GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = app::kGame.name;
    RegisterClassExW(&wc);
    // breakdown-recomp patch: a test run's window is never activated, and keeps its taskbar button
    app::g_hwnd = CreateWindowExW(app::Testing() ? WS_EX_NOACTIVATE | WS_EX_APPWINDOW : 0, wc.lpszClassName,
                                  app::kGame.title, WS_POPUP, 0, 0, 1280, 720, nullptr, nullptr, inst, nullptr);
    // behind a splash the window stays hidden until the game's first frame; handed over, it is set up hidden
    if (handover) {
        app::ApplyNow();
    } else if (!splash) {
        app::ApplyNow();
        ShowWindow(app::g_hwnd, app::Testing() ? SW_SHOWNOACTIVATE : SW_SHOW);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    app::LoadMenuFont();  // breakdown-recomp patch: Segoe UI for the overlay
    ImGui_ImplWin32_Init(app::g_hwnd);

    input::Init();
    if (app::kGame.window) app::kGame.window(app::g_hwnd);
    // breakdown-recomp patch: the hard disk in Paths().saves; a second instance's beside it with its number
    std::filesystem::path hdd = app::Paths().saves;
    if (app::Instance() > 1) hdd += std::to_wstring(app::Instance());
    if (app::Testing()) hdd = app::TestOut() / L"hdd";  // breakdown-recomp patch: a test run's own, fresh
    if (app::Instance())
        SetWindowTextW(app::g_hwnd, (std::wstring(app::kGame.title) + L" [" + std::to_wstring(app::Instance()) + L"]").c_str());
    if (app::Testing()) {  // breakdown-recomp patch
        SetWindowTextW(app::g_hwnd, (std::wstring(app::kGame.title) + L" [test]").c_str());
        app::TestStart();
    }
    if (!kernel::Boot(std::move(game.xbe), IMAGE_XBE, game.dir.string(), hdd.string())) {
        app::TestEnd("the game failed to start");  // breakdown-recomp patch
        if (app::Testing()) return 1;
        MessageBoxW(app::g_hwnd, L"The game failed to start, see the log in the logs folder.", app::kGame.short_title,
                    MB_ICONERROR);
        return 1;
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (app::g_mode_changed) ChangeDisplaySettingsW(nullptr, 0);
    app::TestEnd("closed before the end");  // breakdown-recomp patch: the window was closed (a finished run wrote its own)
    logx::Flush();
    kernel::Shutdown(0);
}
