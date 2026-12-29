#pragma once

struct SDL_Window;

namespace slrr {
struct VideoMode;

// SDL video, window creation and events belong to the main thread. The bgfx
// submission thread only reads the native handles captured here, including on
// swap-chain reset. Tear down the device before destroying these handles.
class DesktopWindow {
 public:
  DesktopWindow() = default;
  ~DesktopWindow() { close(); }
  DesktopWindow(const DesktopWindow&) = delete;
  DesktopWindow& operator=(const DesktopWindow&) = delete;

  bool open(int width, int height, const char* title);
  void close();
  void apply_mode(const VideoMode& mode);
  bool pixel_size(int& width, int& height) const;
  SDL_Window* window() const { return window_; }
  void* native() const { return native_; }
  void* display() const { return display_; }
  bool wayland() const { return wayland_; }

 private:
  SDL_Window* window_ = nullptr;
  void* native_ = nullptr;
  void* display_ = nullptr;
  void* metal_view_ = nullptr;
  bool wayland_ = false;
  bool video_ = false;
};

}  // namespace slrr
