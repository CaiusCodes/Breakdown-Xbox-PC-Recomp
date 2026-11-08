// breakdown-recomp patch: F1 > Report a problem. A zip on the Desktop, Breakdown-report-YYYYMMDD-HHMMSS.zip, holds
// what a bug report needs: the logs (this session's and the four before), the newest crash dumps, settings.toml and an
// info.txt with the version and the machine. Explorer then shows it and the browser opens the issues page, so the
// player only has to attach it. The work runs on its own thread; the game keeps running.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

#include "app/app.h"
#include "app/update.h"
#include "core/log.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace fs = std::filesystem;

namespace app {

namespace {

constexpr size_t kDumps = 3;  // the newest crash dumps in a report

std::mutex g_mutex;
ReportState g_state;

void Set(bool busy, const std::string& message) {
    std::lock_guard lock(g_mutex);
    g_state.busy = busy;
    g_state.message = message;
}

fs::path Desktop() {
    PWSTR p = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}

// the files of dir with this extension, newest first
std::vector<fs::path> Newest(const fs::path& dir, const wchar_t* ext) {
    std::vector<std::pair<fs::file_time_type, fs::path>> found;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.is_regular_file(ec) && e.path().extension() == ext) found.emplace_back(e.last_write_time(ec), e.path());
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<fs::path> out;
    for (auto& f : found) out.push_back(f.second);
    return out;
}

// open: Explorer and the issues page afterwards (not for --save-report)
void Work(bool open) {
    LOGR("report: making a problem report");
    logx::Flush();
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[32];
    swprintf(stamp, 32, L"%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    // BREAKDOWN_REPORT_DIR: another folder than the Desktop, for tests
    const char* dir = std::getenv("BREAKDOWN_REPORT_DIR");
    fs::path desktop = dir && *dir ? fs::path(dir) : Desktop();
    if (desktop.empty()) {
        LOGR("report: the Desktop folder was not found");
        Set(false, "Could not find your Desktop folder");
        return;
    }
    fs::path zip = desktop / (std::wstring(L"Breakdown-report-") + stamp + L".zip");

    // everything is gathered in a temporary folder first, then zipped from there in one go
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    fs::path stage = fs::path(tmp) / (std::wstring(L"Breakdown-report-") + stamp);
    std::error_code ec;
    fs::remove_all(stage, ec);
    fs::create_directories(stage / "logs", ec);
    std::vector<std::wstring> entries;
    size_t logs = 0, dumps = 0;
    for (const fs::path& f : Newest(Paths().logs, L".log"))
        if (fs::copy_file(f, stage / "logs" / f.filename(), fs::copy_options::overwrite_existing, ec)) logs++;
    if (logs) entries.push_back(L"logs");
    std::vector<fs::path> dmp = Newest(Paths().logs / "CrashDumps", L".dmp");
    if (!dmp.empty()) {
        fs::create_directories(stage / "CrashDumps", ec);
        for (size_t i = 0; i < dmp.size() && i < kDumps; i++)
            if (fs::copy_file(dmp[i], stage / "CrashDumps" / dmp[i].filename(), fs::copy_options::overwrite_existing, ec))
                dumps++;
        entries.push_back(L"CrashDumps");
    }
    if (fs::copy_file(Paths().settings / kGame.settings, stage / kGame.settings, fs::copy_options::overwrite_existing, ec))
        entries.push_back(fs::path(kGame.settings).wstring());
    // breakdown-recomp patch: F8's bug marks (bug_mark.cpp) and the menu's "What happened?" text
    size_t marks = 0;
    if (fs::is_directory(BugDir(), ec)) {
        fs::create_directories(stage / "bugs", ec);
        for (const auto& e : fs::directory_iterator(BugDir(), ec))
            if (e.is_regular_file(ec) && fs::copy_file(e.path(), stage / "bugs" / e.path().filename(),
                                                       fs::copy_options::overwrite_existing, ec) &&
                e.path().extension() == L".txt")
                marks++;
        entries.push_back(L"bugs");
    }
    if (std::string note = BugNote(); !note.empty()) {
        std::ofstream(stage / "note.txt") << note << "\n";
        entries.push_back(L"note.txt");
    }
    {
        std::ofstream info(stage / "info.txt");
        for (const std::string& line : SystemSummary()) info << line << "\n";
        info << "Logs: " << logs << ", crash dumps: " << dumps << " of " << dmp.size() << ", bug marks: " << marks
             << " (" << BugMarks() << " this session)\n";
    }
    entries.push_back(L"info.txt");

    std::wstring args = L"-a -c -f \"" + zip.wstring() + L"\" -C \"" + stage.wstring() + L"\"";
    for (const std::wstring& e : entries) args += L" \"" + e + L"\"";
    int rc = RunTar(args, 120000);
    fs::remove_all(stage, ec);
    if (rc != 0 || !fs::exists(zip, ec)) {
        LOGR("report: tar.exe failed (%d) writing %s", rc, Utf8(zip.wstring()).c_str());
        Set(false, "Could not write the report, see the log");
        return;
    }
    LOGR("report: %s, %zu logs, %zu crash dumps, %zu bug marks", Utf8(zip.wstring()).c_str(), logs, dumps, marks);
    Set(false, "Report saved to your Desktop");
    if (!open) return;

    // the zip selected in Explorer, then the page to attach it to
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::wstring select = L"/select,\"" + zip.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", select.c_str(), nullptr, SW_SHOWNORMAL);
    if (kGame.issues_url && *kGame.issues_url)
        ShellExecuteA(nullptr, "open", kGame.issues_url, nullptr, nullptr, SW_SHOWNORMAL);
    CoUninitialize();
}

}  // namespace

std::string Utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

int RunTar(const std::wstring& args, unsigned timeout_ms) {
    wchar_t sys[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH) return -1;
    fs::path tar = fs::path(sys) / L"tar.exe";
    std::wstring cmd = L"\"" + tar.wstring() + L"\" " + args;
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(tar.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                        nullptr, nullptr, &si, &pi)) {
        LOGR("tar.exe did not start (error %lu)", GetLastError());
        return -1;
    }
    DWORD code = DWORD(-1);
    if (WaitForSingleObject(pi.hProcess, timeout_ms) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return int(code);
}

void SaveReport() {
    {
        std::lock_guard lock(g_mutex);
        if (g_state.busy) return;
        g_state.busy = true;
        g_state.message = "Saving the report...";
    }
    std::thread(Work, true).detach();
}

int ReportCommand() {
    Work(false);
    logx::Flush();
    return Report().message == "Report saved to your Desktop" ? 0 : 1;
}

ReportState Report() {
    std::lock_guard lock(g_mutex);
    return g_state;
}

}  // namespace app
