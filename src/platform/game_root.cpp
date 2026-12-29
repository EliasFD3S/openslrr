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

std::string find_game_root(const char* explicit_path, const char* exe_path,
                           const char* application_dir) {
  if (explicit_path && explicit_path[0]) {
    return probe(explicit_path) ? absolute_root(explicit_path) : std::string{};
  }

  std::vector<fs::path> bases{fs::path{}};
  for (const char* path : {exe_path, application_dir}) {
    if (!path || !fs::path(path).has_parent_path()) continue;
    std::error_code ec;
    const auto dir = fs::absolute(fs::path(path), ec).parent_path();
    if (!ec && !dir.empty() && dir != bases.back()) bases.push_back(dir);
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
