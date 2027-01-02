#pragma once

#include "slrr/scene_instances.hpp"
#include "slrr/scx_mesh.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace slrr {

// Pull the six inward-facing world planes through the column-major model
// transform. Vertices already include the SCX scale and Z reflection. Inflate
// in world metres before applying M^T, including for non-uniform scales.
inline SceneFrustum ground_local_frustum(const SceneFrustum& world, const float* matrix,
                                         float world_padding) {
  SceneFrustum local{};
  if (!matrix || !std::isfinite(world_padding)) return local;
  constexpr double roundoff = 16. * std::numeric_limits<float>::epsilon();
  for (size_t i = 0; i < world.size(); ++i) {
    const auto& p = world[i];
    const double length = std::sqrt(double(p[0]) * p[0] + double(p[1]) * p[1] + double(p[2]) * p[2]);
    if (!(length > 0.) || !std::isfinite(length)) continue;
    const double d = p[3] + std::max(0.f, world_padding) * length;
    for (int col = 0; col < 4; ++col) {
      const auto* m = matrix + 4 * col;
      const double x = double(p[0]) * m[0], y = double(p[1]) * m[1], z = double(p[2]) * m[2];
      double value = x + y + z + d * m[3];
      // A translated shell can almost cancel the plane's world offset.
      if (col == 3)
        value += roundoff * (std::abs(x) + std::abs(y) + std::abs(z) + std::abs(d * m[3]) + length);
      if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
        return {};
      local[i][col] = float(value);
    }
    if (local[i][0] == 0.f && local[i][1] == 0.f && local[i][2] == 0.f)
      local[i] = {};  // A singular transform can collapse a plane.
  }
  return local;
}

// One immutable layout per uploaded ground index buffer. Only the bounds
// and group offsets survive the upload. Worker encoders can share them.
class GroundClusters {
  static constexpr uint32_t kBlock = 64 * 3;
  struct Bounds {
    float low[3], high[3];

    bool visible(const SceneFrustum& planes) const {
      for (const auto& p : planes) {
        const float x = p[0] < 0 ? low[0] : high[0];
        const float y = p[1] < 0 ? low[1] : high[1];
        const float z = p[2] < 0 ? low[2] : high[2];
        if (p[0] * x + p[1] * y + p[2] * z + p[3] < 0.f) return false;
      }
      return true;
    }
  };
  struct Range {
    uint32_t first, count, block;
  };
  std::vector<Bounds> blocks_;
  std::vector<Range> ranges_;

  template <class Vertex>
  static bool valid(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices,
                    const std::vector<ScxGroup>& groups) {
    if (indices.empty() || indices.size() > UINT32_MAX || indices.size() % 3) return false;
    uint32_t end = 0;
    for (const auto& g : groups) {
      if (!g.index_count) continue;
      if (g.index_start < end || g.index_start % 3 || g.index_count % 3 ||
          uint64_t(g.index_start) + g.index_count > indices.size()) return false;
      end = g.index_start + g.index_count;
    }
    for (const auto index : indices) {
      if (index >= vertices.size()) return false;
      const auto& v = vertices[index];
      if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return false;
    }
    return true;
  }

  // Interleave X and Z for a Morton key. Quarter-metre bins suffice for
  // grouping nearby triangles. Clamping affects order only, never bounds.
  static uint32_t spread(double sum) {
    uint32_t x = uint32_t(int(std::clamp(sum * (4. / 3.), -32768., 32767.)) + 32768);
    x = (x | x << 8) & 0x00ff00ffu;
    x = (x | x << 4) & 0x0f0f0f0fu;
    x = (x | x << 2) & 0x33333333u;
    return (x | x << 1) & 0x55555555u;
  }

 public:
  bool empty() const { return ranges_.empty(); }

  // The depth-only opaque run combines many distant materials. Sort whole
  // triangles inside that run, preserving winding and all cutout boundaries.
  // Never call this on the colour buffer, where equal-depth order matters.
  template <class Vertex>
  static void sort_depth(const std::vector<Vertex>& vertices, std::vector<uint32_t>& indices,
                         const std::vector<ScxGroup>& depth_groups, int version) {
    if (depth_groups.empty() || (version != 3 && version != 4) ||
        !valid(vertices, indices, depth_groups)) return;
    struct Triangle {
      uint32_t key, a, b, c;
    };
    std::vector<Triangle> triangles, scratch;
    for (const auto& g : depth_groups) {
      const auto surface = scx_surface(version, g);
      if (surface.blend || surface.cutout || g.index_count <= 3) continue;
      const uint32_t end = g.index_start + g.index_count;
      triangles.clear();
      triangles.reserve(g.index_count / 3);
      for (uint32_t i = g.index_start; i < end; i += 3) {
        const uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
        const auto& u = vertices[a];
        const auto& v = vertices[b];
        const auto& w = vertices[c];
        const uint32_t key = spread(double(u.x) + v.x + w.x) |
                             (spread(-double(u.z) - v.z - w.z) << 1);
        triangles.push_back({key, a, b, c});
      }
      // Stable byte passes keep equal keys in source order. The city has
      // over 400k opaque triangles to sort during loading.
      scratch.resize(triangles.size());
      for (unsigned shift = 0; shift < 32; shift += 8) {
        std::array<uint32_t, 256> offsets{};
        for (const auto& t : triangles) ++offsets[(t.key >> shift) & 255];
        uint32_t start = 0;
        for (auto& offset : offsets) {
          const auto count = offset;
          offset = start;
          start += count;
        }
        for (const auto& t : triangles) scratch[offsets[(t.key >> shift) & 255]++] = t;
        triangles.swap(scratch);
      }
      uint32_t i = g.index_start;
      for (const auto& t : triangles) {
        indices[i++] = t.a;
        indices[i++] = t.b;
        indices[i++] = t.c;
      }
    }
  }

  template <class Vertex>
  void build(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices,
             const std::vector<ScxGroup>& groups) {
    blocks_.clear();
    ranges_.clear();
    if (!valid(vertices, indices, groups)) return;
    blocks_.reserve(indices.size() / kBlock + groups.size() + 1);
    ranges_.reserve(groups.size() + 1);
    const auto add = [&](uint32_t first, uint32_t count) {
      if (!count) return;
      ranges_.push_back({first, count, uint32_t(blocks_.size())});
      const uint32_t end = first + count;
      while (first < end) {
        const uint32_t last = first + std::min(kBlock, end - first);
        const auto& v = vertices[indices[first]];
        Bounds b{{float(v.x), float(v.y), float(v.z)}, {float(v.x), float(v.y), float(v.z)}};
        for (++first; first < last; ++first) {
          const auto& point = vertices[indices[first]];
          const float xyz[] = {float(point.x), float(point.y), float(point.z)};
          for (int axis = 0; axis < 3; ++axis) {
            b.low[axis] = std::min(b.low[axis], xyz[axis]);
            b.high[axis] = std::max(b.high[axis], xyz[axis]);
          }
        }
        // Cover rounding in the transformed normal and the support test,
        // including when a rotation nearly cancels one normal component.
        float scale = 1.f;
        for (int axis = 0; axis < 3; ++axis)
          scale = std::max(scale, std::max(std::abs(b.low[axis]), std::abs(b.high[axis])));
        const float guard = 16.f * std::numeric_limits<float>::epsilon() * scale;
        for (int axis = 0; axis < 3; ++axis) {
          b.low[axis] -= guard;
          b.high[axis] += guard;
        }
        blocks_.push_back(b);
      }
    };
    if (groups.empty()) add(0, uint32_t(indices.size()));
    for (const auto& group : groups) add(group.index_start, group.index_count);
  }

  // Emit spans in original index order. Bridge strictly smaller internal
  // gaps to avoid extra submits. Leading and trailing gaps are always free.
  template <class Emit>
  void visible(uint32_t first, uint32_t count, const SceneFrustum& local, uint32_t gap_triangles,
               Emit&& emit) const {
    if (!count) return;
    const auto range = std::lower_bound(ranges_.begin(), ranges_.end(), first,
        [](const Range& r, uint32_t start) { return r.first < start; });
    if (range == ranges_.end() || range->first != first || range->count != count) {
      emit(first, count);
      return;
    }
    const uint32_t end = first + count;
    const uint64_t gap = uint64_t(gap_triangles) * 3;
    uint32_t run = first, stop = first, block = range->block;
    while (first < end) {
      const uint32_t last = first + std::min(kBlock, end - first);
      if (blocks_[block++].visible(local)) {
        if (run == stop) {
          run = first;
        } else if (first != stop && first - stop >= gap) {
          emit(run, stop - run);
          run = first;
        }
        stop = last;
      }
      first = last;
    }
    if (run < stop) emit(run, stop - run);
  }
};

}  // namespace slrr
