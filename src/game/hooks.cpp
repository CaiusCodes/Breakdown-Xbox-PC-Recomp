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
X86_EXTERN_FUNC(__imp__sub_0002C650);
X86_FUNC(sub_0002C650) {
    using clock = std::chrono::steady_clock;
    uint32_t obj = kernel::R32(ctx.esp + 0xC);
    if (obj && !kernel::R32(obj + 0x1C0)) {
        auto start = clock::now();
        while (!kernel::R32(obj + 0x1C0) && clock::now() - start < std::chrono::milliseconds(500))
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        static std::atomic<int> logged{0};
        if (logged++ < 8)
            LOGR("breakdown: load completion for %08X waited %lld us for the loader", obj,
                 (long long)std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - start).count());
    }
    __imp__sub_0002C650(ctx, base);
}
