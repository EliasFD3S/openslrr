#pragma once

// Debug statistics for the debug menu and its text report (#632).
//
// Any subsystem publishes numbers under a path such as
// "Physics/Sync/Prepare batch"; the menu shows them as a tree and the report
// lists them all, so a new measurement needs no menu code. Three kinds:
//
// - Time (ms): add() sums the calls of a frame. Shown as the average per
//   frame over the last second, the worst frame of that second, and calls
//   per second. Use Timer for a scope.
// - Value: set() keeps the last value. Shown as the last, minimum and
//   maximum over the last second.
// - Count: add() counts events. Shown per second, with the total.
//
// Stats are registered once (static references) and updated with atomics:
// add() and set() may run on any thread, a step team helper included. The
// host thread rolls the frame and the window in end_frame().

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace slrr::dbg {

enum class Kind : uint8_t { Time, Value, Count };

class Stat {
 public:
  void add(double amount);
  void set(double value);

  // Published once per window by end_frame (host thread).
  struct Window {
    double average = 0, minimum = 0, maximum = 0, last = 0;
    double per_second = 0, total = 0, calls_per_second = 0;
  };

  // The rest belongs to debug_stats.cpp.
  std::string path_, unit_, help_;
  Kind kind_ = Kind::Time;
  std::atomic<double> frame_{0};    // Time, Count: this frame's sum
  std::atomic<double> value_{0};    // Value: the last set
  std::atomic<uint64_t> calls_{0};  // this frame
  std::atomic<bool> touched_{false};
  // Host-side accumulation over the window.
  double sum_ = 0, min_ = 0, max_ = 0, total_ = 0;
  uint64_t window_calls_ = 0;
  uint32_t samples_ = 0;
  double frame_value_ = 0;  // the last frame's value
  Window window_;
  std::array<float, 60> history_{};  // one entry per window (about 60 s)
  int history_next_ = 0, history_count_ = 0;
};

// The stat at `path`, created on first use. Keep the reference in a static:
// the lookup takes a lock. `unit` is shown after the numbers ("ms" for Time
// by default); `help` is a tooltip in the menu.
Stat& stat(std::string_view path, Kind kind, std::string_view unit = {},
           std::string_view help = {});

// Adds the scope's duration in milliseconds to a Time stat.
class Timer {
 public:
  explicit Timer(Stat& stat, std::atomic<int64_t>* ticks = nullptr);
  ~Timer();
  Timer(const Timer&) = delete;
  Timer& operator=(const Timer&) = delete;
  // Split scopes that enclose a modal script pump on this thread. A
  // concurrent submission or physics job still reports when it finishes.
  static void split(int64_t now);

 private:
  void account(int64_t now);
  Stat& stat_;
  std::atomic<int64_t>* ticks_;
  int64_t start_;
  Timer* next_;
  Timer** link_;
};
int64_t now_ns();
int64_t interval_start_ns();

// A script can present a loading plate or pump an entire modal frame
// before returning to its caller. Give each interval its own sample.
enum class FrameSource : uint8_t { Host, Pump, Loading, Present };
const char* frame_source(FrameSource source);
// Keep gauges and totals, dropping setup time from the first interval.
void begin_intervals(int64_t now);
void end_frame(double frame_ms, FrameSource source = FrameSource::Host);

struct Row {
  std::string path, unit, help;
  Kind kind = Kind::Time;
  bool active = false;  // updated at least once
  Stat::Window window;
  std::vector<float> history;  // oldest first
};
std::vector<Row> rows();
// One row as a report line.
std::string format_row(const Row& row);

// The frames of the last ten seconds and the slowest ones with their causes.
struct FrameRecord {
  double ms = 0;
  // The Time stats that cost the most in that frame, largest first.
  std::vector<std::pair<std::string, double>> causes;
  FrameSource source = FrameSource::Host;
};
struct Frames {
  std::vector<float> ms;  // oldest first, at most 600
  double average = 0, p50 = 0, p99 = 0, worst = 0, fps = 0;
  std::vector<FrameRecord> spikes;  // newest first, at most 24
};
Frames frames();
// Drops the history, the windows and the spike log.
void reset();
// A frame counts as a spike above this multiple of the window's median and
// at least 4 ms above it.
inline constexpr double kSpikeFactor = 1.5;
// A frame this long is also printed to stdout with its causes ("[long
// frame]"), since the spike log keeps only the newest 24 (#676, step 2d).
inline constexpr double kLongFrameMs = 250.;

// All stats as text, grouped by path, for the report.
std::string report_text();

}  // namespace slrr::dbg
