#pragma once
// breakdown-recomp patch: the F1 menu's help for players: a problem report on the Desktop (report.cpp) and updates
// from the project's GitHub releases, installed through the setup (update.cpp). Each runs on its own worker thread;
// the menu reads its state every frame.
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <vector>

namespace app {

// breakdown-recomp patch: started by RecompLauncher (it sets RECOMPLAUNCHER=1 for the game and its setup step). The
// launcher installs every release itself, so the game then never checks for, downloads or installs one.
inline bool FromRecompLauncher() {
    const char* v = std::getenv("RECOMPLAUNCHER");
    return v && v[0] == '1' && !v[1];
}
inline constexpr const char* kLauncherUpdates = "RecompLauncher keeps Breakdown up to date";

// Windows' own tar.exe (System32, Windows 10 1803 and later) run without a window, for the report's zip and the
// update's extraction; its exit code, or -1 when it could not start or ran past timeout_ms
int RunTar(const std::wstring& args, unsigned timeout_ms);
std::string Utf8(const std::wstring& w);

// ---- problem reports (report.cpp) ----
struct ReportState {
    bool busy = false;
    std::string message;  // for the menu's foot: "Report saved to your Desktop", or what went wrong
};
void SaveReport();  // starts the worker: logs, the newest crash dumps, settings and info.txt zipped onto the Desktop
ReportState Report();
// --save-report: the same zip without the menu, nor Explorer or the browser afterwards, then exits (0 written). The
// environment variable BREAKDOWN_REPORT_DIR puts it in another folder than the Desktop.
int ReportCommand();
// --check-copy [folder]: what release a game copy's default.xbe is, written to <name>-copy-check.txt on the Desktop
// (or BREAKDOWN_REPORT_DIR) and opened there (copy_check.cpp); asks for the folder when none is given
int CopyCheckCommand();

// the machine in a few lines (system_info.cpp): version, OS, CPU, RAM, GPUs, display; for the log and info.txt
std::vector<std::string> SystemSummary();

// ---- bug marks (bug_mark.cpp) ----
void MarkBug();                                    // F8: the moment into the log and logs\bugs, a picture of the next frame
bool BugShotDue(std::filesystem::path& file);      // the renderer: a picture is due, into file
std::filesystem::path BugDir();
int BugMarks();                                    // this session's
std::string BugNote();                             // the report's "What happened?" text
void BugNoteBox(float width, float height);        // the F1 menu draws it (UiLock held)
void DrawBugToast();                               // each frame inside the ImGui frame

// ---- updates (update.cpp) ----
enum class UpdateStage { Idle, Checking, UpToDate, NoReleases, Available, Failed, Downloading, Installing, Restarting };
struct UpdateState {
    UpdateStage stage = UpdateStage::Idle;
    std::string latest;   // the newest release's tag, e.g. v0.5
    std::string message;  // a failure's reason, for the menu
    float progress = 0;   // Downloading: 0 to 1, negative when the size is unknown
};
void CheckForUpdates();  // starts the worker; Available when a newer release has this system's package (the Windows
                         // zip; on Linux the tar.gz); under RecompLauncher nothing is asked: UpToDate with
                         // kLauncherUpdates
// Available only, portable releases only: downloads, swaps the exe and starts the new one, which prepares the game
// code again (Windows: through the setup; Linux: its build window); this one closes
void InstallUpdate();
UpdateState Update();
bool CanInstallUpdates();  // a portable release, not under Wine (on Linux: curl or wget found); a build folder updates
                           // through git
void OpenUpdatePage();     // breakdown-recomp patch: the latest release's page in the browser (under Wine)

// tag and version numbers compared: v0.5 and v0.5.1 against kGame.version up to '+' or ' ' (v0.4+21 counts as v0.4)
bool NewerVersion(const std::string& tag, const std::string& current);
std::string CurrentVersion();  // kGame.version as UTF-8, empty without one

// breakdown-recomp patch: the release JSON and the update source (update_shared.cpp), for update.cpp (Windows) and
// platform/linux/update_linux.cpp
namespace release {
// the string after "key": at or after from, escapes undone; empty when missing
std::string JsonString(const std::string& json, const char* key, size_t from = 0, size_t* end = nullptr);
// the browser_download_url ending in /<name> for the first of names that has one
std::string AssetUrl(const std::string& json, std::initializer_list<const char*> names);
uint64_t AssetSize(const std::string& json, const std::string& url);  // its "size", 0 when unknown
std::string PageUrl(const std::string& json);  // the release's page on github.com, empty when not one
// GitHub's releases/latest for kGame.update_repo, or BREAKDOWN_UPDATE_URL (tests: a local server's JSON)
std::string ApiUrl();
bool VersionChecks();  // the comparison's and the JSON lookups' own cases; false (logged) when one is wrong
}  // namespace release

// at every start, before the log: removes what an update left (Breakdown.old.exe, resources\runtime\update). Started
// by an update (--updated), it first waits for the old copy to close.
void CleanUpAfterUpdate(bool updated);
#ifdef XBE_NATIVE_LINUX
// breakdown-recomp patch (Linux, update_linux.cpp): called after the main loop ends; when an update was installed its
// executable replaces this process (exec: the same process, so Steam keeps tracking it). Returns when there is none, or
// the exec failed.
void StartUpdatedVersion();
#endif
// --check-updates (any layout, with or without --test): the check without a window, its result in the log; with
// --install-update as well it installs a newer release but does not start it. The process's exit code: 0 up to date or
// no releases, 1 failed, 2 refused under RecompLauncher (RECOMPLAUNCHER=1), 10 a newer release, 20 installed.
int UpdateCommand(bool install);

// breakdown-recomp patch: --prepare [--game=<disc image or folder>] (prepare.cpp, RecompLauncher's setup step): the
// setup's import and game code build without a window or questions, "progress <0..1> <text>" lines on stdout. Already
// set up: "progress 1 Already built", copy or no copy. The exit code: 0 ready, 1 failed, 2 the copy given is not one this
// build takes ("wrong-input game <reason>"), 3 not imported and no copy given.
int PrepareCommand();

}  // namespace app
