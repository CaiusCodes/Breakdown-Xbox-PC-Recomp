#pragma once
// breakdown-recomp patch: the PC overlay (overlay.cpp)
struct ImFont;
namespace app {
void DrawOverlay();  // each frame inside the ImGui frame, UiLock held, before GameInfo::ui
void ToggleMenu();   // window thread: F1
void LoadMenuFont(); // once, after ImGui::CreateContext
// breakdown-recomp patch (GitHub issue #4): a bold face for the prompts' key caps, loaded large so they stay sharp;
// null when there is none (then the menu's font)
ImFont* KeyCapFont();
}  // namespace app
