#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace slrr {

struct DepthCellMesh {
  std::vector<uint32_t> vertices;  // First source vertex for each position.
  std::vector<uint32_t> indices;
  size_t source_vertices = 0;  // Referenced vertices before joining seams.
};

// Only opaque depth cells consume this stream. UV, normal and material seams
// can share a position. Keep every triangle in order, down to signed zero.
inline DepthCellMesh weld_depth_positions(const std::vector<float>& positions,
                                          std::vector<uint32_t> indices) {
  const size_t count = positions.size() / 3;
  const size_t limit = std::min(count, indices.size());
  // The slot count rounds twice the bound up to a power of two.
  if (!limit || limit > UINT32_MAX || limit > SIZE_MAX / 4 + 1) return {};
  DepthCellMesh mesh;
  mesh.vertices.reserve(limit);
  std::vector<uint32_t> remap(count, UINT32_MAX);
  // One temporary table per mesh, at most half full. Slots hold dense IDs,
  // so matching needs no per-vertex allocation or copy of the position.
  std::vector<uint32_t> slots(std::bit_ceil(2 * limit), UINT32_MAX);
  const size_t mask = slots.size() - 1;
  for (uint32_t& index : indices) {
    if (index >= count) return {};
    auto& id = remap[index];
    if (id == UINT32_MAX) {
      ++mesh.source_vertices;
      const auto* xyz = positions.data() + size_t(index) * 3;
      static_assert(sizeof(float) == sizeof(uint32_t));
      uint32_t bits[3];
      std::memcpy(bits, xyz, sizeof(bits));
      const uint64_t hash = uint64_t(bits[0]) * 0x9e3779b97f4a7c15ULL ^
                            uint64_t(bits[1]) * 0xc2b2ae3d27d4eb4fULL ^
                            uint64_t(bits[2]) * 0x165667b19e3779f9ULL;
      size_t slot = size_t(hash ^ (hash >> 32)) & mask;
      while (slots[slot] != UINT32_MAX) {
        const auto* prior = positions.data() + size_t(mesh.vertices[slots[slot]]) * 3;
        if (std::memcmp(prior, xyz, sizeof(bits)) == 0) break;
        slot = (slot + 1) & mask;
      }
      if (slots[slot] == UINT32_MAX) {
        slots[slot] = uint32_t(mesh.vertices.size());
        mesh.vertices.push_back(index);
      }
      id = slots[slot];
    }
    index = id;
  }
  mesh.indices = std::move(indices);
  return mesh;
}

}  // namespace slrr
