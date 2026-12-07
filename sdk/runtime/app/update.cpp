// breakdown-recomp patch: F1 > Check for updates. The latest GitHub release of kGame.update_repo is read from the
// GitHub API (WinHTTP, no account, a plain User-Agent); a tag with higher numbers than this build's version is
// offered when it has a Breakdown-Windows-x64.zip (Breakdown.zip up to v0.8). Under RecompLauncher (RECOMPLAUNCHER=1)
// nothing is checked or installed: the launcher installs every release itself. Installing it, in a portable release only:
//   1. the zip is downloaded to resources\runtime\update\Breakdown.zip and unpacked into update\new with tar.exe;
//   2. it must hold Breakdown\Breakdown.exe;
//   3. the running Breakdown.exe is renamed Breakdown.old.exe (Windows allows renaming a running exe) and the new
//      one copied in, with README.txt, licenses\ and resources\runtime\compiler\, and (since v0.8.1) the .bat files,
//      recomplauncher.json and resources\runtime\pipelines.txt. resources\game, saves, settings and logs are never
//      touched;
//   4. the new exe starts with --setup --updated, which rebuilds the game code through the setup window, and this
//      one saves its settings and closes.
// A failure after step 3 puts Breakdown.exe back from Breakdown.old.exe. The next start removes Breakdown.old.exe and
// the update folder (CleanUpAfterUpdate).
//
// For tests without the menu: BREAKDOWN_UPDATE_URL replaces the API address (a local server's releases/latest JSON),
// and --check-updates [--install-update] runs the check, or the install without the restart, and exits.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>  // breakdown-recomp patch: OpenUpdatePage

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

#include "app/app.h"
#include "app/update.h"
#include "core/log.h"

#pragma comment(lib, "winhttp.lib")

namespace fs = std::filesystem;

namespace app {

namespace {

constexpr const char* kAsset = "Breakdown.zip";  // releases up to v0.8; also the download's name in the update folder
// breakdown-recomp patch: the release's name after v0.8, with the words RecompLauncher picks a system's file by
constexpr const char* kWindowsAsset = "Breakdown-Windows-x64.zip";

std::mutex g_mutex;
UpdateState g_state;
std::string g_asset_url;  // the latest release's Windows zip, once Available
std::string g_page_url;   // breakdown-recomp patch: its page (html_url), for OpenUpdatePage
bool g_busy = false;

void SetState(UpdateStage stage, const std::string& message = {}, float progress = 0) {
    std::lock_guard lock(g_mutex);
    g_state.stage = stage;
    g_state.message = message;
    g_state.progress = progress;
}

std::wstring Wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), w.data(), n);
    return w;
}

// ---- HTTP ----

struct Response {
    DWORD status = 0;  // 0: no answer (no connection, a bad address)
    std::string body;
    std::string error;  // why there is no answer
};

// GET url; with file, the body goes there instead (progress gets the share done, negative when the size is unknown)
Response Get(const std::string& url, const fs::path& file = {}, const std::function<void(float)>& progress = {}) {
    Response r;
    std::wstring wurl = Wide(url);
    URL_COMPONENTS uc{sizeof(uc)};
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    wchar_t extra[2048] = {};
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        r.error = "bad address " + url;
        return r;
    }
    std::wstring object = std::wstring(path) + extra;
    // the User-Agent names the program only: nothing about the player or the PC
    HINTERNET session = WinHttpOpen(L"Breakdown-PC-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        r.error = "WinHttpOpen failed (" + std::to_string(GetLastError()) + ")";
        return r;
    }
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 30000);
    HINTERNET connect = WinHttpConnect(session, host, uc.nPort, 0);
    HINTERNET req = connect ? WinHttpOpenRequest(connect, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                 WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                 uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                            : nullptr;
    // the API's JSON asks for its own type; a download (which redirects to GitHub's file host) takes anything
    const wchar_t* headers = file.empty() ? L"Accept: application/vnd.github+json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS;
    bool ok = req && WinHttpSendRequest(req, headers, file.empty() ? DWORD(-1) : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(req, nullptr);
    if (!ok) {
        r.error = "no answer from " + Utf8(host) + " (error " + std::to_string(GetLastError()) + ")";
    } else {
        DWORD size = sizeof(r.status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &r.status, &size, WINHTTP_NO_HEADER_INDEX);
        uint64_t total = 0;
        wchar_t len[32] = {};
        size = sizeof(len);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, len, &size,
                                WINHTTP_NO_HEADER_INDEX))
            total = std::wcstoull(len, nullptr, 10);
        std::ofstream out;
        bool to_file = !file.empty() && r.status == 200;
        if (to_file) out.open(file, std::ios::binary | std::ios::trunc);
        std::vector<char> buf(1 << 16);
        uint64_t got = 0;
        for (;;) {
            DWORD n = 0;
            if (!WinHttpReadData(req, buf.data(), DWORD(buf.size()), &n)) {
                r.error = "the download broke off (error " + std::to_string(GetLastError()) + ")";
                break;
            }
            if (!n) break;
            got += n;
            if (to_file) out.write(buf.data(), n);
            else r.body.append(buf.data(), n);
            if (progress) progress(total ? float(double(got) / double(total)) : -1.0f);
        }
        if (to_file && (!out || (total && got != total)) && r.error.empty()) r.error = "the download is incomplete";
    }
    if (req) WinHttpCloseHandle(req);
    if (connect) WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return r;
}

fs::path ExePath() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    return p;
}
fs::path OldExe() { return ExeDir() / (ExePath().stem().wstring() + L".old.exe"); }
fs::path UpdateDir() { return Paths().runtime / "update"; }

// breakdown-recomp patch (2026-12-07, v0.8.1): the package's files beside the executable's own that updaters up to
// v0.8 left out: the shipped pipeline list (resources\runtime\pipelines.txt, whose recipe version changes with the
// shaders, so a stale one preloads nothing), the two .bat files (v0.8's first "Check my Breakdown copy.bat" upset
// virus scanners) and recomplauncher.json. root is an unpacked package's Breakdown folder.
void CopyPackageExtras(const fs::path& root) {
    std::error_code ec;
    auto copy = [&](const fs::path& from, const fs::path& to) {
        if (!fs::is_regular_file(from, ec)) return;  // an older package without it
        fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
        if (ec) LOGR("update: copy %s: %s", Utf8(from.wstring()).c_str(), ec.message().c_str());
    };
    fs::path install = ExeDir();
    for (const char* name : {"Make a problem report.bat", "Check my Breakdown copy.bat", "recomplauncher.json"})
        copy(root / name, install / name);
    copy(root / "resources" / "runtime" / "pipelines.txt", Paths().runtime / "pipelines.txt");
}

// true when the two files hold the same bytes
bool SameFile(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (!fs::is_regular_file(a, ec) || !fs::is_regular_file(b, ec) || fs::file_size(a, ec) != fs::file_size(b, ec))
        return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    std::vector<char> ba(1 << 16), bb(1 << 16);
    while (fa && fb) {
        fa.read(ba.data(), std::streamsize(ba.size()));
        fb.read(bb.data(), std::streamsize(bb.size()));
        if (fa.gcount() != fb.gcount() || std::memcmp(ba.data(), bb.data(), size_t(fa.gcount())) != 0) return false;
    }
    return fa.eof() && fb.eof();
}

// ---- the check ----

UpdateStage Check() {
    std::string url = release::ApiUrl();
    if (url.empty()) {
        SetState(UpdateStage::Failed, "No update source");
        return UpdateStage::Failed;
    }
    LOGR("update: checking %s (this is %s)", url.c_str(), CurrentVersion().c_str());
    Response r = Get(url);
    if (!r.status) {
        LOGR("update: could not check: %s", r.error.c_str());
        SetState(UpdateStage::Failed, "Could not check for updates");
        return UpdateStage::Failed;
    }
    // no release yet, or the repository is still private: nothing to offer, not a failure
    if (r.status == 404) {
        LOGR("update: no releases yet (404)");
        SetState(UpdateStage::NoReleases);
        return UpdateStage::NoReleases;
    }
    if (r.status != 200) {
        LOGR("update: could not check: HTTP %lu", r.status);
        SetState(UpdateStage::Failed, "Could not check for updates");
        return UpdateStage::Failed;
    }
    std::string tag = release::JsonString(r.body, "tag_name"),
                asset = release::AssetUrl(r.body, {kWindowsAsset, kAsset});
    LOGR("update: latest release %s, %s", tag.empty() ? "(no tag)" : tag.c_str(),
         asset.empty() ? "no Windows zip" : asset.c_str());
    {
        std::lock_guard lock(g_mutex);
        g_state.latest = tag;
        g_asset_url = asset;
        g_page_url = release::PageUrl(r.body);
    }
    if (tag.empty() || !NewerVersion(tag, CurrentVersion()) || asset.empty()) {
        LOGR("update: up to date");
        SetState(UpdateStage::UpToDate);
        return UpdateStage::UpToDate;
    }
    LOGR("update: %s is newer than %s", tag.c_str(), CurrentVersion().c_str());
    SetState(UpdateStage::Available);
    return UpdateStage::Available;
}

// ---- the install ----

bool Fail(const std::string& why, const std::string& detail) {
    LOGR("update: failed: %s", detail.c_str());
    SetState(UpdateStage::Available, why);
    return false;
}

// steps 1 to 4 in the file's comment; restart false: everything but starting the new exe and closing (tests)
bool Install(bool restart) {
    std::string url;
    {
        std::lock_guard lock(g_mutex);
        url = g_asset_url;
    }
    std::error_code ec;
    fs::path dir = UpdateDir(), zip = dir / kAsset, unpacked = dir / "new";
    fs::remove_all(dir, ec);
    fs::create_directories(unpacked, ec);
    LOGR("update: downloading %s", url.c_str());
    SetState(UpdateStage::Downloading, {}, 0);
    Response r = Get(url, zip, [](float f) {
        std::lock_guard lock(g_mutex);
        g_state.progress = f;
    });
    if (r.status != 200 || !r.error.empty())
        return Fail("The download failed", "download: HTTP " + std::to_string(r.status) + " " + r.error);
    SetState(UpdateStage::Installing);
    int rc = RunTar(L"-x -f \"" + zip.wstring() + L"\" -C \"" + unpacked.wstring() + L"\"", 300000);
    fs::path root = unpacked / "Breakdown", exe_name = ExePath().filename(), fresh = root / exe_name;
    if (rc != 0 || !fs::is_regular_file(fresh, ec))
        return Fail("The download is not a Breakdown release",
                    "unpack: tar.exe " + std::to_string(rc) + ", " + Utf8(fresh.wstring()) + " missing");

    fs::path exe = ExePath(), old = OldExe(), install = ExeDir();
    fs::remove(old, ec);
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING))
        return Fail("Could not replace Breakdown.exe", "rename to " + Utf8(old.wstring()) + ": error " +
                                                           std::to_string(GetLastError()));
    auto copy = [&](const fs::path& from, const fs::path& to) {
        if (!fs::exists(from, ec)) return true;  // an older package without it
        fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec) LOGR("update: copy %s: %s", Utf8(from.wstring()).c_str(), ec.message().c_str());
        return !ec;
    };
    bool ok = copy(fresh, exe);
    if (ok) {
        // the rest is helpful but not essential: a failure there leaves the new exe in place
        copy(root / "README.txt", install / "README.txt");
        copy(root / "licenses", install / "licenses");
        if (Paths().portable) {
            fs::create_directories(Paths().runtime / "compiler", ec);
            copy(root / "resources" / "runtime" / "compiler", Paths().runtime / "compiler");
            CopyPackageExtras(root);  // breakdown-recomp patch (v0.8.1)
        }
    }
    if (!ok) {
        fs::remove(exe, ec);
        if (!MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING))
            LOGR("update: could not put Breakdown.exe back (error %lu): rename %s to Breakdown.exe by hand",
                 GetLastError(), Utf8(old.wstring()).c_str());
        return Fail("Could not install the update", "copying the new Breakdown.exe failed, the old one is back");
    }
    LOGR("update: installed %s", Utf8(exe.wstring()).c_str());
    if (!restart) {
        SetState(UpdateStage::UpToDate, "Installed");
        return true;
    }

    // the new exe opens the setup, which rebuilds the game code for it; this one closes
    std::wstring cmd = L"\"" + exe.wstring() + L"\" --setup --updated";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, install.c_str(), &si, &pi)) {
        LOGR("update: the new Breakdown.exe did not start (error %lu); it starts next time", GetLastError());
        SetState(UpdateStage::Restarting, "Installed: start Breakdown again");
        return true;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    SetState(UpdateStage::Restarting);
    LOGR("update: the new version is starting, closing this one");
    {
        std::lock_guard lock(UiLock());
        Save();
    }
    logx::Flush();
    PostMessageW(static_cast<HWND>(Window()), WM_CLOSE, 0, 0);
    return true;
}

// one worker at a time; the menu shows stage from now on
void Start(UpdateStage stage, std::function<void()> work) {
    {
        std::lock_guard lock(g_mutex);
        if (g_busy) return;
        g_busy = true;
        g_state.stage = stage;
        g_state.message.clear();
        g_state.progress = 0;
    }
    std::thread([work] {
        work();
        std::lock_guard lock(g_mutex);
        g_busy = false;
    }).detach();
}

}  // namespace

// breakdown-recomp patch: not under Wine: a Proton prefix has no tar.exe to unpack the zip (OpenUpdatePage instead)
bool CanInstallUpdates() { return Paths().portable && !OnWine(); }

// breakdown-recomp patch: the latest release's page in the browser (under Wine: xdg-open on the Linux side)
void OpenUpdatePage() {
    std::string page;
    {
        std::lock_guard lock(g_mutex);
        page = g_page_url;
    }
    if (page.empty() && kGame.update_repo && *kGame.update_repo)
        page = std::string("https://github.com/") + kGame.update_repo + "/releases/latest";
    if (page.empty()) return;
    LOGR("update: opening %s", page.c_str());
    std::wstring w(page.begin(), page.end());
    ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void CheckForUpdates() {
    // breakdown-recomp patch: RecompLauncher installs every release itself: GitHub is not asked
    if (FromRecompLauncher()) {
        LOGR("update: started by RecompLauncher, which keeps Breakdown up to date: not checking");
        SetState(UpdateStage::UpToDate, kLauncherUpdates);
        return;
    }
    Start(UpdateStage::Checking, [] { Check(); });
}

void InstallUpdate() {
    if (FromRecompLauncher()) return;  // breakdown-recomp patch
    if (!CanInstallUpdates() || Update().stage != UpdateStage::Available) return;
    Start(UpdateStage::Downloading, [] { Install(true); });
}

UpdateState Update() {
    std::lock_guard lock(g_mutex);
    return g_state;
}

void CleanUpAfterUpdate(bool updated) {
    std::error_code ec;
    fs::path old = OldExe();
    // started by an update: the old copy is closing; once its exe can be deleted it is gone (at most ten seconds)
    for (int i = 0; updated && i < 100 && fs::exists(old, ec) && !DeleteFileW(old.c_str()); i++) Sleep(100);
    if (fs::exists(old, ec)) DeleteFileW(old.c_str());
    // breakdown-recomp patch (v0.8.1): an update by an older copy (up to v0.8) brought only the exe, README, licenses
    // and the compiler; the rest of the package is still unpacked here. Taken from it when its exe is this one, so a
    // failed update's package never lands beside the old exe it fell back to.
    fs::path root = UpdateDir() / "new" / "Breakdown";
    if (Paths().portable && SameFile(root / ExePath().filename(), ExePath()))
        CopyPackageExtras(root);  // before the log is open: its copy errors are not logged
    fs::remove_all(UpdateDir(), ec);
}

int UpdateCommand(bool install) {
    // breakdown-recomp patch: never under RecompLauncher, which installs every release itself
    if (FromRecompLauncher()) {
        LOGR("update: --check-updates refused: started by RecompLauncher, which keeps Breakdown up to date");
        logx::Flush();
        return 2;
    }
    // the version comparison's own check, in the log
    if (!release::VersionChecks()) {
        logx::Flush();
        return 1;
    }
    UpdateStage stage = Check();
    int code = stage == UpdateStage::Available ? 10 : stage == UpdateStage::Failed ? 1 : 0;
    if (stage == UpdateStage::Available && install) {
        if (CanInstallUpdates()) code = Install(false) ? 20 : 1;
        else LOGR("update: --install-update needs a portable release (a resources folder beside the exe)");
    }
    LOGR("update: --check-updates ends with %d", code);
    logx::Flush();
    return code;
}

}  // namespace app
