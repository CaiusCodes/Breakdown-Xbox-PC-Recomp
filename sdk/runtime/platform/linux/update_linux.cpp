// breakdown-recomp patch (native Linux build): F1 > Check for updates on Linux, as app/update.cpp does on Windows. The
// latest GitHub release of kGame.update_repo is read with the system's curl (or wget), whose answer and downloads go
// to files; a tag with higher numbers than this build's version is offered when it has a Breakdown-Linux-x64.tar.gz.
// Under RecompLauncher (RECOMPLAUNCHER=1) nothing is checked or installed: the launcher installs every release itself.
// Installing it, in a portable release only:
//   1. the tar.gz is downloaded to resources/runtime/update and unpacked into update/new with tar;
//   2. it must hold Breakdown/Breakdown;
//   3. every file of the release is copied beside the one it replaces (<name>.update-new), then each is renamed over
//      the old one, the executable last. A rename leaves a running program's files alone (it keeps the old ones open),
//      so the game, its libraries and the compiler can all be replaced while it runs. resources/game, saves, settings,
//      logs and the compiler's work folder are never touched. The game code library built for the old executable
//      (resources/runtime/libBreakdown-code.so) is removed: the new executable loads the stand-in from lib/ and builds
//      its own in the build window, as at the first start;
//   4. the settings are saved, the main loop ends and the new executable replaces this process (StartUpdatedVersion,
//      exec with the same arguments and --updated), so Steam and Game Mode see the same game running.
// A failure before step 3's renames leaves the install as it was.
//
// For tests without the menu: BREAKDOWN_UPDATE_URL replaces the API address (a local server's releases/latest JSON),
// and --check-updates [--install-update] runs the check, or the install without the restart, and exits.
#include <SDL3/SDL.h>

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "app/app.h"
#include "app/update.h"
#include "core/log.h"
#include "platform/linux/linux_host.h"  // Args

extern char** environ;

namespace app {

namespace {

namespace fs = std::filesystem;

constexpr const char* kLinuxAsset = "Breakdown-Linux-x64.tar.gz";
constexpr const char* kUserAgent = "Breakdown-PC-updater";  // the program only: nothing about the player or the PC
constexpr const char* kNewSuffix = ".update-new";

std::mutex g_mutex;
UpdateState g_state;
std::string g_asset_url;  // the latest release's tar.gz, once Available
uint64_t g_asset_size = 0;
std::string g_page_url;
bool g_busy = false;
fs::path g_exe;           // this executable, as it was started (the update renames another file over it)
fs::path g_restart_exe;   // an installed update's executable, for StartUpdatedVersion

void SetState(UpdateStage stage, const std::string& message = {}, float progress = 0) {
    std::lock_guard lock(g_mutex);
    g_state.stage = stage;
    g_state.message = message;
    g_state.progress = progress;
}

fs::path ExePath() {
    if (g_exe.empty()) {
        std::error_code ec;
        g_exe = fs::read_symlink("/proc/self/exe", ec);
    }
    return g_exe;
}
fs::path UpdateDir() { return Paths().runtime / "update"; }

// ---- the system's programs ----

// a program on PATH, its full path; empty when there is none
std::string Tool(const char* name) {
    const char* path = std::getenv("PATH");
    std::stringstream dirs(path && *path ? path : "/usr/local/bin:/usr/bin:/bin");
    for (std::string dir; std::getline(dirs, dir, ':');) {
        if (dir.empty()) continue;
        std::string full = dir + "/" + name;
        if (access(full.c_str(), X_OK) == 0) return full;
    }
    return {};
}

// runs argv (argv[0] a full path) with its output into out and its errors into err; its exit code, -1 when it did not
// start or did not end normally. tick runs every 200 ms while it does: false ends it. The system's programs get the
// environment without LD_LIBRARY_PATH and LD_PRELOAD (Steam's runtime libraries are not theirs).
int Run(const std::vector<std::string>& argv, const fs::path& out, const fs::path& err,
        const std::function<bool()>& tick = {}) {
    // everything the child needs is made before fork: it only calls the system after it
    std::vector<char*> args;
    for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    std::vector<char*> env;
    for (char** e = environ; e && *e; e++)
        if (std::strncmp(*e, "LD_LIBRARY_PATH=", 16) != 0 && std::strncmp(*e, "LD_PRELOAD=", 11) != 0) env.push_back(*e);
    env.push_back(nullptr);
    int out_fd = open(out.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    int err_fd = open(err.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    int null_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);  // ends with the game
        if (getppid() != parent) _exit(127);
        if (null_fd >= 0) dup2(null_fd, 0);
        if (out_fd >= 0) dup2(out_fd, 1);
        if (err_fd >= 0) dup2(err_fd, 2);
        execve(args[0], args.data(), env.data());
        _exit(127);
    }
    for (int fd : {out_fd, err_fd, null_fd})
        if (fd >= 0) close(fd);
    if (pid < 0) return -1;
    int status = 0;
    for (;;) {
        pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid) break;
        if (done < 0) return -1;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        if (tick && !tick()) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            return -1;
        }
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

std::string ReadFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

std::string FirstLine(const std::string& s) {
    size_t end = s.find('\n');
    std::string line = s.substr(0, end);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    return line;
}

// ---- HTTP through curl or wget ----

struct Response {
    long status = 0;    // 0: no answer (no connection, a bad address, no program to ask with)
    std::string error;  // why there is no answer, or the download broke off
};

std::string Downloader() {
    static const std::string tool = [] {
        std::string t = Tool("curl");
        return t.empty() ? Tool("wget") : t;
    }();
    return tool;
}

// GET url into file (the redirects to GitHub's file host followed). json: the API's own type is asked for and a
// shorter time allowed; a download may take as long as it keeps moving. progress gets the share done every 200 ms
// when total is known.
Response Get(const std::string& url, const fs::path& file, bool json, uint64_t total = 0,
             const std::function<void(float)>& progress = {}) {
    Response r;
    std::string tool = Downloader();
    if (tool.empty()) {
        r.error = "neither curl nor wget was found";
        return r;
    }
    fs::path out = file.parent_path() / "http-out.txt", err = file.parent_path() / "http-err.txt";
    bool curl = fs::path(tool).filename() == "curl";
    std::vector<std::string> argv{tool};
    if (curl) {
        argv.insert(argv.end(), {"-sS", "-L", "-A", kUserAgent, "--connect-timeout", "15", "-o", file.string(), "-w",
                                 "%{http_code}"});
        if (json) argv.insert(argv.end(), {"-H", "Accept: application/vnd.github+json", "--max-time", "60"});
        else argv.insert(argv.end(), {"--speed-limit", "1", "--speed-time", "60"});
    } else {
        // wget: the server's answers (-S) on its error output, the last one's status read from there
        argv.insert(argv.end(), {"-S", "--progress=dot:giga", "-U", kUserAgent, "--timeout=60", "--tries=2", "-O",
                                 file.string()});
        if (json) argv.push_back("--header=Accept: application/vnd.github+json");
    }
    argv.push_back(url);
    auto tick = [&] {
        if (progress && total) {
            std::error_code ec;
            uint64_t got = fs::file_size(file, ec);
            if (!ec) progress(float(double(got) / double(total)));
        }
        return true;
    };
    int rc = Run(argv, out, err, tick);
    std::string errors = ReadFile(err);
    if (curl) {
        r.status = std::strtol(ReadFile(out).c_str(), nullptr, 10);
    } else {
        // the status lines only ("  HTTP/1.1 200 OK"): a header may hold "HTTP/" too (Server: SimpleHTTP/0.6)
        std::istringstream lines(errors);
        for (std::string line; std::getline(lines, line);) {
            size_t at = line.find_first_not_of(' ');
            if (at == std::string::npos || line.compare(at, 5, "HTTP/") != 0) continue;
            size_t sp = line.find(' ', at);
            if (sp != std::string::npos) r.status = std::strtol(line.c_str() + sp + 1, nullptr, 10);
        }
    }
    if (rc != 0 || !r.status) {
        // curl's own message is its error output's first line; wget's is its last
        std::string why = curl ? FirstLine(errors) : errors;
        if (!curl) {
            while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
            why = why.substr(why.find_last_of('\n') == std::string::npos ? 0 : why.find_last_of('\n') + 1);
        }
        r.error = fs::path(tool).filename().string() + " exit " + std::to_string(rc) + (why.empty() ? "" : ": " + why);
        // wget ends with 8 on an HTTP error with the status known: that answer stands, no transfer error
        if (!curl && rc == 8 && r.status) r.error.clear();
        if (curl && rc == 0) r.error.clear();
        if (rc == 0 && !r.status) r.error = "no status from " + fs::path(tool).filename().string();
    }
    if (!json && r.status == 200 && r.error.empty() && total) {
        std::error_code ec;
        if (fs::file_size(file, ec) != total) r.error = "the download is incomplete";
    }
    std::error_code ec;
    fs::remove(out, ec);
    fs::remove(err, ec);
    return r;
}

// ---- the check ----

UpdateStage Check() {
    std::string url = release::ApiUrl();
    if (url.empty()) {
        SetState(UpdateStage::Failed, "No update source");
        return UpdateStage::Failed;
    }
    LOGR("update: checking %s (this is %s)", url.c_str(), CurrentVersion().c_str());
    std::error_code ec;
    fs::create_directories(UpdateDir(), ec);
    fs::path answer = UpdateDir() / "latest.json";
    Response r = Get(url, answer, true);
    std::string body = ReadFile(answer);
    fs::remove(answer, ec);
    if (!r.status || !r.error.empty()) {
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
        LOGR("update: could not check: HTTP %ld", r.status);
        SetState(UpdateStage::Failed, "Could not check for updates");
        return UpdateStage::Failed;
    }
    std::string tag = release::JsonString(body, "tag_name"), asset = release::AssetUrl(body, {kLinuxAsset});
    LOGR("update: latest release %s, %s", tag.empty() ? "(no tag)" : tag.c_str(),
         asset.empty() ? "no Linux tar.gz" : asset.c_str());
    {
        std::lock_guard lock(g_mutex);
        g_state.latest = tag;
        g_asset_url = asset;
        g_asset_size = asset.empty() ? 0 : release::AssetSize(body, asset);
        g_page_url = release::PageUrl(body);
    }
    // a build without a version (made outside a git checkout) cannot tell: every release would look newer
    if (CurrentVersion().empty()) {
        LOGR("update: this build has no version number: not offering %s", tag.c_str());
        SetState(UpdateStage::UpToDate);
        return UpdateStage::UpToDate;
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

// what the release's files leave alone: the player's things and what this PC built
bool Kept(const fs::path& rel) {
    std::string r = rel.generic_string();
    for (const char* dir : {"resources/game", "resources/settings", "resources/saves", "resources/logs",
                            "resources/runtime/compiler/work", "resources/runtime/update"})
        if (r == dir || r.rfind(std::string(dir) + "/", 0) == 0) return true;
    return false;
}

// steps 1 to 4 in the file's comment; restart false: everything but ending the game (tests)
bool Install(bool restart) {
    std::string url;
    uint64_t total;
    {
        std::lock_guard lock(g_mutex);
        url = g_asset_url;
        total = g_asset_size;
    }
    std::error_code ec;
    fs::path dir = UpdateDir(), archive = dir / kLinuxAsset, unpacked = dir / "new";
    fs::remove_all(dir, ec);
    fs::create_directories(unpacked, ec);
    LOGR("update: downloading %s (%llu bytes)", url.c_str(), (unsigned long long)total);
    SetState(UpdateStage::Downloading, {}, total ? 0.0f : -1.0f);
    Response r = Get(url, archive, false, total, [](float f) {
        std::lock_guard lock(g_mutex);
        g_state.progress = std::min(f, 1.0f);
    });
    if (r.status != 200 || !r.error.empty())
        return Fail("The download failed", "download: HTTP " + std::to_string(r.status) + " " + r.error);

    SetState(UpdateStage::Installing);
    std::string tar = Tool("tar");
    if (tar.empty()) return Fail("Could not unpack the update", "no tar on PATH");
    int rc = Run({tar, "-xzf", archive.string(), "-C", unpacked.string()}, dir / "tar-out.txt", dir / "tar-err.txt");
    fs::path root = unpacked / "Breakdown", exe = ExePath(), fresh = root / exe.filename();
    if (rc != 0 || !fs::is_regular_file(fresh, ec))
        return Fail("The download is not a Breakdown release",
                    "unpack: tar " + std::to_string(rc) + " (" + FirstLine(ReadFile(dir / "tar-err.txt")) + "), " +
                        fresh.string() + " missing");
    fs::remove(archive, ec);  // the space back before the copies

    // the copies beside the old files; any failure removes them all and leaves the install as it was
    fs::path install = ExeDir();
    struct Item {
        fs::path temp, target;
    };
    std::vector<Item> items;
    Item exe_item;
    auto undo = [&] {
        std::error_code e;
        for (const Item& i : items) fs::remove(i.temp, e);
        if (!exe_item.temp.empty()) fs::remove(exe_item.temp, e);
    };
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        fs::path rel = it->path().lexically_relative(root);
        if (Kept(rel)) {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        fs::path target = install / rel;
        if (it->is_directory(ec)) {
            fs::create_directories(target, ec);
            if (ec) break;
            continue;
        }
        if (!it->is_regular_file(ec)) continue;  // the release has no links or other kinds
        Item item{target, target};
        item.temp += kNewSuffix;
        fs::copy_file(it->path(), item.temp, fs::copy_options::overwrite_existing, ec);
        if (!ec) fs::permissions(item.temp, it->status(ec).permissions(), ec);
        if (ec) {
            LOGR("update: copy %s: %s", rel.string().c_str(), ec.message().c_str());
            break;
        }
        if (rel == exe.filename()) exe_item = item;
        else items.push_back(item);
    }
    if (ec || exe_item.temp.empty()) {
        undo();
        return Fail("Could not install the update", "copying the new files failed: " + ec.message());
    }

    // the renames: the new files take the old ones' names, the executable last
    for (const Item& i : items) {
        fs::rename(i.temp, i.target, ec);
        if (ec) {
            LOGR("update: rename %s: %s", i.target.string().c_str(), ec.message().c_str());
            undo();
            return Fail("Could not install the update", "renaming the new files failed");
        }
    }
    // the game code built for the old executable: the new one builds its own (it may not even load with it)
    fs::remove(Paths().runtime / "libBreakdown-code.so", ec);
    fs::rename(exe_item.temp, exe, ec);
    if (ec) {
        undo();
        return Fail("Could not install the update", "replacing " + exe.string() + ": " + ec.message());
    }
    LOGR("update: installed %zu files, %s", items.size() + 1, exe.string().c_str());
    fs::remove_all(dir, ec);
    if (!restart) {
        SetState(UpdateStage::UpToDate, "Installed");
        return true;
    }

    // the game ends and the new executable takes the process over (StartUpdatedVersion, after the main loop)
    {
        std::lock_guard lock(g_mutex);
        g_restart_exe = exe;
    }
    SetState(UpdateStage::Restarting);
    LOGR("update: closing this version to start the new one");
    {
        std::lock_guard lock(UiLock());
        Save();
    }
    logx::Flush();
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    if (!SDL_PushEvent(&quit)) {
        LOGR("update: the game could not be closed (%s): start Breakdown again", SDL_GetError());
        SetState(UpdateStage::Restarting, "Installed: start Breakdown again");
    }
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

// a portable release (a resources folder beside the executable) with curl or wget to download with
bool CanInstallUpdates() { return Paths().portable && !Downloader().empty(); }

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
    if (!SDL_OpenURL(page.c_str())) LOGR("update: no browser opened (%s)", SDL_GetError());
}

void CheckForUpdates() {
    // breakdown-recomp patch: RecompLauncher installs every release itself: GitHub is not asked
    if (FromRecompLauncher()) {
        LOGR("update: started by RecompLauncher, which keeps Breakdown up to date: not checking");
        SetState(UpdateStage::UpToDate, kLauncherUpdates);
        return;
    }
    // nothing to ask GitHub with: the release page, as before this updater
    if (Downloader().empty()) {
        LOGR("update: neither curl nor wget was found: opening the release page");
        SetState(UpdateStage::UpToDate, "See the release page");
        OpenUpdatePage();
        return;
    }
    Start(UpdateStage::Checking, [] { Check(); });
}

void InstallUpdate() {
    if (FromRecompLauncher()) return;
    if (!CanInstallUpdates() || Update().stage != UpdateStage::Available) return;
    Start(UpdateStage::Downloading, [] { Install(true); });
}

UpdateState Update() {
    std::lock_guard lock(g_mutex);
    return g_state;
}

void CleanUpAfterUpdate(bool updated) {
    ExePath();  // this executable's path, before an update puts another file in its place
    std::error_code ec;
    fs::remove_all(UpdateDir(), ec);
    (void)updated;  // nothing to wait for: the old version is this same process
}

void StartUpdatedVersion() {
    fs::path exe;
    {
        std::lock_guard lock(g_mutex);
        exe = g_restart_exe;
    }
    if (exe.empty()) return;
    std::vector<std::string> args{exe.string()};
    for (const std::string& a : Args())
        if (a != "--updated" && a != "--relaunched") args.push_back(a);
    args.push_back("--updated");
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    LOGR("update: starting %s", exe.string().c_str());
    logx::Flush();
    // every file this process has open (the display's and the sound's connections, the GPU) closes with the exec,
    // whether or not its library asked for that: a connection left open would keep the old window up
    std::vector<int> fds;
    std::error_code ec;
    for (auto& e : fs::directory_iterator("/proc/self/fd", ec)) {
        int fd = std::atoi(e.path().filename().c_str());
        if (fd > 2) fds.push_back(fd);
    }
    for (int fd : fds) {
        int flags = fcntl(fd, F_GETFD);
        if (flags >= 0) fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
    execv(exe.c_str(), argv.data());
    LOGR("update: the new version did not start (%s): start Breakdown again", std::strerror(errno));
    logx::Flush();
}

int UpdateCommand(bool install) {
    if (FromRecompLauncher()) {
        LOGR("update: --check-updates refused: started by RecompLauncher, which keeps Breakdown up to date");
        logx::Flush();
        return 2;
    }
    if (!release::VersionChecks()) {
        logx::Flush();
        return 1;
    }
    UpdateStage stage = Check();
    int code = stage == UpdateStage::Available ? 10 : stage == UpdateStage::Failed ? 1 : 0;
    if (stage == UpdateStage::Available && install) {
        if (CanInstallUpdates()) code = Install(false) ? 20 : 1;
        else LOGR("update: --install-update needs a portable release (a resources folder beside the executable)");
    }
    LOGR("update: --check-updates ends with %d", code);
    logx::Flush();
    return code;
}

}  // namespace app
