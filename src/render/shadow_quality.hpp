#pragma once
#include "render_debug.hpp"
#include "slrr/host_game_options.hpp"
#include <algorithm>
#include <cstdint>
namespace slrr {
// The renderer passes its frame copies of the options (#676).
inline uint16_t local_shadow_resolution(const RenderDebugOverrides& debug = render_debug(),
                                        const EnhancedGraphics& graphics = host_enhanced_graphics()) {
  if (const int tile = debug.local_shadow_tile; tile > 0)
    return uint16_t(std::clamp(tile, 128, 1024));
  return uint16_t(256u << std::clamp(graphics.shadow_quality, 0, 2));
}
inline uint16_t sun_shadow_resolution(const EnhancedGraphics& graphics = host_enhanced_graphics()) {
  return uint16_t(512u << std::clamp(graphics.shadow_quality, 0, 2));
}
inline uint16_t scenery_shadow_resolution(const RenderDebugOverrides& debug = render_debug(),
                                          const EnhancedGraphics& graphics = host_enhanced_graphics()) {
  if (const int size = debug.sun_shadow_size; size > 0)
    return uint16_t(std::clamp(size, 512, 4096));
  if (graphics.shadow_quality == 0) return 1024;
  return graphics.shadow_resolution > 0 ? 4096 : 2048;
}
} // namespace slrr
