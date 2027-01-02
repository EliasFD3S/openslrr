#include "slrr/worker_thread.hpp"
#include "slrr/step_team.hpp"

#include "slrr/frame_profiler.hpp"
#include "slrr/thread_placement.hpp"
#include "slrr/job_system.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
#include <immintrin.h>
#define SLRR_SPIN_PAUSE() _mm_pause()
#else
#define SLRR_SPIN_PAUSE() std::this_thread::yield()
#endif

namespace slrr {
namespace {

// The round ticket: the round number in the high half, the next index to
// claim in the low half, kClosed while the caller sets up a round.
constexpr uint64_t kClosed = 0xffffffffu;
constexpr uint64_t pack(uint64_t round, uint64_t index) { return round << 32 | index; }
constexpr uint64_t round_of(uint64_t ticket) { return ticket >> 32; }
constexpr uint64_t index_of(uint64_t ticket) { return ticket & 0xffffffffu; }

// How long a helper spins for the next round before it sleeps. Solver steps
// of a frame-locked batch follow each other closely; a free-running thread
// waits about a millisecond between steps, and the helpers then sleep.
constexpr auto kSpin = std::chrono::microseconds(100);

}  // namespace

struct StepTeam::State {
  std::atomic<uint64_t> ticket{pack(0, kClosed)};
  std::atomic<size_t> count{0}, done{0};
  std::atomic<const std::function<void(size_t)>*> body{nullptr};
  uint64_t round = 0;  // the caller's
  std::mutex mu;
  std::condition_variable wake;
  std::mutex error_mu;
  std::exception_ptr error;
  std::vector<WorkerThread> helpers;

  // Runs indices of `current` until none is left or the round has changed.
  // A claimed index keeps its round open (done stays below count), so the
  // count and body read after a successful claim belong to that round.
  void drain(uint64_t current) {
    for (;;) {
      uint64_t ticket_now = ticket.load(std::memory_order_acquire);
      if (round_of(ticket_now) != current || index_of(ticket_now) == kClosed) return;
      if (index_of(ticket_now) >= count.load(std::memory_order_relaxed)) return;
      if (!ticket.compare_exchange_weak(ticket_now, ticket_now + 1, std::memory_order_acq_rel))
        continue;
      try {
        (*body.load(std::memory_order_relaxed))(static_cast<size_t>(index_of(ticket_now)));
      } catch (...) {
        std::lock_guard lock(error_mu);
        if (!error) error = std::current_exception();
      }
      done.fetch_add(1, std::memory_order_release);
    }
  }

  void work(const WorkerStop& stop) {
    perf::worker_thread() = true;
    uint64_t seen = 0;
    const auto ready = [&] {
      const uint64_t t = ticket.load(std::memory_order_acquire);
      return round_of(t) != seen && index_of(t) != kClosed;
    };
    while (!stop.stop_requested()) {
      const auto until = std::chrono::steady_clock::now() + kSpin;
      while (!ready() && std::chrono::steady_clock::now() < until) SLRR_SPIN_PAUSE();
      if (!ready()) {
        std::unique_lock lock(mu);
        stop.wait(lock, ready);
        if (stop.stop_requested()) return;
      }
      seen = round_of(ticket.load(std::memory_order_acquire));
      sample_thread(ThreadRole::Step);
      drain(seen);
    }
  }
};

StepTeam::StepTeam(size_t helpers) : state_(std::make_unique<State>()) {
  for (size_t i = 0; i < helpers; ++i) {
    try {
      state_->helpers.emplace_back(state_->mu, state_->wake, [state = state_.get()](const WorkerStop& stop) { state->work(stop); });
    } catch (const std::system_error&) {
      break;  // run with the helpers that started
    }
  }
}

StepTeam::~StepTeam() {
  for (auto& helper : state_->helpers) helper.request_stop();
  state_->helpers.clear();  // joins
}

size_t StepTeam::threads() const { return state_->helpers.size() + 1; }

void StepTeam::run(size_t count, const std::function<void(size_t)>& body) {
  if (count == 0) return;
  auto& s = *state_;
  if (s.helpers.empty() || count == 1) {
    std::exception_ptr error;
    for (size_t i = 0; i < count; ++i) {
      try {
        body(i);
      } catch (...) {
        if (!error) error = std::current_exception();
      }
    }
    if (error) std::rethrow_exception(error);
    return;
  }
  const uint64_t current = ++s.round;
  // Closed first: a helper still holding the previous round's ticket fails
  // its claim instead of reading this round's count.
  s.ticket.store(pack(current, kClosed), std::memory_order_seq_cst);
  s.count.store(count, std::memory_order_relaxed);
  s.body.store(&body, std::memory_order_relaxed);
  s.done.store(0, std::memory_order_relaxed);
  s.error = nullptr;
  {
    std::lock_guard lock(s.mu);
    s.ticket.store(pack(current, 0), std::memory_order_release);
  }
  s.wake.notify_all();
  s.drain(current);
  while (s.done.load(std::memory_order_acquire) < count) SLRR_SPIN_PAUSE();
  if (s.error) std::rethrow_exception(s.error);
}

size_t step_team_default_helpers() {
  if (const char* value = std::getenv("SLRR_PHYSICS_THREADS")) {
    const long threads = std::strtol(value, nullptr, 10);
    if (threads >= 1) return static_cast<size_t>(std::min(threads, 16L) - 1);
  }
  // The processors this process may use, not the machine's (#691): a
  // process held to four cores by its affinity ran three spinning helpers
  // sized for 24 beside the pool, the submission and the game threads.
  const size_t logical = jobs_logical_processors();
  if (logical < 4) return 0;
  return std::clamp<size_t>(logical / 4 - 1, 1, 3);
}

}  // namespace slrr
