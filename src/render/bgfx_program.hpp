#pragma once
#include <bgfx/bgfx.h>

namespace slrr {
// bgfx exposes adapter IDs but not Vulkan's subPixelPrecisionBits. SwiftShader
// reports four on both Windows and Linux. Other adapters keep the original
// mesh shaders and avoid the inverse projection and viewport uniforms.
inline bool use_grid16_depth(const bgfx::Caps& caps) {
  return caps.rendererType == bgfx::RendererType::Vulkan &&
         caps.vendorId == 0x1ae0 && caps.deviceId == 0xc0de;
}

// Consume both caller-owned shader handles even when linking rejects a pair.
// createProgram(..., true) does not take ownership on every failure path in
// the pinned bgfx. A successful program holds its own shader references.
inline bgfx::ProgramHandle create_owned_program(bgfx::ShaderHandle vertex,
                                                bgfx::ShaderHandle fragment) {
  bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
  if (bgfx::isValid(vertex) && bgfx::isValid(fragment))
    program = bgfx::createProgram(vertex, fragment, false);
  if (bgfx::isValid(vertex))
    bgfx::destroy(vertex);
  if (bgfx::isValid(fragment))
    bgfx::destroy(fragment);
  return program;
}
} // namespace slrr
