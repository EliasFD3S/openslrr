#include "save_io_fixture.hpp"
#include "slrr/script_compiler.hpp"
#include <algorithm>
#include <chrono>
using namespace slrr;
int main() {
  Fixture f;
  NativeRegistry r;
  auto returns = [](int n) { return [n](Object*, const std::vector<Value>&) { return Value::make_int(n); }; };
  r.register_method("A", "voidCall", "(I)V", returns(1));
  r.register_method("A", "bare", "()", returns(2));
  r.register_method("A", "value", "()I", returns(3));
  SLRR_REQUIRE(r.has("A", "voidCall", "(I)"));
  SLRR_REQUIRE(r.has("A", "bare", "()V"));
  SLRR_REQUIRE(r.invoke("A", "voidCall", "(I)", nullptr, {}).v.i == 1);
  SLRR_REQUIRE(r.invoke("A", "bare", "()V", nullptr, {}).v.i == 2);
  const auto* alias = r.find("A", "bare", "()V");
  SLRR_REQUIRE(alias && !r.find("A", "bare", "()I"));
  SLRR_REQUIRE(!r.has("A", "value", "()"));
  SLRR_REQUIRE(!r.has("A", "value", "()F"));
  SLRR_REQUIRE(!r.has("B", "value", "()I"));
  bool missing = false, duplicate = false;
  try { r.invoke("A", "value", "()V", nullptr, {}); } catch (const std::runtime_error&) { missing = true; }
  try { r.register_method("A", "bare", "()", returns(5)); } catch (const std::runtime_error&) { duplicate = true; }
  SLRR_REQUIRE(missing && duplicate);
  SLRR_REQUIRE(r.method_count() == 3);
  // Two exact registrations remain distinct, with exact lookup taking priority.
  r.register_method("A", "bare", "()V", returns(4));
  SLRR_REQUIRE(r.invoke("A", "bare", "()", nullptr, {}).v.i == 2);
  SLRR_REQUIRE(r.invoke("A", "bare", "()V", nullptr, {}).v.i == 4);
  SLRR_REQUIRE((*alias)(nullptr, {}).v.i == 2);
  SLRR_REQUIRE(r.find("A", "bare", "()V") != alias);
  SLRR_REQUIRE(!r.has("Late", "method", "()"));
  r.register_method("Late", "method", "()V", returns(6));
  SLRR_REQUIRE(r.has("Late", "method", "()"));
  for (int i = 0; i < 4000; ++i) r.register_method("Bulk" + std::to_string(i), "m", "()V", returns(i));
  r.register_method("A", "bare", "(F)I", returns(7));
  r.register_method("B", "bare", "()", returns(8));
  for (int i = 0; i < 64; ++i) r.register_method("A", "more" + std::to_string(i), "()", returns(i));
  SLRR_REQUIRE(r.find("A", "bare", "()") == alias && (*alias)(nullptr, {}).v.i == 2);
  SLRR_REQUIRE(r.invoke("A", "bare", "()V", nullptr, {}).v.i == 4);
  SLRR_REQUIRE(r.invoke("B", "bare", "()V", nullptr, {}).v.i == 8);
  SLRR_REQUIRE(r.invoke("A", "bare", "(F)I", nullptr, {}).v.i == 7);
  SLRR_REQUIRE(!r.has("A", "bare", "(F)") && !r.has("B", "bare", "(F)I"));
  const auto entries = r.signatures();
  SLRR_REQUIRE(entries.size() == r.method_count() && r.method_count() == 4071);
  SLRR_REQUIRE(std::count(entries.begin(), entries.end(), "A#bare#(F)I") == 1);
  auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < 100000; ++i) SLRR_REQUIRE(!r.has("JavaBody", "method", "()I"));
  std::printf("PASS 100000 missing native lookups with 4000 registrations: %lld us (informational)\n",
      (long long)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count());
  const auto dir = f.root / "SL/sCrIpTs/Scenes";
  fs::create_directories(dir / "src");
  std::ofstream(dir / "src/Mixed.java") << "public class Mixed { static int value = 42; }";
  auto mixed = script_compile_all(f.root.string(), "sl\\Scripts\\scenes");
  SLRR_REQUIRE(mixed.succeeded == 1 && mixed.failed == 0);
  SLRR_REQUIRE(f.vm.bootstrap_classpath() && f.vm.load_class("java.game.Mixed"));
  SLRR_REQUIRE(f.vm.get_static("java.game.Mixed", "value").v.i == 42);
  const auto old_path = (f.root / "sl\\scripts\\Game\\MIXED.class").string();
  SLRR_REQUIRE(f.vm.load_class_file(old_path));
  SLRR_REQUIRE(f.vm.find_class_in_file(old_path) == f.vm.find_class("java.game.Mixed"));
  const auto map = f.root / "MAPS/example/SCRIPTS";
  fs::create_directories(map);
  fs::copy_file(dir / "Mixed.class", map / "mixed.CLASS");
  SLRR_REQUIRE(!f.vm.bootstrap_classpath());
  fs::remove(map / "mixed.CLASS");
  SLRR_REQUIRE(f.vm.bootstrap_classpath());

  // A missing superclass intentionally prevents caching the resolution.
  const auto lang = f.root / "system/Scripts/lang";
  fs::create_directories(lang / "src");
  std::ofstream(lang / "src/Object.java") << "package java.lang; public class Object {}";
  SLRR_REQUIRE(script_compile_all(f.root.string(), "system/Scripts/lang").failed == 0);
  SLRR_REQUIRE(f.vm.load_class_file((lang / "Object.class").string()));
  fs::create_directories(f.root / "probe/src");
  // Pack existence preserves the Resource literal in the compiler output.
  std::ofstream(f.root / "frontend.rpk", std::ios::binary) << "RPAK";
  rpk_set_active(nullptr);
  auto source = f.root / "probe/src/Lookup.java";
  std::ofstream(source) << R"JAVA(package probe;
public class Lookup {
 static int command = 123;
 static int resource = frontend:0x0095r;
 int base;
 public int pick() { return base; }
 public int pick(int n) { return 10 + n; }
 public int pick(float n) { return 20; }
 public int pick(int n, int m) { return 30; }
 public int pick(Lookup ref) { return 40; }
}
)JAVA";
  auto report = script_compile_all(f.root.string(), "probe");
  SLRR_REQUIRE(report.failed == 0 && report.succeeded > 0);
  fs::path compiled;
  for (auto& entry : fs::recursive_directory_iterator(f.root / "probe"))
    if (entry.path().extension() == ".class") compiled = entry.path();
  SLRR_REQUIRE(!compiled.empty() && f.vm.load_class_file(compiled.string()));
  Object a, b;
  a.class_name = b.class_name = "probe.Lookup";
  a.fields["base"] = Value::make_int(5);
  b.fields["base"] = Value::make_int(6);
  auto pick = [&](std::vector<Value> args) {
    const auto result = f.vm.invoke_by_name("probe.Lookup", "pick", args, false);
    SLRR_REQUIRE(result.tag == ValueTag::Int);
    return result.v.i;
  };
  const Value first = Value::make_obj(&a), second = Value::make_obj(&b);
  const auto typed = [&](Object& receiver, const std::string& descriptor,
                         const std::vector<Value>& args = {}) {
    const auto result = f.vm.tree_call("probe.Lookup", "pick", descriptor, &receiver, args, false);
    SLRR_REQUIRE(result.tag == ValueTag::Int);
    return result.v.i;
  };
  for (int pass = 0; pass < 2; ++pass) {
    SLRR_REQUIRE(typed(a, "()I") == 5 && typed(b, "()I") == 6);
    SLRR_REQUIRE(typed(b, "(I)I", {Value::make_int(8)}) == 18);
    SLRR_REQUIRE(typed(a, "(F)I", {Value::make_float(1.f)}) == 20);
    SLRR_REQUIRE(f.vm.tree_field_kind("probe.Lookup", "command") == 1);
    SLRR_REQUIRE(f.vm.tree_field_kind("probe.Lookup", "base") == 2);
    SLRR_REQUIRE(f.vm.tree_field_kind("probe.Lookup", "missing") == 0);
    SLRR_REQUIRE(pick({first}) == 5 && pick({second}) == 6);
    SLRR_REQUIRE(pick({first, Value::make_int(1)}) == 11);
    SLRR_REQUIRE(pick({first, Value::make_int(2)}) == 12);
    SLRR_REQUIRE(pick({first, Value::make_float(1.f)}) == 20);
    SLRR_REQUIRE(pick({first, second}) == 40);
    SLRR_REQUIRE(pick({first, Value::make_int(1), Value::make_int(2)}) == 30);
  }
  SLRR_REQUIRE(pick({first}) == 5);
  SLRR_REQUIRE(typed(a, "()I") == 5);
  f.registry.register_method("probe.Lookup", "pick", "()I", returns(99));
  SLRR_REQUIRE(pick({second}) == 99);
  SLRR_REQUIRE(typed(b, "()I") == 99);
  SLRR_REQUIRE(typed(b, "(I)I", {Value::make_int(9)}) == 19);
  const auto dispatch_start = std::chrono::steady_clock::now();
  const std::vector<Value> receiver{first};
  for (int i = 0; i < 100000; ++i)
    SLRR_REQUIRE(f.vm.invoke_by_name("probe.Lookup", "pick", receiver, false).v.i == 99);
  std::printf("PASS 100000 name-only native calls: %lld us (informational)\n",
      (long long)std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now()-dispatch_start).count());
  for (int i = 0; i < 10000; ++i) SLRR_REQUIRE(f.vm.get_static("probe.Lookup", "command").v.i == 123);
  f.vm.set_static("probe.Lookup", "command", Value::make_int(321));
  SLRR_REQUIRE(f.vm.get_static("probe.Lookup", "command").v.i == 321);
  for (int i = 0; i < 100; ++i)
    SLRR_REQUIRE(f.vm.get_static("probe.Lookup", "resource").v.i == 149);
  f.packs.open_lib("frontend.rpk");
  rpk_set_active(&f.packs);
  const auto resolved = rpk_resolve_resource("frontend.rpk", 149);
  SLRR_REQUIRE(resolved > 0xffff);
  SLRR_REQUIRE(static_cast<uint32_t>(f.vm.get_static("probe.Lookup", "resource").v.i) == resolved);
  f.vm.set_static("probe.Lookup", "resource", Value::make_int(77));
  SLRR_REQUIRE(f.vm.get_static("probe.Lookup", "resource").v.i == 77);
  // Loaded definitions stay immutable; a fresh VM observes recompiled metadata.
  std::ofstream(source) << "package probe; public class Lookup { static int resource = 149; static int command = 456; }";
  fs::remove(compiled);
  report = script_compile_all(f.root.string(), "probe");
  SLRR_REQUIRE(report.failed == 0 && report.succeeded > 0);
  SLRR_REQUIRE(f.vm.load_class_file(compiled.string()));
  SLRR_REQUIRE(f.vm.get_static("probe.Lookup", "command").v.i == 321);
  SLRR_REQUIRE(f.vm.get_static("probe.Lookup", "resource").v.i == 77);
  Jvm restarted(&f.registry);restarted.set_game_root(f.root.string());
  SLRR_REQUIRE(restarted.load_class_file(compiled.string()));
  SLRR_REQUIRE(restarted.get_static("probe.Lookup", "command").v.i == 456);
  SLRR_REQUIRE(restarted.get_static("probe.Lookup", "resource").v.i == 149);
  rpk_set_active(nullptr);
  SLRR_REQUIRE(f.vm.get_static("probe.Lookup", "missing").tag == ValueTag::Void);
  std::puts("PASS descriptor aliases, exact priority, late registration, mutable statics and class reload");
}
