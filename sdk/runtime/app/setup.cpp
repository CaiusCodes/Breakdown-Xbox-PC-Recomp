// breakdown-recomp patch: the first-run setup screen of a portable release. The player chooses (or drops) their disc
// image or extracted game folder; it is checked against the game profile, then extracted or copied into
// resources\game with progress, and the game starts. Their own files are only read. Nothing is searched beyond the
// folder of the executable and the folder above it.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "app/app.h"
#include "core/game_import.h"
#include "core/log.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace app {

namespace {

namespace fs = std::filesystem;

constexpr COLORREF kBackground = RGB(10, 11, 10);
constexpr COLORREF kPanel = RGB(22, 25, 21);
constexpr COLORREF kText = RGB(227, 232, 219);
constexpr COLORREF kDim = RGB(145, 153, 138);
constexpr COLORREF kGood = RGB(150, 200, 130);
constexpr COLORREF kBad = RGB(230, 140, 120);
constexpr COLORREF kBarEmpty = RGB(28, 33, 26);
constexpr COLORREF kBarFull = RGB(145, 158, 130);
constexpr COLORREF kHover = RGB(60, 68, 56);
constexpr UINT kInspected = WM_APP + 10, kImported = WM_APP + 11;

enum class Stage { Choose, Checking, Importing, Done, Failed };

struct State {
    const gameimport::Profile* profile = nullptr;
    Stage stage = Stage::Choose;
    std::vector<fs::path> found;  // candidates beside the executable
    fs::path chosen;
    gameimport::Check check;
    std::wstring message, fix;  // the last problem
    gameimport::Progress progress;
    std::chrono::steady_clock::time_point started;
    std::thread worker;
    bool result = false;
    int hover = -1;
    std::vector<RECT> buttons;  // painted this frame, in Button order
};
State* g = nullptr;

enum Button { kChooseImage, kChooseFolder, kQuit, kCancel, kFoundFirst };

std::wstring Wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::wstring Megabytes(uint64_t b) { return std::to_wstring((b + (1 << 19)) >> 20) + L" MB"; }

void Fill(HDC dc, const RECT& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

void Text(HDC dc, RECT r, const std::wstring& t, COLORREF c, UINT flags = DT_LEFT | DT_SINGLELINE | DT_VCENTER) {
    SetTextColor(dc, c);
    DrawTextW(dc, t.c_str(), int(t.size()), &r, flags | DT_NOPREFIX | DT_END_ELLIPSIS);
}

// a wrapped paragraph from the top of r; returns the height used
int Paragraph(HDC dc, RECT r, const std::wstring& t, COLORREF c) {
    SetTextColor(dc, c);
    RECT m = r;
    DrawTextW(dc, t.c_str(), int(t.size()), &m, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    DrawTextW(dc, t.c_str(), int(t.size()), &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    return m.bottom - m.top;
}

void PaintButton(HDC dc, int id, RECT r, const std::wstring& label, bool primary) {
    if (g->buttons.size() <= size_t(id)) g->buttons.resize(size_t(id) + 1, RECT{});
    g->buttons[size_t(id)] = r;
    Fill(dc, r, primary ? kBarFull : (g->hover == id ? kHover : kBarEmpty));
    Text(dc, r, label, primary ? kBackground : kText, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
}

void Start(HWND hwnd, const fs::path& source);

void Paint(HDC dc, const RECT& client, int u) {
    g->buttons.assign(g->buttons.size(), RECT{});
    Fill(dc, client, kBackground);
    SetBkMode(dc, TRANSPARENT);
    RECT r{client.left + u * 2, client.top + u * 2, client.right - u * 2, client.top + u * 5};
    std::wstring name = Wide(g->profile->name);
    Text(dc, r, name + L": first-time setup", kText);
    r.top = r.bottom + u / 2;
    r.bottom = client.bottom - u * 6;
    int y = r.top;
    auto para = [&](const std::wstring& t, COLORREF c) {
        RECT p{r.left, y, r.right, r.bottom};
        y += Paragraph(dc, p, t, c) + u;
    };
    switch (g->stage) {
        case Stage::Choose:
        case Stage::Failed: {
            para(L"Choose your original Xbox " + name +
                     L" disc image (.iso, a full disc dump or an xiso) or the folder with the extracted game files. "
                     L"You can also drop it on this window. Your files are only read: the game is copied into this "
                     L"release's resources\\game folder, then it starts.",
                 kDim);
            if (g->stage == Stage::Failed) {
                para(g->message, kBad);
                if (!g->fix.empty()) para(g->fix, kDim);
            }
            if (!g->found.empty()) {
                para(L"Found beside the game:", kText);
                for (size_t i = 0; i < g->found.size() && i < 3; i++) {
                    RECT b{r.left, y, r.right, y + u * 3};
                    PaintButton(dc, int(kFoundFirst + i), b, L"Use " + g->found[i].filename().wstring(), false);
                    y += u * 4;
                }
            }
            RECT row{client.left + u * 2, client.bottom - u * 5, client.right - u * 2, client.bottom - u * 2};
            int w = (row.right - row.left - u * 2) / 3;
            PaintButton(dc, kChooseImage, {row.left, row.top, row.left + w, row.bottom}, L"Choose disc image...", true);
            PaintButton(dc, kChooseFolder, {row.left + w + u, row.top, row.left + 2 * w + u, row.bottom},
                        L"Choose game folder...", false);
            PaintButton(dc, kQuit, {row.right - w, row.top, row.right, row.bottom}, L"Quit", false);
            break;
        }
        case Stage::Checking:
            para(L"Checking " + g->chosen.filename().wstring() + L"...", kText);
            break;
        case Stage::Importing:
        case Stage::Done: {
            const gameimport::Check& c = g->check;
            para(g->chosen.filename().wstring() + L": " + Wide(gameimport::KindName(c.kind)) + L", " +
                     Wide(c.title_name) + L", " + std::to_wstring(c.files) + L" files, " + Megabytes(c.bytes) +
                     L". Supported release.",
                 kGood);
            uint64_t done = g->progress.done, total = std::max<uint64_t>(g->progress.total, 1);
            double frac = double(done) / double(total);
            RECT bar{r.left, y, r.right, y + u * 2};
            Fill(dc, bar, kBarEmpty);
            RECT full = bar;
            full.right = bar.left + LONG((bar.right - bar.left) * frac);
            Fill(dc, full, kBarFull);
            y = bar.bottom + u;
            double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - g->started).count();
            double rate = secs > 0.5 ? done / secs : 0;
            std::wstring line = std::to_wstring(int(frac * 100)) + L"%   " + Megabytes(done) + L" of " +
                                Megabytes(total) + L"   " + std::to_wstring(g->progress.files_done.load()) + L" of " +
                                std::to_wstring(g->progress.files_total.load()) + L" files";
            if (rate > 0 && done < total)
                line += L"   about " + std::to_wstring(int((total - done) / rate) + 1) + L" s left";
            Text(dc, {r.left, y, r.right, y + u * 2}, line, kDim);
            y += u * 3;
            if (g->stage == Stage::Done) {
                Text(dc, {r.left, y, r.right, y + u * 2}, L"Done. Starting the game...", kGood);
            } else {
                std::string cur;
                {
                    std::lock_guard<std::mutex> l(g->progress.lock);
                    cur = g->progress.current;
                }
                Text(dc, {r.left, y, r.right, y + u * 2}, Wide(cur), kDim);
                RECT row{client.right - u * 2 - u * 12, client.bottom - u * 5, client.right - u * 2, client.bottom - u * 2};
                PaintButton(dc, kCancel, row, L"Cancel", false);
            }
            break;
        }
    }
}

int Unit(HWND hwnd) { return MulDiv(9, GetDpiForWindow(hwnd), 96); }

void PaintWindow(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT client;
    GetClientRect(hwnd, &client);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, client.right, client.bottom);
    HGDIOBJ ob = SelectObject(mem, bmp);
    HGDIOBJ of = SelectObject(mem, reinterpret_cast<HFONT>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)));
    Paint(mem, client, Unit(hwnd));
    BitBlt(dc, 0, 0, client.right, client.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, of);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

fs::path Pick(HWND hwnd, bool folder) {
    fs::path out;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return out;
    DWORD opts = 0;
    d->GetOptions(&opts);
    d->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    if (!folder) {
        COMDLG_FILTERSPEC types[] = {{L"Xbox disc images (*.iso, *.xiso)", L"*.iso;*.xiso"}, {L"All files", L"*.*"}};
        d->SetFileTypes(2, types);
    }
    d->SetTitle(folder ? L"Choose the folder with default.xbe" : L"Choose the disc image");
    if (SUCCEEDED(d->Show(hwnd))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(d->GetResult(&item))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                out = p;
                CoTaskMemFree(p);
            }
            item->Release();
        }
    }
    d->Release();
    return out;
}

void Join() {
    if (g->worker.joinable()) g->worker.join();
}

void Start(HWND hwnd, const fs::path& source) {
    if (g->stage == Stage::Checking || g->stage == Stage::Importing || source.empty()) return;
    Join();
    g->chosen = source;
    g->stage = Stage::Checking;
    LOGR("Setup: checking %s", source.string().c_str());
    g->worker = std::thread([hwnd, source] {
        g->check = gameimport::Inspect(source, *g->profile);
        PostMessageW(hwnd, kInspected, 0, 0);
    });
    InvalidateRect(hwnd, nullptr, FALSE);
}

void OnInspected(HWND hwnd) {
    Join();
    const gameimport::Check& c = g->check;
    LOGR("Setup: %s, %s, title %08X '%s', sha1 %s, %u files, %llu bytes: %s", g->chosen.string().c_str(),
         gameimport::KindName(c.kind), c.title_id, c.title_name.c_str(), c.xbe_sha1.c_str(), c.files,
         (unsigned long long)c.bytes, c.ok ? "ok" : c.problem.c_str());
    if (!c.ok) {
        g->stage = Stage::Failed;
        g->message = Wide(c.problem);
        g->fix = Wide(c.fix);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    g->stage = Stage::Importing;
    g->progress.cancel = false;
    g->started = std::chrono::steady_clock::now();
    g->worker = std::thread([hwnd] {
        std::string err;
        bool ok = gameimport::Import(g->chosen, Paths().game, *g->profile, g->progress, err);
        if (!ok) g->message = Wide(err);
        PostMessageW(hwnd, kImported, ok, 0);
    });
}

int HitTest(LPARAM lp) {
    POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    for (size_t i = 0; i < g->buttons.size(); i++)
        if (PtInRect(&g->buttons[i], p)) return int(i);
    return -1;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT:
            PaintWindow(hwnd);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_TIMER:
            if (wp == 2) {
                DestroyWindow(hwnd);
                return 0;
            }
            if (g->stage == Stage::Importing || g->stage == Stage::Checking) InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_MOUSEMOVE: {
            int h = HitTest(lp);
            if (h != g->hover) {
                g->hover = h;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            int h = HitTest(lp);
            bool choosing = g->stage == Stage::Choose || g->stage == Stage::Failed;
            if (choosing && h == kChooseImage) Start(hwnd, Pick(hwnd, false));
            else if (choosing && h == kChooseFolder) Start(hwnd, Pick(hwnd, true));
            else if (choosing && h == kQuit) DestroyWindow(hwnd);
            else if (g->stage == Stage::Importing && h == kCancel) g->progress.cancel = true;
            else if (choosing && h >= kFoundFirst && size_t(h - kFoundFirst) < g->found.size())
                Start(hwnd, g->found[size_t(h - kFoundFirst)]);
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                if (g->stage == Stage::Importing) g->progress.cancel = true;
                else if (g->stage != Stage::Checking) DestroyWindow(hwnd);
            } else if (wp == VK_RETURN && (g->stage == Stage::Choose || g->stage == Stage::Failed)) {
                Start(hwnd, g->found.empty() ? Pick(hwnd, false) : g->found[0]);
            }
            return 0;
        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wp);
            wchar_t path[MAX_PATH * 4];
            if (DragQueryFileW(drop, 0, path, UINT(std::size(path)))) Start(hwnd, fs::path(path));
            DragFinish(drop);
            return 0;
        }
        case kInspected:
            OnInspected(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case kImported:
            Join();
            if (wp) {
                LOGR("Setup: imported into %s", Paths().game.string().c_str());
                g->stage = Stage::Done;
                g->result = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                SetTimer(hwnd, 2, 900, nullptr);  // a moment to read "Done", then on
            } else {
                LOGR("Setup: import failed: %ls", g->message.c_str());
                g->stage = Stage::Failed;
                g->fix = g->progress.cancel ? L"" : L"Your files were not changed. Try again, or choose another copy.";
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_CLOSE:
            if (g->stage == Stage::Importing) {
                g->progress.cancel = true;
                return 0;
            }
            if (g->stage == Stage::Checking) return 0;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

bool RunSetup(const gameimport::Profile& profile) {
    State state;
    g = &state;
    state.profile = &profile;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    state.found = gameimport::Candidates(ExeDir(), profile);
    LOGR("Setup: game not imported yet, %zu candidate(s) beside the executable", state.found.size());

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    std::wstring cls = std::wstring(kGame.name) + L"Setup";
    wc.lpszClassName = cls.c_str();
    RegisterClassExW(&wc);
    UINT dpi = GetDpiForSystem();
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r{0, 0, MulDiv(620, dpi, 96), MulDiv(360, dpi, 96)};
    AdjustWindowRectExForDpi(&r, style, FALSE, WS_EX_ACCEPTFILES, dpi);
    int w = r.right - r.left, h = r.bottom - r.top;
    HWND hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, cls.c_str(), (std::wstring(kGame.title) + L" setup").c_str(), style,
                                (GetSystemMetrics(SM_CXSCREEN) - w) / 2, (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h,
                                nullptr, nullptr, inst, nullptr);
    NONCLIENTMETRICSW m{sizeof(m)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(m), &m, 0, dpi);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(CreateFontIndirectW(&m.lfMessageFont)));
    DragAcceptFiles(hwnd, TRUE);
    SetTimer(hwnd, 1, 100, nullptr);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    state.progress.cancel = true;
    Join();
    g = nullptr;
    UnregisterClassW(cls.c_str(), inst);
    return state.result;
}

}  // namespace app
