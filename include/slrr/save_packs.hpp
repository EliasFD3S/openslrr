#pragma once

// Packs a loaded career refers to that the game root lacks (#534).
//
// A save stores each resource as a pack path plus a pack-local id. When that
// pack file is absent, the resource still loads: the pack path is registered
// as an empty pack (RpkIndex::open_lib), so the script receives an unresolved,
// non-null id, and saving it writes the original path and id back. The list
// below tells the player and the launcher which packs are missing.

#include <string>
#include <vector>

namespace slrr {

// Game-relative pack paths (backslash separators), in first-seen order, that
// resources read from save files under save/ refer to while the pack file is
// absent. The first resource read from a career main file (GameLogic.load)
// clears the list, so it covers the career being loaded and the car files read
// after it. Script view: java.io.CareerPacks.missingCount() / missing(i).
std::vector<std::string> save_missing_packs();
void save_missing_packs_clear();

}  // namespace slrr
