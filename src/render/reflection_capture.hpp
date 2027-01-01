#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include "slrr/scene_instances.hpp"
#include "slrr/scene_reflection.hpp"
namespace slrr {
// Environment probes omit the vehicle subtree, including seated occupants.
// Independent walkers/people remain part of the reflected environment.
// The faces run on the submission thread and pool workers (#676), so this
// reads the frozen world's flag (scene_instances_freeze_passes), never the
// GameRef tree.
inline bool reflection_capture_visible(const SceneInstance &object) {
  return !(object.sky || object.vehicle_material || object.vehicle_subtree);
}
// The faces submitted this frame share one origin and one set of
// bounds. Only the frustum test depends on which face is drawing.
struct ReflectionBounds {
  std::array<float, 3> centre{};
  float radius = 0.f;

  bool visible(const SceneFrustum &frustum) const {
    for (const auto &plane : frustum)
      if (plane[0] * centre[0] + plane[1] * centre[1] + plane[2] * centre[2] + plane[3] < -radius)
        return false;
    return true;
  }
};

inline bool reflection_bounds(const SceneInstance &object, const float* origin, ReflectionBounds &out) {
  if (!object.geometry) return false;
  const auto &info = object.geometry->info;
  const float scale = object.geometry->position_scale;
  const auto &m = object.transform;
  float local[3], half2 = 0.f;
  for (int axis = 0; axis < 3; ++axis) {
    local[axis] = (info.bbox_min[axis] + info.bbox_max[axis]) * .5f * scale;
    const float half = (info.bbox_max[axis] - info.bbox_min[axis]) * .5f * scale;
    half2 += half * half;
  }
  local[2] = -local[2];
  float stretch2 = 0.f;
  for (int col = 0; col < 3; ++col)
    stretch2 = std::max(stretch2, m[col * 4] * m[col * 4] + m[col * 4 + 1] * m[col * 4 + 1] +
                                      m[col * 4 + 2] * m[col * 4 + 2]);
  out.radius = std::sqrt(half2 * stretch2) + .5f;
  for (int axis = 0; axis < 3; ++axis)
    out.centre[axis] = m[axis] * local[0] + m[4 + axis] * local[1] + m[8 + axis] * local[2] +
                       m[12 + axis];
  return reflection_size_visible(*object.geometry, m, out.centre, origin);
}
} // namespace slrr
