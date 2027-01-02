#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace slrr {

// Each engine worker sleeps on a single condition variable. Pair its stop
// flag with that same mutex and wakeup so shutdown cannot race entry into
// a wait. This also works with libc++ versions that lack std::jthread.
class WorkerStop {
 public:
  explicit WorkerStop(std::condition_variable& wake) : wake_(wake) {}
  bool stop_requested() const { return stopping_.load(); }

  template<class Predicate>
  void wait(std::unique_lock<std::mutex>& lock, Predicate ready) const {
    wake_.wait(lock, [&] { return stop_requested() || ready(); });
  }

  template<class Deadline, class Predicate>
  void wait_until(std::unique_lock<std::mutex>& lock, Deadline deadline, Predicate ready) const {
    wake_.wait_until(lock, deadline, [&] { return stop_requested() || ready(); });
  }

 private:
  friend class WorkerThread;
  std::condition_variable& wake_;
  std::atomic<bool> stopping_{false};
};

// The mutex and condition must outlive the worker. Stop state stays at a
// stable address even when a vector of workers grows.
class WorkerThread {
 public:
  template<class Function>
  WorkerThread(std::mutex& mutex, std::condition_variable& wake, Function&& function)
      : mutex_(mutex), stop_(std::make_unique<WorkerStop>(wake)),
        thread_(std::forward<Function>(function), std::cref(*stop_)) {}
  WorkerThread(WorkerThread&&) noexcept = default;
  ~WorkerThread() {
    if (thread_.joinable()) {
      request_stop();
      thread_.join();
    }
  }

  void request_stop() {
    if (!stop_ || stop_->stop_requested()) return;
    {
      std::lock_guard lock(mutex_);
      stop_->stopping_ = true;
    }
    stop_->wake_.notify_all();
  }
  std::thread::id get_id() const { return thread_.get_id(); }

 private:
  std::mutex& mutex_;
  std::unique_ptr<WorkerStop> stop_;
  std::thread thread_;
};

}  // namespace slrr
