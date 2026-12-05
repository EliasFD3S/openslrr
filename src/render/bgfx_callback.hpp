#pragma once
// bgfx callbacks (#714): bgfx's default behaviour plus a pipeline cache on
// disk. Vulkan creates each pipeline at its first draw, on the render
// thread; from the stored blob the driver rebuilds it without compiling.
#include <bgfx/bgfx.h>

#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace slrr {

class BgfxCallback final : public bgfx::CallbackI {
 public:
  ~BgfxCallback() override { close_pipeline_cache(); }
  // SLRR_PIPELINE_CACHE=<directory> moves the cache, SLRR_PIPELINE_CACHE=0
  // turns it off; otherwise %LOCALAPPDATA%\OpenSLRR\pipeline-cache. Starts
  // the cache's I/O thread, which reads every blob into memory (#737).
  void open_pipeline_cache();
  // Writes the blobs still queued and stops the I/O thread; after
  // bgfx::shutdown.
  void close_pipeline_cache();
  const std::filesystem::path& pipeline_cache_dir() const { return cache_dir_; }

  void fatal(const char* path, uint16_t line, bgfx::Fatal::Enum code, const char* str) override;
  void traceVargs(const char* path, uint16_t line, const char* format, va_list args) override;
  void profilerBegin(const char*, uint32_t, const char*, uint16_t) override {}
  void profilerBeginLiteral(const char*, uint32_t, const char*, uint16_t) override {}
  void profilerEnd() override {}
  uint32_t cacheReadSize(uint64_t id) override;
  bool cacheRead(uint64_t id, void* data, uint32_t size) override;
  void cacheWrite(uint64_t id, const void* data, uint32_t size) override;
  void screenShot(const char* path, uint32_t width, uint32_t height, uint32_t pitch,
                  bgfx::TextureFormat::Enum format, const void* data, uint32_t size, bool yflip) override;
  void captureBegin(uint32_t, uint32_t, uint32_t, bgfx::TextureFormat::Enum, bool) override {}
  void captureEnd() override {}
  void captureFrame(const void*, uint32_t) override {}

 private:
  std::filesystem::path cache_path(uint64_t id) const;
  void cache_io_loop();
  std::filesystem::path cache_dir_;
  // Blobs by pipeline hash: those on disk once `loaded_`, and every one
  // bgfx wrote since. The I/O thread writes the ids in `pending_`.
  std::mutex cache_mutex_;
  std::condition_variable cache_cv_;
  std::unordered_map<uint64_t, std::vector<uint8_t>> blobs_;
  std::deque<uint64_t> pending_;
  bool loaded_ = false;
  bool stop_ = false;
  std::thread io_;
};

}  // namespace slrr
