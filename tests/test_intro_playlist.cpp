#include "slrr/intro_playlist.hpp"
#include "standalone_test.hpp"

using namespace slrr;

SLRR_TEST(skips_blank_lines_and_comments) {
  const auto p = parse_intro_playlist("# c\n\n; c\n// c\n  \t\nA.avi\n");
  SLRR_REQUIRE(p.entries.size() == 1 && p.entries[0] == "A.avi");
  SLRR_REQUIRE(p.rejected_lines == 0);
}
SLRR_TEST(empty_and_comment_only_means_no_entries) {
  SLRR_REQUIRE(parse_intro_playlist("").entries.empty());
  SLRR_REQUIRE(parse_intro_playlist("\r\n\r\n# nothing\n").entries.empty());
}
SLRR_TEST(order_crlf_bom_and_trim_preserved) {
  const auto p = parse_intro_playlist("\xEF\xBB\xBF  B.avi  \r\nA.avi\r\nB.avi");
  SLRR_REQUIRE(p.entries.size() == 3);
  SLRR_REQUIRE(p.entries[0] == "B.avi" && p.entries[1] == "A.avi" && p.entries[2] == "B.avi");
}
SLRR_TEST(separators_normalized_and_subfolders_allowed) {
  const auto p = parse_intro_playlist("mod/intro one.mp4\nsub\\x.avi\n");
  SLRR_REQUIRE(p.entries.size() == 2);
  SLRR_REQUIRE(p.entries[0] == "mod\\intro one.mp4");
  SLRR_REQUIRE(p.entries[1] == "sub\\x.avi");
}
SLRR_TEST(unsafe_paths_rejected) {
  const auto p = parse_intro_playlist("..\\x.avi\na/../b.avi\n/abs.avi\n\\abs.avi\nC:\\x.avi\ndir/\nok.avi");
  SLRR_REQUIRE(p.entries.size() == 1 && p.entries[0] == "ok.avi");
  SLRR_REQUIRE(p.rejected_lines == 6);
}
SLRR_TEST(stock_paths_and_game_path) {
  SLRR_REQUIRE(stock_intro_paths().size() == 3);
  SLRR_REQUIRE(stock_intro_paths()[0] == "Data\\FMV\\Activision.avi");
  SLRR_REQUIRE(intro_entry_game_path("A.avi") == "Data\\FMV\\A.avi");
}

int main() {
  const slrr::standalone::Test tests[] = {
      skips_blank_lines_and_comments, empty_and_comment_only_means_no_entries,
      order_crlf_bom_and_trim_preserved, separators_normalized_and_subfolders_allowed,
      unsafe_paths_rejected, stock_paths_and_game_path};
  return slrr::standalone::run("intro_playlist", tests);
}
