// breakdown-recomp patch (native Linux build): the app pieces whose Windows versions are left out (report.cpp) in the
// shape the rest of the runtime calls them. Updates are update_linux.cpp's.
#include <string>

#include "app/app.h"
#include "app/update.h"
#include <windows.h>  // win32compat::Utf8

namespace app {

std::string Utf8(const std::wstring& w) { return win32compat::Utf8(w.c_str()); }

}  // namespace app
