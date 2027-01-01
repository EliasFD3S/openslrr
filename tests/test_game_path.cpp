#include "standalone_test.hpp"
#include "slrr/game_path.hpp"
#include "slrr/game_root.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;
using namespace slrr;

namespace {
struct Root {
  fs::path dir = fs::temp_directory_path() /
                 ("OpenSLRR paths " + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  Root() { SLRR_REQUIRE(fs::create_directory(dir)); }
  ~Root() { std::error_code ec; fs::remove_all(dir, ec); }
};

void game_data_on_disk() {
  Root root;
  fs::create_directories(root.dir / "SYSTEM/scripts/LANG");
  SLRR_REQUIRE(!game_root_looks_valid(root.dir.string()));
  const auto file = root.dir / "SYSTEM/scripts/LANG/syStem.CLASS";
  std::ofstream(file) << "marker";
  SLRR_REQUIRE(game_root_looks_valid(root.dir.string()));
  SLRR_REQUIRE(fs::equivalent(game_path(root.dir / R"(system\Scripts/lang\System.class)"), file));
  fs::create_directories(root.dir / "Save/Player");
  const auto new_file = game_path(root.dir / R"(save\player\New File)");
  SLRR_REQUIRE(new_file.filename() == "New File");
  SLRR_REQUIRE(fs::equivalent(new_file.parent_path(), root.dir / "Save/Player"));
  SLRR_REQUIRE(game_path({}).empty());
  // Root discovery must return a path usable even by unmodified file APIs.
  const auto supplied = root.dir.parent_path() / game_lower(root.dir.filename().string());
  const auto found = find_game_root(supplied.string().c_str(), nullptr);
  SLRR_REQUIRE(!found.empty() && fs::is_directory(found) && fs::equivalent(found, root.dir));
}

void directory_edits_with_same_timestamp() {
  Root root;
  std::ofstream(root.dir / "Other.class") << "existing";
  if (fs::exists(root.dir / "other.class")) return;  // Case-insensitive volume.

  // Keep mtime fixed across edits without depending on filesystem clock resolution.
  fs::last_write_time(root.dir, fs::last_write_time(root.dir) - std::chrono::hours(24));
  const auto stamp = fs::last_write_time(root.dir);
  const auto requested = root.dir / "System.class";
  SLRR_REQUIRE(game_path(requested) == requested);
  const auto created = root.dir / "syStem.CLASS";
  std::ofstream(created) << "marker";
  fs::last_write_time(root.dir, stamp);
  SLRR_REQUIRE(game_path(requested) == created);

  const auto renamed = root.dir / "SYSTEM.Class";
  // A second spelling can become the preferred match even when the first
  // spelling still exists. An exact request always takes precedence.
  std::ofstream(renamed) << "another";
  fs::last_write_time(root.dir, stamp);
  SLRR_REQUIRE(game_path(requested) == renamed);
  SLRR_REQUIRE(game_path(created) == created);
  SLRR_REQUIRE(fs::remove(renamed));
  fs::rename(created, renamed);
  fs::last_write_time(root.dir, stamp);
  SLRR_REQUIRE(game_path(requested) == renamed);
  SLRR_REQUIRE(fs::remove(renamed));
  fs::last_write_time(root.dir, stamp);
  SLRR_REQUIRE(game_path(requested) == requested);
}

void publish_or_keep_previous_file() {
  Root root;
  const auto target = root.dir / "sub folder" / "data";
  unsigned long error = 0;
  SLRR_REQUIRE(write_file_atomic(target, {1, 2, 3}, error) && !error);
  SLRR_REQUIRE(write_file_atomic(target, {4, 0, 5, 6}, error) && !error);
  std::ifstream in(target, std::ios::binary);
  const std::string bytes{std::istreambuf_iterator<char>(in), {}};
  SLRR_REQUIRE(bytes == std::string("\x04\x00\x05\x06", 4));
  in.close();
  SLRR_REQUIRE(!write_file_atomic(target.parent_path(), {7}, error) && error);
  SLRR_REQUIRE(fs::is_regular_file(target));
  SLRR_REQUIRE(std::distance(fs::directory_iterator(root.dir), fs::directory_iterator{}) == 1);
  SLRR_REQUIRE(write_file_atomic(target, {}, error) && !error && !fs::file_size(target));
}
}

int main() {
  const standalone::Test tests[] = {
      game_data_on_disk, directory_edits_with_same_timestamp, publish_or_keep_previous_file};
  return standalone::run("game_path", tests);
}
