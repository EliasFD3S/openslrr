#include "slrr/game_path.hpp"
#include "slrr/game_root.hpp"

#include <cstdio>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace slrr {
namespace {

bool probe(const fs::path& root) {
  const fs::path marker = root / "system" / "Scripts" / "lang" / "System.class";
  std::error_code ec;
  return fs::is_regular_file(game_path(marker), ec);
}

std::string absolute_root(const fs::path& path) {
  std::error_code ec;
  const fs::path absolute = fs::absolute(game_path(path), ec);
  return ec ? std::string{} : absolute.lexically_normal().make_preferred().string();
}

}  // namespace

bool game_root_looks_valid(const std::string& root) {
  if (root.empty()) return false;
  return probe(fs::path(root));
}

std::string find_game_root(const char* explicit_path, const char* exe_path) {
  if (explicit_path && explicit_path[0]) {
    return probe(explicit_path) ? absolute_root(explicit_path) : std::string{};
  }

  // Relative candidates are tried from the working directory first, then
  // from the executable's folder, so a shortcut whose "Start in" folder is
  // elsewhere still finds the game next to the build.
  std::vector<fs::path> bases{fs::path{}};
  if (exe_path && exe_path[0]) {
    std::error_code ec;
    const fs::path exe_dir = fs::absolute(fs::path(exe_path), ec).parent_path();
    if (!ec && !exe_dir.empty()) bases.push_back(exe_dir);
  }

  static const char* kCandidates[] = {
      ".",
      "data/game",
      "game",
      "../game",
      "../../game",
      "Street Legal Racing - Redline",
      "../Street Legal Racing - Redline",
  };

  for (const fs::path& base : bases) {
    for (const char* c : kCandidates) {
      const fs::path candidate = base.empty() ? fs::path(c) : base / c;
      if (probe(candidate)) return absolute_root(candidate);
    }
  }
  return {};
}

}  // namespace slrr
