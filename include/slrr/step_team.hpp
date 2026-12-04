#pragma once

// A small team of threads for fork-join work that repeats at a high rate,
// such as the cars of one vehicle solver step (1000 times a second).
//
// jobs_parallel_for suits long batches: it wakes every pool worker and runs
// serially while another thread's batch is in flight, so the render thread's
// batches would often leave the physics thread on its own. A StepTeam owns a
// few helpers that spin briefly between rounds and then sleep, and the caller
// always takes part, so a helper that wakes late costs nothing but its share.
//
// A round runs body(i) for every i in [0, count) and returns when all have
// finished. Indices are claimed one at a time. When a body throws, the other
// indices still run and the first exception is rethrown by run(). Bodies run
// on several threads at once: they must write only their own slot of a
// caller-owned result (ENGINE_CONTRACT.md §6).

#include <cstddef>
#include <functional>
#include <memory>

namespace slrr {

class StepTeam {
 public:
  // `helpers` threads besides the caller; 0 runs every round serially.
  explicit StepTeam(size_t helpers);
  ~StepTeam();
  StepTeam(const StepTeam&) = delete;
  StepTeam& operator=(const StepTeam&) = delete;

  // Threads that run a round, the caller included.
  size_t threads() const;
  // One round. Must not be called from two threads at once, nor from a body.
  void run(size_t count, const std::function<void(size_t)>& body);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

// Helpers for a team on this machine: SLRR_PHYSICS_THREADS (threads in all,
// the caller included) when set, else a quarter of the logical processors the
// process may run on (its affinity, jobs_logical_processors) minus the
// caller: at least one from four processors, at most three.
size_t step_team_default_helpers();

}  // namespace slrr
