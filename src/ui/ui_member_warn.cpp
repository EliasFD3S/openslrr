#include "ui_contract.hpp"

#include <cstdio>

namespace slrr {

std::string ui_missing_member_message(const std::string& class_name,
                                      const std::string& member, UiMemberKind kind) {
  return "[ui] warning: UI class " + class_name + " has no " +
         (kind == UiMemberKind::Method ? "method " : "field ") + member +
         "; the host looks it up by name (see docs/ui/script-contract.md)";
}

bool UiMemberWarnings::report(const std::string& class_name, const std::string& member,
                              UiMemberKind kind) {
  const std::string message = ui_missing_member_message(class_name, member, kind);
  Sink sink;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!seen_.insert(message).second) return false;
    sink = sink_;
  }
  if (sink) sink(message);
  else std::fprintf(stderr, "%s\n", message.c_str());
  return true;
}

void UiMemberWarnings::set_sink(Sink sink) {
  std::lock_guard<std::mutex> lock(mutex_);
  sink_ = std::move(sink);
}

void UiMemberWarnings::reset() {
  std::lock_guard<std::mutex> lock(mutex_);
  seen_.clear();
}

size_t UiMemberWarnings::count() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return seen_.size();
}

UiMemberWarnings& ui_member_warnings() {
  static UiMemberWarnings warnings;
  return warnings;
}

}  // namespace slrr
