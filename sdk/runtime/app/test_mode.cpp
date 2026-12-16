// breakdown-recomp patch: the background test mode. "--test <file>" on the command line runs the game unattended
// beside whatever the PC's user is doing: a small window in a corner that never takes the focus, no keyboard, mouse or
// controller (pad 1 plays the file's presses), no sound, default settings that are never saved, its own hard disk,
// below normal priority; it saves pictures and a result file into its own folder and closes itself.
//
// The file: "#" comments; "key value" options; presses as "frame buttons [frames held]" (the harness's pad scripts:
// sdk/harness/pad_script.cpp). Frames count the game's presented frames. Options the runtime reads:
//   quit F             close at frame F (default 3000)
//   shots F N [U]      a picture at frame F and every N frames after, up to frame U
//   shot F             one picture at frame F (any number of lines)
//   out folder         where it all goes (default tests\<file name>-<date>-<time> beside the logs)
//   gpu low-power      the integrated graphics, when the PC has them (default: the fast one, as the game uses)
//   stuck S            give up when no frame came for S seconds (default 60)
//   screen F[,F...]    a picture of the whole window at those frames (screen_NNNNNN.png): the F1 menu included
//   menu F:P[,F:P...]  opens the F1 menu on page P (0 Display .. 3 Controls, 4 Textures) at frame F; P -1 closes it
//   import_pack PATH   imports that .zip as F1 > Textures > Import texture pack does (the Textures page picks it)
//   texture_pack NAME  uses that folder of textures\replacement as the texture pack
//   window WxH         the window's inside size (default 480x360), still in the corner and never activated
// Other options are the game's (TestOption). "--test-set key=value" on the command line sets an option over the file.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef _WIN32
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#pragma comment(lib, "shell32.lib")  // CommandLineToArgvW
#else
// breakdown-recomp patch (native Linux build): the command line as main() got it, pictures through SDL's PNG writer
#include <SDL3/SDL.h>
#include "platform/linux/linux_host.h"
#endif

#include <algorithm>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "app/app.h"
#include "app/update.h"  // breakdown-recomp patch: MarkBug
#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"  // breakdown-recomp patch: mem_dump
#include "app/pack_import.h"  // breakdown-recomp patch: import_pack
#include "kernel/memory.h"

namespace app {

namespace {

struct Press {
    uint64_t at;
    std::string buttons;
    uint64_t len;
};

struct TestRun {
    bool on = false;
    std::filesystem::path file, out;
    std::map<std::string, std::string> options;
    std::vector<Press> presses;
    uint64_t quit = 3000;
    uint64_t shot_from = 0, shot_every = 0, shot_until = 0;
    std::vector<uint64_t> shots;
    std::string problem;  // the file could not be read
};

std::atomic<uint64_t> g_frame{0};
std::atomic<uint32_t> g_pictures{0};
std::atomic<bool> g_ended{false};
std::mutex g_result_lock;

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring Wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), w.data(), n);
    return w;
}

// the path after --test, as given, and each "--test-set key=value" (an option over the file's)
std::filesystem::path TestArgument(std::vector<std::pair<std::string, std::string>>& sets) {
#ifndef _WIN32
    const std::vector<std::string>& args = Args();
    std::filesystem::path p;
    for (size_t i = 0; i + 1 < args.size(); i++) {
        if (args[i] == "--test") p = args[i + 1];
        if (args[i] == "--test-set") {
            const std::string& kv = args[i + 1];
            if (size_t eq = kv.find('='); eq != std::string::npos) sets.emplace_back(kv.substr(0, eq), kv.substr(eq + 1));
        }
    }
    return p;
#else
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::filesystem::path p;
    for (int i = 1; argv && i + 1 < argc; i++) {
        if (!wcscmp(argv[i], L"--test")) p = argv[i + 1];
        if (!wcscmp(argv[i], L"--test-set")) {
            std::string kv = Narrow(argv[i + 1]);
            if (size_t eq = kv.find('='); eq != std::string::npos) sets.emplace_back(kv.substr(0, eq), kv.substr(eq + 1));
        }
    }
    if (argv) LocalFree(argv);
    return p;
#endif
}

const TestRun& Run() {
    static const TestRun run = [] {
        TestRun r;
        std::vector<std::pair<std::string, std::string>> sets;
        std::filesystem::path arg = TestArgument(sets);
        if (arg.empty()) return r;
        r.on = true;
        std::error_code ec;
        r.file = arg.is_absolute() ? arg : std::filesystem::weakly_canonical(std::filesystem::current_path(ec) / arg, ec);
        if (!std::filesystem::exists(r.file, ec)) r.file = ExeDir() / arg;
        std::ifstream in(r.file);
        if (!in) r.problem = "cannot read " + Narrow(r.file.wstring());
        std::string line;
        while (std::getline(in, line)) {
            if (size_t hash = line.find('#'); hash != std::string::npos) line.resize(hash);
            std::istringstream ls(line);
            std::string first;
            if (!(ls >> first)) continue;
            if (first.find_first_not_of("0123456789") == std::string::npos) {  // a press
                Press p{std::stoull(first), "", 8};
                ls >> p.buttons >> p.len;
                if (!p.buttons.empty()) r.presses.push_back(p);
                continue;
            }
            std::string rest;
            std::getline(ls >> std::ws, rest);
            while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t' || rest.back() == '\r')) rest.pop_back();
            if (first == "shot") {
                r.shots.push_back(std::strtoull(rest.c_str(), nullptr, 10));
            } else if (first == "shots") {
                std::istringstream v(rest);
                v >> r.shot_from >> r.shot_every >> r.shot_until;
            } else {
                r.options[first] = rest;
            }
        }
        for (auto& [k, v] : sets) r.options[k] = v;
        if (auto it = r.options.find("quit"); it != r.options.end()) r.quit = std::strtoull(it->second.c_str(), nullptr, 10);
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t stamp[32];
        swprintf(stamp, 32, L"-%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        if (auto it = r.options.find("out"); it != r.options.end() && !it->second.empty()) {
            std::filesystem::path o = Wide(it->second);
            r.out = o.is_absolute() ? o : ExeDir() / o;
        } else {
            std::wstring name = r.file.stem().wstring();
            if (auto a = r.options.find("area"); a != r.options.end() && !a->second.empty()) name += L"-" + Wide(a->second);
            r.out = Paths().logs.parent_path() / L"tests" / (name + stamp);
        }
        std::filesystem::create_directories(r.out / L"pictures", ec);
        return r;
    }();
    return run;
}

void Apply(const std::string& s, input::Pad& p) {
    size_t at = 0;
    while (at <= s.size()) {
        size_t e = s.find('+', at);
        if (e == std::string::npos) e = s.size();
        std::string b = s.substr(at, e - at);
        at = e + 1;
        // breakdown-recomp patch (camera comfort tests): a stick part tilts it this percent of the way, "LS:40"
        int16_t full = 32767;
        if (size_t c = b.find(':'); c != std::string::npos) {
            full = int16_t(std::clamp(std::atoi(b.c_str() + c + 1), 0, 100) * 32767 / 100);
            b.resize(c);
        }
        if (b == "UP") p.buttons |= 1;
        else if (b == "DOWN") p.buttons |= 2;
        else if (b == "LEFT") p.buttons |= 4;
        else if (b == "RIGHT") p.buttons |= 8;
        else if (b == "START") p.buttons |= 16;
        else if (b == "BACK") p.buttons |= 32;
        else if (b == "LSB") p.buttons |= 64;
        else if (b == "RSB") p.buttons |= 128;
        else if (b == "A") p.analog[0] = 255;
        else if (b == "B") p.analog[1] = 255;
        else if (b == "X") p.analog[2] = 255;
        else if (b == "Y") p.analog[3] = 255;
        else if (b == "BLACK") p.analog[4] = 255;
        else if (b == "WHITE") p.analog[5] = 255;
        else if (b == "LT") p.analog[6] = 255;
        else if (b == "RT") p.analog[7] = 255;
        else if (b == "LS") p.ly = full;
        else if (b == "LSD") p.ly = int16_t(-full);
        else if (b == "LSL") p.lx = int16_t(-full);
        else if (b == "LSR") p.lx = full;
        else if (b == "RS") p.ry = full;
        else if (b == "RSD") p.ry = int16_t(-full);
        else if (b == "RSL") p.rx = int16_t(-full);
        else if (b == "RSR") p.rx = full;
    }
}

void WriteResult(const char* ended) {
    std::lock_guard lock(g_result_lock);
    if (g_ended.exchange(true)) return;
    const TestRun& r = Run();
    std::ofstream f(r.out / L"result.txt");
    f << "test " << Narrow(r.file.wstring()) << "\n";
    for (auto& [k, v] : r.options) f << "option " << k << " " << v << "\n";
    f << "frames " << g_frame.load() << " of " << r.quit << "\n";
    f << "pictures " << g_pictures.load() << "\n";
    f << "ended " << ended << "\n";
    LOGR("test: ended (%s) at frame %llu, %u pictures, in %s", ended, (unsigned long long)g_frame.load(),
         g_pictures.load(), Narrow(r.out.wstring()).c_str());
    logx::Flush();
}

// gives up on a run that stopped: no frame for the stuck time (the first may take a few minutes: shader compiles)
void Watchdog() {
    const TestRun& r = Run();
    long stuck = 60;
    if (auto it = r.options.find("stuck"); it != r.options.end()) stuck = std::max(10l, std::atol(it->second.c_str()));
    uint64_t last = 0;
    auto since = std::chrono::steady_clock::now();
    while (!g_ended.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        uint64_t f = g_frame.load();
        auto now = std::chrono::steady_clock::now();
        if (f != last) {
            last = f;
            since = now;
            continue;
        }
        long limit = f ? stuck : stuck + 240;
        if (std::chrono::duration_cast<std::chrono::seconds>(now - since).count() >= limit) {
            char why[64];
            snprintf(why, sizeof why, "stuck: no frame for %ld seconds", limit);
            WriteResult(why);
            TerminateProcess(GetCurrentProcess(), 3);
        }
    }
}

}  // namespace

bool Testing() { return Run().on; }

const std::filesystem::path& TestOut() { return Run().out; }

std::string TestOption(const char* key) {
    auto it = Run().options.find(key);
    return it == Run().options.end() ? std::string() : it->second;
}

void TestStart() {
    const TestRun& r = Run();
    if (!r.on) return;
    LOGR("test: %s, %llu presses, quits at frame %llu, pictures in %s", Narrow(r.file.wstring()).c_str(), (unsigned long long)r.presses.size(),
         (unsigned long long)r.quit, Narrow(r.out.wstring()).c_str());
    if (!r.problem.empty()) LOGR("test: %s", r.problem.c_str());
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    std::thread(Watchdog).detach();
}

void TestEnd(const char* ended) {
    if (Testing()) WriteResult(ended);
}

uint64_t TestFrames() { return g_frame.load(); }

void TestFrame(uint64_t frame) {
    g_frame.store(frame);
    // breakdown-recomp patch: "mem_dump F[,F...]" writes guest memory 0 to 64 MB at those frames into the run's folder
    // as mem-F.bin (pages the title never committed as zeros), to diff or search the game's state
    static const std::vector<uint64_t> mem_at = [] {
        std::vector<uint64_t> v;
        std::string s = TestOption("mem_dump");
        for (const char* p = s.c_str(); *p;) {
            char* end = nullptr;
            uint64_t f = std::strtoull(p, &end, 10);
            if (end == p) break;
            if (f) v.push_back(f);
            p = *end ? end + 1 : end;
        }
        return v;
    }();
    if (std::find(mem_at.begin(), mem_at.end(), frame) != mem_at.end()) {
        std::filesystem::path path = Run().out / ("mem-" + std::to_string(frame) + ".bin");
        if (FILE* f = _wfopen(path.c_str(), L"wb")) {
            static const char zero[0x1000] = {};
            for (uint32_t a = 0; a < 0x4000000; a += 0x1000)
                fwrite(mem::IsCommitted(a) ? kernel::HostPtr(a) : zero, 1, 0x1000, f);
            fclose(f);
            LOGR("test: guest memory written to %s", path.string().c_str());
        }
    }
    // breakdown-recomp patch: "bug_mark F[,F...]" presses F8 at those frames (bug_mark.cpp), into the run's own folder
    static const std::vector<uint64_t> bug_at = [] {
        std::vector<uint64_t> v;
        std::string s = TestOption("bug_mark");
        for (const char* p = s.c_str(); *p;) {
            char* end = nullptr;
            uint64_t f = std::strtoull(p, &end, 10);
            if (end == p) break;
            if (f) v.push_back(f);
            p = *end ? end + 1 : end;
        }
        return v;
    }();
    if (std::find(bug_at.begin(), bug_at.end(), frame) != bug_at.end()) MarkBug();
    // breakdown-recomp patch: "menu F:P[,F:P...]" opens the F1 menu on page P at frame F (P -1 closes it)
    static const std::vector<std::pair<uint64_t, int>> menu_at = [] {
        std::vector<std::pair<uint64_t, int>> v;
        std::string s = TestOption("menu");
        for (const char* p = s.c_str(); *p;) {
            char* end = nullptr;
            uint64_t f = std::strtoull(p, &end, 10);
            if (end == p) break;
            int page = 0;
            if (*end == ':') page = int(std::strtol(end + 1, &end, 10));
            v.emplace_back(f, page);
            p = *end ? end + 1 : end;
        }
        return v;
    }();
    for (auto& [f, page] : menu_at)
        if (f == frame) OpenMenuPage(page);
    // breakdown-recomp patch: "import_pack PATH" imports that zip as F1 > Textures > Import texture pack does, at frame
    // 1 (the Textures page, open, then picks it)
    if (frame == 1) {
        if (std::string zip = TestOption("import_pack"); !zip.empty()) packimport::StartFile(zip);
    }
    static bool closing = false;
    if (!closing && frame >= Run().quit) {
        closing = true;
        WriteResult("finished");
        PostMessageW(static_cast<HWND>(Window()), WM_CLOSE, 0, 0);
    }
}

namespace {
std::vector<uint64_t> Frames(const std::string& s) {
    std::vector<uint64_t> v;
    for (const char* p = s.c_str(); *p;) {
        char* end = nullptr;
        uint64_t f = std::strtoull(p, &end, 10);
        if (end == p) break;
        if (f) v.push_back(f);
        p = *end ? end + 1 : end;
    }
    return v;
}
}  // namespace

bool TestScreenDue(uint64_t frame, std::filesystem::path& file) {
    static const std::vector<uint64_t> at = Frames(TestOption("screen"));
    if (std::find(at.begin(), at.end(), frame) == at.end()) return false;
    wchar_t name[32];
    swprintf(name, 32, L"screen_%06llu.png", (unsigned long long)frame);
    file = Run().out / L"pictures" / name;
    return true;
}

bool TestShotDue(uint64_t frame, std::filesystem::path& file) {
    const TestRun& r = Run();
    bool due = std::find(r.shots.begin(), r.shots.end(), frame) != r.shots.end();
    if (r.shot_every && frame >= r.shot_from && (!r.shot_until || frame <= r.shot_until) &&
        (frame - r.shot_from) % r.shot_every == 0)
        due = true;
    if (!due) return false;
    wchar_t name[32];
    swprintf(name, 32, L"frame_%06llu.png", (unsigned long long)frame);
    file = r.out / L"pictures" / name;
    return true;
}

// BGRA rows, top down; written on its own thread
void SaveTestPicture(std::filesystem::path file, std::vector<uint8_t> bgra, uint32_t w, uint32_t h) {
    std::thread([file = std::move(file), px = std::move(bgra), w, h]() mutable {
        for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;  // the game's alpha is not the picture's
#ifndef _WIN32
        // BGRA bytes in memory are SDL's ARGB8888 on a little-endian machine
        SDL_Surface* surface = SDL_CreateSurfaceFrom(int(w), int(h), SDL_PIXELFORMAT_ARGB8888, px.data(), int(w * 4));
        if (surface && SDL_SavePNG(surface, file.string().c_str())) g_pictures++;
        else LOGR("test: picture %s not saved (%s)", file.filename().string().c_str(), SDL_GetError());
        if (surface) SDL_DestroySurface(surface);
#else
        using Microsoft::WRL::ComPtr;
        HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            ComPtr<IWICImagingFactory> wic;
            ComPtr<IWICStream> stream;
            ComPtr<IWICBitmapEncoder> enc;
            ComPtr<IWICBitmapFrameEncode> frame;
            WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
            HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
            if (SUCCEEDED(hr)) hr = wic->CreateStream(&stream);
            if (SUCCEEDED(hr)) hr = stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE);
            if (SUCCEEDED(hr)) hr = wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
            if (SUCCEEDED(hr)) hr = enc->Initialize(stream.Get(), WICBitmapEncoderNoCache);
            if (SUCCEEDED(hr)) hr = enc->CreateNewFrame(&frame, nullptr);
            if (SUCCEEDED(hr)) hr = frame->Initialize(nullptr);
            if (SUCCEEDED(hr)) hr = frame->SetSize(w, h);
            if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&fmt);
            if (SUCCEEDED(hr)) hr = frame->WritePixels(h, w * 4, UINT(px.size()), px.data());
            if (SUCCEEDED(hr)) hr = frame->Commit();
            if (SUCCEEDED(hr)) hr = enc->Commit();
            if (SUCCEEDED(hr)) g_pictures++;
            else LOGR("test: picture %s not saved (%08lX)", Narrow(file.filename().wstring()).c_str(), (unsigned long)hr);
        }
        if (SUCCEEDED(co)) CoUninitialize();
#endif
    }).detach();
}

// pad 1 plays the presses; no other controller
void TestPad(int port, input::Pad& pad) {
    pad = input::Pad{};
    if (port != 0) return;
    uint64_t t = g_frame.load();
    // breakdown-recomp patch (j's v0.8.2 play test, photo mode with no controller): "pad_unplugged F", from frame F
    // pad 1 is not plugged in (with "pad_hook 1" the keyboard stands in for it, as when j plays)
    static const uint64_t unplugged = [] {
        std::string s = TestOption("pad_unplugged");
        return s.empty() ? UINT64_MAX : std::strtoull(s.c_str(), nullptr, 10);
    }();
    if (t >= unplugged) return;
    pad.connected = true;
    for (const Press& p : Run().presses)
        if (t >= p.at && t <= p.at + p.len) Apply(p.buttons, pad);
}

}  // namespace app
