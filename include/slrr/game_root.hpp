#pragma once

#include <string>

namespace slrr {

// Locate an SLRR install (system/Scripts/lang/System.class present).
// Candidates: explicit path, then cwd, data/game, ./game, ../game, ../../game
// and the common Steam layout, tried from the working directory and then from
// the folder of exe_path (argv[0]).
std::string find_game_root(const char* explicit_path = nullptr,
                           const char* exe_path = nullptr);

bool game_root_looks_valid(const std::string& root);

}  // namespace slrr
