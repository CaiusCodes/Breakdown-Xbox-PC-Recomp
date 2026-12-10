// breakdown-recomp patch (j, 2026-12-10: "We don't have an import Texture pack do we?"): F1 > Textures > Import texture
// pack. The player picks a .zip; its images are unpacked on a thread of their own into a new folder of
// textures\replacement named after the zip, which the menu then picks as the texture pack.
#pragma once

#include <string>

namespace app::packimport {

struct Status {
    bool busy = false;  // the picker is open or a zip is being unpacked
    std::string line;   // what happened, for a muted line under the button; empty before the first import
};

// opens the system's file picker for a .zip; nothing when an import is already under way
void Start();
// the same for a .zip named here (a test run's "import_pack PATH")
void StartFile(const std::string& utf8_path);
Status Get();
// the folder name of a pack an import just finished, once; empty otherwise
std::string TakeImported();

}  // namespace app::packimport
