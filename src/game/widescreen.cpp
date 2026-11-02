// True widescreen (Hor+). Breakdown draws a 4:3 picture whatever the console reports (harness: the same frames told a
// 4:3 and a 16:9 TV). Its camera's projection lives at 0x4355B0. The setters (0x191DC0 field of view and aspect,
// 0x191E00 horizontal field of view, 0x191E70 off centre, 0x191EC0 a given matrix) fill it and then reach 0x191BF0
// (through 0x191D30, the viewport, or after 0x191930, the offset projections), which sets it on the device and
// inverts it into the culling frustum (0x18BD20); 0x18D730 sets it again for each 3D pass. Those three widen it in
// place first:
// scaling the clip x column by 1 / WideView shows more at the sides with nothing stretched once the frame is shown
// in the display's shape, and the game culls with the same wider frustum. The renderer squeezes flat draws (HUD,
// menus) back to 4:3 in the middle (gpu/widescreen.h).
#include <bit>
#include <cstring>
#include <mutex>

#include "app/app.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace breakdown {
namespace {

constexpr uint32_t kProjection = 0x4355B0;

std::mutex g_lock;
float g_in[16], g_out[16], g_k = 1;  // the game's last matrix, what it became, by how much
bool g_have = false;

void Read(float m[16]) {
    for (int i = 0; i < 16; i++) m[i] = std::bit_cast<float>(kernel::R32(kProjection + uint32_t(i) * 4));
}
void Write(const float m[16]) {
    for (int i = 0; i < 16; i++) kernel::W32(kProjection + uint32_t(i) * 4, std::bit_cast<uint32_t>(m[i]));
}

void Widen() {
    float k = app::WideView();
    std::lock_guard lock(g_lock);
    float m[16];
    Read(m);
    if (g_have && std::memcmp(m, g_out, sizeof(m)) == 0) {
        if (k == g_k) return;               // already widened by this much
        std::memcpy(m, g_in, sizeof(m));    // the setting changed: start again from the game's
    }
    if (m[11] == 0) return;                 // orthographic: flat draws, the renderer's (row major, _24)
    std::memcpy(g_in, m, sizeof(m));
    for (int r = 0; r < 4; r++) m[r * 4] /= k;
    std::memcpy(g_out, m, sizeof(m));
    g_k = k;
    g_have = true;
    if (k != 1) Write(m);
    static int logged = 0;
    if (logged++ < 4) LOGR("breakdown: camera x scale %.4f -> %.4f (view %.3f times 4:3)", g_in[0], m[0], k);
}

}  // namespace
}  // namespace breakdown

X86_EXTERN_FUNC(__imp__sub_00191D30);
X86_FUNC(sub_00191D30) {
    breakdown::Widen();
    __imp__sub_00191D30(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00191930);
X86_FUNC(sub_00191930) {
    breakdown::Widen();
    __imp__sub_00191930(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_0018D730);
X86_FUNC(sub_0018D730) {
    breakdown::Widen();
    __imp__sub_0018D730(ctx, base);
}
