// Exercise the Vulkan pipeline cache callbacks without a GPU or window.
#include "../src/render/bgfx_callback.hpp"
#include "save_io_fixture.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace {
using Payload = std::array<uint32_t, 64>;

void cache_directory(const fs::path& path) {
#ifdef _WIN32
  SLRR_REQUIRE(_wputenv_s(L"SLRR_PIPELINE_CACHE", path.c_str()) == 0);
#else
  SLRR_REQUIRE(setenv("SLRR_PIPELINE_CACHE", path.c_str(), 1) == 0);
#endif
}

void store(const fs::path& file, const Payload& data) {
  std::ofstream out(file, std::ios::binary);
  SLRR_REQUIRE(out.write(reinterpret_cast<const char*>(data.data()), sizeof(data)));
}

bool matches(slrr::BgfxCallback& cache, uint64_t id, const Payload& expected) {
  Payload data{};
  return cache.cacheReadSize(id) == sizeof(data) && cache.cacheRead(id, data.data(), sizeof(data)) &&
         data == expected;
}

void wait_for_write(const fs::path& file) {
  // Writes follow the directory scan in FIFO order. A marker lets us
  // exercise the completed scan without assuming a particular I/O speed.
  using namespace std::chrono_literals;
  const auto end = std::chrono::steady_clock::now() + 10s;
  while (!fs::exists(file)) {
    SLRR_REQUIRE(std::chrono::steady_clock::now() < end);
    std::this_thread::sleep_for(1ms);
  }
}

void run() {
  FixtureDirectory dir;
  cache_directory(dir.root);
  const auto old = dir.root / "0000000000000003.bin";
  const auto blocked = dir.root / "0000000000000004.bin";
  Payload first{1, 2, 3};
  const auto original = dir.root / "0000000000000001.bin";
  store(original, first);
  const auto unrelated = dir.root / u8"\u6c7d\u8f66.bin";
  store(unrelated, first);
  store(dir.root / "0000000000000002.bin", first);
  // The entry above the read-ahead budget must still load on demand.
  const auto large = dir.root / "0000000000000008.bin";
  store(large, first);
  constexpr auto deferred = slrr::BgfxCallback::kPipelinePreloadBytes + 1;
  fs::resize_file(large, deferred);
  store(old, first);
  fs::last_write_time(old, fs::file_time_type::clock::now() - std::chrono::hours(24 * 45));
  // A non-empty directory cannot be replaced by a rename. Removing the
  // temporary file must not make the unsuccessful write look successful.
  fs::create_directory(blocked);
  store(blocked / "keep", first);
  slrr::BgfxCallback cache;
  cache.open_pipeline_cache();
  SLRR_REQUIRE(cache.pipeline_cache_dir() == dir.root);
  SLRR_REQUIRE(cache.cacheReadSize(1) == sizeof(first));
  // An identical write can release the resident bytes between bgfx's
  // size query and its read. The latter must still return the file.
  cache.cacheWrite(1, first.data(), sizeof(first));
  Payload read{};
  SLRR_REQUIRE(cache.cacheRead(1, read.data(), sizeof(read)) && read == first);
  SLRR_REQUIRE(!cache.cacheRead(1, read.data(), sizeof(read) - 1));
  Payload final{7, 8, 9};
  cache.cacheWrite(4, final.data(), sizeof(final));
  // Race distinct render and preload requests with the cache I/O thread.
  std::atomic<bool> valid{true};
  auto replace = [&](uint64_t id) {
    for (uint32_t i = 0; i < 64; ++i) {
      Payload data{i, uint32_t(id)};
      cache.cacheWrite(id, data.data(), sizeof(data));
      cache.cacheWrite(id, data.data(), sizeof(data));
      if (!matches(cache, id, data)) valid = false;
    }
    cache.cacheWrite(id, final.data(), sizeof(final));
  };
  std::thread pipeline(replace, 2);
  replace(5);
  pipeline.join();
  SLRR_REQUIRE(valid);
  cache.cacheWrite(7, first.data(), sizeof(first));
  wait_for_write(dir.root / "0000000000000007.bin");
  SLRR_REQUIRE(!fs::exists(old));
  SLRR_REQUIRE(cache.cacheReadSize(8) == deferred);
  SLRR_REQUIRE(fs::remove(large));
  SLRR_REQUIRE(fs::exists(blocked / "keep") && matches(cache, 4, final));
  SLRR_REQUIRE(fs::remove(blocked / "keep") && fs::remove(blocked));
  cache.cacheWrite(4, final.data(), sizeof(final));
  // Two producers may replace the same id. A read must see one full
  // version, and shutdown must flush the last replacement.
  auto race = [&](uint32_t start) {
    for (uint32_t i = 0; i < 32; ++i) {
      Payload data{}, observed{};
      data.fill(start + i);
      cache.cacheWrite(6, data.data(), sizeof(data));
      if (!cache.cacheRead(6, observed.data(), sizeof(observed))) valid = false;
      for (uint32_t word : observed) if (word != observed[0]) valid = false;
    }
  };
  std::thread other(race, 100);
  race(200);
  other.join();
  SLRR_REQUIRE(valid);
  cache.cacheWrite(6, final.data(), sizeof(final));
  cache.close_pipeline_cache();
  // If a released file vanishes, an identical rebuild must repair it.
  SLRR_REQUIRE(fs::exists(unrelated));
  cache.open_pipeline_cache();
  SLRR_REQUIRE(matches(cache, 1, first));
  cache.cacheWrite(1, first.data(), sizeof(first));
  cache.cacheWrite(9, first.data(), sizeof(first));
  wait_for_write(dir.root / "0000000000000009.bin");
  SLRR_REQUIRE(fs::remove(original));
  SLRR_REQUIRE(cache.cacheReadSize(1) == 0);
  cache.cacheWrite(1, first.data(), sizeof(first));
  cache.close_pipeline_cache();
  // A fresh callback must read the final disk contents, not stale memory.
  slrr::BgfxCallback fresh;
  fresh.open_pipeline_cache();
  SLRR_REQUIRE(matches(fresh, 1, first));
  for (uint64_t id : {2, 4, 5, 6}) SLRR_REQUIRE(matches(fresh, id, final));
  fresh.close_pipeline_cache();
  cache_directory(dir.root / "empty");
  cache.open_pipeline_cache();
  SLRR_REQUIRE(cache.cacheReadSize(4) == 0 && cache.cacheReadSize(5) == 0);
  cache.close_pipeline_cache();
  cache_directory("0");
  cache.open_pipeline_cache();
  cache.cacheWrite(1, first.data(), sizeof(first));
  SLRR_REQUIRE(cache.pipeline_cache_dir().empty() && cache.cacheReadSize(1) == 0);
}
}  // namespace

int main() {
  try {
    run();
    std::puts("PASS pipeline cache preload, concurrent writes, release, failed rename and reopen");
    return 0;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "pipeline_cache: %s\n", e.what());
    return 1;
  }
}
