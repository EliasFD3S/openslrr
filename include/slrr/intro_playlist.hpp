#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace slrr {

// Boot-intro playlist (Data\FMV\intros.txt under the game root).
// One movie per line, relative to Data\FMV. Blank lines and lines starting
// with '#', ';' or '//' are ignored; a UTF-8 BOM and CRLF are accepted.
// Absolute paths, drive letters and ".." segments are rejected (counted in
// rejected_lines) so a playlist cannot point outside the game folder.
struct IntroPlaylist {
  std::vector<std::string> entries; // normalized with '\\' separators
  int rejected_lines = 0;
};

IntroPlaylist parse_intro_playlist(std::string_view text);

// The three stock intros, as paths relative to the game root.
const std::vector<std::string>& stock_intro_paths();

// Playlist entry -> path relative to the game root (prefixes "Data\\FMV\\").
std::string intro_entry_game_path(const std::string& entry);

} // namespace slrr
