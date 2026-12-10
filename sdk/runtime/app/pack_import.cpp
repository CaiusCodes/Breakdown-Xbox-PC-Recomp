// breakdown-recomp patch (j, 2026-12-10): F1 > Textures > Import texture pack (pack_import.h). The zip is read with
// miniz (sdk/third_party/miniz); only its .png and .dds files are unpacked, each under its own path in the zip, so a
// pack's folders stay as they were (the pack is listed recursively, gpu/texturedumper.cpp).
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#else
#include <SDL3/SDL.h>
#endif

#include "app/pack_import.h"

#include <atomic>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <miniz.h>

#include "app/app.h"
#include "core/log.h"

namespace app::packimport {

namespace {

namespace fs = std::filesystem;

struct State {
    std::mutex lock;
    bool busy = false;
    std::string line;
    std::string imported;  // TakeImported's
};
State& S() {
    static State* s = new State;  // left for the process's end: an import may still be running then
    return *s;
}

void Set(const std::string& line) {
    std::lock_guard l(S().lock);
    S().line = line;
}

std::string Utf8(const fs::path& p) {
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}
fs::path FromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

bool IsImage(const std::string& name) {
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = name.substr(dot);
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".png" || ext == ".dds";
}

// a zip entry's name as a path under the pack's folder; empty when it would leave it (.., a drive, an absolute path)
fs::path Inside(const std::string& name) {
    fs::path out;
    std::string part;
    for (size_t i = 0; i <= name.size(); i++) {
        if (i < name.size() && name[i] != '/' && name[i] != '\\') {
            part += name[i];
            continue;
        }
        if (part == "..") return {};
        if (part.find(':') != std::string::npos) return {};
        if (!part.empty() && part != ".") out /= FromUtf8(part);
        part.clear();
    }
    return out;
}

// the zip's name, as a folder name Windows and Linux both take
std::string PackName(const fs::path& zip) {
    std::string name;
    for (char c : Utf8(zip.stem())) {
        if (static_cast<unsigned char>(c) < 32 || std::string("<>:\"/\\|?*").find(c) != std::string::npos) c = ' ';
        name += c;
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) name.pop_back();
    while (!name.empty() && name.front() == ' ') name.erase(name.begin());
    return name.empty() ? "Imported pack" : name;
}

// miniz hands the unpacked bytes here
size_t WriteOut(void* out, mz_uint64, const void* data, size_t n) {
    static_cast<std::ofstream*>(out)->write(static_cast<const char*>(data), std::streamsize(n));
    return static_cast<std::ofstream*>(out)->good() ? n : 0;
}

// on the import's thread: the zip's images into a new folder of textures\replacement
void Import(const fs::path& zip) {
    std::string zip_name = Utf8(zip.filename());
    LOGR("texture pack import: %s", Utf8(zip).c_str());
    const fs::path root = Paths().textures / "replacement";
    std::string name = PackName(zip);
    std::error_code ec;
    // never into a pack that is there already: "Name 2", "Name 3" ...
    std::string folder = name;
    for (int n = 2; fs::exists(root / FromUtf8(folder), ec); n++) folder = name + " " + std::to_string(n);
    const fs::path dest = root / FromUtf8(folder);

#ifdef _WIN32
    FILE* f = _wfopen(zip.c_str(), L"rb");
#else
    FILE* f = std::fopen(zip.c_str(), "rb");
#endif
    mz_zip_archive z{};
    if (!f || !mz_zip_reader_init_cfile(&z, f, 0, 0)) {
        if (f) std::fclose(f);
        LOGR("texture pack import: not a zip (%s)", f ? mz_zip_get_error_string(mz_zip_get_last_error(&z)) : "can't open");
        Set(zip_name + " couldn't be opened as a zip.");
        return;
    }
    const mz_uint files = mz_zip_reader_get_num_files(&z);
    size_t images = 0, failed = 0;
    for (mz_uint i = 0; i < files; i++) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&z, i, &st) || st.m_is_directory || !IsImage(st.m_filename)) continue;
        fs::path rel = Inside(st.m_filename);
        if (rel.empty()) continue;
        fs::path out = dest / rel;
        fs::create_directories(out.parent_path(), ec);
        std::ofstream o(out, std::ios::binary);
        if (!o || !mz_zip_reader_extract_to_callback(&z, i, WriteOut, &o, 0)) {
            failed++;
            continue;
        }
        images++;
        if (images % 64 == 0) Set("Importing " + std::to_string(images) + " textures...");
    }
    mz_zip_reader_end(&z);
    std::fclose(f);
    LOGR("texture pack import: %zu images into %s, %zu failed", images, Utf8(dest).c_str(), failed);
    if (!images) {
        fs::remove_all(dest, ec);  // the folder this made, empty but for folders
        Set("No textures (.png or .dds) were found in " + zip_name + ".");
        return;
    }
    std::lock_guard l(S().lock);
    S().line = "Imported " + folder + ": " + std::to_string(images) + " textures" +
               (failed ? ", " + std::to_string(failed) + " couldn't be written." : ".");
    S().imported = folder;
}

void Finish(const fs::path& zip) {
    if (!zip.empty()) Import(zip);
    std::lock_guard l(S().lock);
    S().busy = false;
}

#ifdef _WIN32
// the picker, on the import's own thread (it waits for the player)
fs::path Pick() {
    fs::path out;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* d = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
        DWORD opts = 0;
        d->GetOptions(&opts);
        d->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST);
        COMDLG_FILTERSPEC types[] = {{L"Texture packs (*.zip)", L"*.zip"}};
        d->SetFileTypes(1, types);
        d->SetTitle(L"Choose a texture pack (.zip)");
        if (SUCCEEDED(d->Show(nullptr))) {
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
    }
    CoUninitialize();
    return out;
}
#else
void SDLCALL OnPicked(void*, const char* const* files, int) {
    fs::path zip = files && files[0] ? FromUtf8(files[0]) : fs::path();
    if (!files) LOGR("texture pack import: no file picker (%s)", SDL_GetError());
    std::thread([zip] { Finish(zip); }).detach();
}
void SDLCALL ShowPicker(void*) {
    static const SDL_DialogFileFilter kZip[] = {{"Texture packs (.zip)", "zip"}};
    SDL_ShowOpenFileDialog(OnPicked, nullptr, static_cast<SDL_Window*>(Window()), kZip, 1, nullptr, false);
}
#endif

}  // namespace

void Start() {
    {
        std::lock_guard l(S().lock);
        if (S().busy) return;
        S().busy = true;
        S().line.clear();
    }
#ifdef _WIN32
    std::thread([] { Finish(Pick()); }).detach();
#else
    // SDL's dialogs are asked for on the main thread; the answer comes to OnPicked
    if (!SDL_RunOnMainThread(ShowPicker, nullptr, false)) {
        LOGR("texture pack import: no file picker (%s)", SDL_GetError());
        Set("The file picker couldn't open. Copy the pack's folder in with Open instead.");
        Finish({});
    }
#endif
}

void StartFile(const std::string& utf8_path) {
    {
        std::lock_guard l(S().lock);
        if (S().busy) return;
        S().busy = true;
        S().line.clear();
    }
    fs::path zip = FromUtf8(utf8_path);
    std::thread([zip] { Finish(zip); }).detach();
}

Status Get() {
    std::lock_guard l(S().lock);
    return {S().busy, S().line};
}

std::string TakeImported() {
    std::lock_guard l(S().lock);
    return std::exchange(S().imported, std::string());
}

}  // namespace app::packimport
