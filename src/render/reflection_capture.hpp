#pragma once
#include <algorithm>
#include <cmath>
#include "slrr/scene_instances.hpp"
namespace slrr {
// Environment probes omit the vehicle subtree, including seated occupants.
// Independent walkers/people remain part of the reflected environment.
// The faces run on the submission thread and pool workers (#676), so this
// reads the frozen world's flag (scene_instances_freeze_passes), never the
// GameRef tree.
inline bool reflection_capture_visible(const SceneInstance &object) {
  return !(object.sky || object.vehicle_material || object.vehicle_subtree);
}
// Whether an instance's bounding sphere reaches one reflection face (#650).
// The faces of a frame share one collection made inside a box around the
// capture origin; each face drops what lies outside its own frustum. The
// sphere encloses the scaled mesh box, so the test never drops a visible
// instance.
inline bool reflection_face_visible(const SceneInstance &object,
                                    const SceneFrustum &frustum) {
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
  const float radius = std::sqrt(half2 * stretch2) + .5f;
  float centre[3];
  for (int axis = 0; axis < 3; ++axis)
    centre[axis] = m[axis] * local[0] + m[4 + axis] * local[1] + m[8 + axis] * local[2] +
                   m[12 + axis];
  for (const auto &plane : frustum)
    if (plane[0] * centre[0] + plane[1] * centre[1] + plane[2] * centre[2] + plane[3] < -radius)
      return false;
  return true;
}
} // namespace slrr
