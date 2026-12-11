#pragma once
// The clock the simulation reads (#772): script sleeps, GameType timers,
// System.currentTime. Normally the wall clock since start. A frame-locked
// benchmark switches it to a frame clock that advances only by each frame's
// fixed step, so a run with the same --seed replays the same scene whatever
// the machine's speed.
#include <chrono>

namespace slrr {

namespace host_clock_detail {
inline bool frame_locked = false;
inline double frame_seconds = 0;
inline const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
}  // namespace host_clock_detail

// Seconds since start: wall time, or the frames' fixed steps when locked.
inline double host_clock_seconds() {
  using namespace host_clock_detail;
  if (frame_locked) return frame_seconds;
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// Locks the clock to frames, from 0: call it before any script runs.
inline void host_clock_lock_to_frames() {
  using namespace host_clock_detail;
  if (frame_locked) return;
  frame_seconds = 0;
  frame_locked = true;
}

inline bool host_clock_frame_locked() { return host_clock_detail::frame_locked; }

// One frame's step; ignored unless the clock is locked to frames.
inline void host_clock_advance(double seconds) {
  using namespace host_clock_detail;
  if (frame_locked && seconds > 0) frame_seconds += seconds;
}

}  // namespace slrr
