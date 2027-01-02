#include "slrr/worker_thread.hpp"
#include "slrr/job_system.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace slrr {
namespace {

// Set on workers, and on the calling thread while it runs bodies, so a
// nested call runs serially instead of waiting for itself.
thread_local bool t_in_job = false;
// Output of the job body running on this thread, or null outside a batch.
thread_local std::string* t_log = nullptr;

struct Batch {
  size_t count = 0;
  const std::function<void(size_t)>* body = nullptr;
  std::atomic_size_t next{0};
  std::atomic_size_t finished{0};
  std::mutex error_mu;
  std::exception_ptr error;
  std::vector<std::string> logs;  // jobs_printf output, one per index
};

// Prints the batch's job output in index order, as a serial loop would, or
// hands it to the caller's own capture.
void flush_logs(Batch& batch) {
  for (const std::string& log : batch.logs) {
    if (log.empty()) continue;
    if (t_log)
      t_log->append(log);
    else
      std::fwrite(log.data(), 1, log.size(), stdout);
  }
}

size_t logical_processors() {
  size_t count = std::max(1u, std::thread::hardware_concurrency());
#ifdef _WIN32
  // A process restricted to some processors (start /affinity, Task Manager)
  // should not oversubscribe them.
  DWORD_PTR process = 0, system = 0;
  if (GetProcessAffinityMask(GetCurrentProcess(), &process, &system) && process)
    count = std::min<size_t>(count, static_cast<size_t>(std::popcount(
                                        static_cast<uint64_t>(process))));
#endif
  return std::max<size_t>(1, count);
}

void name_worker(size_t index) {
#ifdef _WIN32
  // SetThreadDescription exists from Windows 10 1607; look it up so older
  // systems still start. The name shows in debuggers and profilers.
  using SetDescription = HRESULT(WINAPI*)(HANDLE, PCWSTR);
  static const auto set = reinterpret_cast<SetDescription>(reinterpret_cast<void*>(
      GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")));
  if (!set) return;
  const std::wstring name = L"slrr worker " + std::to_wstring(index);
  set(GetCurrentThread(), name.c_str());
#else
  (void)index;
#endif
}

void drain(Batch& batch, std::mutex& mu, std::condition_variable& done) {
  for (size_t i = batch.next.fetch_add(1); i < batch.count; i = batch.next.fetch_add(1)) {
    std::string* const outer = t_log;
    t_log = &batch.logs[i];
    try {
      (*batch.body)(i);
    } catch (...) {
      std::lock_guard lock(batch.error_mu);
      if (!batch.error) batch.error = std::current_exception();
    }
    t_log = outer;
    if (batch.finished.fetch_add(1) + 1 == batch.count) {
      // Under the lock, so the caller cannot miss it between its check and
      // its wait.
      std::lock_guard lock(mu);
      done.notify_all();
    }
  }
}

class Pool {
 public:
  ~Pool() { stop(); }

  size_t concurrency() {
    start();
    std::lock_guard lock(mu_);
    return workers_.size() + 1;
  }

  void run(size_t count, const std::function<void(size_t)>& body) {
    if (count == 0) return;
    start();
    // A nested call does its own work instead of waiting for the pool. Calls
    // from different threads share the workers (#676): the submission thread
    // and the game thread can each run a batch at the same time.
    if (count == 1 || t_in_job || !has_workers()) {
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
    auto batch = std::make_shared<Batch>();
    batch->count = count;
    batch->body = &body;
    batch->logs.resize(count);
    {
      std::lock_guard lock(mu_);
      batches_.push_back(batch);
      ++generation_;
    }
    wake_.notify_all();
    t_in_job = true;
    drain(*batch, mu_, done_);
    t_in_job = false;
    {
      // Workers that claimed an index finish it before the batch counts as
      // done; one that wakes later finds no index left and never calls body.
      std::unique_lock lock(mu_);
      done_.wait(lock, [&] { return batch->finished.load() == count; });
      batches_.erase(std::find(batches_.begin(), batches_.end(), batch));
    }
    flush_logs(*batch);
    if (batch->error) std::rethrow_exception(batch->error);
  }

  void stop() {
    std::vector<WorkerThread> workers;
    {
      std::lock_guard lock(mu_);
      workers.swap(workers_);
      stopped_ = true;
    }
    for (auto& worker : workers) worker.request_stop();
    workers.clear();  // joins
  }

 private:
  bool has_workers() {
    std::lock_guard lock(mu_);
    return !workers_.empty();
  }

  void start() {
    std::call_once(started_, [this] {
      const size_t wanted = logical_processors() - 1;
      std::lock_guard lock(mu_);
      if (stopped_) return;
      try {
        for (size_t i = 0; i < wanted; ++i)
          workers_.emplace_back(mu_, wake_, [this, i](const WorkerStop& stop) { work(stop, i + 1); });
      } catch (const std::system_error&) {
        // Run with the workers that started; the caller always takes part.
      }
      std::printf("[jobs] %zu worker threads + host thread\n", workers_.size());
    });
  }

  void work(const WorkerStop& stop, size_t index) {
    name_worker(index);
    t_in_job = true;
    uint64_t seen = 0;
    std::unique_lock lock(mu_);
    while (true) {
      stop.wait(lock, [&] { return generation_ != seen; });
      if (stop.stop_requested()) return;
      seen = generation_;
      // Every batch with an index left, oldest first. A batch started while
      // this one drained changed the generation, so it is found here or
      // after the next wait.
      while (true) {
        std::shared_ptr<Batch> batch;
        for (const auto& candidate : batches_)
          if (candidate->next.load() < candidate->count) {
            batch = candidate;
            break;
          }
        if (!batch) break;
        lock.unlock();
        drain(*batch, mu_, done_);
        lock.lock();
      }
    }
  }

  std::once_flag started_;
  std::mutex mu_;
  std::condition_variable wake_;
  std::condition_variable done_;
  std::vector<std::shared_ptr<Batch>> batches_;  // running, oldest first
  uint64_t generation_ = 0;
  bool stopped_ = false;
  std::vector<WorkerThread> workers_;
};

Pool& pool() {
  static Pool instance;
  return instance;
}

}  // namespace

size_t jobs_concurrency() { return pool().concurrency(); }

size_t jobs_logical_processors() { return logical_processors(); }

bool jobs_inside() { return t_in_job; }

JobLogCapture::JobLogCapture(std::string& out) : previous_(t_log) { t_log = &out; }

JobLogCapture::~JobLogCapture() { t_log = previous_; }

void jobs_printf(const char* format, ...) {
  va_list args;
  va_start(args, format);
  if (!t_log) {
    std::vfprintf(stdout, format, args);
    va_end(args);
    return;
  }
  va_list copy;
  va_copy(copy, args);
  const int size = std::vsnprintf(nullptr, 0, format, copy);
  va_end(copy);
  if (size > 0) {
    const size_t at = t_log->size();
    t_log->resize(at + static_cast<size_t>(size) + 1);
    std::vsnprintf(t_log->data() + at, static_cast<size_t>(size) + 1, format, args);
    t_log->resize(at + static_cast<size_t>(size));
  }
  va_end(args);
}

void jobs_parallel_for(size_t count, const std::function<void(size_t)>& body) {
  pool().run(count, body);
}

void jobs_shutdown() { pool().stop(); }

}  // namespace slrr
