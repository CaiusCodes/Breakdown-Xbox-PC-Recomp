// Sharper shadows for Breakdown: the game's real-time shadow maps drawn at more detail than the render scale gives.
//
// The game draws its shadow casters depth-only into 512x512 targets (three a frame in the opening rooms, progress.md
// 43) and the receivers compare against them. The D3D12 renderer makes every target at the render scale, so at 2x the
// maps are 1024x1024 already; this option multiplies that for 512x512 targets only (gpu::g_target_detail), up to 4096
// texels a side (three D24S8 maps then take 192 MB). The renderer sets viewports, scissors and slope depth bias by
// each target's own size and samples a target by its own size, so nothing else changes. No other 512x512 target has
// been seen in the game; one would only gain detail too.
#include <algorithm>
#include <cstdint>

#include "gpu/backend.h"

#ifdef _WIN32
#include <imgui.h>
#include "app/app.h"
#endif

namespace breakdown {

// settings.toml: shadow_detail (0 as the render scale, the console's look at 1x; 1 twice; 2 four times)
uint32_t g_shadow_detail = 0;
extern const wchar_t* const kShadowDetails[] = {L"As the render scale", L"High (2x)", L"Very high (4x)", nullptr};

namespace {
constexpr uint32_t kShadowMapSize = 512;

float Detail(uint32_t gw, uint32_t gh) {
    if (gw != kShadowMapSize || gh != kShadowMapSize) return 1;
    return float(1u << std::min<uint32_t>(g_shadow_detail, 2));
}

[[maybe_unused]] const bool g_detail_set = (gpu::g_target_detail = &Detail, true);
}  // namespace

// the F1 menu's entry, in the game's own section
void ShadowMenu() {
#ifdef _WIN32
    const char* details[] = {"As the render scale", "High (2x)", "Very high (4x)"};
    int detail = int(std::min<uint32_t>(g_shadow_detail, 2));
    if (ImGui::Combo("Shadow detail", &detail, details, 3)) {
        g_shadow_detail = uint32_t(detail);
        gpu::g_target_detail_epoch++;
        app::Save();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Sharper edges on the real-time shadows of people and objects: their shadow maps are drawn at "
                       "two or four times the render scale. Costs some video memory; applies at once.");
    ImGui::PopStyleColor();
#endif
}

}  // namespace breakdown
