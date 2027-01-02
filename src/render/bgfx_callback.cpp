// bgfx callbacks (#714): bgfx's default callbacks plus a pipeline cache on
// disk. Vulkan creates a pipeline at its first draw on the render thread;
// with the cache the driver rebuilds it from the stored blob instead of
// compiling it again. A worker preloads recent entries and handles all
// writes. A request can also load one file on demand (#737, #713).
#include "bgfx_callback.hpp"
#include "slrr/thread_placement.hpp"
#include "slrr/render_backend.hpp"

#include <bimg/bimg.h>
#include <bx/allocator.h>
#include <bx/debug.h>
#include <bx/readerwriter.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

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

// Cache names are exactly sixteen hex digits. Inspect native characters
// so an unrelated Unicode filename never needs an ANSI conversion.
std::optional<uint64_t> pipeline_id(const std::filesystem::path& path) {
  const auto stem = path.stem().native();
  if (stem.size() != 16) return {};
  uint64_t id = 0;
  for (auto c : stem) {
    id <<= 4;
    if (c >= '0' && c <= '9') id |= c - '0';
    else if (c >= 'a' && c <= 'f') id |= c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') id |= c - 'A' + 10;
    else return {};
  }
  return id;
}

bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, uint32_t limit) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  const auto size = file ? std::streamoff(file.tellg()) : std::streamoff(-1);
  if (size <= 0 || size > std::streamoff(limit)) return false;
  out.resize(static_cast<size_t>(size));
  file.seekg(0);
  return bool(file.read(reinterpret_cast<char*>(out.data()), size));
}

}  // namespace

void BgfxCallback::open_pipeline_cache() {
  close_pipeline_cache();
  blobs_.clear();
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
// draw, while every recording worker waited on the pipeline mutex. That
// accounted for 85 of the 101 ms the first drive's 51 pipelines took.
void BgfxCallback::cache_io_loop() {
  using clock = std::filesystem::file_time_type::clock;
  const auto now = clock::now();
#ifdef _WIN32
  const auto pid = _getpid();
#else
  const auto pid = getpid();
#endif
  const auto suffix = "." + std::to_string(pid) + ".tmp";
  const auto max_idle = std::chrono::hours(24 * kPipelineCacheMaxIdleDays);
  size_t count = 0, bytes = 0, removed = 0;
  struct File {
    uint64_t id;
    std::filesystem::path path;
    std::filesystem::file_time_type modified;
  };
  std::vector<File> files, expired;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(cache_dir_, ec), end; !ec && it != end; it.increment(ec)) {
    const auto& path = it->path();
    if (path.extension() != ".bin") continue;
    const auto key = pipeline_id(path);
    if (!key) continue;
    std::error_code time_ec;
    const auto written = std::filesystem::last_write_time(path, time_ec);
    auto& entries = !time_ec && now - written > max_idle ? expired : files;
    entries.push_back({*key, path, written});
  }
  // An install with several driver or shader revisions can hold hundreds
  // of MB. Prioritise recently used entries and defer the rest to demand.
  std::sort(files.begin(), files.end(), [](const File& a, const File& b) {
    return a.modified > b.modified;
  });
  size_t deferred = 0;
  for (const auto& file : files) {
    {
      std::lock_guard lock(cache_mutex_);
      if (stop_) break;
      if (blobs_.contains(file.id)) continue;
    }
    // Publish one complete file at a time. In particular, never hold up
    // the render or pipeline thread while digesting the whole directory.
    const auto remaining = kPipelinePreloadBytes - uint32_t(bytes);
    Blob blob = remaining ? read_blob(file.path, remaining) : Blob{};
    if (blob.data) {
      ++count;
      bytes += blob.size;
    } else {
      ++deferred;
    }
    std::lock_guard lock(cache_mutex_);
    // A size of zero records a deferred id. Early reads and writes win.
    blobs_.try_emplace(file.id, std::move(blob));
  }
  {
    std::lock_guard lock(cache_mutex_);
    loaded_ = true;
  }
  // A first draw may have claimed an old file during the scan. From
  // here on, missing ids never start a new demand read.
  for (const auto& file : expired) {
    {
      std::lock_guard lock(cache_mutex_);
      if (blobs_.contains(file.id)) continue;
    }
    // A second game process can refresh an entry during the scan.
    std::error_code remove_ec;
    const auto written = std::filesystem::last_write_time(file.path, remove_ec);
    if (remove_ec || now - written <= max_idle) continue;
    removed += std::filesystem::remove(file.path, remove_ec) ? 1 : 0;
  }
  std::fprintf(stderr, "[bgfx] pipeline cache: %zu blobs, %.1f MB read, %zu unused for %d days removed, %zu deferred\n",
               count, double(bytes) / (1024.0 * 1024.0), removed, kPipelineCacheMaxIdleDays, deferred);
  std::unique_lock lock(cache_mutex_);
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
    const auto bytes_to_write = found->second.data;
    lock.unlock();
    // Write beside and rename, so a crash never leaves a torn blob.
    auto temp = path;
    temp += suffix;
    bool ok;
    {
      std::ofstream file(temp, std::ios::binary | std::ios::trunc);
      ok = file && file.write(reinterpret_cast<const char*>(bytes_to_write->data()),
                              std::streamsize(bytes_to_write->size())) && file.flush();
    }
    std::error_code rename_ec;
    if (ok) std::filesystem::rename(temp, path, rename_ec);
    ok = ok && !rename_ec;
    if (!ok) std::filesystem::remove(temp, rename_ec);
    lock.lock();
    auto& current = blobs_.at(id);
    if (current.data != bytes_to_write) {
      // Coalesce replacements while one version is in flight.
      pending_.emplace_back(id, Io::write);
    } else {
      current.dirty = false;
      current.persisted = ok;
      if (ok) current.data.reset();
    }
  }
}

std::filesystem::path BgfxCallback::cache_path(uint64_t id) const {
  if (cache_dir_.empty()) return {};
  char name[32];
  std::snprintf(name, sizeof name, "%016llx.bin", static_cast<unsigned long long>(id));
  return cache_dir_ / name;
}

BgfxCallback::Blob BgfxCallback::read_blob(const std::filesystem::path& path, uint32_t limit) {
  Blob blob;
  auto data = std::make_shared<std::vector<uint8_t>>();
  if (read_file(path, *data, limit)) {
    blob.size = uint32_t(data->size());
    blob.digest = blob_digest(data->data(), data->size());
    blob.data = std::move(data);
    blob.persisted = true;
  }
  return blob;
}

// The caller retains the lock while it uses the result. An early pipeline
// or a second read after release can still need a file. Resolve the id
// again after that read, since another thread may have published newer data.
BgfxCallback::Blob* BgfxCallback::find_blob(uint64_t id, std::unique_lock<std::mutex>& lock) {
  if (auto found = blobs_.find(id); found != blobs_.end()) {
    if (found->second.data) return &found->second;
  } else if (loaded_) {
    return nullptr;
  }
  lock.unlock();
  Blob disk = read_blob(cache_path(id));
  lock.lock();
  if (auto found = blobs_.find(id); found != blobs_.end()) {
    auto& blob = found->second;
    if (blob.data) return &blob;
    if (!blob.size) {
      if (!disk.data) return nullptr;
      blob = std::move(disk);
      return &blob;
    }
    if (disk.size != blob.size || disk.digest != blob.digest) {
      // A later identical cacheWrite must be able to repair a lost file.
      blob.persisted = false;
      return nullptr;
    }
    blob.persisted = true;
    blob.data = std::move(disk.data);
    return &blob;
  }
  if (loaded_ || !disk.data) return nullptr;
  return &blobs_.emplace(id, std::move(disk)).first->second;
}

void BgfxCallback::fatal(const char* path, uint16_t line, bgfx::Fatal::Enum code, const char* str) {
  std::fprintf(stderr, "[bgfx] fatal 0x%08x %s(%u): %s\n", unsigned(code), path, unsigned(line), str);
  std::fflush(stderr);
  if (code == bgfx::Fatal::DebugCheck) bx::debugBreak();
  else std::abort();
}

#if defined(BGFX_HAS_RENDER_THREAD_FRAME)
void BgfxCallback::renderThreadFrame() { sample_thread(ThreadRole::Render); }
#endif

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
  std::unique_lock lock(cache_mutex_);
  const auto* blob = find_blob(id, lock);
  return blob ? blob->size : 0;
}

bool BgfxCallback::cacheRead(uint64_t id, void* data, uint32_t size) {
  if (cache_dir_.empty()) return false;
  std::unique_lock lock(cache_mutex_);
  auto* blob = find_blob(id, lock);
  if (!blob || blob->size != size) return false;
  const auto bytes = blob->data;
  const bool touch = !blob->read && io_.joinable();
  if (touch) {
    blob->read = true;
    pending_.emplace_back(id, Io::touch);
  }
  lock.unlock();
  if (touch) cache_cv_.notify_one();
  std::memcpy(data, bytes->data(), size);
  return true;
}

// Most warm draws hand back exactly the resident bytes. In that case no
// hashing, allocation or disk operation is needed on the rendering thread.
void BgfxCallback::cacheWrite(uint64_t id, const void* data, uint32_t size) {
  if (cache_dir_.empty() || !io_.joinable() || !size) return;
  std::unique_lock lock(cache_mutex_);
  if (auto found = blobs_.find(id); found != blobs_.end()) {
    auto& blob = found->second;
    if (blob.data && blob.size == size && !std::memcmp(blob.data->data(), data, size)) {
      if (blob.persisted) blob.data.reset();
      if (blob.persisted || blob.dirty) return;
      // A previous write failed. Retry the bytes already in memory.
      blob.dirty = true;
      pending_.emplace_back(id, Io::write);
      lock.unlock();
      cache_cv_.notify_one();
      return;
    }
  }
  lock.unlock();
  const auto digest = blob_digest(data, size);
  const auto* begin = static_cast<const uint8_t*>(data);
  auto bytes = std::make_shared<const std::vector<uint8_t>>(begin, begin + size);
  lock.lock();
  auto& blob = blobs_[id];
  if (blob.persisted && !blob.data && blob.size == size && blob.digest == digest) return;
  blob.data = std::move(bytes);
  blob.size = size;
  blob.digest = digest;
  blob.persisted = false;
  if (blob.dirty) return;
  blob.dirty = true;
  pending_.emplace_back(id, Io::write);
  lock.unlock();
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
