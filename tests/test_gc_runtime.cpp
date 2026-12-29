#include "save_io_fixture.hpp"
#include "slrr/script_compiler.hpp"
#include "slrr/script_threads.hpp"
#include <chrono>
using namespace slrr;
struct GcFixture {
  fs::path base = fs::absolute("build/gc-runtime-fixtures"), root;
  NativeRegistry registry;
  Jvm vm{&registry};
  RpkIndex packs;
  SectionMachine sections{&vm};
  GcFixture() {
    root = base /
           ("test-" + std::to_string(slrr::standalone::process_id()) + "-" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    packs.set_root(root.string());
    register_io_natives(vm, packs, sections);
    vm.set_game_root(fs::absolute("game").string());
    SLRR_REQUIRE(vm.bootstrap_classpath());
    vm.new_object("java.lang.Object");
    vm.new_string("warm");
    vm.collect_garbage();
  }
  ~GcFixture() {
    script_threads_shutdown(vm);
    if (root.parent_path() == base &&
        root.filename().string().starts_with("test-")) {
      std::error_code error;
      fs::remove_all(root, error);
    }
  }
  void compile(const char *name, const std::string &code) {
    fs::create_directories(root / "probe/src");
    std::ofstream(root / "probe/src" / (std::string(name) + ".java")) << code;
    const auto report = script_compile_all(root.string(), "probe");
    SLRR_REQUIRE(report.failed == 0);
    SLRR_REQUIRE(vm.load_class_file(
        (root / "probe" / (std::string(name) + ".class")).string()));
  }
};
static void roots_cycles_and_foreign_pointers() {
  GcFixture f;
  const auto baseline = f.vm.heap_size();
  Object foreign;
  Object *live = nullptr;
  f.vm.add_gc_roots([&](const GcRootVisitor &visit) {
    visit(live);
    visit(&foreign);
    visit(reinterpret_cast<void *>(uintptr_t(1)));
  });
  auto *a = f.vm.new_object("java.lang.Object");
  auto *b = f.vm.new_object("java.lang.Object");
  a->fields["peer"] = Value::make_obj(b);
  b->slots.push_back(Value::make_obj(a));
  b->is_array = true;
  live = a;
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline + 2);
  a->gc_disabled = true;
  live = nullptr;
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline + 2);
  a->gc_disabled = false;
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline);
  auto *orphan = f.vm.new_object("java.lang.Object");
  foreign.fields["child"] = Value::make_obj(orphan);
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline);
  live = orphan; // stale native address must not be dereferenced after sweep.
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline);
  live = nullptr;
  auto *scoped = f.vm.new_object("java.lang.Object");
  {
    Jvm::RootScope roots(f.vm,
                         [&](const GcRootVisitor &visit) { visit(scoped); });
    f.vm.collect_garbage();
    SLRR_REQUIRE(f.vm.heap_size() == baseline + 1);
  }
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline);
}
static void finalizers_and_resurrection() {
  GcFixture f;
  f.compile("FinalBase", R"JAVA(package gcprobe;
    public class FinalBase { public native void finalize(); }
    class Child extends FinalBase { }
    class Scripted { static int calls; public void finalize(){calls=calls+1;} }
  )JAVA");
  const auto baseline = f.vm.heap_size();
  int count = 0;
  bool deferred = false;
  f.registry.register_method(
      "gcprobe.FinalBase", "finalize", "()V",
      [&](Object *self, const std::vector<Value> &) {
        ++count;
        SLRR_REQUIRE(self->fields.at("payload").v.o->str == "input intact");
        f.vm.set_static("java.lang.Object", "gc_live", Value::make_obj(self));
        self->fields["child"] =
            Value::make_obj(f.vm.new_string("resurrected child"));
        f.vm.new_object("java.lang.Object");
        deferred = f.vm.collect_garbage() == -1;
        return Value::make_void();
      });
  auto *child = f.vm.new_object("gcprobe.Child");
  child->fields["payload"] = Value::make_obj(f.vm.new_string("input intact"));
  f.vm.new_object("gcprobe.Scripted");
  f.vm.collect_garbage();
  SLRR_REQUIRE(count == 1 && deferred && child->gc_finalized);
  SLRR_REQUIRE(f.vm.get_static("gcprobe.Scripted", "calls").v.i == 1);
  // Finalized objects stay alive with their graph until the next collection
  // (#740): the resurrected child, its strings, the finalizer's allocation
  // and the finalized Scripted object.
  SLRR_REQUIRE(f.vm.heap_size() == baseline + 5);
  // Newly allocated, unrooted objects survive only this collection; the
  // finalized Scripted object is freed now, without a second finalizer call.
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline + 3 && count == 1);
  SLRR_REQUIRE(f.vm.get_static("gcprobe.Scripted", "calls").v.i == 1);
  f.vm.set_static("java.lang.Object", "gc_live", Value::make_obj(nullptr));
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline && count == 1);
}
// A finalizer stores what its object reaches into an object the trace from
// the roots already marked, and drops another marked object (#740).
static void resurrection_through_marked_objects() {
  GcFixture f;
  f.compile("Keeper", "package gcprobe; public class Keeper {public native "
                      "void finalize();}");
  const auto baseline = f.vm.heap_size();
  auto *holder = f.vm.new_object("java.lang.Object");
  f.vm.set_static("java.lang.Object", "gc_holder", Value::make_obj(holder));
  auto *victim = f.vm.new_object("gcprobe.Keeper");
  holder->fields["victim"] = Value::make_obj(victim);
  auto *dying = f.vm.new_object("gcprobe.Keeper");
  auto *child = f.vm.new_string("kept by a marked object");
  dying->fields["child"] = Value::make_obj(child);
  int calls = 0;
  f.registry.register_method(
      "gcprobe.Keeper", "finalize", "()V",
      [&](Object *self, const std::vector<Value> &) {
        ++calls;
        if (self == dying) {
          holder->fields["saved"] = self->fields.at("child");
          holder->fields.erase("victim");
        }
        return Value::make_void();
      });
  f.vm.collect_garbage();
  SLRR_REQUIRE(calls == 1 && dying->gc_finalized && !victim->gc_finalized);
  SLRR_REQUIRE(f.vm.heap_size() == baseline + 4);
  // The victim, unreachable since that finalizer, gets its own finalizer.
  f.vm.collect_garbage();
  SLRR_REQUIRE(calls == 2 && victim->gc_finalized);
  SLRR_REQUIRE(f.vm.heap_size() == baseline + 3);
  SLRR_REQUIRE(holder->fields.at("saved").v.o == child && child->str ==
               "kept by a marked object");
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline + 2 && calls == 2);
  f.vm.set_static("java.lang.Object", "gc_holder", Value::make_obj(nullptr));
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline);
}
static void cache_and_late_bindings() {
  GcFixture f;
  f.compile("LateNative", "package gcprobe; public class LateNative {public "
                          "native void finalize();}");
  const auto baseline = f.vm.heap_size();
  auto before = f.vm.gc_finalizer_lookups();
  for (int i = 0; i < 200; ++i)
    f.vm.new_object("gcprobe.LateNative");
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.gc_finalizer_lookups() == before + 1);
  before = f.vm.gc_finalizer_lookups();
  for (int i = 0; i < 200; ++i)
    f.vm.new_object("gcprobe.LateNative");
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.gc_finalizer_lookups() == before);
  int calls = 0;
  f.registry.register_method("gcprobe.LateNative", "finalize", "()V",
                             [&](Object *, const std::vector<Value> &) {
                               ++calls;
                               return Value::make_void();
                             });
  for (int i = 0; i < 200; ++i)
    f.vm.new_object("gcprobe.LateNative");
  f.vm.collect_garbage();
  SLRR_REQUIRE(calls == 200 && f.vm.gc_finalizer_lookups() == before + 1);
  f.registry.register_method("gcprobe.LateClass", "finalize", "()V",
                             [&](Object *, const std::vector<Value> &) {
                               ++calls;
                               return Value::make_void();
                             });
  auto *unknown = f.vm.new_object("java.lang.Object");
  unknown->class_name = "gcprobe.LateClass";
  f.vm.collect_garbage();
  SLRR_REQUIRE(calls == 200);
  f.compile("LateClass", "package gcprobe; public class LateClass {public "
                         "native void finalize();}");
  f.vm.new_object("gcprobe.LateClass");
  f.vm.collect_garbage();
  // Finalized objects are freed by the next collection (#740).
  SLRR_REQUIRE(calls == 201 && f.vm.heap_size() == baseline + 1);
  f.vm.collect_garbage();
  SLRR_REQUIRE(calls == 201 && f.vm.heap_size() == baseline);
}
static void suspended_stack_roots() {
  GcFixture f;
  f.compile("Worker", R"JAVA(package gcprobe; import java.lang.*;
    public class Worker {
      public native void hold(Payload value);
      public void run(){Payload local=new Payload();hold(local);}
    }
    class Payload {}
  )JAVA");
  const auto baseline = f.vm.heap_size();
  int stage = 0;
  f.vm.add_gc_roots(
      [&](const GcRootVisitor &visit) { script_threads_roots(f.vm, visit); });
  f.registry.register_method(
      "gcprobe.Worker", "hold", "(Lgcprobe.Payload;)V",
      [&](Object *, const std::vector<Value> &args) {
        SLRR_REQUIRE(args.size() == 1 && args[0].tag == ValueTag::Obj);
        args[0].v.o->fields["proof"] = Value::make_int(42);
        stage = 1;
        script_thread_sleep(f.vm, 0);
        SLRR_REQUIRE(args[0].v.o->fields.at("proof").v.i == 42);
        stage = 2;
        return Value::make_void();
      });
  auto *worker = f.vm.new_object("gcprobe.Worker");
  script_thread_start(f.vm, worker);
  for (int i = 0; i < 10 && stage == 0; ++i)
    script_threads_tick(f.vm);
  SLRR_REQUIRE(stage == 1 && script_thread_alive(f.vm, worker));
  SLRR_REQUIRE(f.vm.collect_garbage() >= 0 && f.vm.heap_size() == baseline + 3);
  for (int i = 0; i < 10 && script_thread_alive(f.vm, worker); ++i)
    script_threads_tick(f.vm);
  SLRR_REQUIRE(stage == 2 && !script_thread_alive(f.vm, worker));
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline);
  script_threads_shutdown(f.vm);
}
static void thread_cancellation() {
  GcFixture f;
  f.compile("Sleeper", R"JAVA(package gcprobe;
    public class Sleeper { public native void run(); }
  )JAVA");
  int entered = 0, resumed = 0, unwound = 0;
  auto *worker = f.vm.new_object("gcprobe.Sleeper");
  auto *replacement = f.vm.new_object("gcprobe.Sleeper");
  script_thread_init(f.vm, replacement, "replacement");
  bool restarted = false;
  f.registry.register_method(
      "gcprobe.Sleeper", "run", "()V",
      [&](Object *self, const std::vector<Value> &) {
        struct Scope {
          int &count;
          ~Scope() { ++count; }
        } scope{unwound};
        ++entered;
        SLRR_REQUIRE(self == worker && script_thread_active(f.vm));
        try {
          script_thread_suspend(f.vm, self, true);
        } catch (...) {
          // A native cleaning up during shutdown cannot enqueue another
          // stack or hand control back to a host that is releasing it.
          script_thread_start(f.vm, replacement);
          restarted = script_thread_alive(f.vm, replacement);
          script_thread_sleep(f.vm, 0);
          throw;
        }
        ++resumed;
        script_thread_sleep(f.vm, 60000);
        SLRR_REQUIRE(false); // cancellation must unwind the sleeping scope
        return Value::make_void();
      });

  // Shutdown before the first tick must also reset the Java-visible flag.
  script_thread_start(f.vm, worker);
  SLRR_REQUIRE(worker->fields.at("_thread_alive").v.i == 1);
  script_threads_shutdown(f.vm);
  SLRR_REQUIRE(worker->fields.at("_thread_alive").v.i == 0 && entered == 0);

  script_thread_start(f.vm, worker);
  script_threads_tick(f.vm);
  script_threads_tick(f.vm);
  SLRR_REQUIRE(entered == 1 && resumed == 0 && unwound == 0);
  SLRR_REQUIRE(!script_thread_active(f.vm) && script_thread_alive(f.vm, worker));
  script_thread_suspend(f.vm, worker, false);
  script_threads_tick(f.vm);
  SLRR_REQUIRE(resumed == 1 && unwound == 0);
  script_thread_stop(f.vm, worker);
  SLRR_REQUIRE(!script_thread_alive(f.vm, worker));
  script_threads_tick(f.vm);
  SLRR_REQUIRE(unwound == 1 && !script_thread_active(f.vm));

  // A second run shuts down while suspended inside the native.
  script_thread_start(f.vm, worker);
  script_threads_tick(f.vm);
  SLRR_REQUIRE(entered == 2 && resumed == 1 && unwound == 1);
  script_threads_shutdown(f.vm);
  SLRR_REQUIRE(unwound == 2 && resumed == 1);
  SLRR_REQUIRE(!restarted && replacement->fields.at("_thread_alive").v.i == 0);
  SLRR_REQUIRE(!script_thread_active(f.vm) && !script_thread_alive(f.vm, worker));
  SLRR_REQUIRE(worker->fields.at("_thread_alive").v.i == 0);
}
static void benchmark() {
  GcFixture f;
  const auto baseline = f.vm.heap_size();
  for (int round = 0; round < 2; ++round) {
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 60000; ++i) {
      switch (i % 3) {
      case 0:
        f.vm.new_object("java.lang.Object");
        break;
      case 1:
        f.vm.new_string("temporary");
        break;
      default:
        f.vm.new_object("[I")->is_array = true;
        break;
      }
    }
    const auto allocated = std::chrono::steady_clock::now();
    f.vm.collect_garbage();
    const auto end = std::chrono::steady_clock::now();
    f.vm.release_garbage(-1);
    const auto released = std::chrono::steady_clock::now();
    std::printf("GC BENCH 60000 mixed objects round=%d alloc=%.3f "
                "collect=%.3f release=%.3f ms\n",
                round,
                std::chrono::duration<double, std::milli>(allocated - start)
                    .count(),
                std::chrono::duration<double, std::milli>(end - allocated)
                    .count(),
                std::chrono::duration<double, std::milli>(released - end)
                    .count());
    SLRR_REQUIRE(f.vm.heap_size() == baseline);
  }
}
// #621: swept objects leave the heap and the membership index at once; their
// destructors run later, within a budget, at safe points.
static void deferred_release() {
  GcFixture f;
  f.vm.release_garbage(-1);
  const auto baseline = f.vm.heap_size();
  Object *stale = nullptr;
  f.vm.add_gc_roots([&](const GcRootVisitor &visit) { visit(stale); });
  for (int i = 0; i < 5000; ++i)
    f.vm.new_string("released later");
  stale = f.vm.new_object("java.lang.Object");
  stale = nullptr;
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline && f.vm.gc_unreleased() == 5001);
  stale = f.vm.new_object("java.lang.Object"); // live again: indexed
  f.vm.gc_safe_point();
  SLRR_REQUIRE(f.vm.gc_unreleased() < 5001);
  const auto left = f.vm.gc_unreleased();
  SLRR_REQUIRE(f.vm.release_garbage(-1) == left && f.vm.gc_unreleased() == 0);
  f.vm.collect_garbage();
  SLRR_REQUIRE(f.vm.heap_size() == baseline + 1);
  stale = nullptr;
  f.vm.collect_garbage();
  f.vm.release_garbage(-1);
  SLRR_REQUIRE(f.vm.heap_size() == baseline && f.vm.gc_unreleased() == 0);
}
static void pointer_set() {
  PointerSet set;
  std::vector<int> cells(20000);
  for (auto &c : cells)
    set.insert(&c);
  SLRR_REQUIRE(set.size() == cells.size());
  for (size_t i = 0; i < cells.size(); i += 2)
    set.erase(&cells[i]);
  for (size_t i = 0; i < cells.size(); ++i)
    SLRR_REQUIRE(set.contains(&cells[i]) == (i % 2 == 1));
  for (size_t i = 0; i < cells.size(); i += 2)
    set.insert(&cells[i]); // reuses tombstones
  for (const auto &c : cells)
    SLRR_REQUIRE(set.contains(&c));
  SLRR_REQUIRE(!set.contains(nullptr) && !set.contains(&set));
}
int main() {
  const standalone::Test tests[] = {
      roots_cycles_and_foreign_pointers, finalizers_and_resurrection,
      resurrection_through_marked_objects, cache_and_late_bindings, suspended_stack_roots,
      thread_cancellation, deferred_release, pointer_set,
      benchmark};
  return standalone::run("gc_runtime", tests);
}
