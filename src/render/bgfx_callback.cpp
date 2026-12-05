// bgfx callbacks (#714): bgfx's default callbacks plus a pipeline cache on
// disk. Vulkan creates a pipeline at its first draw on the render thread;
// with the cache the driver rebuilds it from the stored blob instead of
// compiling it again. The blobs are kept in memory and the disk is read and
// written by the cache's own thread (#737).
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
  close_pipeline_cache();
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
  {
    std::lock_guard lock(cache_mutex_);
    loaded_ = false;
    stop_ = false;
  }
  io_ = std::thread([this] { cache_io_loop(); });
}

void BgfxCallback::close_pipeline_cache() {
  if (!io_.joinable()) return;
  {
    std::lock_guard lock(cache_mutex_);
    stop_ = true;
  }
  cache_cv_.notify_all();
  io_.join();
}

// The cache's I/O thread (#737). Reading a blob cost 0.6 ms and writing it
// back 1.1 ms (up to 6 ms) on the render thread, at each pipeline's first
// draw, while every recording worker waited on the pipeline mutex: 85 of the
// 101 ms the first drive's 51 pipelines took. The thread reads the whole
// folder once, then writes the blobs bgfx hands over.
void BgfxCallback::cache_io_loop() {
  std::unordered_map<uint64_t, std::vector<uint8_t>> disk;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(cache_dir_, ec), end; !ec && it != end; it.increment(ec)) {
    const auto& path = it->path();
    if (path.extension() != ".bin") continue;
    const auto stem = path.stem().string();
    char* rest = nullptr;
    const unsigned long long id = std::strtoull(stem.c_str(), &rest, 16);
    if (stem.size() != 16 || !rest || *rest) continue;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file ? std::streamoff(file.tellg()) : std::streamoff(-1);
    if (size <= 0 || size > std::streamoff(UINT32_MAX)) continue;
    std::vector<uint8_t> blob(static_cast<size_t>(size));
    file.seekg(0);
    if (file.read(reinterpret_cast<char*>(blob.data()), size)) disk.emplace(id, std::move(blob));
  }
  std::unique_lock lock(cache_mutex_);
  // A blob bgfx wrote meanwhile is newer than the file.
  for (auto& [id, blob] : disk) blobs_.try_emplace(id, std::move(blob));
  loaded_ = true;
  for (;;) {
    cache_cv_.wait(lock, [this] { return stop_ || !pending_.empty(); });
    if (pending_.empty()) return;  // stop_, nothing left to write
    const uint64_t id = pending_.front();
    pending_.pop_front();
    const auto found = blobs_.find(id);
    if (found == blobs_.end()) continue;
    const std::vector<uint8_t> blob = found->second;
    lock.unlock();
    const auto path = cache_path(id);
    // Write beside and rename, so a crash never leaves a torn blob.
    auto temp = path;
    temp += ".tmp";
    bool ok;
    {
      std::ofstream file(temp, std::ios::binary | std::ios::trunc);
      ok = file && file.write(reinterpret_cast<const char*>(blob.data()), std::streamsize(blob.size())) &&
           file.flush();
    }
    std::error_code rename_ec;
    if (ok) std::filesystem::rename(temp, path, rename_ec);
    if (!ok || rename_ec) std::filesystem::remove(temp, rename_ec);
    lock.lock();
  }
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

// bgfx asks the size, then the blob. Before the I/O thread has read the
// folder (a pipeline built during the first frames), the size reads that one
// file into memory.
uint32_t BgfxCallback::cacheReadSize(uint64_t id) {
  if (cache_dir_.empty()) return 0;
  std::lock_guard lock(cache_mutex_);
  if (const auto found = blobs_.find(id); found != blobs_.end()) return uint32_t(found->second.size());
  if (loaded_) return 0;
  std::ifstream file(cache_path(id), std::ios::binary | std::ios::ate);
  const auto size = file ? std::streamoff(file.tellg()) : std::streamoff(-1);
  if (size <= 0 || size > std::streamoff(UINT32_MAX)) return 0;
  std::vector<uint8_t> blob(static_cast<size_t>(size));
  file.seekg(0);
  if (!file.read(reinterpret_cast<char*>(blob.data()), size)) return 0;
  blobs_.emplace(id, std::move(blob));
  return uint32_t(size);
}

bool BgfxCallback::cacheRead(uint64_t id, void* data, uint32_t size) {
  if (cache_dir_.empty()) return false;
  std::lock_guard lock(cache_mutex_);
  const auto found = blobs_.find(id);
  if (found == blobs_.end() || found->second.size() != size) return false;
  std::memcpy(data, found->second.data(), size);
  return true;
}

// bgfx hands back every pipeline's blob, also one it just loaded unchanged:
// only a new or changed blob is queued for the I/O thread.
void BgfxCallback::cacheWrite(uint64_t id, const void* data, uint32_t size) {
  if (cache_dir_.empty() || !io_.joinable()) return;
  {
    std::lock_guard lock(cache_mutex_);
    auto& blob = blobs_[id];
    if (blob.size() == size && std::memcmp(blob.data(), data, size) == 0) return;
    blob.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    pending_.push_back(id);
  }
  cache_cv_.notify_one();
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
