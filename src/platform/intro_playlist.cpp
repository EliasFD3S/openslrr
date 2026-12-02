#include "slrr/intro_playlist.hpp"

#include <cstddef>

namespace slrr {
namespace {

bool is_space(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

std::string_view trim(std::string_view s) {
  while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
  while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
  return s;
}

bool is_comment(std::string_view s) {
  return s[0] == '#' || s[0] == ';' || (s.size() >= 2 && s[0] == '/' && s[1] == '/');
}

// Returns false for paths that are absolute or contain a ".." segment.
bool normalize(std::string_view s, std::string &out) {
  out.clear();
  if (s.front() == '\\' || s.front() == '/') return false;
  if (s.size() >= 2 && s[1] == ':') return false;
  size_t seg = 0;
  for (size_t i = 0; i <= s.size(); ++i) {
    const bool end = i == s.size();
    const char c = end ? '\0' : s[i];
    if (end || c == '/' || c == '\\') {
      const std::string_view part = s.substr(seg, i - seg);
      if (part == "..") return false;
      seg = i + 1;
      if (!end) out += '\\';
    } else {
      out += c;
    }
  }
  return true;
}

} // namespace

IntroPlaylist parse_intro_playlist(std::string_view text) {
  IntroPlaylist result;
  if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
      static_cast<unsigned char>(text[1]) == 0xBB &&
      static_cast<unsigned char>(text[2]) == 0xBF)
    text.remove_prefix(3);
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t nl = text.find('\n', pos);
    if (nl == std::string_view::npos) nl = text.size();
    const std::string_view line = trim(text.substr(pos, nl - pos));
    pos = nl + 1;
    if (line.empty() || is_comment(line)) continue;
    std::string norm;
    if (normalize(line, norm) && !norm.empty() && norm.back() != '\\')
      result.entries.push_back(std::move(norm));
    else
      ++result.rejected_lines;
  }
  return result;
}

const std::vector<std::string> &stock_intro_paths() {
  static const std::vector<std::string> kStock = {
      "Data\\FMV\\Activision.avi",
      "Data\\FMV\\Invictus.avi",
      "Data\\FMV\\StreetLegal.avi",
  };
  return kStock;
}

std::string intro_entry_game_path(const std::string &entry) {
  return "Data\\FMV\\" + entry;
}

} // namespace slrr
