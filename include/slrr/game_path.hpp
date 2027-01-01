#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace slrr {

// Windows game paths can mix slash styles and disagree with on-disk case.
// Resolve existing components, leaving new names alone. This is a spelling
// conversion, not an access check: script paths must still pass under_game.
std::filesystem::path game_path(std::filesystem::path path);
std::string game_lower(std::string_view text);

// Write a unique sibling, flush and close it before replacing the destination.
// A failed write leaves the previous file intact. error is a native OS code.
bool write_file_atomic(const std::filesystem::path& destination,
                       const std::vector<uint8_t>& bytes, unsigned long& error);

}  // namespace slrr
