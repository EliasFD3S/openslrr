#include "slrr/debug_stats.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>

namespace slrr::dbg {

struct Registry {
  std::mutex mu;
  std::deque<Stat> stats;  // stable addresses
  std::map<std::string, Stat*, std::less<>> by_path;
  // Frames.
  std::deque<float> frame_ms;
  std::vector<double> window_frames;
  int64_t window_start = 0;
  double fps = 0;
  std::deque<FrameRecord> spikes;
  double window_median = 0;

  static void roll(Stat& s, double seconds) {
    auto& w = s.window_;
    switch (s.kind_) {
      case Kind::Time:
        w.average = s.samples_ ? s.sum_ / s.samples_ : 0;
        w.maximum = s.max_;
        w.calls_per_second = seconds > 0 ? s.window_calls_ / seconds : 0;
        w.last = s.frame_value_;
        break;
      case Kind::Value:
        w.average = s.samples_ ? s.sum_ / s.samples_ : 0;
        w.minimum = s.min_;
        w.maximum = s.max_;
        w.last = s.value_.load(std::memory_order_relaxed);
        break;
      case Kind::Count:
        w.per_second = seconds > 0 ? s.sum_ / seconds : 0;
        w.total = s.total_;
        w.maximum = s.max_;
        break;
    }
    const double shown = s.kind_ == Kind::Count ? w.per_second : s.kind_ == Kind::Value ? w.last : w.average;
    s.history_[size_t(s.history_next_)] = float(shown);
    s.history_next_ = (s.history_next_ + 1) % int(s.history_.size());
    s.history_count_ = std::min(s.history_count_ + 1, int(s.history_.size()));
    s.sum_ = s.max_ = 0;
    s.min_ = 0;
    s.samples_ = 0;
    s.window_calls_ = 0;
  }
};

namespace {
Registry& registry() {
  static Registry r;
  return r;
}

template <class T>
void atomic_add(std::atomic<T>& target, T amount) {
  T current = target.load(std::memory_order_relaxed);
  while (!target.compare_exchange_weak(current, current + amount, std::memory_order_relaxed)) {
  }
}
}  // namespace

void Stat::add(double amount) {
  atomic_add(frame_, amount);
  calls_.fetch_add(1, std::memory_order_relaxed);
  touched_.store(true, std::memory_order_relaxed);
}

void Stat::set(double value) {
  value_.store(value, std::memory_order_relaxed);
  calls_.fetch_add(1, std::memory_order_relaxed);
  touched_.store(true, std::memory_order_relaxed);
}

Stat& stat(std::string_view path, Kind kind, std::string_view unit, std::string_view help) {
  auto& r = registry();
  std::lock_guard lock(r.mu);
  if (auto found = r.by_path.find(path); found != r.by_path.end()) return *found->second;
  auto& s = r.stats.emplace_back();
  s.path_ = path;
  s.kind_ = kind;
  s.unit_ = unit.empty() && kind == Kind::Time ? "ms" : std::string(unit);
  s.help_ = help;
  r.by_path.emplace(s.path_, &s);
  return s;
}

int64_t now_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

Timer::Timer(Stat& stat) : stat_(stat), start_(now_ns()) {}
Timer::~Timer() { stat_.add(double(now_ns() - start_) * 1e-6); }

void end_frame(double frame_ms) {
  auto& r = registry();
  std::lock_guard lock(r.mu);
  const int64_t now = now_ns();
  if (!r.window_start) r.window_start = now;
  // This frame's values.
  std::vector<std::pair<std::string, double>> causes;
  for (auto& s : r.stats) {
    double value = 0;
    if (s.kind_ == Kind::Value) {
      value = s.value_.load(std::memory_order_relaxed);
      if (!s.touched_.load(std::memory_order_relaxed)) continue;
      if (s.samples_ == 0) s.min_ = s.max_ = value;
      s.min_ = std::min(s.min_, value);
      s.max_ = std::max(s.max_, value);
    } else {
      value = s.frame_.exchange(0, std::memory_order_relaxed);
      s.max_ = std::max(s.max_, value);
      s.total_ += s.kind_ == Kind::Count ? value : 0;
      if (s.kind_ == Kind::Time && value >= .25) causes.push_back({s.path_, value});
    }
    s.frame_value_ = value;
    s.sum_ += value;
    s.window_calls_ += s.calls_.exchange(0, std::memory_order_relaxed);
    ++s.samples_;
  }
  // Frames and spikes.
  if (frame_ms > 0) {
    r.frame_ms.push_back(float(frame_ms));
    while (r.frame_ms.size() > 600) r.frame_ms.pop_front();
    r.window_frames.push_back(frame_ms);
    const bool spike = r.window_median > 0 && frame_ms > r.window_median * kSpikeFactor &&
                       frame_ms > r.window_median + 4;
    if (spike || frame_ms >= kLongFrameMs) {
      std::sort(causes.begin(), causes.end(),
                [](const auto& a, const auto& b) { return a.second > b.second; });
      if (causes.size() > 10) causes.resize(10);
    }
    if (frame_ms >= kLongFrameMs) {
      std::string line;
      for (const auto& [path, ms] : causes) {
        char item[256];
        std::snprintf(item, sizeof(item), "; %s %.1f", path.c_str(), ms);
        line += item;
      }
      std::printf("[long frame] %.1f ms%s\n", frame_ms, line.c_str());
      std::fflush(stdout);
    }
    if (spike) {
      r.spikes.push_front({frame_ms, std::move(causes)});
      while (r.spikes.size() > 24) r.spikes.pop_back();
    }
  }
  const double seconds = double(now - r.window_start) * 1e-9;
  if (seconds < 1) return;
  for (auto& s : r.stats) Registry::roll(s, seconds);
  if (!r.window_frames.empty()) {
    auto sorted = r.window_frames;
    std::sort(sorted.begin(), sorted.end());
    r.window_median = sorted[sorted.size() / 2];
    r.fps = double(sorted.size()) / seconds;
  }
  r.window_frames.clear();
  r.window_start = now;
}

std::vector<Row> rows() {
  auto& r = registry();
  std::lock_guard lock(r.mu);
  std::vector<Row> out;
  out.reserve(r.stats.size());
  for (const auto& s : r.stats) {
    Row row;
    row.path = s.path_;
    row.unit = s.unit_;
    row.help = s.help_;
    row.kind = s.kind_;
    row.active = s.touched_.load(std::memory_order_relaxed);
    row.window = s.window_;
    row.history.reserve(size_t(s.history_count_));
    const int size = int(s.history_.size());
    for (int i = 0; i < s.history_count_; ++i)
      row.history.push_back(s.history_[size_t((s.history_next_ - s.history_count_ + i + size) % size)]);
    out.push_back(std::move(row));
  }
  std::sort(out.begin(), out.end(), [](const Row& a, const Row& b) { return a.path < b.path; });
  return out;
}

Frames frames() {
  auto& r = registry();
  std::lock_guard lock(r.mu);
  Frames f;
  f.ms.assign(r.frame_ms.begin(), r.frame_ms.end());
  if (!f.ms.empty()) {
    std::vector<float> sorted = f.ms;
    std::sort(sorted.begin(), sorted.end());
    double total = 0;
    for (float v : sorted) total += v;
    f.average = total / double(sorted.size());
    f.p50 = sorted[sorted.size() / 2];
    f.p99 = sorted[std::min(sorted.size() - 1, sorted.size() * 99 / 100)];
    f.worst = sorted.back();
  }
  f.fps = r.fps;
  f.spikes.assign(r.spikes.begin(), r.spikes.end());
  return f;
}

void reset() {
  auto& r = registry();
  std::lock_guard lock(r.mu);
  r.frame_ms.clear();
  r.window_frames.clear();
  r.spikes.clear();
  r.window_median = 0;
  for (auto& s : r.stats) {
    s.window_ = {};
    s.history_count_ = s.history_next_ = 0;
    s.sum_ = s.min_ = s.max_ = s.total_ = 0;
    s.samples_ = 0;
    s.window_calls_ = 0;
  }
}

std::string format_row(const Row& row) {
  char line[512];
  const auto& w = row.window;
  const char* unit = row.unit.c_str();
  switch (row.kind) {
    case Kind::Time:
      std::snprintf(line, sizeof line, "%s: %.3f %s/frame (worst %.3f, %.0f calls/s)", row.path.c_str(),
                    w.average, unit, w.maximum, w.calls_per_second);
      break;
    case Kind::Value:
      std::snprintf(line, sizeof line, "%s: %.4g %s (min %.4g, max %.4g)", row.path.c_str(), w.last, unit,
                    w.minimum, w.maximum);
      break;
    case Kind::Count:
      std::snprintf(line, sizeof line, "%s: %.4g/s %s (total %.0f, worst frame %.0f)", row.path.c_str(),
                    w.per_second, unit, w.total, w.maximum);
      break;
  }
  return line;
}

std::string report_text() {
  std::string out;
  const auto f = frames();
  char line[512];
  std::snprintf(line, sizeof line,
                "frames (last %zu): %.1f FPS | avg %.2f ms | median %.2f | p99 %.2f | worst %.2f\n",
                f.ms.size(), f.fps, f.average, f.p50, f.p99, f.worst);
  out += line;
  if (!f.spikes.empty()) {
    out += "spikes (newest first):\n";
    for (const auto& spike : f.spikes) {
      std::snprintf(line, sizeof line, "  %.2f ms:", spike.ms);
      out += line;
      for (size_t i = 0; i < spike.causes.size() && i < 6; ++i) {
        std::snprintf(line, sizeof line, " %s %.2f;", spike.causes[i].first.c_str(), spike.causes[i].second);
        out += line;
      }
      out += "\n";
    }
  }
  out += "stats:\n";
  for (const auto& row : rows())
    if (row.active) out += "  " + format_row(row) + "\n";
  return out;
}

}  // namespace slrr::dbg
