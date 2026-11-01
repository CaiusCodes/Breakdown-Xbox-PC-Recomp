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

void WaitForLoader(uint32_t obj, uint32_t slot, const char* what) {
    using clock = std::chrono::steady_clock;
    if (!obj || kernel::R32(obj + slot)) return;
    auto start = clock::now();
    while (!kernel::R32(obj + slot) && clock::now() - start < std::chrono::milliseconds(500))
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    static std::atomic<int> logged{0};
    if (logged++ < 16)
        LOGR("breakdown: %s completion for %08X waited %lld us for the loader", what, obj,
             (long long)std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - start).count());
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
