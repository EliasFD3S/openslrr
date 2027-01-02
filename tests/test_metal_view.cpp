// A pixel-size event must leave the drawable alone until bgfx resets it.
#include "standalone_test.hpp"
#include "../src/platform/desktop_window.hpp"

#include <SDL3/SDL.h>
#include <metal-cpp/metal.hpp>
#include <string_view>

namespace {
void resize_keeps_drawable_size() {
  slrr::DesktopWindow desktop;
  SLRR_REQUIRE(desktop.open(320, 240, "OpenSLRR Metal view test"));
  const auto* layer = static_cast<CA::MetalLayer*>(desktop.native());
  SLRR_REQUIRE(layer);

  int old_width, old_height;
  SLRR_REQUIRE(desktop.pixel_size(old_width, old_height));
  const CGSize before = layer->drawableSize();
  SLRR_REQUIRE(before.width == old_width && before.height == old_height);

  // Exercise the event that would trigger SDL's drawable resize callback.
  SDL_PumpEvents();
  SDL_FlushEvent(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED);
  SLRR_REQUIRE(SDL_SetWindowSize(desktop.window(), 400, 300));
  SLRR_REQUIRE(SDL_SyncWindow(desktop.window()));
  SDL_PumpEvents();
  SLRR_REQUIRE(SDL_HasEvent(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED));

  int width, height;
  SLRR_REQUIRE(desktop.pixel_size(width, height));
  SLRR_REQUIRE(width != old_width && height != old_height);
  const CGSize after = layer->drawableSize();
  SLRR_REQUIRE(after.width == before.width && after.height == before.height);
  SLRR_REQUIRE(SDL_GetWindowFlags(desktop.window()) & SDL_WINDOW_HIDDEN);
}
}  // namespace

int main() {
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
    std::fprintf(stderr, "[metal_view] SKIP: SDL video unavailable: %s\n", SDL_GetError());
    return 77;
  }
  const std::string_view driver = SDL_GetCurrentVideoDriver();
  if (driver != "cocoa") {
    std::fprintf(stderr, "[metal_view] SKIP: expected Cocoa, got %s\n", driver.data());
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return 77;
  }
  const slrr::standalone::Test tests[] = {resize_keeps_drawable_size};
  const int result = slrr::standalone::run("metal_view", tests);
  SDL_QuitSubSystem(SDL_INIT_VIDEO);
  return result;
}
