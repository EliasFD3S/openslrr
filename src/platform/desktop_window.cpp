#include "desktop_window.hpp"

#include "slrr/host_cursor.hpp"
#include "slrr/host_game_options.hpp"

#include <SDL3/SDL.h>
#ifdef __APPLE__
#include <SDL3/SDL_metal.h>
#endif
#include <cstdint>
#include <cstdio>

namespace slrr {

bool DesktopWindow::open(int width, int height, const char* title) {
  close();
  auto fail = [&](const char* operation) {
    std::fprintf(stderr, "[display] %s: %s\n", operation, SDL_GetError());
    close();
    return false;
  };
  video_ = SDL_InitSubSystem(SDL_INIT_VIDEO);
  if (!video_) return fail("SDL video initialization failed");
  SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE;
#ifdef __APPLE__
  flags |= SDL_WINDOW_METAL;
#else
  flags |= SDL_WINDOW_VULKAN;
#endif
  window_ = SDL_CreateWindow(title ? title : "OpenSLRR", width, height, flags);
  if (!window_) return fail("cannot create window");
#ifdef __APPLE__
  // Pass the layer directly. bgfx starts on another thread, where creating
  // an NSView or changing the window's content view is not allowed.
  // Only bgfx can resize the drawable together with its depth and MSAA
  // targets. SDL's pixel-size event can arrive in the middle of a frame.
  if (!SDL_SetHintWithPriority(SDL_HINT_VIDEO_METAL_AUTO_RESIZE_DRAWABLE, "0", SDL_HINT_OVERRIDE))
    return fail("cannot disable SDL's automatic Metal drawable resize");
  metal_view_ = SDL_Metal_CreateView(window_);
  if (!metal_view_) return fail("cannot create Metal view");
  native_ = SDL_Metal_GetLayer(metal_view_);
  if (!native_) return fail("cannot obtain CAMetalLayer");
#else
  const auto properties = SDL_GetWindowProperties(window_);
  display_ = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
  wayland_ = display_ != nullptr;
  if (wayland_) {
    // The compositor must configure the surface before the first present.
    if (!SDL_ShowWindow(window_)) return fail("cannot map Wayland surface");
    native_ = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
  } else {
    display_ = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    const auto xid = SDL_GetNumberProperty(properties, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    native_ = reinterpret_cast<void*>(static_cast<uintptr_t>(xid));
  }
  if (!native_ || !display_) {
    SDL_SetError("expected an X11 or Wayland window, got %s", SDL_GetCurrentVideoDriver());
    return fail("cannot obtain Vulkan surface handles");
  }
#endif
  host_cursor_attach(window_);
  return true;
}

void DesktopWindow::close() {
  if (!video_) return;
  if (window_) {
    SDL_StopTextInput(window_);
    host_cursor_shutdown();
#ifdef __APPLE__
    if (metal_view_) SDL_Metal_DestroyView(metal_view_);
#endif
    SDL_DestroyWindow(window_);
  }
  window_ = nullptr;
  native_ = display_ = metal_view_ = nullptr;
  SDL_QuitSubSystem(SDL_INIT_VIDEO);
  video_ = wayland_ = false;
}

bool DesktopWindow::pixel_size(int& width, int& height) const {
  int w, h;
  if (!window_ || !SDL_GetWindowSizeInPixels(window_, &w, &h) || w <= 0 || h <= 0) return false;
  width = w;
  height = h;
  return true;
}

void DesktopWindow::apply_mode(const VideoMode& mode) {
  if (!window_ || mode.width <= 0 || mode.height <= 0) return;
  const auto* screen = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(window_));
  const bool full = screen && mode.width == screen->w && mode.height == screen->h;
  // The list exposed to scripts uses SDL display coordinates as well.
  // Wait for fullscreen transitions before applying a following windowed size.
  bool fullscreen = SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN;
  if (full != fullscreen) {
    if (SDL_SetWindowFullscreen(window_, full)) SDL_SyncWindow(window_);
    // The window manager may decline a request. Without one (e.g. bare
    // X11), still resize the window instead of keeping the old resolution.
    fullscreen = SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN;
    if (full != fullscreen)
      std::fprintf(stderr, "[display] fullscreen request declined, staying %s\n",
                   fullscreen ? "fullscreen" : "windowed");
  }
  if (!fullscreen) {
    SDL_SetWindowSize(window_, mode.width, mode.height);
    if (!wayland_) SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
  }
}

}  // namespace slrr
