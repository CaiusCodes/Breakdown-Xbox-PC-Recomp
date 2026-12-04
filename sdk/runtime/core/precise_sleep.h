// breakdown-recomp patch (perf pass, 2026-12-05): sleeping until a point in time without burning a core. The frame
// limiters (app::Pace, Breakdown's fast play) slept in 1 ms steps until 2 ms before the frame was due and spun on
// yield() for the rest: up to 2 ms of a core every frame (12% of a core at 60 fps, a quarter at 144). The emulated
// vertical blank slept with std::this_thread::sleep_until, which on Windows wakes up to a millisecond or more late,
// so the console's 60 Hz blank (and every frame paced by it) jittered by that much.
//
// SleepUntil waits on a high resolution waitable timer (Windows 10 1803 and later; plain 1 ms sleeps before that)
// until shortly before the time, then yields for what is left: a few hundred microseconds at most. On Linux the
// kernel's own sleep is already that precise.
#pragma once
#include <chrono>

namespace timing {

void SleepUntil(std::chrono::steady_clock::time_point t);

}  // namespace timing
