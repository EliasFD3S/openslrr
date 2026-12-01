#pragma once

#include <functional>
#include <initializer_list>
#include <mutex>
#include <set>
#include <string>

// Warnings for replaced UI classes that lack a member the host looks up by
// name. The member list is documented in docs/ui/script-contract.md.
namespace slrr {

class Jvm;

enum class UiMemberKind { Method, Field };

// Reports each (class, kind, member) once. Pure and testable.
class UiMemberWarnings {
 public:
  using Sink = std::function<void(const std::string&)>;
  // True when this is the first report for the triple (a message was emitted).
  bool report(const std::string& class_name, const std::string& member,
              UiMemberKind kind);
  void set_sink(Sink sink);  // empty restores the default (stderr)
  void reset();
  size_t count() const;

 private:
  mutable std::mutex mutex_;
  std::set<std::string> seen_;
  Sink sink_;
};

UiMemberWarnings& ui_member_warnings();
std::string ui_missing_member_message(const std::string& class_name,
                                      const std::string& member, UiMemberKind kind);

// True when class_name (or a superclass) declares the member. An unloadable
// class returns true: that failure is reported by the class loader, and a
// missing-member warning would only add noise. For methods, a host native
// registered under sig (when non-empty) also counts.
bool ui_class_declares(Jvm& jvm, const std::string& class_name,
                       const std::string& member, UiMemberKind kind,
                       const std::string& native_sig = {});

// Warns once per class/member when missing. Returns whether it is present.
bool ui_require_member(Jvm& jvm, const std::string& class_name,
                       const std::string& member, UiMemberKind kind,
                       const std::string& native_sig = {});
bool ui_require_fields(Jvm& jvm, const std::string& class_name,
                       std::initializer_list<const char*> fields);

}  // namespace slrr
