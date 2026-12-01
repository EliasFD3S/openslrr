#include "slrr/script_contract.hpp"

#include "slrr/jvm.hpp"
#include "slrr/object.hpp"

#include <cstdio>
#include <mutex>
#include <unordered_set>

namespace slrr::script_contract {
namespace {

std::mutex g_mutex;
std::unordered_set<std::string> g_reported;
std::vector<std::string> g_order;

bool host_private(const char* member) { return !member || member[0] == '_'; }

bool lists_member(const TufaClass& cls, const std::vector<TufaMember>& list,
                  const std::string& member) {
  for (const TufaMember& m : list)
    if (cls.utf8(m.name) == member) return true;
  return false;
}

bool class_declares(const TufaClass& cls, const std::string& member, Member kind) {
  switch (kind) {
    case Member::StaticField: return lists_member(cls, cls.static_fields, member);
    case Member::InstanceField: return lists_member(cls, cls.instance_fields, member);
    case Member::Method:
      return lists_member(cls, cls.static_methods, member) ||
             lists_member(cls, cls.instance_methods, member);
  }
  return false;
}

const char* use_of(Member kind, bool write) {
  switch (kind) {
    case Member::StaticField: return write ? "static field write" : "static field read";
    case Member::InstanceField: return write ? "field write" : "field read";
    case Member::Method: return "static method call";
  }
  return "";
}

// Checks one access and reports a member the class does not declare.
void check(Jvm& jvm, const std::string& class_fqn, const char* member, Member kind,
           bool write, bool load) {
  if (host_private(member) || class_fqn.empty()) return;
  if (declares(jvm, class_fqn, member, kind, load)) return;
  report_missing(class_fqn, member, use_of(kind, write), jvm.find_class(class_fqn) != nullptr);
}

}  // namespace

bool declares(Jvm& jvm, const std::string& class_fqn, const std::string& member,
              Member kind, bool load) {
  std::string current = class_fqn;
  for (int depth = 0; depth < 48 && !current.empty(); ++depth) {
    const TufaClass* cls = jvm.find_class(current);
    if (!cls && load) {
      jvm.load_class(current);
      cls = jvm.find_class(current);
    }
    if (!cls) return false;
    if (class_declares(*cls, member, kind)) return true;
    current = cls->super_name();
  }
  return false;
}

bool report_missing(const std::string& class_fqn, const std::string& member,
                    const char* use, bool class_found) {
  const std::string key = class_fqn + "." + member;
  {
    std::lock_guard lock(g_mutex);
    if (!g_reported.insert(key).second) return false;
    g_order.push_back(key);
  }
  std::fprintf(stderr,
               "[script-contract] missing %s (%s): %s; the host continues without it "
               "(docs/scripting/career-contract.md)\n",
               key.c_str(), use ? use : "",
               class_found ? "the class does not declare it" : "the class is not loaded");
  std::fflush(stderr);
  return true;
}

Value read_static(Jvm& jvm, const char* class_fqn, const char* field) {
  // get_static loads the class when needed; check without loading it again.
  const Value value = jvm.get_static(class_fqn, field);
  check(jvm, class_fqn, field, Member::StaticField, false, false);
  return value;
}

Object* read_static_object(Jvm& jvm, const char* class_fqn, const char* field) {
  const Value value = read_static(jvm, class_fqn, field);
  return value.tag == ValueTag::Obj ? value.v.o : nullptr;
}

void write_static(Jvm& jvm, const char* class_fqn, const char* field, Value value) {
  if (jvm.find_class(class_fqn))
    check(jvm, class_fqn, field, Member::StaticField, true, false);
  jvm.set_static(class_fqn, field, value);
}

Value call_static(Jvm& jvm, const char* class_fqn, const char* method,
                  const char* jni_sig, const std::vector<Value>& args) {
  if (!host_private(method) && !declares(jvm, class_fqn, method, Member::Method, true)) {
    report_missing(class_fqn, method, use_of(Member::Method, false),
                   jvm.find_class(class_fqn) != nullptr);
    return Value::make_void();
  }
  return jvm.invoke(class_fqn, method, jni_sig, args, true);
}

Value read_field(Jvm& jvm, Object* object, const char* field) {
  if (!object) return Value::make_void();
  // The object exists, so loading its class was already attempted; a retry
  // would search the class path again on every frame.
  check(jvm, object->class_name, field, Member::InstanceField, false, false);
  const auto it = object->fields.find(field);
  return it == object->fields.end() ? Value::make_void() : it->second;
}

Object* read_field_object(Jvm& jvm, Object* object, const char* field) {
  const Value value = read_field(jvm, object, field);
  return value.tag == ValueTag::Obj ? value.v.o : nullptr;
}

void write_field(Jvm& jvm, Object* object, const char* field, Value value) {
  if (!object) return;
  check(jvm, object->class_name, field, Member::InstanceField, true, false);
  object->fields[field] = value;
}

std::vector<std::string> missing_members() {
  std::lock_guard lock(g_mutex);
  return g_order;
}

void reset() {
  std::lock_guard lock(g_mutex);
  g_reported.clear();
  g_order.clear();
}

}  // namespace slrr::script_contract
