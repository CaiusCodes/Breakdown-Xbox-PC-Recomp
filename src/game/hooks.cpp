// Hooks for default.xbe. A strong definition replaces the recompiled function at that address, for example:
//
// #include "xdk/hle.h"
//
// X86_EXTERN_FUNC(__imp__sub_00012345);
// X86_FUNC(sub_00012345) {
//     __imp__sub_00012345(ctx, base);  // the original
// }
#include <atomic>
#include <chrono>
#include <thread>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

// Area loads: the loader (0x2C3D0, on the main thread) queues a read with the file worker thread, wakes it, and only
// on return stores the new buffer at obj+0x1C0; the completion (0x2C650, on the worker) reads that slot. On the
// single-core console the worker cannot finish a read in that gap. Here it runs in parallel and the cached read is
// instant, so about 1 boot in 8 the completion saw a null slot and crashed writing to address 0x10 (right after
// opening.evd loads). The completion now waits for the slot, as the console's ordering guaranteed.
// The block preloader (0x2CD80, read queued by 0x1A210) has the same gap: it stores the read's handle at obj+0x1BC
// on return, and its completion (0x2C980) copies that slot to 0x2A8E54, which the area code then opens as a pak.
// Seen once as a null read at 0x1B4C0 after "block_A_s02a01_010_p.pak" opened.
namespace {

// waits (at most half a second) until done() says the loader has stored what the completion needs
template <class Done>
void WaitForLoaderUntil(uint32_t obj, const char* what, Done done) {
    using clock = std::chrono::steady_clock;
    if (!obj || done()) return;
    auto start = clock::now();
    while (!done() && clock::now() - start < std::chrono::milliseconds(500))
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    static std::atomic<int> logged{0};
    if (logged++ < 16)
        LOGR("breakdown: %s completion for %08X waited %lld us for the loader", what, obj,
             (long long)std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - start).count());
}

void WaitForLoader(uint32_t obj, uint32_t slot, const char* what) {
    WaitForLoaderUntil(obj, what, [&] { return kernel::R32(obj + slot) != 0; });
}

}  // namespace

X86_EXTERN_FUNC(__imp__sub_0002C650);
X86_FUNC(sub_0002C650) {
    WaitForLoader(kernel::R32(ctx.esp + 0xC), 0x1C0, "load");
    __imp__sub_0002C650(ctx, base);
}

// (status, obj): only a successful read stores the handle
X86_EXTERN_FUNC(__imp__sub_0002C980);
X86_FUNC(sub_0002C980) {
    if (int32_t(kernel::R32(ctx.esp + 8)) >= 0) WaitForLoader(kernel::R32(ctx.esp + 0xC), 0x1BC, "preload");
    __imp__sub_0002C980(ctx, base);
}

// The same gap at the start of the game (2026-12-15, a Linux player's black screen on relaunch): a task queues a pak
// read with 0x1A1D0, then, on return, stores the read's handle and its own waiting state. A cached read finished on
// the worker first, and its completion's state ("loaded") was then written over by the task's "waiting", which no
// completion ever changes again: the game kept drawing a black screen and never reached the title. Seen in the cloud
// about 1 start in 10 with Skip intro on (the title's read then comes at once, its file still in the PC's cache), not
// at all with the logos playing. Each completion (status, obj) now waits, on success, until its task has stored both.
// - title.pak, the title screen (0x11CFC0 state 3 -> 0x1A1D0 -> handle obj+0x44, state obj+0x34 = 0; completion
//   0x117AA0 sets state 4)
// - base.pak at boot (0x26550 state 0 -> handle obj+0x40, state obj+0x3C = 1; completion 0x26480 sets state 2)
// - the two other reads written the same way (0x13571F: handle obj+0x44, state 0, completion 0x134EC0; 0x1348FF:
//   state 0 first, then handle obj+0x58, completion 0x133E30)
namespace {
bool Succeeded(X86Context& ctx) { return int32_t(kernel::R32(ctx.esp + 8)) >= 0; }
uint32_t Obj(X86Context& ctx) { return kernel::R32(ctx.esp + 0xC); }
}  // namespace

X86_EXTERN_FUNC(__imp__sub_00117AA0);
X86_FUNC(sub_00117AA0) {
    uint32_t obj = Obj(ctx);
    if (Succeeded(ctx))
        WaitForLoaderUntil(obj, "title", [&] { return kernel::R32(obj + 0x44) && kernel::R32(obj + 0x34) == 0; });
    __imp__sub_00117AA0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00026480);
X86_FUNC(sub_00026480) {
    uint32_t obj = Obj(ctx);
    if (int32_t(kernel::R32(ctx.esp + 8)) > 0)  // its own test: jle is a failure
        WaitForLoaderUntil(obj, "boot", [&] { return kernel::R32(obj + 0x40) && kernel::R32(obj + 0x3C) == 1; });
    __imp__sub_00026480(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00134EC0);
X86_FUNC(sub_00134EC0) {
    uint32_t obj = Obj(ctx);
    if (Succeeded(ctx))
        WaitForLoaderUntil(obj, "menu", [&] { return kernel::R32(obj + 0x44) && kernel::R32(obj + 0x34) == 0; });
    __imp__sub_00134EC0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_00133E30);
X86_FUNC(sub_00133E30) {
    if (Succeeded(ctx)) WaitForLoader(Obj(ctx), 0x58, "menu");
    __imp__sub_00133E30(ctx, base);
}
