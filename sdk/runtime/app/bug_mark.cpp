// breakdown-recomp patch: F8 marks a bug for a play tester. The moment is written to the log ("bug mark N") and to
// logs\bugs\bug-<date>-<time>.txt with what the game says about it (GameInfo::bug_state: the area, the player's
// position and facing, the last few seconds of input), and the next presented frame is saved beside it as a .png.
// A short note in the corner says it was saved. F1 > Report a problem zips the bug folder with the logs, and its
// "What happened?" box goes into the zip as note.txt (report.cpp).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include <imgui.h>

#include "app/app.h"
#include "app/update.h"
#include "core/log.h"

namespace fs = std::filesystem;

namespace app {

namespace {

constexpr size_t kKeepMarks = 200;  // the newest bug marks kept, each a .txt and a .png (j takes screenshots with F8: 30 lost some)

std::mutex g_lock;
fs::path g_shot;                 // the picture the next frame is saved to, empty when none is due
std::string g_note;              // the report's "What happened?" box
int g_marks = 0;                 // this session's
std::atomic<int64_t> g_toast_until{0};
std::string g_toast;

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void Prune(const fs::path& dir) {
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type, fs::path>> txt;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.path().extension() == L".txt") txt.emplace_back(e.last_write_time(ec), e.path());
    if (txt.size() <= kKeepMarks) return;
    std::sort(txt.begin(), txt.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t i = kKeepMarks; i < txt.size(); i++) {
        fs::path png = txt[i].second;
        png.replace_extension(L".png");
        fs::remove(txt[i].second, ec);
        fs::remove(png, ec);
    }
}

}  // namespace

fs::path BugDir() { return Testing() ? TestOut() / "bugs" : Paths().logs / "bugs"; }

void MarkBug() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[40];
    swprintf(stamp, 40, L"bug-%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    fs::path dir = BugDir();
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::vector<std::string> state;
    if (kGame.bug_state) state = kGame.bug_state();
    int n;
    {
        std::lock_guard l(g_lock);
        n = ++g_marks;
        g_shot = dir / (std::wstring(stamp) + L".png");
    }
    {
        std::ofstream f(dir / (std::wstring(stamp) + L".txt"));
        std::vector<std::string> sys = SystemSummary();
        f << "Bug mark " << n << " (F8), " << (sys.empty() ? std::string() : sys[0]) << "\n";
        f << "Log: " << logx::Path() << "\n";
        for (const std::string& line : state) f << line << "\n";
    }
    LOGR("bug mark %d: %s (F8)", n, Utf8(stamp).c_str());
    for (const std::string& line : state) LOGR("bug mark %d:   %s", n, line.c_str());
    logx::Flush();
    Prune(dir);
    {
        std::lock_guard l(g_lock);
        g_toast = "Bug " + std::to_string(n) + " marked.";
    }
    g_toast_until = NowMs() + 3500;
}

bool BugShotDue(fs::path& file) {
    std::lock_guard l(g_lock);
    if (g_shot.empty()) return false;
    file = std::move(g_shot);
    g_shot.clear();
    return true;
}

// breakdown-recomp patch: a title's photo mode asks for the next frame as the window shows it (app.h)
namespace {
std::mutex g_screen_lock;
fs::path g_screen;
}  // namespace

void RequestScreenPicture(fs::path file) {
    std::lock_guard l(g_screen_lock);
    g_screen = std::move(file);
}

bool ScreenPictureDue(fs::path& file) {
    std::lock_guard l(g_screen_lock);
    if (g_screen.empty()) return false;
    file = std::move(g_screen);
    g_screen.clear();
    return true;
}

int BugMarks() {
    std::lock_guard l(g_lock);
    return g_marks;
}

std::string BugNote() {
    std::lock_guard l(g_lock);
    return g_note;
}

// the F1 menu's "What happened?" box (UiLock held)
void BugNoteBox(float width, float height) {
    static char text[2048] = "";
    ImGui::InputTextMultiline("##what", text, sizeof(text), ImVec2(width, height));
    std::lock_guard l(g_lock);
    g_note = text;
}

// each frame inside the ImGui frame: the note that a mark was saved, at the top of the window
void DrawBugToast() {
    if (NowMs() > g_toast_until.load()) return;
    std::string text;
    {
        std::lock_guard l(g_lock);
        text = g_toast;
    }
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* d = ImGui::GetForegroundDrawList();
    ImVec2 size = ImGui::CalcTextSize(text.c_str());
    float pad = size.y * 0.6f;
    ImVec2 a(io.DisplaySize.x / 2 - size.x / 2 - pad, size.y * 1.5f);
    ImVec2 b(io.DisplaySize.x / 2 + size.x / 2 + pad, a.y + size.y + pad * 2);
    d->AddRectFilled(a, b, IM_COL32(0, 0, 0, 200), pad * 0.5f);
    d->AddRect(a, b, IM_COL32(200, 40, 40, 255), pad * 0.5f, 0, 2.0f);
    d->AddText(ImVec2(a.x + pad, a.y + pad), IM_COL32(240, 240, 240, 255), text.c_str());
}

}  // namespace app
