// breakdown-recomp patch: Breakdown.exe --check-copy [folder]. Reads default.xbe of a player's game copy and writes
// what release it is (region, version, build date, fingerprints, and against the supported release the 1 KB blocks
// that differ, with their bytes) to <title>-copy-check.txt on the Desktop, then shows the file. It only reads the
// copy. Without a folder it asks for one. This was "Check my Breakdown copy.bat", a PowerShell script inside a batch
// file, which antivirus heuristics flagged (VirusTotal, December 2026); the release now has no scripts that run
// PowerShell.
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
#include <shobjidl.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "app/app.h"
#include "app/update.h"
#include "core/game_import.h"
#include "core/log.h"
#include "kernel/crypto.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace fs = std::filesystem;

namespace app {

namespace {

std::string Format(const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    return buf;
}

std::string Date(uint32_t unix_time, const char* fmt) {
    std::time_t t = unix_time;
    std::tm tm{};
    gmtime_s(&tm, &t);
    char buf[64];
    std::strftime(buf, sizeof(buf), fmt, &tm);
    return buf;
}

std::string Hex(const uint8_t* p, size_t n) {
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; i++) {
        s += "0123456789abcdef"[p[i] >> 4];
        s += "0123456789abcdef"[p[i] & 15];
    }
    return s;
}

// default.xbe in dir, or up to two folders below it
fs::path FindXbe(const fs::path& dir) {
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return {};
    if (fs::is_regular_file(dir / "default.xbe", ec)) return dir / "default.xbe";
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it.depth() > 2) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec) && _wcsicmp(it->path().filename().c_str(), L"default.xbe") == 0) return it->path();
    }
    return {};
}

fs::path PickFolder(const std::wstring& title) {
    fs::path out;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return out;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(title.c_str());
    if (SUCCEEDED(dlg->Show(nullptr))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) out = p;
            CoTaskMemFree(p);
            item->Release();
        }
    }
    dlg->Release();
    return out;
}

fs::path DesktopFolder() {
    PWSTR p = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}

// the report's lines for one default.xbe
std::vector<std::string> Describe(const fs::path& xbe_path, const std::vector<uint8_t>& b,
                                  const gameimport::Profile* profile) {
    std::vector<std::string> out;
    auto u32 = [&](size_t o) -> uint32_t {
        uint32_t v = 0;
        if (o + 4 <= b.size()) std::memcpy(&v, b.data() + o, 4);
        return v;
    };
    auto u16 = [&](size_t o) -> uint16_t {
        uint16_t v = 0;
        if (o + 2 <= b.size()) std::memcpy(&v, b.data() + o, 2);
        return v;
    };
    auto ascii = [&](size_t o, size_t n) {
        std::string s;
        for (size_t i = 0; i < n && o + i < b.size() && b[o + i]; i++) s += char(b[o + i]);
        return s;
    };
    {
        std::time_t now = std::time(nullptr);
        std::tm tm{};
        localtime_s(&tm, &now);
        char buf[64];
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
        out.push_back(std::string("Breakdown copy check, ") + buf);
    }
    out.push_back("File: " + Utf8(xbe_path.wstring()));
    out.push_back("Size: " + std::to_string(b.size()) + " bytes");
    out.push_back("SHA-1: " + gameimport::Sha1Hex(b));
    if (b.size() < 0x180 || std::memcmp(b.data(), "XBEH", 4) != 0) {
        out.push_back("Not an Xbox executable (no XBEH header).");
    } else {
        uint32_t base = u32(0x104), image = u32(0x10C);
        size_t cert = size_t(u32(0x118) - base);
        out.push_back("Built: " + Date(u32(0x114), "%Y-%m-%d %H:%M") + " UTC");
        std::string name;
        for (size_t i = 0; i < 40 && cert + 0xC + i * 2 + 2 <= b.size(); i++) {
            uint16_t c = u16(cert + 0xC + i * 2);
            if (!c) break;
            name += c < 0x80 ? char(c) : '?';
        }
        out.push_back(Format("Title: %s (title ID %08X)", name.c_str(), u32(cert + 8)));
        uint32_t region = u32(cert + 0xA0);
        std::string parts;
        auto part = [&](const char* p) { parts += (parts.empty() ? "" : ", ") + std::string(p); };
        if (region & 1) part("North America");
        if (region & 2) part("Japan");
        if (region & 4) part("Europe/rest of world");
        if (region & 0x80000000u) part("manufacturing");
        out.push_back(Format("Region: %08X (%s)", region, parts.c_str()));
        out.push_back(Format("Version: %u, disc %u", u32(cert + 0xAC), u32(cert + 0xA8)));
        out.push_back(Format("Media flags: %08X, ratings %08X, certificate date %s", u32(cert + 0x9C), u32(cert + 0xA4),
                             Date(u32(cert + 4), "%Y-%m-%d").c_str()));
        std::string libs;
        uint32_t n = std::min<uint32_t>(u32(0x160), 32);
        size_t la = size_t(u32(0x164) - base);
        for (uint32_t i = 0; i < n; i++) {
            size_t o = la + i * 16;
            if (o + 14 > b.size()) break;
            libs += (libs.empty() ? "" : ", ") +
                    Format("%s %u.%u.%u", ascii(o, 8).c_str(), u16(o + 8), u16(o + 10), u16(o + 12));
        }
        out.push_back("Libraries: " + libs);
        // the game code's fingerprint, as the setup checks it
        std::string code = gameimport::XbeCodeSha1(b);
        out.push_back("Code fingerprint: " + (code.empty() ? std::string("(the section table is damaged)") : code));
        auto decode = [&](uint32_t v, uint32_t retail, uint32_t debug) {
            uint32_t r = v ^ retail;
            return r >= base && r - base < image ? r : v ^ debug;
        };
        out.push_back(Format("Entry %08X, kernel thunk %08X, base %08X", decode(u32(0x128), 0xA8FC57AB, 0x94859D4B),
                             decode(u32(0x158), 0x5B6D40B6, 0xEFB1F152), base));
        std::string secs;
        uint32_t count = std::min<uint32_t>(u32(0x11C), 256);
        size_t hdr = size_t(u32(0x120) - base);
        for (uint32_t i = 0; i < count; i++) {
            size_t h = hdr + size_t(i) * 0x38;
            if (h + 0x38 > b.size()) break;
            secs += (secs.empty() ? "" : ", ") +
                    Format("%s %X+%X", ascii(size_t(u32(h + 0x14) - base), 12).c_str(), u32(h + 4), u32(h + 8));
        }
        out.push_back("Sections: " + secs);
        bool known = profile && !code.empty() &&
                     std::find(profile->xbe_code_sha1.begin(), profile->xbe_code_sha1.end(), code) !=
                         profile->xbe_code_sha1.end();
        out.push_back(known ? "=> Breakdown (USA), the release this PC version supports (or a known patched copy of it)."
                            : "=> Different game code from Breakdown (USA): another release or a modified file.");
    }
    // against the supported release: which 1 KB blocks differ (SHA-1 of each block, first 8 bytes), and this copy's
    // bytes in them, so a patched copy's changes can be found
    if (profile && profile->xbe_blocks && profile->xbe_size) {
        size_t blocks = (b.size() + 1023) / 1024;
        if (b.size() == profile->xbe_size && std::strlen(profile->xbe_blocks) == blocks * 16) {
            std::vector<size_t> diff;
            for (size_t i = 0; i < blocks; i++) {
                size_t len = std::min<size_t>(1024, b.size() - i * 1024);
                alignas(8) uint8_t ctx[128];
                uint8_t digest[20];
                crypto::ShaInit(ctx);
                crypto::ShaUpdate(ctx, b.data() + i * 1024, len);
                crypto::ShaFinal(ctx, digest);
                if (Hex(digest, 8) != std::string(profile->xbe_blocks + i * 16, 16)) diff.push_back(i);
            }
            out.push_back("Blocks that differ from Breakdown (USA): " + std::to_string(diff.size()) + " of " +
                          std::to_string(blocks));
            for (size_t k = 0; k < diff.size() && k < 24; k++) {
                size_t o = diff[k] * 1024, len = std::min<size_t>(1024, b.size() - o);
                std::string bytes;
                for (size_t j = 0; j < len; j++) bytes += Format("%02X", b[o + j]);
                out.push_back(Format("Block %06zX: ", o) + bytes);
            }
        } else {
            out.push_back("The file is not the size of Breakdown (USA), so it was not compared block by block.");
        }
    }
    uintmax_t files = 0, bytes = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(xbe_path.parent_path(), fs::directory_options::skip_permission_denied,
                                             ec),
         end;
         !ec && it != end; it.increment(ec)) {
        std::error_code fe;
        if (it->is_regular_file(fe)) {
            files++;
            bytes += it->file_size(fe);
        }
    }
    out.push_back("Game folder: " + std::to_string(files) + " files, " + std::to_string(bytes) + " bytes");
    return out;
}

}  // namespace

int CopyCheckCommand() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::wstring title = std::wstring(kGame.short_title) + L" copy check";
    // the folder after --check-copy, if one is given
    fs::path dir;
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i + 1 < argc; i++)
            if (std::wcscmp(argv[i], L"--check-copy") == 0 && argv[i + 1][0] != L'-') dir = argv[i + 1];
        LocalFree(argv);
    }
    fs::path xbe = FindXbe(dir);
    if (xbe.empty()) {
        MessageBoxW(nullptr,
                    L"Choose your Breakdown game folder, the one with default.xbe in it. This only reads it: nothing "
                    L"is changed or sent.",
                    title.c_str(), MB_OK | MB_ICONINFORMATION);
        fs::path picked = PickFolder(L"Choose the Breakdown game folder (the one with default.xbe in it)");
        if (picked.empty()) return 2;
        xbe = FindXbe(picked);
        if (xbe.empty()) {
            MessageBoxW(nullptr, (L"There is no default.xbe in " + picked.wstring() + L".").c_str(), title.c_str(),
                        MB_OK | MB_ICONWARNING);
            return 1;
        }
    }
    std::vector<uint8_t> b;
    {
        std::ifstream f(xbe, std::ios::binary);
        if (f) b.assign(std::istreambuf_iterator<char>(f), {});
        if (!f && !f.eof()) b.clear();
    }
    if (b.empty()) {
        MessageBoxW(nullptr, (L"Could not read " + xbe.wstring() + L".").c_str(), title.c_str(), MB_OK | MB_ICONWARNING);
        return 1;
    }
    std::vector<std::string> lines = Describe(xbe, b, kGame.profile);
    for (const std::string& l : lines) LOGR("copy check: %.200s", l.c_str());
    // the Desktop, or BREAKDOWN_REPORT_DIR as for --save-report
    fs::path folder = DesktopFolder();
    if (wchar_t env[MAX_PATH]; GetEnvironmentVariableW(L"BREAKDOWN_REPORT_DIR", env, MAX_PATH)) folder = env;
    fs::path txt = folder / (std::wstring(kGame.name) + L"-copy-check.txt");
    {
        std::ofstream f(txt, std::ios::binary | std::ios::trunc);
        for (const std::string& l : lines) f << l << "\r\n";
        if (!f) {
            MessageBoxW(nullptr, (L"Could not write " + txt.wstring() + L".").c_str(), title.c_str(),
                        MB_OK | MB_ICONWARNING);
            return 1;
        }
    }
    logx::Flush();
    if (!GetEnvironmentVariableW(L"BREAKDOWN_REPORT_DIR", nullptr, 0))
        ShellExecuteW(nullptr, L"open", txt.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return 0;
}

}  // namespace app
