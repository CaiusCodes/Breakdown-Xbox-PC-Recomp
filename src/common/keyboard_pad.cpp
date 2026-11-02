// breakdown-recomp: keyboard as controller port 1 while the game window has focus, for testing without a pad.
// Enter START, Backspace BACK, arrows d-pad, Space/Z A, Escape/X B, C X, V Y, WASD left stick, IJKL right stick,
// Q/E left/right trigger. Merged with a real pad on that port. The planned keyboard and mouse scheme is docs/input-plan.md.
#include "core/input.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace breakdown {

void KeyboardPad(int port, input::Pad& pad) {
#ifdef _WIN32
    if (port != 0) return;
    // the keyboard stays plugged in while another window has focus: no "reconnect the controller" pause on alt-tab
    pad.connected = true;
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
    if (down('Q')) pad.analog[6] = 0xFF;
    if (down('E')) pad.analog[7] = 0xFF;
    // sticks: full deflection, only where the real pad is centred
    auto axis = [&](int minus, int plus) { return int16_t((down(plus) ? 32767 : 0) - (down(minus) ? 32767 : 0)); };
    if (int16_t v = axis('A', 'D')) pad.lx = v;
    if (int16_t v = axis('S', 'W')) pad.ly = v;
    if (int16_t v = axis('J', 'L')) pad.rx = v;
    if (int16_t v = axis('K', 'I')) pad.ry = v;
#else
    (void)port;
    (void)pad;
#endif
}

}  // namespace breakdown
