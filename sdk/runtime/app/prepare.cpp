// breakdown-recomp patch: --prepare, the setup step RecompLauncher runs (recomplauncher.json, update.h PrepareCommand).
// It does what the setup window does on Play, without a window or questions: the player's copy (--game=<disc image or
// folder>) is checked and copied into resources/game, the game's code is built for this PC, and a settings file with
// the defaults is written when there is none (the launcher starts the game itself, past the setup window). Each step
// prints "progress <0..1> <text>" on stdout, in UTF-8, and goes to the log (Breakdown-prepare.log).
//   - set up already (imported, code current): "progress 1 Already built", with or without a copy
//   - imported but the code is out of date (a new release): built again from resources/game, no copy needed
//   - a copy that is not one this build takes: "wrong-input game <reason>", exit 2
//   - not imported and no copy given: exit 3
// resources/runtime/prepared.txt is removed before any work and written once the game is ready to play: the json's
// "done" names it, so a step cut short never looks finished.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include "platform/linux/game_code_linux.h"
#include "platform/linux/linux_host.h"
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "app/app.h"
#include "app/update.h"
#include "core/game_import.h"
#include "core/log.h"

namespace app {

namespace {

namespace fs = std::filesystem;

constexpr char kXbe[] = "default.xbe";
constexpr char kPrepared[] = "prepared.txt";

// a line for the launcher (stdout, which it pipes; with nothing attached the write does nothing) and the log
void Say(const std::string& line) {
    std::string out = line + "\n";
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written = 0;
    if (h && h != INVALID_HANDLE_VALUE) WriteFile(h, out.data(), DWORD(out.size()), &written, nullptr);
#else
    std::fwrite(out.data(), 1, out.size(), stdout);
    std::fflush(stdout);
#endif
    LOGR("prepare: %s", line.c_str());
}

void Step(double fraction, const std::string& text) {
    char number[16];
    std::snprintf(number, sizeof(number), "%.3f", std::clamp(fraction, 0.0, 1.0));
    Say(std::string("progress ") + number + " " + text);
}

// a long step's progress: a line when the text changes, the share moves by 2% or 10 seconds pass
struct Reporter {
    std::string last;
    double last_fraction = -1;
    std::chrono::steady_clock::time_point at{};
    void operator()(double fraction, const std::string& text) {
        auto now = std::chrono::steady_clock::now();
        if (text == last && fraction - last_fraction < 0.02 && now - at < std::chrono::seconds(10)) return;
        last = text;
        last_fraction = fraction;
        at = now;
        Step(fraction, text);
    }
};

int Finish(int code, const std::string& last) {
    if (!last.empty()) Say(last);
    LOGR("prepare: ends with %d", code);
    logx::Flush();
    return code;
}

std::string Name(const fs::path& p) { return Utf8(p.filename().wstring()); }

// the copy given: --game=<path>, one argument so the launcher can leave it out when the player has no copy any more;
// --game <path> too, for a person at a command line
fs::path GameArg() {
    fs::path out;
#ifdef _WIN32
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; i++) {
        std::wstring a = argv[i];
        if (a.rfind(L"--game=", 0) == 0) out = a.substr(7);
        else if (a == L"--game" && i + 1 < argc) out = argv[++i];
    }
    if (argv) LocalFree(argv);
#else
    const std::vector<std::string>& args = Args();
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i].rfind("--game=", 0) == 0) out = args[i].substr(7);
        else if (args[i] == "--game" && i + 1 < args.size()) out = args[++i];
    }
#endif
    return out;
}

// one at a time: the game's own build holds the same mutex (game_code.cpp, PrepareGameCode), so a copy of the game
// started meanwhile waits for this; on Linux a lock on a file in resources/runtime
class OneAtATime {
public:
    OneAtATime() {
#ifdef _WIN32
        lock_ = CreateMutexW(nullptr, FALSE, (std::wstring(kGame.name) + L"-GameCode").c_str());
        if (lock_ && WaitForSingleObject(lock_, 0) == WAIT_TIMEOUT) {
            Step(0, "Waiting for Breakdown to finish preparing in another window");
            WaitForSingleObject(lock_, INFINITE);
        }
#else
        fd_ = open((Paths().runtime / ".prepare.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
        if (fd_ >= 0 && flock(fd_, LOCK_EX | LOCK_NB) != 0) {
            Step(0, "Waiting for Breakdown to finish preparing in another window");
            flock(fd_, LOCK_EX);
        }
#endif
    }
    ~OneAtATime() {
#ifdef _WIN32
        if (lock_) {
            ReleaseMutex(lock_);
            CloseHandle(lock_);
        }
#else
        if (fd_ >= 0) close(fd_);
#endif
    }

private:
#ifdef _WIN32
    HANDLE lock_ = nullptr;
#else
    int fd_ = -1;
#endif
};

// the imported game's folder and its xbe, as FindGame finds them but without its message boxes
bool ReadImported(GameFiles& game) {
    game.dir = Paths().game;
    fs::path xbe = game.dir / kXbe;
    std::error_code ec;
    if (!fs::is_regular_file(xbe, ec))  // a copy from a disc keeps the disc's case
        for (auto& e : fs::directory_iterator(game.dir, ec)) {
            std::string n = e.path().filename().string();
            std::transform(n.begin(), n.end(), n.begin(), [](char c) { return char(std::tolower(uint8_t(c))); });
            if (n == kXbe) xbe = e.path();
        }
    std::ifstream f(xbe, std::ios::binary);
    if (!f) return false;
    game.xbe.assign(std::istreambuf_iterator<char>(f), {});
    return !game.xbe.empty();
}

bool CodeStale(const GameFiles& game) {
#ifdef _WIN32
    return GameCodeStale(game);
#else
    return linuxhost::NeedsBuild(game);
#endif
}

// the game's code for this PC; why holds the reason when it fails
bool BuildCode(const GameFiles& game, std::string& why) {
    Reporter report;
    auto share = [](double f) { return 0.5 + 0.48 * f; };  // the second half of the step, up to linking
#ifdef _WIN32
    std::wstring failure = BuildGameCodeQuietly(
        game, [&](float f, const std::wstring& stage) { report(share(f), Utf8(stage)); });
    why = Utf8(failure);
    return failure.empty();
#else
    linuxhost::GameCodeProgress& p = linuxhost::Progress();
    p.cancel = false;
    std::atomic<bool> done{false};
    bool ok = false;
    std::thread worker([&] {
        ok = linuxhost::BuildGameCode(game);
        done = true;
    });
    while (!done) {
        double f = 0;
        std::string text;
        switch (p.stage.load()) {
            case linuxhost::GameCodeStage::Translating: text = "Translating the game's code"; break;
            case linuxhost::GameCodeStage::Compiling:
                f = p.bytes_total ? double(p.bytes_done) / double(p.bytes_total) : 0;
                text = "Compiling the game's code, file " +
                       std::to_string(std::min(p.files_done + 1, p.files_total.load())) + " of " +
                       std::to_string(p.files_total);
                break;
            default: f = 1; text = "Linking the game's code"; break;
        }
        report(share(f), text);
        for (int i = 0; i < 5 && !done; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    worker.join();
    why = linuxhost::Failure();
    if (!ok && why.empty()) why = "Building the game's code failed.";
    return ok;
#endif
}

// the launcher starts the game directly, past the setup window that would write it
void WriteDefaultSettings() {
    std::error_code ec;
    fs::path file = Paths().settings / kGame.settings;
    if (fs::exists(file, ec)) return;
    Save();
    LOGR("prepare: settings with the defaults written to %s", Utf8(file.wstring()).c_str());
}

void MarkPrepared() {
    std::ofstream f(Paths().runtime / kPrepared);
    f << "# written by Breakdown --prepare once the game was imported and its code built for this PC\n";
    // kGame.version directly: CurrentVersion() lives in update.cpp, which the Linux build leaves out
    f << "version = \"" << (kGame.version ? Utf8(kGame.version) : std::string()) << "\"\n";
}

}  // namespace

int PrepareCommand() {
    // the log echoes each line to stderr, which the launcher reads with stdout: its last lines are shown to the player
    // on a failure, so they must end with the reason, not with the log's copies. The log file keeps everything.
#ifdef _WIN32
    std::freopen("NUL", "w", stderr);
#else
    std::freopen("/dev/null", "w", stderr);
#endif
    LOGR("prepare: %s", FromRecompLauncher() ? "started by RecompLauncher" : "started without RecompLauncher");
    Load();
    const gameimport::Profile* profile = kGame.profile;
    if (!profile || !Paths().portable)
        return Finish(1, "This is not a Breakdown release folder: the resources folder beside the program is missing. "
                         "Extract the whole release again.");
    OneAtATime one;
    Step(0, "Checking what is already set up");
    fs::path given = GameArg();
    std::error_code ec;
    fs::path marker = Paths().runtime / kPrepared;
    bool imported = gameimport::Imported(Paths().game, *profile);
    LOGR("prepare: imported %d, copy given: %s", int(imported), given.empty() ? "none" : Utf8(given.wstring()).c_str());

    if (!imported) {
        if (given.empty())
            return Finish(3, "Breakdown is not set up yet and no copy of the game was given. Choose your Breakdown "
                             "disc image or extracted game folder.");
        Step(0.01, "Checking " + Name(given));
        gameimport::Check c = gameimport::Inspect(given, *profile);
        LOGR("prepare: %s, %s, title %08X '%s', sha1 %s, code %s, %u files, %llu bytes: %s",
             Utf8(given.wstring()).c_str(), gameimport::KindName(c.kind), c.title_id, c.title_name.c_str(),
             c.xbe_sha1.c_str(), c.xbe_code_sha1.c_str(), c.files, (unsigned long long)c.bytes,
             c.ok ? "ok" : c.problem.c_str());
        if (!c.ok) {
            Say("wrong-input game " + c.problem + (c.fix.empty() ? "" : " " + c.fix));
            return Finish(2, {});
        }
        fs::remove(marker, ec);
        gameimport::Progress progress;
        std::string error;
        std::atomic<bool> done{false};
        bool ok = false;
        std::thread worker([&] {
            ok = gameimport::Import(given, Paths().game, *profile, progress, error);
            done = true;
        });
        Reporter report;
        while (!done) {
            uint64_t total = progress.total, copied = progress.done;
            double f = total ? double(copied) / double(total) : 0;
            // no sizes until the import has listed the files, so no "0 of 0 MB"
            report(0.02 + 0.46 * f, total ? "Copying the game into resources/game: " + std::to_string(copied >> 20) +
                                                " of " + std::to_string(total >> 20) + " MB"
                                          : std::string("Copying the game into resources/game"));
            for (int i = 0; i < 5 && !done; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        worker.join();
        if (!ok) return Finish(1, "Copying the game failed: " + error);
        LOGR("prepare: imported into %s", Utf8(Paths().game.wstring()).c_str());
    }

    GameFiles game;
    if (!ReadImported(game))
        return Finish(1, "The game in resources/game could not be read. Set the game up again with your copy.");
    if (!CodeStale(game)) {
        WriteDefaultSettings();
        if (!fs::exists(marker, ec)) MarkPrepared();  // set up before, by the setup window
        Step(1, "Already built");
        return Finish(0, {});
    }
    fs::remove(marker, ec);
    Step(0.5, "Building the game's code for this PC");
    std::string why;
    if (!BuildCode(game, why))
        return Finish(1, "Building the game's code failed: " + why + " The details are in resources/logs/compile.log.");
    WriteDefaultSettings();
    MarkPrepared();
    Step(1, "Ready to play");
    return Finish(0, {});
}

}  // namespace app
