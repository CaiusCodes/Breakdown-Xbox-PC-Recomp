// breakdown-recomp: keyboard as controller port 1 while the game window has focus, for testing without a pad.
// Enter START, Backspace BACK, arrows d-pad, Space/Z A, Escape/X B, C X, V Y. Merged with a real pad on that port.
#include "core/input.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace breakdown {

void KeyboardPad(int port, input::Pad& pad) {
#ifdef _WIN32
    if (port != 0) return;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (!fg || !GetWindowThreadProcessId(fg, &pid) || pid != GetCurrentProcessId()) return;
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    // buttons: dpad up/down/left/right, start, back, left thumb, right thumb
    const int kButtons[] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_BACK};
    uint16_t held = 0;
    for (int i = 0; i < 6; i++)
        if (down(kButtons[i])) held |= uint16_t(1u << i);
    // analog: A B X Y
    const bool face[4] = {down(VK_SPACE) || down('Z'), down(VK_ESCAPE) || down('X'), down('C'), down('V')};
    pad.connected = true;
    pad.buttons |= held;
    for (int i = 0; i < 4; i++)
        if (face[i]) pad.analog[i] = 0xFF;
#else
    (void)port;
    (void)pad;
#endif
}

}  // namespace breakdown
