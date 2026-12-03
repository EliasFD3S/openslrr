#pragma once

// Debug menu panels built on the debug stats registry (#632): the overview,
// the stat trees (CPU, Physics, Traffic, Scripts, all stats) and the full
// report. debug_overlay.cpp owns the window and the other tabs.

#include <functional>
#include <string>

namespace slrr::debug_menu {

// Frame times, the frame graph, CPU or GPU bound, the main thread split,
// headline numbers of each subsystem and the spike log. `report` builds the
// full text report for the Copy and Save buttons; `save` writes it and
// returns the path or an error.
void draw_overview(const std::function<std::string()>& report,
                   const std::function<std::string(const std::string&)>& save);

// The stats under `prefix` ("" for all) as a tree with sparklines, with a
// filter box. `id` keeps each tab's filter apart.
void draw_stats_tree(const char* id, const char* prefix);

// The stats report: frame summary, spikes and every active stat.
std::string stats_report();

}  // namespace slrr::debug_menu
