#include "ui_contract.hpp"

#include "slrr/jvm.hpp"

namespace slrr {
namespace {

bool declares(const TufaClass& cls, const std::string& member, UiMemberKind kind) {
  auto has = [&](const std::vector<TufaMember>& list) {
    for (const TufaMember& m : list)
      if (cls.utf8(m.name) == member) return true;
    return false;
  };
  return kind == UiMemberKind::Method
             ? has(cls.static_methods) || has(cls.instance_methods)
             : has(cls.static_fields) || has(cls.instance_fields);
}

}  // namespace

bool ui_class_declares(Jvm& jvm, const std::string& class_name,
                       const std::string& member, UiMemberKind kind,
                       const std::string& native_sig) {
  if (class_name.empty()) return true;
  if (!jvm.find_class(class_name)) jvm.load_class(class_name);
  if (!jvm.find_class(class_name)) return true;
  std::string cur = class_name;
  for (int depth = 0; depth < 48 && !cur.empty(); ++depth) {
    if (!jvm.find_class(cur)) jvm.load_class(cur);
    const TufaClass* cls = jvm.find_class(cur);
    if (!cls) break;
    if (declares(*cls, member, kind)) return true;
    if (kind == UiMemberKind::Method && !native_sig.empty() &&
        jvm.natives().has(cur, member, native_sig))
      return true;
    cur = cls->super_name();
  }
  return false;
}

bool ui_require_member(Jvm& jvm, const std::string& class_name,
                       const std::string& member, UiMemberKind kind,
                       const std::string& native_sig) {
  if (ui_class_declares(jvm, class_name, member, kind, native_sig)) return true;
  ui_member_warnings().report(class_name, member, kind);
  return false;
}

bool ui_require_fields(Jvm& jvm, const std::string& class_name,
                       std::initializer_list<const char*> fields) {
  bool all = true;
  for (const char* f : fields)
    all = ui_require_member(jvm, class_name, f, UiMemberKind::Field) && all;
  return all;
}

}  // namespace slrr
