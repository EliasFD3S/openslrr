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
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace slrr {

struct Screenshot;

class BgfxCallback final : public bgfx::CallbackI {
 public:
  // A blob not read or written for this long is deleted when the cache
  // opens (#737).
  static constexpr int kPipelineCacheMaxIdleDays = 30;
  static constexpr uint32_t kPipelinePreloadBytes = 64u * 1024u * 1024u;

  ~BgfxCallback() override { close_pipeline_cache(); }
#if defined(BGFX_HAS_RENDER_THREAD_FRAME)
  void renderThreadFrame() override;
#endif
  // SLRR_PIPELINE_CACHE=<directory> moves the cache, SLRR_PIPELINE_CACHE=0
  // turns it off; otherwise %LOCALAPPDATA%\OpenSLRR\pipeline-cache. Starts
  // the cache's I/O thread, which preloads recent blobs up to the
  // read-ahead limit and deletes unused entries (#737, #713).
  void open_pipeline_cache();
  // Writes the blobs still queued and stops the I/O thread; after
  // bgfx::shutdown.
  void close_pipeline_cache();
  const std::filesystem::path& pipeline_cache_dir() const { return cache_dir_; }

  // bgfx accepts a single readback per framebuffer and frame. Keep its
  // destinations together until the render thread delivers the pixels.
  using Screenshots = std::vector<std::shared_ptr<Screenshot>>;
  void submit_screenshots(Screenshots shots);
  void clear_screenshots();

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
  std::mutex screenshot_mutex_;
  uint64_t next_screenshot_ = 0;
  std::unordered_map<std::string, Screenshots> screenshots_;

  // One cached blob. Once bgfx has read it and handed it back unchanged,
  // the bytes are freed and only the size and digest stay, to recognise the
  // next identical write; a later read reloads the file (#737).
  struct Blob {
    // An outstanding write can keep its own immutable snapshot while
    // the renderer replaces the bytes for the same id.
    std::shared_ptr<const std::vector<uint8_t>> data;
    uint64_t digest = 0;
    uint32_t size = 0;       // zero for an id awaiting its first demand read
    bool read = false;       // handed to bgfx this run
    bool persisted = false;  // the file contains these bytes
    bool dirty = false;      // queued or being written
  };
  // What the I/O thread does with a queued id.
  enum class Io : uint8_t { write, touch };

  std::filesystem::path cache_path(uint64_t id) const;
  static Blob read_blob(const std::filesystem::path& path, uint32_t limit = UINT32_MAX);
  Blob* find_blob(uint64_t id, std::unique_lock<std::mutex>& lock);
  void cache_io_loop();
  std::filesystem::path cache_dir_;
  // Once loaded_, every known file has a record, including deferred
  // ones. The I/O thread writes or touches the ids in pending_.
  std::mutex cache_mutex_;
  std::condition_variable cache_cv_;
  std::unordered_map<uint64_t, Blob> blobs_;
  std::deque<std::pair<uint64_t, Io>> pending_;
  bool loaded_ = false;
  bool stop_ = false;
  std::thread io_;
};

}  // namespace slrr
