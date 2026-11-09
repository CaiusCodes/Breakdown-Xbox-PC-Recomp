// breakdown-recomp patch: the release's folders (app.h, Folders)
#include <fstream>
#include <string>
#include <system_error>

#include "app/app.h"

namespace app {

namespace {

// breakdown-recomp patch: the saves folder the player chose in the setup, one UTF-8 line in
// resources\settings\saves_location.txt; none (or an unusable folder) keeps resources\saves
std::filesystem::path SavesLocationFile(const std::filesystem::path& settings) { return settings / "saves_location.txt"; }

std::filesystem::path ChosenSaves(const std::filesystem::path& settings) {
    std::ifstream f(SavesLocationFile(settings), std::ios::binary);
    std::string line;
    if (!f || !std::getline(f, line)) return {};
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
    if (line.empty()) return {};
    std::filesystem::path p = std::filesystem::u8path(line);
    // a folder that is not there (a drive unplugged) falls back to resources\saves for this start, without making it
    std::error_code ec;
    return std::filesystem::is_directory(p, ec) ? p : std::filesystem::path();
}

Folders& Mutable() {
    static Folders f = [] {
        Folders f;
        std::filesystem::path exe = ExeDir(), res = exe / "resources";
        std::error_code ec;
        f.portable = std::filesystem::is_directory(res, ec);
        if (f.portable) {
            f.game = res / "game";
            f.settings = res / "settings";
            f.saves = res / "saves";
            f.logs = res / "logs";
            f.runtime = res / "runtime";
            f.textures = res / "textures";
            for (auto* d : {&f.settings, &f.saves, &f.logs, &f.runtime}) std::filesystem::create_directories(*d, ec);
            if (std::filesystem::path chosen = ChosenSaves(f.settings); !chosen.empty()) f.saves = chosen;
        } else {
            f.settings = exe;
            f.saves = exe / "hdd";
            f.logs = exe / "logs";
            f.runtime = exe;
            f.textures = exe / "textures";
        }
        return f;
    }();
    return f;
}

}  // namespace

const Folders& Paths() { return Mutable(); }

std::filesystem::path DefaultSaves() {
    return Paths().portable ? ExeDir() / "resources" / "saves" : ExeDir() / "hdd";
}

// the setup's choice: written for later starts and used from now on (before the game boots); empty: the default
bool SetSavesLocation(const std::filesystem::path& dir) {
    Folders& f = Mutable();
    if (!f.portable) return false;
    std::error_code ec;
    std::filesystem::path target = dir.empty() ? DefaultSaves() : dir;
    std::filesystem::create_directories(target, ec);
    if (!std::filesystem::is_directory(target, ec)) return false;
    if (dir.empty() || std::filesystem::equivalent(target, DefaultSaves(), ec)) {
        std::filesystem::remove(SavesLocationFile(f.settings), ec);
    } else {
        std::u8string u = target.u8string();
        std::ofstream(SavesLocationFile(f.settings), std::ios::binary).write(reinterpret_cast<const char*>(u.data()),
                                                                             std::streamsize(u.size()));
    }
    f.saves = target;
    return true;
}

}  // namespace app
