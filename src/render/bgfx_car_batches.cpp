// Car draw reduction: identical car parts of several cars in one submit.
//
// Streamed traffic reuses a handful of car models, and every part of a car is
// its own SceneInstance drawn section by section: about 2,300 car draws a
// frame on Valo City with 100 traffic cars. Parts that share a mesh (the
// ScxGeometry cache hands every car of a model the same pointers; a deformed
// part gets its own copy), a paint texture, texture replacements and a light
// differ only by their matrix, paint colour and fade. build_car_batches
// groups them once per frame; the colour (vs_vehicle_inst), car depth, AO
// prepass and car tile passes (vs_mesh_inst) then draw a group with one
// instanced submit per section.
#include "bgfx_lib_backend.hpp"

#include "render_debug.hpp"
#include "slrr/frame_profiler.hpp"

#include <bx/math.h>

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace slrr {
namespace {

bool same_car_light(const SceneSun& a, const SceneSun& b) {
  return a.set == b.set && a.has_direction == b.has_direction &&
         std::equal(std::begin(a.diffuse), std::end(a.diffuse), std::begin(b.diffuse)) &&
         std::equal(std::begin(a.ambient), std::end(a.ambient), std::begin(b.ambient)) &&
         std::equal(std::begin(a.specular), std::end(a.specular), std::begin(b.specular)) &&
         std::equal(std::begin(a.direction), std::end(a.direction), std::begin(b.direction));
}

// What draw_instance's vehicle path reads besides the matrix, the paint
// colour (instance.color) and the fade, all of which ride per instance.
// Lamps (their own state and emissive gain), occupants, skinned meshes,
// cracked glass (per-part uniforms) and see-through parts stay alone.
bool car_batchable(const SceneInstance& instance) {
  return instance.geometry && instance.vehicle_material && !instance.light_flags &&
         !instance.occupant && !instance.gpu_skin && !instance.sky &&
         !instance.emissive_overlay && instance.opacity >= .99f &&
         instance.glass_crack[3] <= 0.f;
}

bool same_car_material(const SceneInstance& a, const SceneInstance& b) {
  return a.geometry == b.geometry && a.paint_slot == b.paint_slot &&
         a.cull_backfaces == b.cull_backfaces && a.paint_texture == b.paint_texture &&
         a.texture_replacements == b.texture_replacements &&
         same_car_light(a.lighting, b.lighting);
}

}  // namespace

void LibBgfxBackend::build_car_batches() {
  car_batch_count_ = 0;
  car_batched_parts_ = 0;
  car_batch_of_.clear();
  if (!render_debug().car_instancing) return;
  perf::Scope scope(perf::Zone::CollectInstances);
  car_batch_of_.assign(instances_.size(), 0u);
  // Candidate groups per mesh; a mesh rarely has more than a few materials.
  thread_local std::unordered_map<const ScxGeometry*, std::vector<uint32_t>> by_mesh;
  for (auto& [mesh, slots] : by_mesh) slots.clear();
  for (uint32_t index = 0; index < instances_.size(); ++index) {
    const auto& instance = instances_[index];
    if (!car_batchable(instance)) continue;
    auto& slots = by_mesh[instance.geometry.get()];
    uint32_t slot = UINT32_MAX;
    for (const uint32_t candidate : slots)
      if (same_car_material(instances_[car_batches_[candidate].leader], instance)) {
        slot = candidate;
        break;
      }
    if (slot == UINT32_MAX) {
      slot = uint32_t(car_batch_count_++);
      if (car_batches_.size() < car_batch_count_) car_batches_.emplace_back();
      car_batches_[slot].leader = index;
      car_batches_[slot].members.clear();
      slots.push_back(slot);
    }
    car_batches_[slot].members.push_back(index);
  }
  // A part with no twin this frame keeps the single-instance path. Compact
  // the groups with two or more members to the front.
  size_t kept = 0;
  for (size_t b = 0; b < car_batch_count_; ++b) {
    if (car_batches_[b].members.size() < 2) continue;
    if (kept != b) std::swap(car_batches_[kept], car_batches_[b]);
    for (const uint32_t member : car_batches_[kept].members)
      car_batch_of_[member] = uint32_t(kept + 1);
    car_batched_parts_ += uint32_t(car_batches_[kept].members.size());
    ++kept;
  }
  car_batch_count_ = kept;
  // The map keeps its keys (mesh pointers) for the next frame; drop it when a
  // scene change leaves many stale ones.
  if (by_mesh.size() > 4096) by_mesh.clear();
}

bool LibBgfxBackend::car_instance_data(bgfx::InstanceDataBuffer& idb,
                                       const SceneInstance* const* parts, size_t count,
                                       const float* post, bool paint) {
  struct CarInstance {
    float matrix[16];
    float extra[4];
  };
  static_assert(sizeof(CarInstance) == 80);
  constexpr uint16_t stride = sizeof(CarInstance);
  if (!count) return false;
  const uint32_t want = uint32_t(std::min<size_t>(count, UINT32_MAX));
  // Another encoder may allocate in between: all or nothing, so a batch is
  // never drawn in part.
  if (bgfx::getAvailInstanceDataBuffer(want, stride) < want) return false;
  bgfx::allocInstanceDataBuffer(&idb, want, stride);
  if (idb.num < want) return false;
  auto* dst = reinterpret_cast<CarInstance*>(idb.data);
  for (size_t i = 0; i < count; ++i) {
    const auto& part = *parts[i];
    if (post)
      bx::mtxMul(dst[i].matrix, part.transform.data(), post);
    else
      std::memcpy(dst[i].matrix, part.transform.data(), sizeof(dst[i].matrix));
    if (paint) {
      // draw_instance's paint: white is "no paint".
      if (part.color != 0xffffffu) {
        dst[i].extra[0] = ((part.color >> 16) & 255) / 255.f;
        dst[i].extra[1] = ((part.color >> 8) & 255) / 255.f;
        dst[i].extra[2] = (part.color & 255) / 255.f;
      } else {
        dst[i].extra[0] = dst[i].extra[1] = dst[i].extra[2] = -1.f;
      }
      dst[i].extra[3] = 1.f - std::clamp(part.fade, 0.f, 1.f);
    } else {
      // vs_mesh_inst: w above 1.5 is the night overlay's depth offset.
      dst[i].extra[0] = dst[i].extra[1] = dst[i].extra[2] = dst[i].extra[3] = 1.f;
    }
  }
  return true;
}

}  // namespace slrr
