#pragma once
// breakdown-recomp patch: the PC overlay (overlay.cpp)
#include <cstddef>
#include <cstdint>
#include <vector>
struct ImFont;
namespace app {
void DrawOverlay();  // each frame inside the ImGui frame, UiLock held, before GameInfo::ui
void ToggleMenu();   // window thread: F1
void LoadMenuFont(); // once, after ImGui::CreateContext
// breakdown-recomp patch (GitHub issue #4): a bold face for the prompts' key caps, loaded large so they stay sharp;
// null when there is none (then the menu's font)
ImFont* KeyCapFont();
// breakdown-recomp patch (GitHub issue #4, Kenney's icon fonts for the prompts): a font of the game's own, added with
// the menu's fonts at pixel height px, only the code points given; ttf stays the caller's and must outlive the overlay.
// Call before LoadMenuFont (GameInfo::init); *out is the font once loaded, else null.
void AddOverlayFont(const void* ttf, size_t bytes, float px, std::vector<uint32_t> codes, ImFont** out);
}  // namespace app
