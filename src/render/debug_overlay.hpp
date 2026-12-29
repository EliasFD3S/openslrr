#pragma once

#include "slrr/part_runtime.hpp"

#include <atomic>
#include <functional>
#include <span>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
union SDL_Event;
#endif

namespace slrr {
class SectionMachine;

class DebugOverlay {
 public:
  struct RenderOptions {
    bool map_shadows = true;
    // Cube faces captured per frame; a cubemap is published when its six
    // faces are done. 4 refreshes it every 1.5 frames (#644).
    int reflection_faces = 4;
    bool vsync = true;
    bool shadows = true;
    bool sun_flare = true;
    bool game_osd = true;
  };
  void set_context(Jvm& jvm, const SectionMachine& sections);
  bool visible() const { return open_; }
  // The in-game telemetry overlay (#557), turned on in the Vehicle tab; it
  // stays on screen with the debug window closed.
  bool telemetry() const { return telemetry_; }
  // Whether the overlay draws anything this frame (debug window or telemetry).
  bool active() const { return open_ || telemetry_; }
  void set_visible(bool open) { open_ = open; }
  const RenderOptions& render_options() const { return render_options_; }
  RenderOptions& render_options() { return render_options_; }
  // A frame is split like the renderer's (#676). `build` runs in the
  // collection: it makes the ImGui widgets, which read and edit the game,
  // and reads only published render stats (render_debug_stats,
  // render_frame_stats). `render` runs in the submission, on frames whose
  // collection found the overlay active: it creates ImGui's bgfx resources
  // the first time and hands ImGui's draw data to bgfx. `vehicles` lists the cars the Vehicle tab can pick; it walks
  // every scene instance, so it is called only while that tab is shown
  // (#638).
  void build(int mouse_x, int mouse_y, uint16_t width, uint16_t height,
             const std::function<std::vector<Object*>()>& vehicles);
  void render();
  void shutdown();
  bool captures_mouse() const;
#ifdef _WIN32
  bool handle_message(HWND hwnd, UINT message, WPARAM key, LPARAM detail,
                      bool game_dragging);
#else
  bool handle_event(const SDL_Event& event, int x, int y, bool game_dragging);
#endif

 private:
  void draw_vehicle_tab(std::span<Object* const> vehicles);
  void draw_telemetry(uint16_t width, uint16_t height);
  bool open_ = false;
  bool telemetry_ = false;
  // Set by the submission thread, read by the window procedure (#676).
  std::atomic<bool> initialized_{false};
  bool built_ = false;  // build began an ImGui frame that render ends
  bool shortcut_down_ = false;
  bool freeze_vehicle_ = false;
  bool have_vehicle_ = false;
  bool edit_fields_ = false;
  int32_t selected_vehicle_ = 0;
  uint8_t mouse_buttons_ = 0;
  Jvm* jvm_ = nullptr;
  const SectionMachine* sections_ = nullptr;
  RenderOptions render_options_;
  PartPhysicsState vehicle_;
};

}  // namespace slrr
