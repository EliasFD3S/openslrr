#include "slrr/jvm.hpp"
#include "slrr/debug_stats.hpp"
#include "slrr/osd_registry.hpp"
#include "slrr/slrr_font.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <limits>

namespace slrr {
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
bool Jvm::needs_finalizer(const std::string &name) {
  // Array descriptors are not classes and cannot declare a finalizer.
  if (name.empty() || name.front() == '[')
    return false;
  if (gc_native_count_ != natives_->method_count()) {
    gc_finalizer_cache_.clear();
    gc_native_count_ = natives_->method_count();
  }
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
  std::vector<Object *> work;
  auto mark = [&](const void *address) {
    if (!address || !heap_members_.contains(address))
      return;
    auto *object = static_cast<Object *>(const_cast<void *>(address));
    if (object->gc_mark_epoch == gc_epoch_)
      return;
    object->gc_mark_epoch = gc_epoch_;
    work.push_back(object);
  };
  auto mark_roots = [&] {
    work.clear();
    if (++gc_epoch_ == 0) {
      for (const auto &o : heap_)
        o->gc_mark_epoch = 0;
      gc_epoch_ = 1;
    }
    static const bool rstats = std::getenv("SLRR_GC_STATS") != nullptr;
    auto r0 = Clock::now();
    auto lapr = [&](const char *what) {
      if (!rstats) return;
      auto n = Clock::now();
      std::printf("[gc-roots] %s %.3fms work=%zu\n", what, ms(r0, n), work.size());
      r0 = n;
    };
    for (const auto &type : statics_)
      for (const auto &field : type.second)
        if (field.second.tag == ValueTag::Obj)
          mark(field.second.v.o);
    lapr("statics");
    for (const auto &o : heap_)
      if (o->gc_disabled)
        mark(o.get());
    lapr("pinned");
    for (const auto &provider : gc_roots_) {
      provider(mark);
      lapr("provider");
    }
    for (const auto &frame : gc_frames_)
      frame.second(mark);
    lapr("frames");
  };
  auto trace = [&] {
    for (size_t cursor = 0; cursor < work.size(); ++cursor) {
      Object *o = work[cursor];
      for (const auto &field : o->fields)
        if (field.second.tag == ValueTag::Obj)
          mark(field.second.v.o);
      for (const Value &v : o->slots)
        if (v.tag == ValueTag::Obj)
          mark(v.v.o);
    }
  };
  mark_roots();
  const auto t_roots = Clock::now();
  trace();
  const auto t_mark = Clock::now();
  std::vector<Object *> finalizers;
  // Finalizer lookup can allocate/load classes, but cannot sweep recursively.
  // Indexing a fixed prefix avoids copying every pointer into a snapshot.
  const size_t candidates = heap_.size();
  for (size_t i = 0; i < candidates; ++i) {
    Object *o = heap_[i].get();
    if (o->gc_mark_epoch == gc_epoch_ || o->gc_finalized)
      continue;
    if (needs_finalizer(o->class_name))
      finalizers.push_back(o);
  }
  const auto t_discover = Clock::now();
  // SLRR_GC_STATS: per-class finalizer time, freed classes and strings.
  static const bool stats = std::getenv("SLRR_GC_STATS") != nullptr;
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
  auto t_reroots = t_calls;
  // A finalizer may resurrect an object, change native roots or allocate.
  // Trace again and keep this cycle's new allocations alive until next time.
  if (!finalizers.empty() || heap_.size() != before) {
    mark_roots();
    for (size_t i = before; i < heap_.size(); ++i)
      mark(heap_[i].get());
    t_reroots = Clock::now();
    trace();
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
  size_t kept = 0;
  for (size_t i = 0; i < sweep_size; ++i) {
    auto &o = heap_[i];
    if (o->gc_mark_epoch == gc_epoch_) {
      if (kept != i)
        heap_[kept] = std::move(o);
      ++kept;
      continue;
    }
    heap_members_.erase(o.get());
    osd_forget(o.get());
    slrr_font_forget(o.get());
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
  gc_allocated_ = 0;
  gc_threshold_ = std::max<size_t>(8192, heap_.size() / 2);
  // Phases of this collection (#670). The second marking pass (after the
  // finalizers) is counted in roots/trace, not in finalizers.
  const double pause = ms(t0, t_sweep) - ms(t_final, t_stats);
  const double roots_ms = ms(t0, t_roots) + ms(t_calls, t_reroots);
  const double trace_ms = ms(t_roots, t_mark) + ms(t_reroots, t_final);
  const double discover_ms = ms(t_mark, t_discover);
  const double calls_ms = ms(t_discover, t_calls);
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
                                     "Root enumeration, both marking passes");
    static auto &p_trace = dbg::stat("Scripts/GC/Pause/Trace", K::Value, "ms",
                                     "Object graph tracing, both marking passes");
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
