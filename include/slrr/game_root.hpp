#pragma once

#include <string>

namespace slrr {

// Locate an SLRR install (system/Scripts/lang/System.class present).
// An explicit path overrides discovery. Otherwise try the working directory,
// the launcher path (which may be a symlink) and the application directory
// with its trailing separator as supplied by SDL_GetBasePath().
std::string find_game_root(const char* explicit_path = nullptr,
                           const char* exe_path = nullptr,
                           const char* application_dir = nullptr);

bool game_root_looks_valid(const std::string& root);

}  // namespace slrr
