// bgfx callbacks (#714): bgfx's default callbacks plus a pipeline cache on
// disk. Vulkan creates a pipeline at its first draw on the render thread;
// with the cache the driver rebuilds it from the stored blob instead of
// compiling it again. The blobs are kept in memory until bgfx has used them,
// and the disk is read and written by the cache's own thread (#737).
#include "bgfx_callback.hpp"
#include "slrr/render_backend.hpp"

#include <bimg/bimg.h>
#include <bx/allocator.h>
#include <bx/debug.h>
#include <bx/readerwriter.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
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

// FNV-1a: recognises a blob bgfx hands back unchanged after its bytes were
// freed.
uint64_t blob_digest(const void* data, size_t size) {
  uint64_t hash = 14695981039346656037ull;
  const auto* bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 1099511628211ull;
  return hash;
}

bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  const auto size = file ? std::streamoff(file.tellg()) : std::streamoff(-1);
  if (size <= 0 || size > std::streamoff(UINT32_MAX)) return false;
  out.resize(static_cast<size_t>(size));
  file.seekg(0);
  return bool(file.read(reinterpret_cast<char*>(out.data()), size));
}

}  // namespace

void BgfxCallback::open_pipeline_cache() {
  close_pipeline_cache();
  cache_dir_.clear();
  std::filesystem::path dir = env_path("SLRR_PIPELINE_CACHE");
  if (dir == "0") return;
  if (dir.empty()) {
#ifdef _WIN32
    const auto local = env_path("LOCALAPPDATA");
#elif defined(__APPLE__)
    const auto home = env_path("HOME");
    if (home.empty()) return;
    const auto local = home / "Library/Caches";
#else
    auto local = env_path("XDG_CACHE_HOME");
    if (!local.is_absolute()) {
      const auto home = env_path("HOME");
      if (home.empty()) return;
      local = home / ".cache";
    }
#endif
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
// 101 ms the first drive's 51 pipelines took. The thread deletes the blobs
// no run used for kPipelineCacheMaxIdleDays, reads the others once, then
// writes the blobs bgfx hands over and refreshes the date of those it read.
void BgfxCallback::cache_io_loop() {
  using clock = std::filesystem::file_time_type::clock;
  const auto now = clock::now();
  const auto max_idle = std::chrono::hours(24 * kPipelineCacheMaxIdleDays);
  std::unordered_map<uint64_t, std::vector<uint8_t>> disk;
  size_t bytes = 0, removed = 0;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(cache_dir_, ec), end; !ec && it != end; it.increment(ec)) {
    const auto& path = it->path();
    if (path.extension() != ".bin") continue;
    const auto stem = path.stem().string();
    char* rest = nullptr;
    const unsigned long long id = std::strtoull(stem.c_str(), &rest, 16);
    if (stem.size() != 16 || !rest || *rest) continue;
    std::error_code time_ec;
    const auto written = std::filesystem::last_write_time(path, time_ec);
    if (!time_ec && now - written > max_idle) {
      std::error_code remove_ec;
      removed += std::filesystem::remove(path, remove_ec) ? 1 : 0;
      continue;
    }
    std::vector<uint8_t> blob;
    if (!read_file(path, blob)) continue;
    bytes += blob.size();
    disk.emplace(id, std::move(blob));
  }
  std::unique_lock lock(cache_mutex_);
  // A blob bgfx read or wrote meanwhile is at least as new as the file.
  for (auto& [id, data] : disk) {
    Blob blob;
    blob.size = uint32_t(data.size());
    blob.digest = blob_digest(data.data(), data.size());
    blob.data = std::move(data);
    blobs_.try_emplace(id, std::move(blob));
  }
  loaded_ = true;
  std::fprintf(stderr, "[bgfx] pipeline cache: %zu blobs, %.1f MB read, %zu unused for %d days removed\n",
               disk.size(), double(bytes) / (1024.0 * 1024.0), removed, kPipelineCacheMaxIdleDays);
  disk.clear();
  for (;;) {
    cache_cv_.wait(lock, [this] { return stop_ || !pending_.empty(); });
    if (pending_.empty()) return;  // stop_, nothing left to do
    const auto [id, op] = pending_.front();
    pending_.pop_front();
    const auto found = blobs_.find(id);
    if (found == blobs_.end()) continue;
    const auto path = cache_path(id);
    if (op == Io::touch) {
      lock.unlock();
      std::error_code touch_ec;
      std::filesystem::last_write_time(path, clock::now(), touch_ec);
      lock.lock();
      continue;
    }
    if (!found->second.dirty) continue;  // an earlier write of this id took it
    found->second.dirty = false;
    const std::vector<uint8_t> blob = found->second.data;
    const uint64_t digest = found->second.digest;
    lock.unlock();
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
    // Written and unchanged since: the file holds it now.
    if (ok && !rename_ec) {
      const auto again = blobs_.find(id);
      if (again != blobs_.end() && !again->second.dirty && again->second.digest == digest) {
        again->second.data = {};
        again->second.released = true;
      }
    }
  }
}

std::filesystem::path BgfxCallback::cache_path(uint64_t id) const {
  if (cache_dir_.empty()) return {};
  char name[32];
  std::snprintf(name, sizeof name, "%016llx.bin", static_cast<unsigned long long>(id));
  return cache_dir_ / name;
}

// Reads one blob's file into `blob`, under cache_mutex_: a pipeline built
// before the I/O thread has read the folder, or a blob whose bytes were
// freed and that bgfx asks for again.
bool BgfxCallback::load_blob_locked(uint64_t id, Blob& blob) {
  std::vector<uint8_t> data;
  if (!read_file(cache_path(id), data)) return false;
  blob.size = uint32_t(data.size());
  blob.digest = blob_digest(data.data(), data.size());
  blob.data = std::move(data);
  blob.released = false;
  return true;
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

// bgfx asks the size, then the blob, from the render thread and from its
// pipeline thread.
uint32_t BgfxCallback::cacheReadSize(uint64_t id) {
  if (cache_dir_.empty()) return 0;
  std::lock_guard lock(cache_mutex_);
  if (const auto found = blobs_.find(id); found != blobs_.end()) {
    if (found->second.released && !load_blob_locked(id, found->second)) return 0;
    return found->second.size;
  }
  if (loaded_) return 0;
  Blob blob;
  if (!load_blob_locked(id, blob)) return 0;
  const uint32_t size = blob.size;
  blobs_.emplace(id, std::move(blob));
  return size;
}

bool BgfxCallback::cacheRead(uint64_t id, void* data, uint32_t size) {
  if (cache_dir_.empty()) return false;
  {
    std::lock_guard lock(cache_mutex_);
    const auto found = blobs_.find(id);
    if (found == blobs_.end() || found->second.released || found->second.data.size() != size) return false;
    std::memcpy(data, found->second.data.data(), size);
    // Used this run: keep the file from being removed as stale.
    if (found->second.read || !io_.joinable()) return true;
    found->second.read = true;
    pending_.emplace_back(id, Io::touch);
  }
  cache_cv_.notify_one();
  return true;
}

// bgfx hands back every pipeline's blob, also one it just loaded unchanged:
// an unchanged blob frees its bytes, only a new or changed one is queued for
// the I/O thread.
void BgfxCallback::cacheWrite(uint64_t id, const void* data, uint32_t size) {
  if (cache_dir_.empty() || !io_.joinable()) return;
  {
    std::lock_guard lock(cache_mutex_);
    auto& blob = blobs_[id];
    if (blob.size == size && (blob.released ? blob.digest == blob_digest(data, size)
                                            : std::memcmp(blob.data.data(), data, size) == 0)) {
      if (!blob.dirty && !blob.released) {
        blob.data = {};
        blob.released = true;
      }
      return;
    }
    blob.data.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    blob.size = size;
    blob.digest = blob_digest(data, size);
    blob.released = false;
    if (blob.dirty) return;  // already queued: the I/O thread takes the latest bytes
    blob.dirty = true;
    pending_.emplace_back(id, Io::write);
  }
  cache_cv_.notify_one();
}

void BgfxCallback::submit_screenshots(Screenshots shots) {
  // A short unique key also handles successive frames writing the same path.
  const auto id = ++next_screenshot_;
  const auto key = std::to_string(id);
  {
    std::lock_guard lock(screenshot_mutex_);
    // A swapchain without readback support can skip the callback. Each
    // bgfx::frame waits for the previous render, so only the immediately
    // preceding submission can still be in flight. Keep skipped shots unsaved.
    if (id > 2) screenshots_.erase(std::to_string(id - 2));
    screenshots_.emplace(key, std::move(shots));
  }
  bgfx::requestScreenShot(BGFX_INVALID_HANDLE, key.c_str());
}

void BgfxCallback::clear_screenshots() {
  std::lock_guard lock(screenshot_mutex_);
  screenshots_.clear();
}

void BgfxCallback::screenShot(const char* key, uint32_t width, uint32_t height, uint32_t pitch,
                              bgfx::TextureFormat::Enum format, const void* data, uint32_t, bool yflip) {
  Screenshots shots;
  {
    std::lock_guard lock(screenshot_mutex_);
    auto it = screenshots_.find(key);
    if (it == screenshots_.end()) return;
    shots = std::move(it->second);
    screenshots_.erase(it);
  }
  // Encode once without modifying the driver's buffer. A failure writing
  // one destination must not prevent the others from receiving this frame.
  const uint64_t bytes = 18 + uint64_t(width) * height * 4;
  if (!data || !width || !height || width > UINT16_MAX || height > UINT16_MAX || bytes > INT32_MAX)
    return;
  std::vector<uint8_t> converted;
  if (format != bgfx::TextureFormat::BGRA8) {
    const uint32_t dst_pitch = width * 4;
    converted.resize(size_t(dst_pitch) * height);
    if (format == bgfx::TextureFormat::RGBA8) {
      bimg::imageSwizzleBgra8(converted.data(), dst_pitch, width, height, data, pitch);
    } else {
      bx::DefaultAllocator allocator;
      if (!bimg::imageConvert(&allocator, converted.data(), bimg::TextureFormat::BGRA8, data,
                              bimg::TextureFormat::Enum(format), width, height, 1)) return;
    }
    data = converted.data();
    pitch = dst_pitch;
  }
  std::vector<char> tga(static_cast<size_t>(bytes));
  bx::StaticMemoryBlock block(tga.data(), static_cast<uint32_t>(bytes));
  bx::MemoryWriter writer(&block);
  bx::Error error;
  const int32_t written = bimg::imageWriteTga(&writer, width, height, pitch, data, false, yflip, &error);
  if (!error.isOk() || written != static_cast<int32_t>(bytes)) return;
  for (const auto& shot : shots) {
    std::ofstream file(shot->path, std::ios::binary);
    file.write(tga.data(), written);
    file.close();
    if (file) shot->saved = true;
    else std::fprintf(stderr, "[bgfx] cannot write screenshot %s\n", shot->path.c_str());
  }
}

}  // namespace slrr
