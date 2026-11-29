#pragma once
#include <chrono>  // breakdown-recomp patch: BlankWaitTimer
#include <cstdint>
#include <mutex>

#include "gpu/state.h"

namespace d3d {

gpu::State& State();
std::recursive_mutex& Lock();
// breakdown-recomp patch: vertical blanks whose title callback has run, and a wait for the next one (false on the
// timeout, or when no blank thread runs)
uint64_t BlanksDone();
bool WaitBlankDone(uint64_t seen, uint32_t timeout_ms);
// breakdown-recomp patch: the time a thread waits for a vertical blank (BlockUntilVerticalBlank, WaitBlankDone, a
// title's own pacing), kept apart from its work in the title frame log; one on the stack covers its scope
uint64_t& ThreadBlankWaitNs();
struct BlankWaitTimer {
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    ~BlankWaitTimer() {
        ThreadBlankWaitNs() += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    }
};
// breakdown-recomp patch: a title's own wait in place of BlockUntilVerticalBlank, given the call's return address;
// true when it has waited (a frame rate above the display's paces itself instead of waiting for a blank)
using BlankWaitHook = bool (*)(uint32_t ret);
inline BlankWaitHook g_blank_wait_hook = nullptr;

}  // namespace d3d
