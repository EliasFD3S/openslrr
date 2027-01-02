#include "slrr/atomic_ref.hpp"
#include "slrr/jvm.hpp"
#include "slrr/debug_stats.hpp"
#include "slrr/job_system.hpp"
#include "slrr/osd_registry.hpp"
#include "slrr/slrr_font.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#if defined(_M_X64) || defined(__x86_64__)
#include <immintrin.h>
#endif
#include <mutex>
#include <thread>
#include <unordered_map>
#include <limits>

namespace slrr {
namespace {
// Threads that mark and look for finalizers: the worker pool's, at most 8.
// SLRR_GC_THREADS=<n> overrides it; 1 keeps every phase on the host thread.
size_t gc_threads() {
  static const size_t threads = [] {
    if (const char *text = std::getenv("SLRR_GC_THREADS")) {
      const long n = std::strtol(text, nullptr, 10);
      if (n >= 1)
        return static_cast<size_t>(n);
    }
    return std::min<size_t>(jobs_concurrency(), 8);
  }();
  return threads;
}

using GcClock = std::chrono::steady_clock;
// One root provider, or one shard of a sharded provider.
using GcRootSource = std::function<void(const GcRootVisitor &)>;

// Stop-the-world parallel marking (#740). The host thread waits in
// jobs_parallel_for while the tasks run the root providers, scan the heap for
// pinned objects and trace. No other thread writes VM objects or the
// registries the providers read, so the tasks only read; the mark stamp is
// the one word they write, claimed with an atomic exchange so each object is
// scanned once. The marked set is the same as a serial trace's: only the
// visiting order changes.
class ParallelMarker {
public:
  ParallelMarker(const PointerSet &members, uint64_t epoch,
                 const std::vector<std::unique_ptr<Object>> &heap,
                 size_t heap_end, const std::vector<const void *> &roots,
                 const std::vector<GcRootSource> &sources)
      : members_(members), epoch_(epoch), heap_(heap), heap_end_(heap_end),
        roots_(roots), sources_(sources), source_ms_(sources.size()) {}

  void run(size_t threads) {
    if (threads <= 1 || jobs_inside()) {
      task();
      return;
    }
    jobs_parallel_for(threads, [this](size_t) { task(); });
  }
  // When the last root provider returned (the end of the root listing).
  GcClock::time_point sources_done() const {
    return GcClock::time_point(GcClock::duration(sources_done_.load()));
  }
  const std::vector<double> &source_ms() const { return source_ms_; }
  // Objects this marker claimed (marked for the first time this epoch).
  size_t marked() const { return marked_.load(); }

private:
  static constexpr size_t kRootChunk = 512, kHeapChunk = 2048,
                          kShareChunk = 128;

  bool claim(Object *o) const {
    AtomicRef<uint64_t> stamp(o->gc_mark_epoch);
    if (stamp.load(std::memory_order_relaxed) == epoch_)
      return false;
    return stamp.exchange(epoch_, std::memory_order_relaxed) != epoch_;
  }
  // Root providers hand over native addresses: only heap members are read.
  void visit(const void *address, std::vector<Object *> &local) const {
    if (!address || !members_.contains(address))
      return;
    auto *o = static_cast<Object *>(const_cast<void *>(address));
    if (claim(o))
      local.push_back(o);
  }
  void scan(const Object *o, std::vector<Object *> &local) const {
    for (const auto &field : o->fields)
      if (field.second.tag == ValueTag::Obj)
        visit(field.second.v.o, local);
    for (const Value &v : o->slots)
      if (v.tag == ValueTag::Obj)
        visit(v.v.o, local);
  }
  // Seeds: the root providers, chunks of the root list, then chunks of the
  // heap for pinned objects.
  bool seed(std::vector<Object *> &local, const GcRootVisitor &visitor) {
    if (source_cursor_.load(std::memory_order_relaxed) < sources_.size()) {
      const size_t i = source_cursor_.fetch_add(1);
      if (i < sources_.size()) {
        const auto start = GcClock::now();
        sources_[i](visitor);
        const auto end = GcClock::now();
        source_ms_[i] =
            std::chrono::duration<double, std::milli>(end - start).count();
        auto done = sources_done_.load();
        while (done < end.time_since_epoch().count() &&
               !sources_done_.compare_exchange_weak(
                   done, end.time_since_epoch().count())) {
        }
        return true;
      }
    }
    if (root_cursor_.load(std::memory_order_relaxed) < roots_.size()) {
      const size_t begin = root_cursor_.fetch_add(kRootChunk);
      if (begin < roots_.size()) {
        const size_t end = std::min(roots_.size(), begin + kRootChunk);
        for (size_t i = begin; i < end; ++i)
          visit(roots_[i], local);
        return true;
      }
    }
    if (heap_cursor_.load(std::memory_order_relaxed) < heap_end_) {
      const size_t begin = heap_cursor_.fetch_add(kHeapChunk);
      if (begin < heap_end_) {
        const size_t end = std::min(heap_end_, begin + kHeapChunk);
        for (size_t i = begin; i < end; ++i) {
          Object *o = heap_[i].get();
          if (o->gc_disabled && claim(o))
            local.push_back(o);
        }
        return true;
      }
    }
    return false;
  }
  bool take(std::vector<Object *> &local) {
    if (shared_count_.load() == 0)
      return false;
    std::lock_guard lock(mu_);
    if (shared_.empty())
      return false;
    local.insert(local.end(), shared_.back().begin(), shared_.back().end());
    shared_.pop_back();
    shared_count_.fetch_sub(1);
    return true;
  }
  // Hands the oldest (shallowest) entries to idle tasks.
  void share(std::vector<Object *> &local) {
    std::vector<Object *> chunk(local.begin(), local.begin() + kShareChunk);
    local.erase(local.begin(), local.begin() + kShareChunk);
    std::lock_guard lock(mu_);
    shared_.push_back(std::move(chunk));
    shared_count_.fetch_add(1);
  }
  void task() {
    // A task that throws (a provider, an allocation) leaves the marking
    // incomplete: the others stop waiting for it, run() rethrows and the
    // collection ends without sweeping.
    bool counted = false;
    try {
      work(counted);
    } catch (...) {
      failed_.store(true);
      if (counted)
        active_.fetch_sub(1);
      throw;
    }
  }
  void work(bool &counted) {
    std::vector<Object *> local;
    local.reserve(4096);
    const GcRootVisitor visitor = [this, &local](const void *address) {
      visit(address, local);
    };
    active_.fetch_add(1);
    counted = true;
    size_t claimed = 0;
    for (;;) {
      while (!local.empty()) {
        Object *o = local.back();
        local.pop_back();
        ++claimed;
        scan(o, local);
        if (local.size() >= 2 * kShareChunk && shared_count_.load() < 4)
          share(local);
      }
      if (seed(local, visitor) || take(local))
        continue;
      // Idle: only an active task can share more work. Seeds never refill.
      active_.fetch_sub(1);
      counted = false;
      for (unsigned spin = 0;; ++spin) {
        if (failed_.load()) {
          marked_.fetch_add(claimed);
          return;
        }
        if (shared_count_.load() != 0) {
          active_.fetch_add(1);
          counted = true;
          if (take(local))
            break;
          active_.fetch_sub(1);
          counted = false;
        } else if (active_.load() == 0) {
          std::lock_guard lock(mu_);
          if (shared_.empty()) {
            marked_.fetch_add(claimed);
            return;
          }
        }
        if (spin < 64)
#if defined(_M_X64) || defined(__x86_64__)
          _mm_pause();
#else
          std::this_thread::yield();
#endif
        else
          std::this_thread::yield();
      }
    }
  }

  const PointerSet &members_;
  const uint64_t epoch_;
  const std::vector<std::unique_ptr<Object>> &heap_;
  const size_t heap_end_;
  const std::vector<const void *> &roots_;
  const std::vector<GcRootSource> &sources_;
  std::vector<double> source_ms_; // each slot written by one task
  std::atomic<GcClock::rep> sources_done_{0};
  std::atomic<size_t> source_cursor_{0}, root_cursor_{0}, heap_cursor_{0};
  std::mutex mu_;
  std::vector<std::vector<Object *>> shared_;
  std::atomic<size_t> shared_count_{0}, marked_{0};
  std::atomic<int> active_{0};
  std::atomic<bool> failed_{false};
};
} // namespace
Jvm::RootScope::RootScope(Jvm &vm, GcRootProvider provider)
    : vm_(vm), id_(++vm.gc_frame_id_) {
  vm_.gc_frames_.emplace(id_, std::move(provider));
}
Jvm::RootScope::~RootScope() { vm_.gc_frames_.erase(id_); }
void Jvm::exchange_execution_state(ExecutionState &state) {
  std::swap(state.calls, gc_call_depth_);
  std::swap(state.invokes, invoke_depth_);
  std::swap(state.constructors, field_init_depth_);
}
void Jvm::add_gc_roots(GcRootProvider provider) {
  gc_roots_.push_back(std::move(provider));
}
void Jvm::add_gc_root_shards(GcRootShards provider) {
  gc_root_shards_.push_back(std::move(provider));
}
int Jvm::request_gc() {
  if (gc_report_ready_ && !gc_running_) {
    gc_report_ready_ = false;
    return gc_report_;
  }
  gc_pending_ = true;
  return -1;
}
void Jvm::gc_safe_point() {
  if (gc_pending_ || gc_allocated_ >= gc_threshold_)
    collect_garbage();
  else
    release_garbage(kGcReleaseBudgetMs);
}
size_t Jvm::release_garbage(double budget_ms) {
  // Swept objects are unreachable and already gone from the membership index
  // and every native registry; only their C++ destructors remain.
  if (gc_graveyard_.empty())
    return 0;
  using Clock = std::chrono::steady_clock;
  const auto start = Clock::now();
  size_t released = 0;
  while (!gc_graveyard_.empty()) {
    for (int i = 0; i < 64 && !gc_graveyard_.empty(); ++i, ++released)
      gc_graveyard_.pop_back();
    if (budget_ms >= 0 &&
        std::chrono::duration<double, std::milli>(Clock::now() - start)
                .count() >= budget_ms)
      break;
  }
  if (gc_graveyard_.empty())
    gc_graveyard_.shrink_to_fit();
  return released;
}
void Jvm::refresh_finalizer_cache() {
  if (gc_native_count_ != natives_->method_count()) {
    gc_finalizer_cache_.clear();
    gc_native_count_ = natives_->method_count();
  }
}
bool Jvm::needs_finalizer(const std::string &name) {
  // Array descriptors are not classes and cannot declare a finalizer.
  if (name.empty() || name.front() == '[')
    return false;
  refresh_finalizer_cache();
  if (const auto it = gc_finalizer_cache_.find(name);
      it != gc_finalizer_cache_.end())
    return it->second;
  ++gc_finalizer_lookups_;
  std::string owner;
  const auto *method =
      find_method_inherited(name, "finalize", "()V", false, &owner);
  const auto *cls = owner.empty() ? nullptr : find_class(owner);
  std::string native_owner;
  const bool bound = !owner.empty() &&
                     native_has_alias(owner, "finalize", "()V", &native_owner);
  const bool script = method && cls && method->tree < cls->trees.size() &&
                      !cls->trees[method->tree].empty();
  // String owns its payload in C++; avoid clearing a finalizer's arguments.
  const bool needed = (bound && native_owner != "java.lang.String") || script;
  // Lookup can load classes, whose insertion clears this cache. Publish only
  // after that lookup; never retain an iterator across class loading.
  gc_finalizer_cache_[name] = needed;
  return needed;
}
int Jvm::collect_garbage() {
  // Active callbacks can pump nested frames. Only the quiescent host context
  // may sweep; suspended cooperative stacks have explicit frame-root scopes.
  if (gc_call_depth_ || gc_running_) {
    gc_pending_ = true;
    return -1;
  }
  gc_running_ = true;
  struct Guard {
    bool &running;
    ~Guard() { running = false; }
  } guard{gc_running_};
  const bool requested = gc_pending_;
  gc_pending_ = false;
  using Clock = std::chrono::steady_clock;
  const auto ms = [](Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
  };
  const auto t0 = Clock::now();
  osd_compact_widgets();
  const size_t before = heap_.size();
  const size_t lookups_before = gc_finalizer_lookups_;
  const size_t threads = gc_threads();
  static const bool stats = std::getenv("SLRR_GC_STATS") != nullptr;
  // Every root provider, each shard of a sharded one, and the suspended
  // stacks' scopes are sources the marking tasks claim one at a time (#740).
  std::vector<GcRootSource> sources;
  std::vector<std::string> source_names;
  // Several shards per thread: a task the OS preempts in the middle of one
  // holds back less of the root listing.
  const size_t shard_count = threads > 1 ? threads * 4 : 1;
  for (const auto &shards : gc_root_shards_)
    for (size_t k = 0; k < shard_count; ++k) {
      sources.push_back([&shards, k, shard_count](const GcRootVisitor &visit) {
        shards(k, shard_count, visit);
      });
      source_names.push_back("shards " +
                             std::to_string(&shards - gc_root_shards_.data()) +
                             "." + std::to_string(k));
    }
  for (const auto &provider : gc_roots_) {
    sources.push_back([&provider](const GcRootVisitor &visit) {
      provider(visit);
    });
    source_names.push_back("provider " +
                           std::to_string(&provider - gc_roots_.data()));
  }
  sources.push_back([this](const GcRootVisitor &visit) {
    for (const auto &frame : gc_frames_)
      frame.second(visit);
  });
  source_names.push_back("frames");
  // Class statics, later this cycle's allocations and finalized objects.
  std::vector<const void *> roots;
  // Marking from the roots: a fresh epoch, every root source, the statics
  // and the pinned objects found in the heap.
  if (++gc_epoch_ == 0) {
    for (const auto &o : heap_)
      o->gc_mark_epoch = 0;
    gc_epoch_ = 1;
  }
  const auto t_start = Clock::now();
  for (const auto &type : statics_)
    for (const auto &field : type.second)
      if (field.second.tag == ValueTag::Obj && field.second.v.o)
        roots.push_back(field.second.v.o);
  auto t_roots = t_start;
  {
    ParallelMarker marker(heap_members_, gc_epoch_, heap_, heap_.size(), roots,
                          sources);
    marker.run(threads);
    if (stats)
      for (size_t i = 0; i < sources.size(); ++i)
        std::printf("[gc-roots] %s %.3fms\n", source_names[i].c_str(),
                    marker.source_ms()[i]);
    t_roots = std::max(t_start, marker.sources_done());
  }
  const auto t_mark = Clock::now();
  std::vector<Object *> finalizers;
  // Finalizer lookup can allocate/load classes, but cannot sweep recursively.
  // Indexing a fixed prefix avoids copying every pointer into a snapshot.
  // The workers keep the unmarked objects whose class is not known to have no
  // finalizer, in heap order; the host then asks needs_finalizer for each,
  // so the finalizers run in the same order as a serial walk.
  const size_t candidates = heap_.size();
  refresh_finalizer_cache();
  {
    constexpr size_t kRange = 1024;
    const size_t ranges = (candidates + kRange - 1) / kRange;
    std::vector<std::vector<Object *>> found(ranges);
    auto discover = [&](size_t r) {
      const size_t end = std::min(candidates, (r + 1) * kRange);
      for (size_t i = r * kRange; i < end; ++i) {
        Object *o = heap_[i].get();
        if (o->gc_mark_epoch == gc_epoch_ || o->gc_finalized)
          continue;
        const std::string &name = o->class_name;
        if (name.empty() || name.front() == '[')
          continue;
        // Read-only lookup: nothing inserts while the workers run.
        const auto it = gc_finalizer_cache_.find(name);
        if (it == gc_finalizer_cache_.end() || it->second)
          found[r].push_back(o);
      }
    };
    if (threads > 1 && ranges > 1 && !jobs_inside())
      jobs_parallel_for(ranges, discover);
    else
      for (size_t r = 0; r < ranges; ++r)
        discover(r);
    for (const auto &range : found)
      for (Object *o : range)
        if (needs_finalizer(o->class_name))
          finalizers.push_back(o);
  }
  const auto t_discover = Clock::now();
  // An object whose finalizer runs stays alive until the next collection,
  // with everything it reaches, as a JVM keeps it F-reachable (#740). A
  // finalizer can only store what it reaches: its object's graph, marked
  // objects, and objects it allocates. Marking from the finalized objects
  // (and from what class loading allocated since `before`) in the same epoch
  // therefore keeps everything a finalizer can resurrect, and the trace from
  // the roots runs once. The next collection frees what is still
  // unreachable; a finalizer runs once. finalized_kept counts what the old
  // second trace would have freed, for the next threshold.
  size_t finalized_kept = 0;
  if (!finalizers.empty() || heap_.size() != before) {
    const std::vector<GcRootSource> no_sources;
    roots.clear();
    for (size_t i = before; i < heap_.size(); ++i)
      roots.push_back(heap_[i].get());
    ParallelMarker(heap_members_, gc_epoch_, heap_, 0, roots, no_sources)
        .run(threads);
    roots.assign(finalizers.begin(), finalizers.end());
    ParallelMarker kept(heap_members_, gc_epoch_, heap_, 0, roots, no_sources);
    kept.run(threads);
    finalized_kept = kept.marked();
  }
  const auto t_final = Clock::now();
  if (stats) {
    std::unordered_map<std::string, size_t> by_class, by_text;
    for (const auto &o : heap_)
      if (o->gc_mark_epoch != gc_epoch_) {
        ++by_class[o->class_name];
        if (o->class_name == "java.lang.String")
          ++by_text[o->str.substr(0, 48)];
      }
    auto top = [](const std::unordered_map<std::string, size_t> &m,
                  const char *label) {
      std::vector<std::pair<size_t, std::string>> v;
      for (const auto &[k, n] : m)
        v.emplace_back(n, k);
      std::sort(v.rbegin(), v.rend());
      for (size_t i = 0; i < v.size() && i < 25; ++i)
        std::printf("[gc-stats] %s %zu %s\n", label, v[i].first,
                    v[i].second.c_str());
    };
    top(by_class, "class");
    top(by_text, "string");
  }
  const auto t_stats = Clock::now();
  const size_t sweep_size = heap_.size();
  // Hotkeys of the objects about to be swept, in one pass over the hotkeys.
  host_input_forget_dead([this](const Object *o) {
    return o && heap_members_.contains(o) && o->gc_mark_epoch != gc_epoch_;
  });
  // The pool drops the dead objects from the membership index in ranges,
  // notes which slots die and lists the few objects that the OSD or font
  // registries know (#740); the host calls those forget hooks, in heap order,
  // and compacts the heap from the notes without touching the objects again.
  std::vector<uint8_t> dead(sweep_size);
  {
    constexpr size_t kRange = 2048;
    const size_t ranges = (sweep_size + kRange - 1) / kRange;
    std::vector<std::vector<Object *>> hooked(ranges);
    std::vector<size_t> erased(ranges, 0);
    auto sweep = [&](size_t r) {
      const size_t end = std::min(sweep_size, (r + 1) * kRange);
      for (size_t i = r * kRange; i < end; ++i) {
        Object *o = heap_[i].get();
        if (o->gc_mark_epoch == gc_epoch_)
          continue;
        dead[i] = 1;
        if (heap_members_.erase_shared(o))
          ++erased[r];
        if (osd_may_forget(o) || slrr_font_may_forget(o))
          hooked[r].push_back(o);
      }
    };
    if (threads > 1 && ranges > 1 && !jobs_inside())
      jobs_parallel_for(ranges, sweep);
    else
      for (size_t r = 0; r < ranges; ++r)
        sweep(r);
    size_t total = 0;
    for (size_t r = 0; r < ranges; ++r) {
      total += erased[r];
      for (Object *o : hooked[r]) {
        osd_forget(o);
        slrr_font_forget(o);
      }
    }
    heap_members_.finish_shared_erase(total);
  }
  size_t kept = 0;
  for (size_t i = 0; i < sweep_size; ++i) {
    auto &o = heap_[i];
    if (!dead[i]) {
      if (kept != i)
        heap_[kept] = std::move(o);
      ++kept;
      continue;
    }
    // Destruction (field maps, strings) is deferred to later safe points.
    gc_graveyard_.push_back(std::move(o));
  }
  heap_.resize(kept);
  gc_last_freed_ = sweep_size - heap_.size();
  if (requested) {
    gc_report_ = static_cast<int>(std::min(
        gc_last_freed_, static_cast<size_t>(std::numeric_limits<int>::max())));
    gc_report_ready_ = true;
  }
  const auto t_sweep = Clock::now();
  // Finalizers run after the sweep: their objects and everything those reach
  // are marked, so nothing a finalizer can touch was swept. Their own
  // allocations are new objects, alive until the next collection.
  // SLRR_GC_STATS: per-class finalizer time, freed classes and strings.
  std::unordered_map<std::string, std::pair<size_t, double>> finalize_ms;
  for (Object *o : finalizers) {
    o->gc_finalized = true;
    const auto f0 = Clock::now();
    invoke(o->class_name, "finalize", "()V", {Value::make_obj(o)}, false);
    if (stats) {
      auto &e = finalize_ms[o->class_name];
      ++e.first;
      e.second += ms(f0, Clock::now());
    }
  }
  for (const auto &[name, e] : finalize_ms)
    std::printf("[gc-stats] finalize %zu %.2fms %s\n", e.first, e.second,
                name.c_str());
  const auto t_calls = Clock::now();
  gc_allocated_ = 0;
  // Same threshold as when the finalized objects were freed in this cycle.
  gc_threshold_ = std::max<size_t>(
      8192, (heap_.size() - std::min(heap_.size(), finalized_kept)) / 2);
  // Phases of this collection (#670, #740). roots ends when the last root
  // provider returned (the trace has already started); trace is the rest of
  // the marking from the roots plus the marking from the finalized objects.
  const double pause = ms(t0, t_calls) - ms(t_final, t_stats);
  const double roots_ms = ms(t0, t_roots);
  const double trace_ms = ms(t_roots, t_mark) + ms(t_discover, t_final);
  const double discover_ms = ms(t_mark, t_discover);
  const double calls_ms = ms(t_sweep, t_calls);
  const double sweep_ms = ms(t_stats, t_sweep);
  {
    using K = dbg::Kind;
    static auto &runs = dbg::stat("Scripts/GC/Collections", K::Count, "runs");
    static auto &freed = dbg::stat("Scripts/GC/Objects freed", K::Count, "objects");
    static auto &finalized = dbg::stat("Scripts/GC/Objects finalized", K::Count, "objects");
    static auto &alive = dbg::stat("Scripts/GC/Heap after collection", K::Value, "objects");
    static auto &threshold = dbg::stat("Scripts/GC/Next threshold", K::Value, "allocations");
    // Values, not per-frame times: a collection runs every few seconds and
    // the last one stays readable in the report until the next.
    static auto &last = dbg::stat("Scripts/GC/Pause/Last", K::Value, "ms",
                                  "The last collection, all phases");
    static auto &worst = dbg::stat("Scripts/GC/Pause/Worst", K::Value, "ms",
                                   "The longest collection since the start");
    static auto &p_roots = dbg::stat("Scripts/GC/Pause/Roots", K::Value, "ms",
                                     "Until the last root provider returned");
    static auto &p_trace = dbg::stat("Scripts/GC/Pause/Trace", K::Value, "ms",
                                     "Rest of the marking from the roots, plus the marking from finalized objects");
    static auto &p_disc = dbg::stat("Scripts/GC/Pause/Finalizer discovery", K::Value, "ms");
    static auto &p_calls = dbg::stat("Scripts/GC/Pause/Finalizer calls", K::Value, "ms");
    static auto &p_sweep = dbg::stat("Scripts/GC/Pause/Sweep", K::Value, "ms");
    static double worst_ms = 0;
    worst_ms = std::max(worst_ms, pause);
    runs.add(1);
    freed.add(double(gc_last_freed_));
    finalized.add(double(finalizers.size()));
    alive.set(double(heap_.size()));
    threshold.set(double(gc_threshold_));
    last.set(pause);
    worst.set(worst_ms);
    p_roots.set(roots_ms);
    p_trace.set(trace_ms);
    p_disc.set(discover_ms);
    p_calls.set(calls_ms);
    p_sweep.set(sweep_ms);
  }
  std::printf("[gc] before=%zu alive=%zu freed=%zu finalized=%zu "
              "finalizer_lookups=%zu ms=%.2f roots=%.2f trace=%.2f "
              "discover=%.2f finalize=%.2f sweep=%.2f\n",
              before, heap_.size(), gc_last_freed_, finalizers.size(),
              gc_finalizer_lookups_ - lookups_before, pause, roots_ms,
              trace_ms, discover_ms, calls_ms, sweep_ms);
  return static_cast<int>(std::min(
      gc_last_freed_, static_cast<size_t>(std::numeric_limits<int>::max())));
}
} // namespace slrr
