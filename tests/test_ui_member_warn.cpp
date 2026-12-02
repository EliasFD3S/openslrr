#include "../src/ui/ui_contract.hpp"
#include "standalone_test.hpp"

#include <vector>

using namespace slrr;

SLRR_TEST(warns_once_per_class_and_member) {
  UiMemberWarnings w;
  std::vector<std::string> log;
  w.set_sink([&](const std::string& m) { log.push_back(m); });
  SLRR_REQUIRE(w.report("java.game.CarSelect", "TakeButton", UiMemberKind::Field));
  SLRR_REQUIRE(!w.report("java.game.CarSelect", "TakeButton", UiMemberKind::Field));
  SLRR_REQUIRE(!w.report("java.game.CarSelect", "TakeButton", UiMemberKind::Field));
  SLRR_REQUIRE(log.size() == 1);
  SLRR_REQUIRE(log[0].find("java.game.CarSelect") != std::string::npos);
  SLRR_REQUIRE(log[0].find("TakeButton") != std::string::npos);
  SLRR_REQUIRE(log[0].find("field") != std::string::npos);
}
SLRR_TEST(distinct_members_classes_and_kinds_each_warn) {
  UiMemberWarnings w;
  int n = 0;
  w.set_sink([&](const std::string&) { ++n; });
  w.report("A", "m", UiMemberKind::Method);
  w.report("A", "m", UiMemberKind::Field);
  w.report("A", "n", UiMemberKind::Method);
  w.report("B", "m", UiMemberKind::Method);
  SLRR_REQUIRE(n == 4 && w.count() == 4);
}
SLRR_TEST(reset_allows_warning_again) {
  UiMemberWarnings w;
  int n = 0;
  w.set_sink([&](const std::string&) { ++n; });
  w.report("A", "m", UiMemberKind::Method);
  w.reset();
  SLRR_REQUIRE(w.report("A", "m", UiMemberKind::Method) && n == 2);
}
SLRR_TEST(message_names_method) {
  const auto m = ui_missing_member_message("java.game.Mechanic", "run", UiMemberKind::Method);
  SLRR_REQUIRE(m.find("method run") != std::string::npos);
}

int main() {
  const slrr::standalone::Test tests[] = {
      warns_once_per_class_and_member, distinct_members_classes_and_kinds_each_warn,
      reset_allows_warning_again, message_names_method};
  return slrr::standalone::run("ui_member_warn", tests);
}
