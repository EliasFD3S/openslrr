#pragma once

#include "slrr/native_registry.hpp"
#include "slrr/object.hpp"
#include "slrr/pointer_set.hpp"
#include "slrr/tree_eval.hpp"
#include "slrr/tufa.hpp"
#include "slrr/gc_roots.hpp"
#include "slrr/types.hpp"

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace slrr {

// Host observer of script (TREE) method frames. enter() returns true when it
// recorded the frame; leave() is then called once that frame returns or
// throws. args excludes the receiver. Save serialization uses it to learn
// which script method and object wrote each value of an open File.
using ScriptFrameEnter = bool (*)(const std::string& owner, const std::string& method,
                                  Object* self, const std::vector<Value>& args);
using ScriptFrameLeave = void (*)();
void set_script_frame_hooks(ScriptFrameEnter enter, ScriptFrameLeave leave);
// Reports a frame to the installed hooks (Jvm::invoke does this for TREE
// methods). Call script_frame_leave() once for each enter that returned true.
bool script_frame_enter(const std::string& owner, const std::string& method, Object* self,
                        const std::vector<Value>& args);
void script_frame_leave();

class Jvm : public TreeHost {
 public:
  explicit Jvm(NativeRegistry* natives);
  ~Jvm();
  struct ExecutionState { int calls=0, invokes=0, constructors=0; };
  void exchange_execution_state(ExecutionState& state);
  class RootScope {
   public:
    RootScope(Jvm& vm, GcRootProvider provider);
    ~RootScope();
    RootScope(const RootScope&)=delete;
   private:
    Jvm& vm_; uint64_t id_;
  };

  void set_game_root(std::string root);
  const std::string& game_root() const { return game_root_; }

  NativeRegistry& natives() { return *natives_; }
  const NativeRegistry& natives() const { return *natives_; }

  bool bootstrap_classpath();
  // Why the last bootstrap_classpath failed, for a player-facing message;
  // empty after success (#763: a class name in two sl/Scripts folders).
  const std::string& classpath_error() const { return classpath_error_; }
  bool load_class(const std::string& fqn_or_path);
  bool load_class_file(const std::string& path);
  const TufaClass* find_class(const std::string& fqn) const;
  // The class a `.class` file defined, matched to the file name without
  // case: resource `script` paths can differ in case from the class name
  // (Shutukou.rpk names Shutukou.class, the class is shutukou).
  const TufaClass* find_class_in_file(const std::string& path) const;

  Object* new_object(const std::string& class_fqn);
  Object* new_string(const std::string& utf8);

  Value invoke(const std::string& class_fqn, const std::string& method,
               const std::string& jni_sig, const std::vector<Value>& args,
               bool is_static);

  Value invoke_by_name(const std::string& class_fqn, const std::string& method,
                       const std::vector<Value>& args, bool prefer_static);

  Value get_static(const std::string& class_fqn, const std::string& field);
  // The class declaring static `field`, from `class_fqn` up its supers (#765).
  std::string static_owner(const std::string& class_fqn, const std::string& field,
                           bool may_load);
  void set_static(const std::string& class_fqn, const std::string& field,
                  Value v);

  bool classpath_ready() const { return classpath_ready_; }
  int classes_loaded() const { return static_cast<int>(by_name_.size()); }
  // Root providers run during a collection while the host thread waits,
  // each on whichever GC thread claims it (#740): they read their registry
  // and call visit, nothing else. Shards of one registry run at once.
  void add_gc_roots(GcRootProvider provider);
  void add_gc_root_shards(GcRootShards provider);
  int request_gc(); // -1: queued/busy; collection runs at the host safe point.
  int collect_garbage();
  void gc_safe_point();
  // Destroys swept objects for up to budget_ms (negative: all). Safe points
  // call it between collections so one frame never pays every destructor.
  size_t release_garbage(double budget_ms);
  static constexpr double kGcReleaseBudgetMs = 0.5;
  size_t gc_unreleased() const { return gc_graveyard_.size(); }
  size_t heap_size() const { return heap_.size(); }
  size_t gc_last_freed() const { return gc_last_freed_; }
  size_t gc_finalizer_lookups() const { return gc_finalizer_lookups_; }

  double advance_sim_time(double seconds);
  double sim_time() const { return sim_time_; }
  float time_warp(float scale);
  float time_warp() const { return time_warp_; }

  // While set, the first native method with no host binding aborts that call
  // chain (nested TREE invokes propagate the stop to the outermost invoke).
  void set_halt_on_unbound(bool on) { halt_on_unbound_ = on; }
  void clear_unbound() { unbound_.clear(); }
  const std::string& unbound_native() const { return unbound_; }

  // TreeHost
  Object* tree_new(const std::string& class_fqn) override;
  Value tree_call(const std::string& class_fqn, const std::string& method,
                  const std::string& jni_sig, Object* self,
                  const std::vector<Value>& args, bool is_static) override;
  Value tree_call_by_name(const std::string& class_fqn,
                          const std::string& method,
                          const std::vector<Value>& args,
                          bool prefer_static) override;
  Value tree_get_static(const std::string& class_fqn,
                        const std::string& field) override;
  void tree_set_static(const std::string& class_fqn, const std::string& field,
                       Value v) override;
  Object* tree_new_string(const std::string& utf8) override;
  bool tree_instance_of(Object* obj, const std::string& type) override;
  int tree_field_kind(const std::string& owner,
                      const std::string& field) override;

 private:
  double sim_time_ = 0.0;
  float time_warp_ = 1.0f;

  struct GcCallScope {
    int& depth;
    explicit GcCallScope(int& d) : depth(d) { ++depth; }
    ~GcCallScope() { --depth; }
  };
  int gc_call_depth_ = 0;
  bool gc_pending_ = false, gc_running_ = false, gc_report_ready_ = false;
  int gc_report_ = 0;
  size_t gc_allocated_ = 0, gc_last_freed_ = 0, gc_threshold_ = 8192;
  uint32_t gc_next_identity_ = 1;
  uint64_t gc_epoch_ = 0;
  // Membership must be checked before dereferencing a native/foreign address.
  PointerSet heap_members_;
  std::unordered_map<std::string, bool> gc_finalizer_cache_;
  size_t gc_native_count_ = 0, gc_finalizer_lookups_ = 0;
  bool needs_finalizer(const std::string& class_name);
  // Drops cached eligibility when native registrations changed.
  void refresh_finalizer_cache();
  std::vector<GcRootProvider> gc_roots_;
  std::vector<GcRootShards> gc_root_shards_;
  uint64_t gc_frame_id_=0;
  std::unordered_map<uint64_t,GcRootProvider> gc_frames_;
  std::string resolve_class_path(const std::string& fqn) const;
  // Where a missing sl/Scripts class file is now (#763), or "".
  std::string moved_script_path(const std::string& path) const;
  void seed_static_fields(const TufaClass& cls);
  void enrich_static_fields(const TufaClass& cls);
  void apply_field_defaults(Object* obj);
  Value invoke_typed(const std::string& class_fqn, const std::string& method,
                     const std::string& jni_sig, Object* self,
                     const std::vector<Value>& call_args, bool is_static);
  const TufaMember* find_method(const TufaClass& cls, const std::string& method,
                                const std::string& jni_sig,
                                bool prefer_static) const;
  const TufaMember* find_method_by_name(
      const TufaClass& cls, const std::string& method, int argc,
      bool prefer_static, const std::vector<Value>* runtime = nullptr,
      int* match_score = nullptr) const;
  // Walk class → super… for TREE member + declaring class FQN.
  const TufaMember* find_method_inherited(const std::string& class_fqn,
                                          const std::string& method,
                                          const std::string& jni_sig,
                                          bool prefer_static,
                                          std::string* out_owner_fqn) const;
  // Native registry lookup along the same inheritance chain.
  bool find_native_owner(const std::string& class_fqn, const std::string& method,
                         const std::string& jni_sig,
                         std::string* out_owner_fqn) const;
  // TUFA uses short class names; host natives register FQNs — try both.
  const NativeFn* find_native(const std::string& class_name, const std::string& method,
                              const std::string& jni_sig, std::string* out_registry_key = nullptr) const;
  static int count_args(const std::string& jni_sig);
  void halt_unbound(const std::string& owner, const std::string& method,
                    const std::string& jni);

  NativeRegistry* natives_ = nullptr;
  std::string game_root_;
  bool classpath_ready_ = false;
  std::string classpath_error_;
  std::vector<std::pair<std::string, std::string>> classpath_;
  std::unordered_map<std::string, TufaClass> by_name_;
  // Last all-numeric overload per method name. Loaded members have
  // stable addresses. Never retain a receiver or a native binding.
  struct NumericCall {
    std::string receiver_class, owner;
    const TufaClass* declaring;
    const TufaMember* member;
    uint32_t signature;
  };
  std::unordered_map<std::string, NumericCall> numeric_calls_;
  // An explicit descriptor is independent of argument values. Reuse
  // only the script declaration, even when it dispatches to a native.
  struct TypedCall {
    std::string receiver_class, owner, descriptor;
    const TufaClass* declaring;
    const TufaMember* member;
    bool is_static;
  };
  std::unordered_map<std::string, TypedCall> typed_calls_;
  std::unordered_map<const TufaClass*, std::unordered_map<std::string, int>> field_kinds_;
  // tree_instance_of results by class name, then type (#636). Classes are
  // only ever added, so a resolved superclass chain never changes; a result
  // that met a class that failed to load is not kept.
  std::unordered_map<std::string, std::unordered_map<std::string, bool>> instance_of_cache_;
  // Class files currently inside load_class_file. A field path during static
  // init must not enrich the same file again.
  std::unordered_set<std::string> loading_paths_;
  std::unordered_set<std::string> loaded_paths_;
  std::unordered_map<std::string, std::vector<std::string>> file_classes_;
  std::vector<std::unique_ptr<Object>> heap_;
  // Unreachable, unindexed objects awaiting destruction (release_garbage).
  std::vector<std::unique_ptr<Object>> gc_graveyard_;
  std::unordered_map<std::string, std::unordered_map<std::string, Value>>
      statics_;
  // Immutable initializer metadata, initialized once per class for this VM.
  // Absent fields have no eligible RID literal; mutable static Values stay separate.
  std::unordered_map<std::string,
      std::unordered_map<std::string, std::vector<TufaClass::Resource>>> static_rids_;
  int invoke_depth_ = 0;
  int field_init_depth_ = 0;
  bool halt_on_unbound_ = false;
  std::string unbound_;
};

}  // namespace slrr
