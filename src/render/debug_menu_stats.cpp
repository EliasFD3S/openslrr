#include "debug_menu_stats.hpp"

#include "slrr/debug_stats.hpp"
#include "slrr/host_clipboard.hpp"
#include "slrr/host_sfx.hpp"
#include "slrr/scene_instances.hpp"
#include "render_debug.hpp"

#include <bgfx/bgfx.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace slrr::debug_menu {
namespace {

using dbg::Kind;
using dbg::Row;

// The rows of this frame, looked up by path.
struct Snapshot {
  std::vector<Row> rows;
  std::map<std::string_view, const Row*> by_path;

  Snapshot() : rows(dbg::rows()) {
    for (const auto& row : rows) by_path.emplace(row.path, &row);
  }
  const Row* find(std::string_view path) const {
    const auto it = by_path.find(path);
    return it == by_path.end() ? nullptr : it->second;
  }
  // The number a row shows first: the average per frame, the last value or
  // the rate.
  double shown(std::string_view path) const {
    const Row* row = find(path);
    if (!row || !row->active) return 0;
    switch (row->kind) {
      case Kind::Time: return row->window.average;
      case Kind::Value: return row->window.last;
      case Kind::Count: return row->window.per_second;
    }
    return 0;
  }
};

ImVec4 time_colour(double ms) {
  if (ms >= 5) return {1.f, .35f, .3f, 1.f};
  if (ms >= 2) return {1.f, .7f, .25f, 1.f};
  if (ms >= .5) return {.95f, .95f, .6f, 1.f};
  return ImGui::GetStyleColorVec4(ImGuiCol_Text);
}

void sparkline(const Row& row) {
  if (row.history.size() < 2) return;
  ImGui::PushID(row.path.c_str());
  ImGui::PlotLines("##history", row.history.data(), int(row.history.size()), 0, nullptr, FLT_MAX,
                   FLT_MAX, ImVec2(-FLT_MIN, 16));
  ImGui::PopID();
}

// The value columns of a row (1 to 4).
void row_columns(const Row& row) {
  const auto& w = row.window;
  const char* unit = row.unit.c_str();
  ImGui::TableSetColumnIndex(1);
  if (!row.active) {
    ImGui::TextDisabled("idle");
    return;
  }
  switch (row.kind) {
    case Kind::Time:
      ImGui::TextColored(time_colour(w.average), "%.3f ms", w.average);
      ImGui::TableSetColumnIndex(2);
      ImGui::TextColored(time_colour(w.maximum), "%.2f", w.maximum);
      ImGui::TableSetColumnIndex(3);
      ImGui::Text("%.0f/s", w.calls_per_second);
      break;
    case Kind::Value:
      ImGui::Text("%.4g %s", w.last, unit);
      ImGui::TableSetColumnIndex(2);
      ImGui::Text("%.4g - %.4g", w.minimum, w.maximum);
      ImGui::TableSetColumnIndex(3);
      ImGui::Text("avg %.4g", w.average);
      break;
    case Kind::Count:
      ImGui::Text("%.4g/s", w.per_second);
      ImGui::TableSetColumnIndex(2);
      ImGui::Text("max %.0f", w.maximum);
      ImGui::TableSetColumnIndex(3);
      ImGui::Text("total %.0f", w.total);
      break;
  }
  ImGui::TableSetColumnIndex(4);
  sparkline(row);
}

struct Node {
  std::string name;
  const Row* row = nullptr;
  std::vector<Node> children;
};

void insert(Node& root, const Row& row, size_t skip) {
  Node* node = &root;
  std::string_view rest = std::string_view(row.path).substr(skip);
  while (!rest.empty()) {
    const size_t slash = rest.find('/');
    const std::string_view name = rest.substr(0, slash);
    auto it = std::find_if(node->children.begin(), node->children.end(),
                           [&](const Node& n) { return n.name == name; });
    if (it == node->children.end()) {
      node->children.push_back({std::string(name)});
      it = node->children.end() - 1;
    }
    node = &*it;
    rest = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash + 1);
  }
  node->row = &row;
}

// The sum of the Time rows right under a folder that has no row of its own.
double folder_time(const Node& node) {
  double sum = 0;
  for (const auto& child : node.children)
    if (child.row && child.row->kind == Kind::Time && child.row->active) sum += child.row->window.average;
  return sum;
}

void draw_node(const Node& node, int depth) {
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanFullWidth;
  if (depth < 2) flags |= ImGuiTreeNodeFlags_DefaultOpen;
  if (node.children.empty()) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
  const bool open = ImGui::TreeNodeEx(node.name.c_str(), flags);
  if (node.row && !node.row->help.empty() && ImGui::IsItemHovered())
    ImGui::SetTooltip("%s\n%s", node.row->path.c_str(), node.row->help.c_str());
  else if (node.row && ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", node.row->path.c_str());
  if (node.row) {
    row_columns(*node.row);
  } else if (const double sum = folder_time(node); sum > 0) {
    ImGui::TableSetColumnIndex(1);
    ImGui::TextColored(time_colour(sum), "%.3f ms", sum);
    ImGui::TableSetColumnIndex(3);
    ImGui::TextDisabled("sum");
  }
  if (open && !node.children.empty()) {
    for (const auto& child : node.children) draw_node(child, depth + 1);
    ImGui::TreePop();
  }
}

bool begin_stats_table(const char* id) {
  constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                    ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
  if (!ImGui::BeginTable(id, 5, flags, ImVec2(0, ImGui::GetContentRegionAvail().y))) return false;
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableSetupColumn("Stat", ImGuiTableColumnFlags_WidthStretch, 3.f);
  ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthFixed, 95.f);
  ImGui::TableSetupColumn("Worst / range", ImGuiTableColumnFlags_WidthFixed, 105.f);
  ImGui::TableSetupColumn("Rate", ImGuiTableColumnFlags_WidthFixed, 85.f);
  ImGui::TableSetupColumn("Last 60 s", ImGuiTableColumnFlags_WidthStretch, 1.5f);
  ImGui::TableHeadersRow();
  return true;
}

std::string& status_text() {
  static std::string text;
  return text;
}

}  // namespace

void draw_stats_tree(const char* id, const char* prefix) {
  static std::map<std::string, ImGuiTextFilter> filters;
  static bool show_idle = false;
  ImGui::PushID(id);
  auto& filter = filters[id];
  filter.Draw("Filter (a,-b)", 260);
  ImGui::SameLine();
  ImGui::Checkbox("Show idle", &show_idle);
  ImGui::SameLine();
  ImGui::TextDisabled("(?)");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Time: average ms per frame over the last second, the worst frame of that second, calls per second.\n"
        "Value: the last value, its range over the last second and its average.\n"
        "Count: events per second, the most in one frame, the total since the start or a reset.\n"
        "A folder without its own timer shows the sum of the timers right under it.\n"
        "The graph shows one point per second.");
  const Snapshot snapshot;
  const std::string_view root(prefix);
  const size_t skip = root.empty() ? 0 : root.size() + 1;
  if (begin_stats_table("stats")) {
    if (filter.IsActive()) {
      for (const auto& row : snapshot.rows) {
        if (!row.path.starts_with(root) || (!show_idle && !row.active)) continue;
        if (!filter.PassFilter(row.path.c_str())) continue;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(row.path.c_str() + std::min(skip, row.path.size()));
        if (!row.help.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", row.help.c_str());
        row_columns(row);
      }
    } else {
      Node tree;
      for (const auto& row : snapshot.rows) {
        if (!root.empty() && !(row.path.starts_with(root) && row.path.size() > root.size() &&
                               row.path[root.size()] == '/'))
          continue;
        if (!show_idle && !row.active) continue;
        insert(tree, row, skip);
      }
      for (const auto& child : tree.children) draw_node(child, 0);
      if (tree.children.empty()) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextDisabled("Nothing measured yet here.");
      }
    }
    ImGui::EndTable();
  }
  ImGui::PopID();
}

void draw_overview(const std::function<std::string()>& report,
                   const std::function<std::string(const std::string&)>& save) {
  const auto frames = dbg::frames();
  const Snapshot s;
  if (ImGui::Button("Copy full report")) {
    host_clipboard_set_text(report());
    status_text() = "Report copied to the clipboard.";
  }
  ImGui::SameLine();
  if (ImGui::Button("Save full report")) status_text() = "Saved: " + save(report());
  ImGui::SameLine();
  if (ImGui::Button("Reset stats")) {
    dbg::reset();
    status_text() = "Stats reset.";
  }
  if (!status_text().empty()) {
    ImGui::SameLine();
    ImGui::TextDisabled("%s", status_text().c_str());
  }
  ImGui::Separator();

  // Frame times.
  const double frame_ms = frames.fps > 0 ? 1000. / frames.fps : frames.average;
  ImGui::TextColored(time_colour(frame_ms > 16.7 ? 5 : 0), "%.1f FPS", frames.fps);
  ImGui::SameLine();
  ImGui::Text("| last %zu frames: avg %.2f ms | median %.2f | p99 %.2f | worst %.2f", frames.ms.size(),
              frames.average, frames.p50, frames.p99, frames.worst);
  if (frames.ms.size() > 1) {
    const float top = float(std::max(40., std::min(frames.worst * 1.1, 120.)));
    ImGui::PlotLines("##frames", frames.ms.data(), int(frames.ms.size()), 0, "frame ms (last 10 s)", 0.f,
                     top, ImVec2(-FLT_MIN, 90));
    const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    auto* draw = ImGui::GetWindowDrawList();
    for (const auto& [ms, label, colour] : {std::tuple{16.67f, "60", IM_COL32(90, 200, 90, 160)},
                                            std::tuple{33.33f, "30", IM_COL32(230, 160, 60, 160)}}) {
      if (ms > top) continue;
      const float y = max.y - (max.y - min.y) * ms / top;
      draw->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), colour);
      draw->AddText(ImVec2(min.x + 2, y - 13), colour, label);
    }
  }

  // CPU or GPU.
  double gpu = 0, render_cpu = 0;
  unsigned draws = 0;
  if (const auto* stats = render_frame_stats().get()) {
    const auto ms = [](int64_t ticks, int64_t frequency) { return frequency > 0 ? ticks * 1000. / frequency : 0.; };
    gpu = ms(stats->gpuTimeEnd - stats->gpuTimeBegin, stats->gpuTimerFreq);
    render_cpu = ms(stats->cpuTimeEnd - stats->cpuTimeBegin, stats->cpuTimerFreq);
    draws = stats->numDraw;
  }
  // The submission thread presents; the main thread waits for it (#676).
  const double present = s.shown("CPU/Submission thread/Present wait");
  const double submission = s.shown("CPU/Submission thread");
  const double submission_wait = s.shown("CPU/Main thread/Render flush/Wait for submission");
  const double catch_up = s.shown("Physics/Sync/Catch-up wait");
  const char* bound = "CPU bound: the main thread";
  if (gpu > frame_ms * .85 || (present > 2 && submission_wait > 1))
    bound = "GPU or VSync bound: the main thread waits for the submission, which waits on present";
  else if (submission_wait > 1) bound = "Submission bound: the main thread waits for the submission thread";
  else if (catch_up > 1) bound = "Physics bound: the main thread waits for the physics thread";
  ImGui::Text("GPU %.2f ms | render thread %.2f ms | %u draws | present wait %.2f ms", gpu, render_cpu, draws,
              present);
  ImGui::Text("Submission thread %.2f ms, beside the next game update: work %.2f | present wait %.2f ms",
              submission, std::max(0., submission - present), present);
  ImGui::Text("Main thread wait for the submission %.2f ms", submission_wait);
  ImGui::TextColored(ImVec4(.6f, .85f, 1.f, 1.f), "%s", bound);

  // Main thread split. Render flush is shown as its work and its wait for
  // the previous frame's submission (#742): the wait is the GPU, VSync or
  // the submission thread showing through, not main-thread work.
  if (ImGui::CollapsingHeader("Main thread, per frame", ImGuiTreeNodeFlags_DefaultOpen)) {
    constexpr std::string_view kMain = "CPU/Main thread/";
    constexpr std::string_view kFlush = "Render flush";
    struct Part {
      std::string name;
      double ms = 0, worst = 0;
      bool wait = false;
    };
    double measured = 0;
    std::vector<Part> parts;
    const Row* flush_wait = s.find("CPU/Main thread/Render flush/Wait for submission");
    for (const auto& row : s.rows)
      if (row.active && row.kind == Kind::Time && row.path.starts_with(kMain) &&
          row.path.find('/', kMain.size()) == std::string::npos) {
        measured += row.window.average;
        const std::string name = row.path.substr(kMain.size());
        if (name == kFlush && flush_wait && flush_wait->active) {
          const double wait = std::min(flush_wait->window.average, row.window.average);
          parts.push_back({name + ": collection and submission start", row.window.average - wait, -1});
          parts.push_back({name + ": wait for the previous frame (GPU, VSync, submission)", wait,
                           flush_wait->window.maximum, true});
        } else {
          parts.push_back({name, row.window.average, row.window.maximum});
        }
      }
    std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.ms > b.ms; });
    const auto bar = [&](const std::string& name, double ms, double worst, bool wait) {
      char label[200];
      if (worst >= 0)
        std::snprintf(label, sizeof label, "%s  %.2f ms (worst %.2f)", name.c_str(), ms, worst);
      else
        std::snprintf(label, sizeof label, "%s  %.2f ms", name.c_str(), ms);
      ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                            wait ? ImVec4(.45f, .5f, .6f, 1.f) : time_colour(ms));
      ImGui::ProgressBar(frame_ms > 0 ? float(std::clamp(ms / frame_ms, 0., 1.)) : 0.f, ImVec2(-FLT_MIN, 0),
                         label);
      ImGui::PopStyleColor();
    };
    for (const Part& part : parts) bar(part.name, part.ms, part.worst, part.wait);
    bar("Other (not measured: input, sections, sleep)", std::max(0., frame_ms - measured), 0, false);
    if (parts.empty()) ImGui::TextDisabled("Profiler zones appear once the menu has been open for a second.");
    else ImGui::TextDisabled("Grey bars are waits, not work.");
  }

  if (ImGui::CollapsingHeader("Subsystems", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Text("Physics: %.0f Hz | thread %.2f ms/frame, load %.0f %% | %.0f steps/s | dropped %.1f ms/s",
                s.shown("Physics/Clock/Solver rate"), s.shown("CPU/Threads/Physics thread (beside the host)"),
                s.shown("Physics/Clock/Thread load"), s.shown("Physics/Clock/Steps per second"),
                s.shown("Physics/Clock/Time dropped"));
    ImGui::Text("  cars %.0f in batch: %.0f stepped, %.0f kinematic, %.0f coarse | slowest car %.3f ms | %.0f threads",
                s.shown("Physics/Cars/In batch"), s.shown("Physics/Cars/Active (solver)"),
                s.shown("Physics/Cars/Kinematic (lane traffic)"), s.shown("Physics/Cars/Coarse rate (125 or 60 Hz)"),
                s.shown("Physics/Thread/Slowest car step"), s.shown("Physics/Thread/Step team threads"));
    ImGui::Text("  host sync: catch-up %.2f | join %.2f | commit %.2f | effects %.2f | prepare %.2f ms",
                catch_up, s.shown("Physics/Sync/Join"), s.shown("Physics/Sync/Commit batch"),
                s.shown("Physics/Sync/Engine audio, skids, tyres") +
                    s.shown("Physics/Sync/Feedback, flaps, poses, particles"),
                s.shown("Physics/Sync/Prepare batch"));
    ImGui::Text("Traffic: streamed %.0f/%.0f | racers %.0f/%.0f | police %.0f/%.0f | pooled %.0f | tick %.2f ms",
                s.shown("Traffic/Population/Streamed cars"), s.shown("Traffic/Population/Streamed cap"),
                s.shown("Traffic/Population/Racers"), s.shown("Traffic/Population/Racer cap"),
                s.shown("Traffic/Population/Police"), s.shown("Traffic/Population/Police cap"),
                s.shown("Traffic/Population/Pooled"), s.shown("Traffic/Tick"));
    ImGui::Text("Scripts: %.2f ms | GC %.2f ms, %.2f runs/s, heap %.0f objects",
                s.shown("CPU/Main thread/Scripts"), s.shown("CPU/Main thread/GC"),
                s.shown("Scripts/GC/Collections"), s.shown("Scripts/GC/Heap after collection"));
    const auto audio = host_sfx_stats();
    ImGui::Text("Audio: %u SFX voices, %llu coalesced | collision mesh rebuilds %llu", audio.active,
                static_cast<unsigned long long>(audio.coalesced),
                static_cast<unsigned long long>(scene_instances_floor_builds()));
  }

  char title[64];
  std::snprintf(title, sizeof title, "Spikes (%zu)###spikes", frames.spikes.size());
  if (ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::TextDisabled("Frames %.1fx over the median and 4 ms over it, with their largest timers.",
                        dbg::kSpikeFactor);
    for (const auto& spike : frames.spikes) {
      std::string line;
      char part[200];
      for (size_t i = 0; i < spike.causes.size() && i < 5; ++i) {
        std::snprintf(part, sizeof part, "%s%s %.2f", i ? " | " : "", spike.causes[i].first.c_str(),
                      spike.causes[i].second);
        line += part;
      }
      ImGui::TextColored(time_colour(5), "%6.1f ms", spike.ms);
      ImGui::SameLine();
      ImGui::TextWrapped("%s", line.c_str());
    }
  }
}

std::string stats_report() { return dbg::report_text(); }

}  // namespace slrr::debug_menu
