#pragma once

#include "slrr/scene_instances.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <vector>

namespace slrr {
// For a 90 degree, 256 pixel probe face, a four pixel span corresponds
// to distance / 32. Beyond 150 m raise the minimum span continuously
// to eight pixels at 300 m. Use one radial cutoff so cube edges agree.
// The pivot need not lie within the mesh. Both points are render metres.
inline bool reflection_size_visible(const ScxGeometry& mesh, const std::array<float, 16>& matrix,
                                    const std::array<float, 3>& centre, const float* origin) {
  const float dx = centre[0] - origin[0];
  const float dy = centre[1] - origin[1];
  const float dz = centre[2] - origin[2];
  const float distance2 = dx * dx + dy * dy + dz * dz;
  if (distance2 <= 12.f * 12.f) return true;
  float longest2 = 0.f;
  for (int axis = 0; axis < 3; ++axis) {
    const float span = (mesh.info.bbox_max[axis] - mesh.info.bbox_min[axis]) * mesh.position_scale;
    const float* column = matrix.data() + 4 * axis;
    const float scale2 = column[0] * column[0] + column[1] * column[1] + column[2] * column[2];
    longest2 = std::max(longest2, span * span * scale2);
  }
  const float far_scale2 = std::max(1.f, distance2 / (150.f * 150.f));
  return !(longest2 > 0.f && distance2 * far_scale2 > 1024.f * longest2);
}

struct SceneReflectionFace {
  SceneFrustum frustum{};
  std::vector<SceneBatch> batches;
};

// Collect the requested faces of a single probe in one walk. A placement
// can cross several faces and retains its original order within each one.
void scene_instances_collect_reflection_batches(std::span<SceneReflectionFace> faces,
                                                const std::array<float, 3>& origin);
}  // namespace slrr
