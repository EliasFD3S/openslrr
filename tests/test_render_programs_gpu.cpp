// Test real bgfx shader ownership with the selected desktop shader profile.
#include "../src/render/bgfx_lib_backend.hpp"
#include "../src/render/bgfx_program.hpp"
#include "fs_mesh.sc.bin.h"
#include "fs_osd_text.sc.bin.h"
#include "vs_mesh.sc.bin.h"
#include <cstring>
#include <vector>
#include "save_io_fixture.hpp"
using namespace slrr;

struct ShaderBytes {
  const uint8_t* data;
  size_t size;
};
#ifdef __APPLE__
#define BACKEND_SHADER(name) (ShaderBytes{name##_mtl, sizeof(name##_mtl)})
constexpr auto expected_renderer = bgfx::RendererType::Metal;
#else
#define BACKEND_SHADER(name) (ShaderBytes{name##_spv, sizeof(name##_spv)})
constexpr auto expected_renderer = bgfx::RendererType::Vulkan;
#endif

// Change an unused interface hash, not executable bytecode, so bgfx cannot
// hide leaked references by deduplicating these against the backend shaders.
static uint32_t serial = 0x10500000;
bgfx::ShaderHandle shader(ShaderBytes bytes, bool vertex) {
  const auto tag = ++serial;
  const size_t offset =
      vertex ? 4 : 8; // input hash for VS / output hash for FS.
  SLRR_REQUIRE(bytes.data && bytes.size >= offset + sizeof(tag));
  std::vector<uint8_t> unique(bytes.data, bytes.data + bytes.size);
  std::memcpy(unique.data() + offset, &tag, sizeof(tag));
  return bgfx::createShader(bgfx::copy(unique.data(), uint32_t(unique.size())));
}
namespace slrr {
struct ShaderRegression {
  static auto settle() {
    for (int i = 0; i < 8; ++i)
      bgfx::frame();
    return bgfx::getStats()->numShaders;
  }
  static auto check_ownership() {
    const auto baseline = settle();
    // Reproduce the original early-rejection leak, then clean it explicitly.
    auto vertex = shader(BACKEND_SHADER(vs_mesh), true);
    auto fragment = shader(BACKEND_SHADER(fs_osd_text), false);
    SLRR_REQUIRE(bgfx::isValid(vertex) && bgfx::isValid(fragment));
    auto old = bgfx::createProgram(vertex, fragment, true);
    SLRR_REQUIRE(!bgfx::isValid(old));
    const auto leaked = settle();
    SLRR_REQUIRE(leaked == baseline + 2);
    bgfx::destroy(vertex);
    bgfx::destroy(fragment);
    SLRR_REQUIRE(settle() == baseline);
    for (int i = 0; i < 32; ++i) {
      auto linked = create_owned_program(shader(BACKEND_SHADER(vs_mesh), true),
                                         shader(BACKEND_SHADER(fs_mesh), false));
      SLRR_REQUIRE(bgfx::isValid(linked));
      bgfx::destroy(linked);
      auto mismatch = create_owned_program(shader(BACKEND_SHADER(vs_mesh), true),
                                           shader(BACKEND_SHADER(fs_osd_text), false));
      SLRR_REQUIRE(!bgfx::isValid(mismatch));
      auto missing_fs =
          create_owned_program(shader(BACKEND_SHADER(vs_mesh), true), BGFX_INVALID_HANDLE);
      auto missing_vs = create_owned_program(BGFX_INVALID_HANDLE,
                                             shader(BACKEND_SHADER(fs_mesh), false));
      SLRR_REQUIRE(!bgfx::isValid(missing_fs) && !bgfx::isValid(missing_vs));
      SLRR_REQUIRE(!bgfx::isValid(
          create_owned_program(BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE)));
    }
    const auto after = settle();
    std::printf(
        "shader ownership: baseline=%u legacy rejected=%u after 32 cycles=%u\n",
        baseline, leaked, after);
    SLRR_REQUIRE(after == baseline);
    return baseline;
  }
  static void run(LibBgfxBackend& backend) {
    SLRR_REQUIRE(backend.open(640, 480, "Shader lifetime regression"));
    SLRR_REQUIRE(bgfx::getRendererType() == expected_renderer);
    std::printf("renderer: %s\n", bgfx::getRendererName(bgfx::getRendererType()));
#ifdef _WIN32
    ShowWindow(static_cast<HWND>(backend.native_hwnd()), SW_HIDE);
#endif
    // bgfx::frame belongs on the thread that called bgfx::init.
    uint32_t baseline = 0;
    backend.run_submission([&] { baseline = check_ownership(); });
    backend.close();
    // Reopening must recreate only live rendering programs/resources.
    SLRR_REQUIRE(backend.open(640, 480, "Shader reopen regression"));
#ifdef _WIN32
    ShowWindow(static_cast<HWND>(backend.native_hwnd()), SW_HIDE);
#endif
    backend.run_submission([&] { SLRR_REQUIRE(settle() == baseline); });
    backend.close();
  }
};
}  // namespace slrr
int main() {
  LibBgfxBackend backend;
  try {
    ShaderRegression::run(backend);
    std::puts("PASS shader success/rejection/missing-stage ownership and "
              "backend reopen");
    return 0;
  } catch (const std::exception &e) {
    std::fprintf(stderr, "render_programs_gpu: %s\n", e.what());
    if (backend.ready())
      backend.close();
    return 1;
  }
}
