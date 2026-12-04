// bgfx callbacks (#714): bgfx's default callbacks plus a pipeline cache on
// disk. Vulkan creates a pipeline at its first draw on the render thread;
// with the cache the driver rebuilds it from the stored blob instead of
// compiling it again.
#include "bgfx_callback.hpp"

#include <bimg/bimg.h>
#include <bx/allocator.h>
#include <bx/debug.h>
#include <bx/file.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace slrr {

namespace {

// Environment variables as paths: wide on Windows, so a profile folder with
// non-ASCII characters still works.
std::filesystem::path env_path(const char* name) {
#ifdef _WIN32
  std::wstring wide(name, name + std::strlen(name));
  const wchar_t* value = _wgetenv(wide.c_str());
#else
  const char* value = std::getenv(name);
#endif
  return value ? std::filesystem::path(value) : std::filesystem::path();
}

}  // namespace

void BgfxCallback::open_pipeline_cache() {
  cache_dir_.clear();
  std::filesystem::path dir = env_path("SLRR_PIPELINE_CACHE");
  if (dir == "0") return;
  if (dir.empty()) {
    const auto local = env_path("LOCALAPPDATA");
    if (local.empty()) return;
    dir = local / "OpenSLRR" / "pipeline-cache";
  }
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    std::fprintf(stderr, "[bgfx] pipeline cache disabled: %s: %s\n",
                 reinterpret_cast<const char*>(dir.u8string().c_str()), ec.message().c_str());
    return;
  }
  cache_dir_ = dir;
}

std::filesystem::path BgfxCallback::cache_path(uint64_t id) const {
  if (cache_dir_.empty()) return {};
  char name[32];
  std::snprintf(name, sizeof name, "%016llx.bin", static_cast<unsigned long long>(id));
  return cache_dir_ / name;
}

void BgfxCallback::fatal(const char* path, uint16_t line, bgfx::Fatal::Enum code, const char* str) {
  std::fprintf(stderr, "[bgfx] fatal 0x%08x %s(%u): %s\n", unsigned(code), path, unsigned(line), str);
  std::fflush(stderr);
  if (code == bgfx::Fatal::DebugCheck) bx::debugBreak();
  else std::abort();
}

void BgfxCallback::traceVargs(const char* path, uint16_t line, const char* format, va_list args) {
  char text[2048];
  const int len = std::snprintf(text, sizeof text, "%s (%d): ", path, int(line));
  if (len < 0 || len >= int(sizeof text)) return;
  std::vsnprintf(text + len, sizeof text - size_t(len), format, args);
  bx::debugOutput(text);
}

uint32_t BgfxCallback::cacheReadSize(uint64_t id) {
  const auto path = cache_path(id);
  if (path.empty()) return 0;
  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  return ec || size > UINT32_MAX ? 0 : uint32_t(size);
}

bool BgfxCallback::cacheRead(uint64_t id, void* data, uint32_t size) {
  const auto path = cache_path(id);
  if (path.empty()) return false;
  std::ifstream file(path, std::ios::binary);
  return file.read(static_cast<char*>(data), size) && file.gcount() == std::streamsize(size);
}

void BgfxCallback::cacheWrite(uint64_t id, const void* data, uint32_t size) {
  const auto path = cache_path(id);
  if (path.empty()) return;
  // Write beside and rename, so a crash never leaves a torn blob.
  auto temp = path;
  temp += ".tmp";
  bool ok;
  {
    std::ofstream file(temp, std::ios::binary | std::ios::trunc);
    ok = file && file.write(static_cast<const char*>(data), size) && file.flush();
  }
  std::error_code ec;
  if (ok) std::filesystem::rename(temp, path, ec);
  if (!ok || ec) std::filesystem::remove(temp, ec);
}

// bgfx's own screenshot writer (CallbackStub): a TGA beside the given path.
// --bench-shots relies on it.
void BgfxCallback::screenShot(const char* file_path, uint32_t width, uint32_t height, uint32_t pitch,
                              bgfx::TextureFormat::Enum format, const void* data, uint32_t, bool yflip) {
  const std::string path = std::string(file_path) + ".tga";
  bx::FileWriter writer;
  if (!bx::open(&writer, path.c_str())) return;
  if (format == bgfx::TextureFormat::RGBA8) {
    bimg::imageSwizzleBgra8(const_cast<void*>(data), pitch, width, height, data, pitch);
    bimg::imageWriteTga(&writer, width, height, pitch, data, false, yflip);
  } else if (format == bgfx::TextureFormat::BGRA8) {
    bimg::imageWriteTga(&writer, width, height, pitch, data, false, yflip);
  } else {
    const uint32_t dst_pitch = width * 4;
    std::vector<uint8_t> converted(size_t(dst_pitch) * height);
    bx::DefaultAllocator allocator;
    bimg::imageConvert(&allocator, converted.data(), bimg::TextureFormat::BGRA8, data,
                       bimg::TextureFormat::Enum(format), width, height, 1);
    bimg::imageWriteTga(&writer, width, height, dst_pitch, converted.data(), false, yflip);
  }
  bx::close(&writer);
}

}  // namespace slrr
