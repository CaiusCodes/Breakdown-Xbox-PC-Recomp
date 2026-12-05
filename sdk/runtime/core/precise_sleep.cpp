// breakdown-recomp patch (perf pass, 2026-12-05): see precise_sleep.h
#include "core/precise_sleep.h"

#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

namespace timing {

#ifdef _WIN32
namespace {
// a high resolution timer wakes within about a tenth of a millisecond; what is left after it is yielded away
constexpr auto kSpin = std::chrono::microseconds(250);

struct Timer {
    HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    ~Timer() {
        if (h) CloseHandle(h);
    }
};
}  // namespace

void SleepUntil(std::chrono::steady_clock::time_point t) {
    using clock = std::chrono::steady_clock;
    thread_local Timer timer;
    for (;;) {
        auto left = t - clock::now();
        if (left <= kSpin) break;
        if (timer.h) {
            LARGE_INTEGER due;
            due.QuadPart = -std::chrono::duration_cast<std::chrono::nanoseconds>(left - kSpin).count() / 100;  // relative
            if (due.QuadPart < 0 && SetWaitableTimerEx(timer.h, &due, 0, nullptr, nullptr, nullptr, 0)) {
                WaitForSingleObject(timer.h, INFINITE);
                continue;
            }
        }
        // no high resolution timer (before Windows 10 1803): 1 ms sleeps (timeBeginPeriod(1)) until 2 ms before
        if (left <= std::chrono::milliseconds(2)) break;
        Sleep(1);
    }
    while (clock::now() < t) std::this_thread::yield();
}
#else
void SleepUntil(std::chrono::steady_clock::time_point t) { std::this_thread::sleep_until(t); }
#endif

}  // namespace timing
