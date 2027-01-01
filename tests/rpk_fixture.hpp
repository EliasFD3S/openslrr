#pragma once
#include "save_io_fixture.hpp"

#include <cstdint>
#include <cstring>

namespace {
struct PackEntry {
  uint32_t parent, id;
  std::string payload;
  uint8_t type = 8;
};

void write_pack(const fs::path& path, const std::vector<std::string>& dependencies,
                const std::vector<PackEntry>& entries) {
  const size_t table = 16 + dependencies.size() * 64;
  const size_t first = table + 16;
  size_t payload = first + entries.size() * 23;
  size_t size = payload;
  for (const auto& entry : entries) size += entry.payload.size();
  std::vector<uint8_t> bytes(size);
  auto put = [&](size_t at, uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes[at + i] = uint8_t(value >> (8 * i));
  };
  std::memcpy(bytes.data(), "RPAK", 4);
  put(4, 0x200);
  put(8, static_cast<uint32_t>(dependencies.size()));
  for (size_t i = 0; i < dependencies.size(); ++i) {
    SLRR_REQUIRE(dependencies[i].size() < 56);
    put(16 + i * 64, static_cast<uint32_t>((i + 1) << 16));
    std::memcpy(bytes.data() + 20 + i * 64, dependencies[i].data(), dependencies[i].size());
  }
  put(table, static_cast<uint32_t>(entries.size() * 23));
  put(table + 4, static_cast<uint32_t>(entries.size()));
  for (size_t i = 0; i < entries.size(); ++i) {
    const auto& entry = entries[i];
    const size_t at = first + i * 23;
    put(at, entry.parent);
    put(at + 4, entry.id);
    bytes[at + 8] = entry.type;
    put(at + 14, static_cast<uint32_t>(payload));
    put(at + 18, static_cast<uint32_t>(entry.payload.size()));
    std::memcpy(bytes.data() + payload, entry.payload.data(), entry.payload.size());
    payload += entry.payload.size();
  }
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  SLRR_REQUIRE(bool(out));
}
} // namespace
