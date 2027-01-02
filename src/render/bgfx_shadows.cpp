// Active cached map/garage shadows and vehicle depth maps.
#include "bgfx_lib_backend.hpp"
#include "depth_cell_mesh.hpp"
#include "point_shadows.hpp"
#include "shadow_quality.hpp"
#include "shadow_cascades.hpp"
#include "slrr/debug_stats.hpp"
#include "slrr/frame_profiler.hpp"
#include "slrr/job_system.hpp"
#include "slrr/particle_cloud.hpp"

#include <bx/math.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <utility>
#include <cstring>

#include "slrr/part_config.hpp"
#include "slrr/part_runtime.hpp"

namespace slrr {
namespace {
uint32_t skin_palette_hash(const std::vector<float> &palette) {
  uint32_t hash = 2166136261u;
  for (const float value : palette) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    hash = (hash ^ bits) * 16777619u;
  }
  return hash;
}

// A cache refresh can produce the same ordered placements. Compare only
// then, without copying their matrices or treating a new list as a redraw.
bool same_sun_placements(const std::shared_ptr<const std::vector<SceneBatch>>& previous,
                         const std::shared_ptr<const std::vector<SceneBatch>>& current) {
  if (previous == current) return true;
  if (!previous || !current || previous->size() != current->size()) return false;
  for (size_t i = 0; i < current->size(); ++i) {
    const auto& a = (*previous)[i];
    const auto& b = (*current)[i];
    if (a.geometry != b.geometry || a.instances.size() != b.instances.size()) return false;
    for (size_t j = 0; j < a.instances.size(); ++j)
      if (a.instances[j].transform != b.instances[j].transform) return false;
  }
  return true;
}
} // namespace

LibBgfxBackend::InteriorCasters LibBgfxBackend::collect_interior_casters() {
  InteriorCasters out;
  out.stamps.reserve(instances_.size());
  out.objects.reserve(instances_.size());
  for (const auto& instance : instances_) {
    if (!instance.geometry || instance.sky || instance.light_flags || instance.emissive_overlay ||
        (instance.vehicle_material && !debug_overlay_.render_options().shadows)) continue;
    auto& part = cache_scene_mesh(instance.geometry, instance.key, false, instance.deformed);
    if (!bgfx::isValid(part.ibh)) continue;
    auto vertex = part.vbh;
    auto revision = instance.geometry->revision;
    if (instance.gpu_skin) {
      if (!frame_debug().skinned_casters || instance.skin.size() < 48 * 16 ||
          !bgfx::isValid(ao_skin_depth_program_) || instance.opacity < .99f) continue;
      if (!bgfx::isValid(part.skin_vbh)) upload_skin(part);
      vertex = part.skin_vbh;
      // The mesh and its placement can stay fixed while the limbs move.
      revision ^= skin_palette_hash(instance.skin);
    }
    if (!bgfx::isValid(vertex)) continue;
    out.objects.push_back(&instance);
    out.stamps.push_back({instance.geometry.get(), revision, vertex.idx,
                          part.ibh.idx, instance.transform});
  }
  return out;
}

void LibBgfxBackend::draw_interior_casters(uint16_t view, const InteriorCasters& casters,
                                          const SceneFrustum* frustum, const float* origin,
                                          bool aperture_pass) {
  float post[16];
  if (origin) bx::mtxTranslate(post, -origin[0], -origin[1], -origin[2]);
  const auto relative = [&](const SceneInstance& item) {
    auto m = item.transform;
    if (origin)
      for (int i = 0; i < 3; ++i) m[12+i] -= origin[i];
    return m;
  };
  std::vector<const SceneInstance*> members;
  for (const auto* item : casters.objects) {
    // The interior sun uses a separate aperture shader setup on the room.
    if (aperture_pass && !item->vehicle_material && !item->gpu_skin) continue;
    const auto& part = instance_meshes_.at(item->geometry.get());
    const auto* batch = bgfx::isValid(inst_shadow_program_) ? car_batch_of(*item) : nullptr;
    if (batch && item != &instances_[batch->leader]) continue;
    members.clear();
    const auto add = [&](const SceneInstance& candidate) {
      // A bind-pose box can miss a posed arm or leg.
      if (frustum && !candidate.gpu_skin &&
          !shadow_bounds_visible(*candidate.geometry, relative(candidate), *frustum)) return;
      members.push_back(&candidate);
    };
    if (batch) {
      for (const auto index : batch->members) add(instances_[index]);
    } else add(*item);
    if (members.empty()) continue;
    bgfx::InstanceDataBuffer idb{};
    const bool instanced = members.size() > 1 &&
        car_instance_data(idb, members.data(), members.size(), origin ? post : nullptr, false);
    for (const auto& group : part.shadow_groups) {
      const auto surface = scx_surface(part.geo.info.version, group);
      if (surface.blend) continue;
      const float threshold = !surface.cutout ? -1.f :
          part.geo.info.version == 4 ? group.alpha_reference / 255.f : .5f;
      const float params[4] = {0, threshold, float(group.base_map.channel), 0};
      const auto slot = group.texture_index;
      const auto texture = slot < part.tex.size() && bgfx::isValid(part.tex[slot])
          ? part.tex[slot] : white_tex_;
      for (const auto* member : members) {
        set_shadow_caster_params(params);
        enc()->setTexture(0, s_tex_, texture);
        if (instanced) enc()->setInstanceDataBuffer(&idb, 0, idb.num);
        else enc()->setTransform(relative(*member).data());
        if (item->gpu_skin) enc()->setUniform(u_skin_bones_, item->skin.data(), 48);
        enc()->setVertexBuffer(0, item->gpu_skin ? part.skin_vbh : part.vbh);
        enc()->setIndexBuffer(part.shadow_ibh(), group.index_start, group.index_count);
        enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
        set_draw_kind(member);
        submit_counted(view, instanced ? inst_shadow_program_ :
            item->gpu_skin ? ao_skin_depth_program_ : static_shadow_program_);
        if (instanced) break;
      }
    }
  }
}

void LibBgfxBackend::update_fixture_shadows(const VideoOptions &video) {
  ++light_uniform_revision_;
  bool was_active = fixture_shadow_active_;
  fixture_shadow_active_ = false;
  // The open showroom has fixtures but no registered scenery lights.
  // Never borrow their atlas on a map where they can use it.
  if (fixture_lights_.empty() || (!garage_ && scene_.scenery_registered) || video.shadows == 0 ||
      !frame_debug().fixture_shadows ||
      !debug_overlay_.render_options().map_shadows) {
    fixture_shadow_casters_.clear();
    return;
  }
  // Reserve one tile per shadowed spot or rectangle. Additional points
  // get either all six faces or none, never a partial cube. An unshadowed
  // light still contributes its direct illumination.
  fixture_shadow_slots_.fill(-1);
  std::array<const FixtureLight*, kFixtureTiles> sources{};
  size_t tiles = 0;
  for (bool points : {false, true}) {
    const size_t faces = points ? 6 : 1;
    for (size_t i = 0; i < fixture_lights_.size() && i < kFixtureLights; ++i) {
      const auto& light = fixture_lights_[i];
      if (!light.casts_shadows || (light.kind == FixtureLight::Kind::Point) != points ||
          tiles + faces > kFixtureTiles) continue;
      fixture_shadow_slots_[i] = int(tiles);
      for (size_t face = 0; face < faces; ++face)
        sources[tiles++] = &light;
    }
  }
  if (!tiles) {
    fixture_shadow_casters_.clear();
    return;
  }
  const uint16_t tile=local_shadow_resolution(frame_debug(), frame_graphics()),width=tile*4,height=tile*3;
  if(bgfx::isValid(fixture_shadow_fb_) && fixture_shadow_tile_!=tile) {
    bgfx::destroy(fixture_shadow_fb_);fixture_shadow_fb_=BGFX_INVALID_HANDLE;
    fixture_shadow_tex_=BGFX_INVALID_HANDLE;was_active=false;
  }
  fixture_shadow_tile_=tile;
  if (!bgfx::isValid(fixture_shadow_fb_)) {
    const auto depth = bgfx::createTexture2D(
        width, height, false, 1, bgfx::TextureFormat::D32F,
        BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(depth))
      return;
    fixture_shadow_fb_ = bgfx::createFrameBuffer(1, &depth, true);
    if (!bgfx::isValid(fixture_shadow_fb_)) {
      bgfx::destroy(depth);
      return;
    }
    fixture_shadow_tex_ = depth;
  }
  std::array<std::array<float, 16>, kFixtureTiles> views{}, projections{};
  fixture_shadow_matrices_ = {};
  const auto *caps = bgfx::getCaps();
  const float crop[16] = {.5f,
                          0,
                          0,
                          0,
                          0,
                          caps->originBottomLeft ? .5f : -.5f,
                          0,
                          0,
                          0,
                          0,
                          caps->homogeneousDepth ? .5f : 1.f,
                          0,
                          .5f,
                          .5f,
                          caps->homogeneousDepth ? .5f : 0.f,
                          1};
  const bx::Vec3 axes[] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};
  size_t point_face = 0;
  for (size_t i = 0; i < tiles; ++i) {
    const auto &light = *sources[i];
    const bx::Vec3 position{light.position[0], light.position[1],
                            light.position[2]};
    const bool point = light.kind == FixtureLight::Kind::Point;
    const auto direction = point ? axes[point_face++ % 6] :
        bx::Vec3{light.direction[0], light.direction[1], light.direction[2]};
    const bx::Vec3 up =
        std::abs(direction.y) > .98f ? bx::Vec3{0, 0, 1} : bx::Vec3{0, 1, 0};
    bx::mtxLookAt(views[i].data(), position, bx::add(position, direction), up);
    // A rectangle uses a single perspective map at its centre.
    const float fov = point ? 90.f : light.kind == FixtureLight::Kind::Rect ? 170.f :
        2.f * std::acos(light.outer_cos) * 57.2957795f;
    bx::mtxProj(projections[i].data(), fov, 1.f, .05f, light.range, caps->homogeneousDepth);
    float clip[16];
    bx::mtxMul(clip, views[i].data(), projections[i].data());
    bx::mtxMul(fixture_shadow_matrices_[i].data(), clip, crop);
  }
  auto casters = collect_interior_casters();
  auto& stamps = casters.stamps;
  fixture_shadow_active_ = true;
  if (was_active && frame_debug().shadow_caching &&
      fixture_cached_matrices_ == fixture_shadow_matrices_ &&
      stamps == fixture_shadow_casters_)
    return;
  for (size_t i = 0; i < tiles; ++i) {
    const uint16_t view = uint16_t(128 + i);
    bgfx::setViewFrameBuffer(view, fixture_shadow_fb_);
    bgfx::setViewRect(view, uint16_t(i % 4 * tile), uint16_t(i / 4 * tile),
                      tile, tile);
    bgfx::setViewClear(view, BGFX_CLEAR_DEPTH, 0, 1.f);
    bgfx::setViewTransform(view, views[i].data(), projections[i].data());
    enc()->touch(view);
    const auto frustum = view_frustum(views[i].data(), projections[i].data());
    draw_interior_casters(view, casters, &frustum, nullptr);
  }
  fixture_shadow_casters_ = std::move(stamps);
  fixture_cached_matrices_ = fixture_shadow_matrices_;
  ++fixture_shadow_revision_;
}

// Street lamp shadows (#237). Outside garages the fixture atlas is free: the
// nearest kLampShadows scenery lamps each get one tile with a downward
// 150-degree perspective projection. A lamp hangs above the street and lights
// mostly downward, so one projection covers the ground out to about 3.7 times
// its height (29 m for the 7.8 m lamp_base, where its light is about a tenth
// of the peak) for one depth pass, instead of the five or six passes of a
// cube. The shader fades the shadow out at the tile rim.
void LibBgfxBackend::update_lamp_shadows(const VideoOptions &video) {
  ++light_uniform_revision_;
  lamp_shadow_atlas_bound_ = false;
  lamp_shadow_count_ = 0;
  const auto free_slots = [&] {
    for (auto &slot : lamp_shadow_slots_) slot = {};
    car_shadow_tiles_.clear();
    car_shadow_stamps_.clear();
    car_shadow_valid_ = false;
  };
  // No tiles while the lamps are faint or the sun still casts shadows
  // (#271): a lamp shadow beside a sun shadow reads as a doubled shadow.
  const auto& sun = env_.sun_state;
  const float night = sun.night;
  if (garage_ || night < kLampShadowNightMin || sun.shadowing || !scene_.scenery_registered ||
      video.shadows == 0 ||
      !frame_debug().lamp_shadows || !frame_debug().lamp_lighting ||
      !frame_graphics().street_lamps ||
      !debug_overlay_.render_options().map_shadows ||
      !frame_graphics().local_lights ||
      !bgfx::isValid(static_shadow_program_)) {
    free_slots();
    lamp_shadow_clock_ = -1.0;
    return;
  }
  perf::Scope perf_scope(perf::Zone::Shadows);
  perf::Scope detail_scope(perf::Zone::LampShadows);
  // Lamps added here at full power fade with the darkness too (#271).
  const uint16_t tile = local_shadow_resolution(frame_debug(), frame_graphics());
  if (bgfx::isValid(fixture_shadow_fb_) && fixture_shadow_tile_ != tile) {
    bgfx::destroy(fixture_shadow_fb_);
    fixture_shadow_fb_ = BGFX_INVALID_HANDLE;
    fixture_shadow_tex_ = BGFX_INVALID_HANDLE;
    free_slots();
  }
  fixture_shadow_tile_ = tile;
  if (!bgfx::isValid(fixture_shadow_fb_)) {
    const auto depth = bgfx::createTexture2D(
        uint16_t(tile * 4), uint16_t(tile * 3), false, 1, bgfx::TextureFormat::D32F,
        BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(depth)) return;
    fixture_shadow_fb_ = bgfx::createFrameBuffer(1, &depth, true);
    if (!bgfx::isValid(fixture_shadow_fb_)) {
      bgfx::destroy(depth);
      return;
    }
    fixture_shadow_tex_ = depth;
    free_slots();
  }
  // The garage fixtures may have drawn into the atlas since the last frame.
  if (fixture_shadow_active_) free_slots();
  // Fade step: real time, so the fade does not depend on the frame rate.
  float dt = lamp_shadow_dt_override_;
  if (dt < 0.f) {
    const double now = std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    dt = lamp_shadow_clock_ < 0.0 ? 0.f
                                  : float(std::clamp(now - lamp_shadow_clock_, 0.0, .1));
    lamp_shadow_clock_ = now;
  }
  const float step = dt / kLampShadowFade;
  const auto find_lamp = [&](const void *source) {
    for (size_t i = 0; i < scenery_lamps_.size(); ++i)
      if (scenery_lamps_[i].source == source) return int(i);
    return -1;
  };
  // Candidates: lamps whose light reaches the focus (the followed car, else
  // the camera), nearest first. Not the camera frustum and not the camera
  // direction: a car's shadows must stay put while the camera turns.
  const std::array<float, 3> focus =
      lamp_focus_valid_ ? std::array<float, 3>{lamp_focus_[0], lamp_focus_[1], -lamp_focus_[2]}
                        : std::array<float, 3>{cull_eye_[0], cull_eye_[1], -cull_eye_[2]};
  const auto candidates = scenery_lights_near(scene_.scenery, focus, kLampShadowReach, kLightGroupCity);
  const auto find_candidate = [&](const void *source) {
    for (size_t i = 0; i < candidates.size(); ++i)
      if (candidates[i].source == source) return int(i);
    return -1;
  };
  // Debug budget (#243): fewer shadowed lamps; extra held slots fade out.
  // The saved option (#377) sets the default; the debug budget can lower it.
  const int saved_lamps = std::clamp(frame_graphics().shadowed_lamps, 0, int(kLampShadows));
  const size_t shadow_budget = size_t(std::min(saved_lamps,
      render_debug_budget(frame_debug().shadowed_lamps, int(kLampShadows), int(kLampShadows))));
  // 1. Held lamps keep their slot while their light still reaches the focus.
  for (auto &slot : lamp_shadow_slots_) {
    if (!slot.source) continue;
    slot.hold += dt;
    const int index = find_candidate(slot.source);
    if (index < 0 || shadow_budget == 0) slot.wanted = false;
    else slot.distance = candidates[size_t(index)].distance;
  }
  // A smaller (debug) budget releases the farthest held lamps.
  for (;;) {
    LampShadowSlot *farthest = nullptr;
    size_t wanted = 0;
    for (auto &slot : lamp_shadow_slots_)
      if (slot.source && slot.wanted) {
        ++wanted;
        if (!farthest || slot.distance > farthest->distance) farthest = &slot;
      }
    if (wanted <= shadow_budget || !farthest) break;
    farthest->wanted = false;
  }
  // 2. Priority with hysteresis: replace the farthest held lamp only by a
  //    clearly nearer one, after a minimum hold, one swap per frame.
  {
    LampShadowSlot *worst = nullptr;
    for (auto &slot : lamp_shadow_slots_)
      if (slot.source && slot.wanted && (!worst || slot.distance > worst->distance)) worst = &slot;
    const SceneryLightPick *best = nullptr;
    for (const auto &candidate : candidates)
      if (std::none_of(lamp_shadow_slots_.begin(), lamp_shadow_slots_.end(),
                       [&](const LampShadowSlot &slot) { return slot.source == candidate.source; })) {
        best = &candidate;
        break;
      }
    const size_t wanted = size_t(std::count_if(lamp_shadow_slots_.begin(), lamp_shadow_slots_.end(),
        [](const LampShadowSlot &slot) { return slot.source && slot.wanted; }));
    if (worst && best && wanted >= shadow_budget && worst->hold >= kLampShadowHold &&
        best->distance < kLampShadowSwitchRatio * worst->distance &&
        worst->distance - best->distance > kLampShadowSwitchMargin)
      worst->wanted = false;
  }
  // 3. Fade: wanted lamps toward full strength, released ones toward zero.
  for (auto &slot : lamp_shadow_slots_) {
    if (!slot.source) continue;
    slot.weight = std::clamp(slot.weight + (slot.wanted ? step : -step), 0.f, 1.f);
    if (!slot.wanted && slot.weight <= 0.f) slot = {};
  }
  const auto *caps = bgfx::getCaps();
  const float crop[16] = {.5f, 0, 0, 0,
                          0, caps->originBottomLeft ? .5f : -.5f, 0, 0,
                          0, 0, caps->homogeneousDepth ? .5f : 1.f, 0,
                          .5f, .5f, caps->homogeneousDepth ? .5f : 0.f, 1};
  const auto projection_of = [&](const std::array<float, 3> &p, float range,
                                 float *view, float *proj) {
    const bx::Vec3 position{p[0], p[1], p[2]};
    bx::mtxLookAt(view, position, bx::add(position, bx::Vec3{0, -1, 0}),
                  bx::Vec3{0, 0, 1});
    bx::mtxProj(proj, kLampShadowFov, 1.f, kLampShadowNear, range,
                caps->homogeneousDepth);
  };
  // 4. Fill: the nearest unassigned candidates while fewer than kLampShadows
  //    lamps are wanted and a slot is free.
  for (const auto &candidate : candidates) {
    const size_t wanted = size_t(std::count_if(lamp_shadow_slots_.begin(), lamp_shadow_slots_.end(),
        [](const LampShadowSlot &slot) { return slot.source && slot.wanted; }));
    if (wanted >= shadow_budget) break;
    const bool assigned = std::any_of(lamp_shadow_slots_.begin(), lamp_shadow_slots_.end(),
        [&](const LampShadowSlot &slot) { return slot.source == candidate.source; });
    if (assigned || !candidate.source) continue;
    LampLight lamp;
    lamp.position = candidate.position;
    lamp.color = candidate.color;
    lamp.attenuation = candidate.attenuation;
    lamp.intensity = candidate.intensity * night;
    lamp.range = candidate.range;
    lamp.source = candidate.source;
    const auto free = std::find_if(lamp_shadow_slots_.begin(), lamp_shadow_slots_.end(),
        [](const LampShadowSlot &slot) { return !slot.source; });
    // Every slot busy: the wanted lamp waits until a fading slot frees.
    if (free == lamp_shadow_slots_.end()) break;
    LampShadowSlot slot;
    slot.source = lamp.source;
    slot.position = lamp.position;
    slot.range = lamp.range;
    slot.wanted = true;
    slot.weight = std::min(step, 1.f); // fades in from zero: no pop
    slot.distance = candidate.distance;
    slot.lamp = lamp;
    // Static scenery inside this lamp's projection, collected once. The
    // ground POLY (city-wide, also buildings) does not cast: it would cost
    // its whole mesh per lamp and its streets only receive. Meshes whose box
    // holds the lamp are its own housing and pole, which would black it out.
    float view[16], proj[16];
    projection_of(slot.position, slot.range, view, proj);
    const auto frustum = view_frustum(view, proj);
    const auto holds_lamp = [&](const ScxGeometry &geo, const std::array<float, 16> &m) {
      float lower[3], upper[3];
      if (!shadow_bounds_box(geo, m, lower, upper)) return false;
      for (int axis = 0; axis < 3; ++axis)
        if (slot.position[axis] < lower[axis] - .5f || slot.position[axis] > upper[axis] + .5f)
          return false;
      return true;
    };
    for (auto &instance : scene_instances_collect_casters(&frustum)) {
      if (!instance.geometry || instance.sky || instance.vehicle_material || instance.occupant ||
          instance.gpu_skin || instance.light_flags || instance.emissive_overlay ||
          instance.geometry->ground_polygons || instance.opacity < .99f ||
          holds_lamp(*instance.geometry, instance.transform) ||
          !shadow_bounds_visible(*instance.geometry, instance.transform, frustum))
        continue;
      cache_scene_mesh(instance.geometry, nullptr, false);
      slot.statics.push_back(std::move(instance));
    }
    std::vector<SceneBatch> batches;
    scene_instances_collect_batches(&frustum, batches);
    for (auto &batch : batches) {
      if (!batch.geometry) continue;
      SceneBatch kept;
      kept.geometry = batch.geometry;
      kept.lighting = batch.lighting;
      for (const auto &instance : batch.instances)
        if (!holds_lamp(*batch.geometry, instance.transform) &&
            shadow_bounds_visible(*batch.geometry, instance.transform, frustum))
          kept.instances.push_back(instance);
      if (kept.instances.empty()) continue;
      cache_scene_mesh(kept.geometry, nullptr, true);
      slot.static_batches.push_back(std::move(kept));
    }
    *free = std::move(slot);
    ++lamp_shadow_assignments_;
  }
  const bool conservative = (caps->supported & BGFX_CAPS_CONSERVATIVE_RASTER) != 0;
  const auto submit_groups = [&](uint16_t view, const ScenePart &part,
                                 const std::array<float, 16> &transform,
                                 const SceneInstance *skinned) {
    for (const auto &group : part.shadow_groups) {
      const auto surface = scx_surface(part.geo.info.version, group);
      if (surface.blend) continue;
      const float threshold = !surface.cutout ? -1.f
                              : part.geo.info.version == 4 ? group.alpha_reference / 255.f
                                                           : .5f;
      const float params[4] = {0, threshold, float(group.base_map.channel), 0};
      set_shadow_caster_params(params);
      const auto slot = group.texture_index;
      enc()->setTexture(0, s_tex_, slot < part.tex.size() && bgfx::isValid(part.tex[slot])
                                      ? part.tex[slot] : white_tex_);
      enc()->setTransform(transform.data());
      if (skinned) {
        enc()->setUniform(u_skin_bones_, skinned->skin.data(), 48);
        enc()->setVertexBuffer(0, part.skin_vbh);
      } else {
        enc()->setVertexBuffer(0, part.vbh);
      }
      enc()->setIndexBuffer(part.shadow_ibh(), group.index_start, group.index_count);
      enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS |
                     (conservative ? BGFX_STATE_CONSERVATIVE_RASTER : 0));
      submit_counted(view, skinned ? ao_skin_depth_program_ : static_shadow_program_);
    }
  };
  // Car tiles: the shadowed lamps (#608: one shadow per shadowed lamp, not
  // one from every lamp reaching the car, which multiplied the car's shadow)
  // whose light reaches the cover sphere around the followed car, nearest
  // first, up to kCarShadowTiles. A tile follows its slot's fade. Strength fades over
  // kCarShadowFade metres before the reach (or the first lamp past the
  // budget), so a lamp gains or loses its car shadow where its light on the
  // car is near zero.
  const size_t car_budget = size_t(render_debug_budget(frame_debug().car_tiles,
      int(kCarShadowTiles), int(kCarShadowTiles)));
  const bool car_shadows = lamp_focus_valid_ && debug_overlay_.render_options().shadows &&
                           frame_debug().car_lamp_tiles && car_budget > 0;
  const std::array<float, 3> car_center{focus[0], focus[1] + 1.f, focus[2]};
  const auto covered_by_car_tiles = [&](const SceneInstance &instance) {
    if (!car_shadows) return false;
    float lower[3], upper[3];
    if (!shadow_bounds_box(*instance.geometry, instance.transform, lower, upper)) return false;
    float d2 = 0.f;
    for (int axis = 0; axis < 3; ++axis) {
      const float c = .5f * (lower[axis] + upper[axis]) - car_center[axis];
      d2 += c * c;
    }
    return d2 < kCarShadowCover * kCarShadowCover;
  };
  car_shadow_tiles_.clear();
  const auto slot_weight = [&](const void *source) {
    for (const auto &slot : lamp_shadow_slots_)
      if (slot.source && slot.source == source) return slot.weight;
    return 0.f;
  };
  if (car_shadows) {
    std::vector<const SceneryLightPick *> reach;
    for (const auto &candidate : candidates) {
      if (!(slot_weight(candidate.source) > 0.f)) continue;
      const float dx = candidate.position[0] - car_center[0];
      const float dy = candidate.position[1] - car_center[1];
      const float dz = candidate.position[2] - car_center[2];
      const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
      if (d < candidate.range + kCarShadowCover) reach.push_back(&candidate);
    }
    float cut = kSceneryLightMaxRange + kCarShadowCover;
    if (reach.size() > car_budget) {
      cut = reach[car_budget]->distance;
      reach.resize(car_budget);
    }
    for (const auto *candidate : reach) {
      const float t = std::clamp((std::min(cut, candidate->range + kCarShadowCover) -
                                  candidate->distance) / kCarShadowFade, 0.f, 1.f);
      CarShadowTile tile;
      tile.source = candidate->source;
      tile.strength = t * t * (3.f - 2.f * t) * slot_weight(candidate->source);
      if (tile.strength <= 0.f) continue;
      const bx::Vec3 eye{candidate->position[0], candidate->position[1], candidate->position[2]};
      const bx::Vec3 at{car_center[0], car_center[1], car_center[2]};
      const auto delta = bx::sub(at, eye);
      const float d = bx::length(delta);
      const auto dir = bx::normalize(delta);
      const bx::Vec3 up = std::abs(dir.y) > .98f ? bx::Vec3{0, 0, 1} : bx::Vec3{0, 1, 0};
      bx::mtxLookAt(tile.view.data(), eye, at, up);
      const float half = d > kCarShadowCover ? std::asin(kCarShadowCover / d) : 1.48f;
      bx::mtxProj(tile.proj.data(), std::min(2.f * half * 57.2957795f, 170.f), 1.f,
                  std::max(.1f, d - kCarShadowCover), candidate->range, caps->homogeneousDepth);
      float clip[16];
      bx::mtxMul(clip, tile.view.data(), tile.proj.data());
      bx::mtxMul(tile.sample.data(), clip, crop);
      tile.lamp.position = candidate->position;
      tile.lamp.color = candidate->color;
      tile.lamp.attenuation = candidate->attenuation;
      tile.lamp.intensity = candidate->intensity * night;
      tile.lamp.range = candidate->range;
      tile.lamp.source = candidate->source;
      car_shadow_tiles_.push_back(tile);
    }
  }
  if (!car_shadow_tiles_.empty()) {
    // Casters: the vehicles in the cover sphere, all tiles together.
    std::vector<const SceneInstance *> cars;
    std::vector<ShadowCasterStamp> stamps;
    for (const auto &instance : instances_) {
      if (!instance.geometry || !instance.vehicle_material || instance.light_flags ||
          instance.opacity < .99f || !covered_by_car_tiles(instance))
        continue;
      const auto found = instance_meshes_.find(instance.geometry.get());
      if (found == instance_meshes_.end() || !bgfx::isValid(found->second.vbh) ||
          !bgfx::isValid(found->second.ibh))
        continue;
      cars.push_back(&instance);
      stamps.push_back({instance.geometry.get(), instance.geometry->revision,
                        found->second.vbh.idx, found->second.ibh.idx, instance.transform});
    }
    // No vehicle in the sphere (car hidden, cockpit-only): no car tiles.
    if (cars.empty()) car_shadow_tiles_.clear();
    // The tile matrices are part of the cache key (lamp set and car pose).
    for (const auto &tile : car_shadow_tiles_)
      stamps.push_back({nullptr, 0, 0, 0, tile.sample});
    if (!car_shadow_tiles_.empty() && (!car_shadow_valid_ || stamps != car_shadow_stamps_ ||
                                       !frame_debug().shadow_caching)) {
      const uint16_t half = uint16_t(tile / 2);
      bgfx::setViewFrameBuffer(kCarShadowView, fixture_shadow_fb_);
      bgfx::setViewRect(kCarShadowView, 0, uint16_t(2 * tile), uint16_t(4 * tile), tile);
      bgfx::setViewClear(kCarShadowView, BGFX_CLEAR_DEPTH, 0, 1.f);
      float identity[16];
      bx::mtxIdentity(identity);
      bgfx::setViewTransform(kCarShadowView, identity, identity);
      // Identical car parts (car draw reduction): a batch's members in the
      // cover sphere go in one instanced submit per section and tile.
      std::vector<std::vector<const SceneInstance *>> casters;
      {
        std::unordered_map<const CarBatch *, size_t> slot_of;
        const bool batched = bgfx::isValid(inst_shadow_program_);
        for (const auto *car : cars) {
          const auto *batch = batched ? car_batch_of(*car) : nullptr;
          if (!batch) {
            casters.push_back({car});
            continue;
          }
          const auto [slot, added] = slot_of.try_emplace(batch, casters.size());
          if (added) casters.emplace_back();
          casters[slot->second].push_back(car);
        }
      }
      // The tile draws are one job (#270): it may run on a worker encoder.
      const bool bottom_left = caps->originBottomLeft;
      queue_or_run([this, casters, tile, half, bottom_left] {
      enc()->touch(kCarShadowView);
      for (size_t k = 0; k < car_shadow_tiles_.size(); ++k) {
        const auto &tile_info = car_shadow_tiles_[k];
        const int column = int(k % 8), row = int(k / 8);
        // Clip remap into this quarter of the view rect, plus a scissor.
        float remap[16];
        bx::mtxIdentity(remap);
        remap[0] = .125f;
        remap[12] = -1.f + .125f + .25f * float(column);
        remap[5] = .5f;
        remap[13] = bottom_left ? -.5f + float(row) : .5f - float(row);
        float view_proj[16], to_tile[16];
        bx::mtxMul(view_proj, tile_info.view.data(), tile_info.proj.data());
        bx::mtxMul(to_tile, view_proj, remap);
        for (const auto &caster : casters) {
          const auto *instance = caster.front();
          const bool instanced = car_batch_of(*instance) != nullptr;
          float model[16];
          bx::mtxMul(model, instance->transform.data(), to_tile);
          bgfx::InstanceDataBuffer idb{};
          if (instanced && !car_instance_data(idb, caster.data(), caster.size(), to_tile, false))
            continue;
          const auto &part = instance_meshes_.at(instance->geometry.get());
          for (const auto &group : part.shadow_groups) {
            const auto surface = scx_surface(part.geo.info.version, group);
            if (surface.blend) continue;
            const float params[4] = {0, -1.f, 0, 0};
            set_shadow_caster_params(params);
            enc()->setTexture(0, s_tex_, white_tex_);
            if (instanced) enc()->setInstanceDataBuffer(&idb, 0, idb.num);
            else enc()->setTransform(model);
            enc()->setVertexBuffer(0, part.vbh);
            enc()->setIndexBuffer(part.shadow_ibh(), group.index_start, group.index_count);
            enc()->setScissor(uint16_t(column * half), uint16_t(2 * tile + row * half), half, half);
            // No conservative raster here (#595): it writes every touched
            // texel with depth extrapolated off the triangle, nearer the lamp
            // than the body. The body is caster and receiver of this tight
            // tile, so those texels shadowed it in scattered blocks at night.
            enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
            set_draw_kind(DrawKind::Car);
            submit_counted(kCarShadowView, instanced ? inst_shadow_program_ : static_shadow_program_);
          }
        }
      }
      });
      car_shadow_stamps_ = std::move(stamps);
      car_shadow_valid_ = true;
      ++car_shadow_redraws_;
    }
  } else {
    car_shadow_valid_ = false;
    car_shadow_stamps_.clear();
  }
  std::vector<size_t> shadowed; // slots
  for (size_t s = 0; s < kLampShadowSlots; ++s) {
    auto &slot = lamp_shadow_slots_[s];
    if (!slot.source) continue;
    float view[16], proj[16], clip[16];
    projection_of(slot.position, slot.range, view, proj);
    bx::mtxMul(clip, view, proj);
    bx::mtxMul(slot.sample.data(), clip, crop);
    const auto frustum = view_frustum(view, proj);
    // Dynamic casters from the main view: vehicles (the player car too) and
    // characters with complete palettes. Their stamps decide the redraw.
    std::vector<ShadowCasterStamp> stamps;
    std::vector<const SceneInstance *> dynamic;
    for (const auto &instance : instances_) {
      if (!instance.geometry || instance.sky || instance.light_flags ||
          instance.emissive_overlay || instance.opacity < .99f)
        continue;
      const auto found = instance_meshes_.find(instance.geometry.get());
      if (found == instance_meshes_.end() || !bgfx::isValid(found->second.ibh)) continue;
      if (instance.gpu_skin) {
        if (instance.skin.size() < 48u * 16u || !bgfx::isValid(found->second.skin_vbh) ||
            !bgfx::isValid(ao_skin_depth_program_) || !frame_debug().skinned_casters)
          continue;
        // Skinned bounds are the rest pose: cull by distance instead.
        const float dx = instance.transform[12] - slot.position[0];
        const float dy = instance.transform[13] - slot.position[1];
        const float dz = instance.transform[14] - slot.position[2];
        if (dx * dx + dy * dy + dz * dz > (slot.range + 3.f) * (slot.range + 3.f)) continue;
        stamps.push_back({instance.geometry.get(), instance.geometry->revision,
                          found->second.skin_vbh.idx, found->second.ibh.idx, instance.transform});
        stamps.back().revision ^= skin_palette_hash(instance.skin);
      } else if (instance.vehicle_material) {
        if (!debug_overlay_.render_options().shadows || !bgfx::isValid(found->second.vbh) ||
            !shadow_bounds_visible(*instance.geometry, instance.transform, frustum) ||
            covered_by_car_tiles(instance))
          continue;
        stamps.push_back({instance.geometry.get(), instance.geometry->revision,
                          found->second.vbh.idx, found->second.ibh.idx, instance.transform});
      } else {
        continue;
      }
      dynamic.push_back(&instance);
    }
    shadowed.push_back(s);
    if (slot.valid && stamps == slot.stamps && frame_debug().shadow_caching) continue;
    const uint16_t view_id = uint16_t(128 + s);
    bgfx::setViewFrameBuffer(view_id, fixture_shadow_fb_);
    bgfx::setViewRect(view_id, uint16_t(s % 4 * tile), uint16_t(s / 4 * tile), tile, tile);
    bgfx::setViewClear(view_id, BGFX_CLEAR_DEPTH, 0, 1.f);
    bgfx::setViewTransform(view_id, view, proj);
    enc()->touch(view_id);
    for (const auto &instance : slot.statics) {
      const auto found = instance_meshes_.find(instance.geometry.get());
      if (found == instance_meshes_.end() || !bgfx::isValid(found->second.vbh) ||
          !bgfx::isValid(found->second.ibh))
        continue;
      set_draw_kind(&instance);
      submit_groups(view_id, found->second, instance.transform, nullptr);
    }
    draw_prop_batches(view_id, slot.static_batches, true, conservative);
    for (const auto *instance : dynamic) {
      set_draw_kind(instance);
      submit_groups(view_id, instance_meshes_.at(instance->geometry.get()), instance->transform,
                    instance->gpu_skin ? instance : nullptr);
    }
    slot.stamps = std::move(stamps);
    slot.valid = true;
    ++lamp_shadow_redraws_;
  }
  // Shadowed lamps go first in the lamp array, in slot order; the rest keep
  // their nearest-first order. A shadowed lamp outside the frustum-selected
  // set is added at full power (its light is near the car; the lit set
  // leaves kLampShadowSlots entries free for this).
  // Car-tiled lamps follow (or share an entry with) the scenery-shadowed
  // ones; together at most kLampSpecial entries.
  std::vector<LampLight> ordered;
  ordered.reserve(scenery_lamps_.size() + shadowed.size() + car_shadow_tiles_.size());
  std::vector<char> taken(scenery_lamps_.size(), 0);
  const auto car_tile_of = [&](const void *source) {
    for (size_t k = 0; k < car_shadow_tiles_.size(); ++k)
      if (car_shadow_tiles_[k].source == source) return int(k);
    return -1;
  };
  const auto set_car_tile = [&](size_t entry, const void *source) {
    const int k = car_tile_of(source);
    if (k < 0) {
      lamp_car_tiles_[entry] = {0.f, 0.f, 0.f, 0.f};
      return;
    }
    const auto &tile = car_shadow_tiles_[size_t(k)];
    lamp_car_matrices_[entry] = tile.sample;
    lamp_car_tiles_[entry] = {float(k % 8) * .125f, 2.f / 3.f + float(k / 8) / 6.f,
                              tile.strength, 0.f};
  };
  const auto push_lamp = [&](const void *source, const LampLight &fallback) {
    const int index = find_lamp(source);
    if (index >= 0) {
      ordered.push_back(scenery_lamps_[size_t(index)]);
      taken[size_t(index)] = 1;
    } else {
      ordered.push_back(fallback);
    }
  };
  for (const auto s : shadowed) {
    const auto &slot = lamp_shadow_slots_[s];
    lamp_shadow_matrices_[ordered.size()] = slot.sample;
    lamp_shadow_tiles_[ordered.size()] = {float(s % 4) * .25f, float(s / 4) / 3.f,
                                          slot.weight, 0.f};
    set_car_tile(ordered.size(), slot.source);
    push_lamp(slot.source, slot.lamp);
  }
  for (const auto &tile : car_shadow_tiles_) {
    if (std::any_of(shadowed.begin(), shadowed.end(), [&](size_t s) {
          return lamp_shadow_slots_[s].source == tile.source;
        }))
      continue;
    lamp_shadow_tiles_[ordered.size()] = {0.f, 0.f, 0.f, 0.f};
    set_car_tile(ordered.size(), tile.source);
    push_lamp(tile.source, tile.lamp);
  }
  lamp_shadow_count_ = ordered.size();
  for (size_t i = 0; i < scenery_lamps_.size(); ++i)
    if (!taken[i]) ordered.push_back(scenery_lamps_[i]);
  // Traffic spots are appended last. Only they may spill past the
  // shader limit when additional street lamps need shadow slots.
  if (ordered.size() > kSceneryLamps) ordered.resize(kSceneryLamps);
  scenery_lamps_ = std::move(ordered);
  lamp_shadow_atlas_bound_ = lamp_shadow_count_ > 0;
}

// A separate directional field: punctual shadow visibility must never occlude
// sunlight, nor may the sky's ambient term replace the direct source.
// Moving car lights (#283, #746). A perspective frustum per beam, from
// kHeadlightShadowNear to the light's range. Rebuild the prop lists from
// the frozen map so a camera turn cannot remove an occluder.
void LibBgfxBackend::update_headlight_shadows(const VideoOptions &video) {
  for (auto &lamp : scenery_lamps_) {
    lamp.shadow_tile = -1;
    lamp.shadow_weight = 0;
  }
  const auto previous = car_shadows_;
  car_shadows_ = {};
  const size_t was = headlight_shadow_count_;
  headlight_shadow_count_ = 0;
  if (was) ++light_uniform_revision_;
  const size_t budget = size_t(render_debug_budget(frame_debug().headlight_tiles,
      int(kHeadlightShadows), int(kHeadlightShadows)));
  if (garage_ || video.shadows == 0 || !frame_debug().headlight_shadows || !budget ||
      !frame_graphics().headlight_shadows || !frame_graphics().car_lights ||
      !frame_debug().car_lights || !frame_graphics().local_lights ||
      !bgfx::isValid(static_shadow_program_))
    return;
  std::vector<size_t> candidates;
  for (int pass = 0; pass < 2; ++pass)
    for (size_t i = 0; i < std::min(scenery_lamps_.size(), kSceneryLamps); ++i) {
      const auto &lamp = scenery_lamps_[i];
      if ((!lamp.headlight && !lamp.brake) || !(lamp.intensity > 0.f) || lamp.cos_outer < -1.f)
        continue;
      const bool focus = headlight_focus_car_ && lamp.car == headlight_focus_car_;
      if (focus != (pass == 0)) continue;
      candidates.push_back(i);
    }
  if (candidates.empty()) return;
  // A displaced light keeps its moving tile while the shadow fades.
  // Reversing the order during a fade continues from the current weight.
  // A lamp that is no longer emitting needs no tile at all.
  const float dt = lamp_shadow_dt_override_ >= 0.f ? lamp_shadow_dt_override_
      : was ? float(std::clamp(env_.seconds - car_shadow_clock_, 0., .1)) : 1.f / 60.f;
  car_shadow_clock_ = env_.seconds;
  const float step = std::min(1.f, dt / .15f);
  std::vector<size_t> picks;
  const auto keep = [&](size_t i, float weight) {
    auto &lamp = scenery_lamps_[i];
    car_shadows_[picks.size()] = {lamp.source, lamp.car, lamp.brake, weight};
    lamp.shadow_weight = weight;
    picks.push_back(i);
  };
  for (size_t t = 0; t < was && picks.size() < budget; ++t) {
    const auto &old = previous[t];
    const auto found = std::find_if(candidates.begin(), candidates.end(), [&](size_t i) {
      const auto &lamp = scenery_lamps_[i];
      return lamp.source == old.source && lamp.car == old.car && lamp.brake == old.brake &&
             std::find(picks.begin(), picks.end(), i) == picks.end();
    });
    if (found == candidates.end()) continue;
    const bool selected = size_t(found - candidates.begin()) < budget;
    if (selected || old.weight > step)
      keep(*found, selected ? std::min(1.f, old.weight + step) : old.weight - step);
  }
  for (size_t k = 0; k < std::min(budget, candidates.size()) && picks.size() < budget; ++k) {
    const auto i = candidates[k];
    if (std::find(picks.begin(), picks.end(), i) == picks.end()) keep(i, step);
  }
  if (picks.empty()) return;
  perf::Scope perf_scope(perf::Zone::Shadows);
  const uint16_t tile = uint16_t(std::max<int>(64, local_shadow_resolution(frame_debug(), frame_graphics()) / 2));
  if (bgfx::isValid(headlight_shadow_fb_) && headlight_shadow_tile_ != tile) {
    bgfx::destroy(headlight_shadow_fb_);
    headlight_shadow_fb_ = BGFX_INVALID_HANDLE;
    headlight_shadow_tex_ = BGFX_INVALID_HANDLE;
  }
  headlight_shadow_tile_ = tile;
  if (!bgfx::isValid(headlight_shadow_fb_)) {
    const auto depth = bgfx::createTexture2D(uint16_t(tile * 3), uint16_t(tile * 2), false, 1,
        bgfx::TextureFormat::D32F, BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(depth)) return;
    headlight_shadow_fb_ = bgfx::createFrameBuffer(1, &depth, true);
    if (!bgfx::isValid(headlight_shadow_fb_)) { bgfx::destroy(depth); return; }
    headlight_shadow_tex_ = depth;
  }
  const auto *caps = bgfx::getCaps();
  const float crop[16] = {.5f, 0, 0, 0,
                          0, caps->originBottomLeft ? .5f : -.5f, 0, 0,
                          0, 0, caps->homogeneousDepth ? .5f : 1.f, 0,
                          .5f, .5f, caps->homogeneousDepth ? .5f : 0.f, 1};
  const bool conservative = (caps->supported & BGFX_CAPS_CONSERVATIVE_RASTER) != 0;
  for (size_t t = 0; t < picks.size(); ++t) {
    auto &lamp = scenery_lamps_[picks[t]];
    const bx::Vec3 eye{lamp.position[0], lamp.position[1], lamp.position[2]};
    const bx::Vec3 dir{lamp.direction[0], lamp.direction[1], lamp.direction[2]};
    const bx::Vec3 up = std::abs(dir.y) > .98f ? bx::Vec3{0, 0, 1} : bx::Vec3{0, 1, 0};
    float view[16], proj[16], clip[16];
    bx::mtxLookAt(view, eye, bx::add(eye, dir), up);
    const float half = std::acos(std::clamp(lamp.cos_outer, -1.f, 1.f)) * 57.2957795f;
    bx::mtxProj(proj, std::min(2.f * half + 2.f * kHeadlightShadowMargin, 170.f), 1.f,
                kHeadlightShadowNear, std::max(lamp.range, kHeadlightShadowNear + 1.f),
                caps->homogeneousDepth);
    bx::mtxMul(clip, view, proj);
    bx::mtxMul(headlight_shadow_matrices_[t].data(), clip, crop);
    const float u = 1.f / 3.f, v = .5f;
    headlight_shadow_rects_[t] = {float(t % 3) * u, float(t / 3) * v, u, v};
    const auto frustum = view_frustum(view, proj);
    struct TileDraws {
      std::vector<SceneInstance> props;
      std::vector<SceneBatch> batches;
      std::vector<const SceneInstance *> casters;
    };
    auto draws = std::make_shared<TileDraws>();
    if (frame_debug().map_props) {
      scene_instances_collect_batches(&frustum, draws->batches);
      draws->props = scene_instances_collect_prop_casters(&frustum);
    }
    const auto consider = [&](const SceneInstance &instance) {
      if (!instance.geometry || instance.sky || instance.light_flags || instance.emissive_overlay ||
          instance.opacity < .99f || instance.geometry->ground_polygons)
        return;
      const auto found = instance_meshes_.find(instance.geometry.get());
      if (found == instance_meshes_.end() || !bgfx::isValid(found->second.ibh)) return;
      if (instance.gpu_skin) {
        if (instance.skin.size() < 48u * 16u || !bgfx::isValid(found->second.skin_vbh) ||
            !bgfx::isValid(ao_skin_depth_program_) || !frame_debug().skinned_casters)
          return;
        const float dx = instance.transform[12] - lamp.position[0];
        const float dy = instance.transform[13] - lamp.position[1];
        const float dz = instance.transform[14] - lamp.position[2];
        if (dx * dx + dy * dy + dz * dz > (lamp.range + 3.f) * (lamp.range + 3.f)) return;
      } else if (!bgfx::isValid(found->second.vbh) ||
                 !shadow_bounds_visible(*instance.geometry, instance.transform, frustum)) {
        return;
      }
      draws->casters.push_back(&instance);
    };
    for (const auto &instance : instances_) {
      if (instance.ground_prop) continue;
      if (lamp.car && instance.chassis == lamp.car) continue;
      consider(instance);
    }
    for (const auto &prop : draws->props) consider(prop);
    const uint16_t view_id = uint16_t(kHeadlightShadowView + t);
    bgfx::setViewFrameBuffer(view_id, headlight_shadow_fb_);
    bgfx::setViewRect(view_id, uint16_t(t % 3 * tile), uint16_t(t / 3 * tile), tile, tile);
    bgfx::setViewClear(view_id, BGFX_CLEAR_DEPTH, 0, 1.f);
    bgfx::setViewTransform(view_id, view, proj);
    // One job per tile view (#270): it may run on a worker encoder.
    queue_or_run([this, view_id, draws, conservative] {
      enc()->touch(view_id);
      for (const auto *instance : draws->casters) {
        const auto &part = instance_meshes_.at(instance->geometry.get());
        const bool skinned = instance->gpu_skin;
        for (const auto &group : part.shadow_groups) {
          const auto surface = scx_surface(part.geo.info.version, group);
          if (surface.blend) continue;
          const float threshold = !surface.cutout ? -1.f
                                  : part.geo.info.version == 4 ? group.alpha_reference / 255.f : .5f;
          const float params[4] = {0, threshold, float(group.base_map.channel), 0};
          set_shadow_caster_params(params);
          const auto slot = group.texture_index;
          enc()->setTexture(0, s_tex_, slot < part.tex.size() && bgfx::isValid(part.tex[slot])
                                          ? part.tex[slot] : white_tex_);
          enc()->setTransform(instance->transform.data());
          if (skinned) {
            enc()->setUniform(u_skin_bones_, instance->skin.data(), 48);
            enc()->setVertexBuffer(0, part.skin_vbh);
          } else {
            enc()->setVertexBuffer(0, part.vbh);
          }
          enc()->setIndexBuffer(part.shadow_ibh(), group.index_start, group.index_count);
          enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS |
                          (conservative ? BGFX_STATE_CONSERVATIVE_RASTER : 0));
          set_draw_kind(instance);
          submit_counted(view_id, skinned ? ao_skin_depth_program_ : static_shadow_program_);
        }
      }
      draw_prop_batches(view_id, draws->batches, true, conservative);
    });
    lamp.shadow_tile = int(t);
    ++headlight_shadow_redraws_;
  }
  headlight_shadow_count_ = picks.size();
  ++light_uniform_revision_;
}

void LibBgfxBackend::update_interior_sun(const VideoOptions &video) {
  ++light_uniform_revision_;
  bool was_active = interior_sun_active_;
  interior_sun_active_ = false;
  if (!garage_ || video.shadows == 0 ||
      !frame_graphics().dynamic_lighting ||
      !debug_overlay_.render_options().map_shadows) {
    interior_sun_casters_.clear();
    return;
  }
  struct Aperture {
    std::array<float, 16> inverse;
    std::array<float, 4> uv, edge;
  };
  std::vector<Aperture> apertures;
  bgfx::TextureHandle window_texture = BGFX_INVALID_HANDLE;
  // Stock compatibility adapter: "ablak" is the authored window section.
  // Do not infer light transmission from arbitrary blended signs or glass cars.
  for (const auto &instance : instances_) {
    if (!instance.geometry || instance.sky || instance.vehicle_material)
      continue;
    const auto &geo = *instance.geometry;
    for (const auto &group : geo.groups) {
      if (group.name != "ablak" ||
          !scx_surface(geo.info.version, group).blend ||
          group.texture_index >= geo.textures.size())
        continue;
      const auto texture = tex_for_osd_icon(geo.textures[group.texture_index]);
      if (!bgfx::isValid(texture) || texture.idx == white_tex_.idx)
        continue;
      // One texture and at most 32 triangles per interior are budgeted. Reject
      // unsupported mixed masks rather than opening an unmasked wall.
      if (bgfx::isValid(window_texture) && texture.idx != window_texture.idx)
        continue;
      window_texture = texture;
      const auto &uv = group.base_map.channel == 2   ? geo.uv3
                       : group.base_map.channel == 1 ? geo.uv2
                                                     : geo.uvs;
      for (size_t i = group.index_start;
           i + 2 < group.index_start + group.index_count &&
           apertures.size() < 32;
           i += 3) {
        bx::Vec3 v[3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
        float t[3][2];
        bool valid = true;
        for (int k = 0; k < 3; ++k) {
          const auto index = geo.indices[i + k];
          if (index * 3 + 2 >= geo.positions.size() ||
              index * 2 + 1 >= uv.size()) {
            valid = false;
            break;
          }
          const float scale = geo.position_scale;
          v[k] = bx::mul({geo.positions[index * 3] * scale,
                          geo.positions[index * 3 + 1] * scale,
                          -geo.positions[index * 3 + 2] * scale},
                         instance.transform.data());
          t[k][0] =
              uv[index * 2] * group.base_map.scale_u + group.base_map.offset_u;
          t[k][1] = uv[index * 2 + 1] * group.base_map.scale_v +
                    group.base_map.offset_v;
        }
        if (!valid)
          continue;
        const auto a = bx::sub(v[1], v[0]), b = bx::sub(v[2], v[0]);
        const auto cross = bx::cross(a, b);
        if (bx::dot(cross, cross) < 1e-8f)
          continue;
        const auto n = bx::normalize(cross);
        const float basis[16] = {a.x, a.y, a.z, 0, b.x,    b.y,    b.z,    0,
                                 n.x, n.y, n.z, 0, v[0].x, v[0].y, v[0].z, 1};
        Aperture aperture;
        bx::mtxInverse(aperture.inverse.data(), basis);
        aperture.uv = {t[0][0], t[0][1], t[1][0] - t[0][0], t[1][1] - t[0][1]};
        aperture.edge = {t[2][0] - t[0][0], t[2][1] - t[0][1], 0, 0};
        apertures.push_back(aperture);
      }
    }
  }
  if (apertures.empty()) {
    interior_sun_casters_.clear();
    return;
  }
  interior_sun_ = SceneSun{};
  scene_sun_apply_day_cycle_at(interior_sun_, env_.sun_time);
  if (interior_sun_.direction[1] >= 0)
    return;
  const uint16_t size=sun_shadow_resolution(frame_graphics());
  if(interior_sun_size_!=size) {
    if(bgfx::isValid(interior_sun_fb_)) bgfx::destroy(interior_sun_fb_);
    if(bgfx::isValid(interior_aperture_fb_)) bgfx::destroy(interior_aperture_fb_);
    interior_sun_fb_=BGFX_INVALID_HANDLE;interior_sun_tex_=BGFX_INVALID_HANDLE;
    interior_aperture_fb_=BGFX_INVALID_HANDLE;interior_aperture_tex_=BGFX_INVALID_HANDLE;
    was_active=false;
  }
  interior_sun_size_=size;
  if (!bgfx::isValid(interior_sun_fb_)) {
    const auto depth = bgfx::createTexture2D(
        size, size, false, 1, bgfx::TextureFormat::D32F,
        BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(depth))
      return;
    interior_sun_fb_ = bgfx::createFrameBuffer(1, &depth, true);
    if (!bgfx::isValid(interior_sun_fb_)) {
      bgfx::destroy(depth);
      return;
    }
    interior_sun_tex_ = depth;
  }
  if(!bgfx::isValid(interior_aperture_fb_)) {
    const auto transmission=bgfx::createTexture2D(size,size,false,1,bgfx::TextureFormat::RG32F,
        BGFX_TEXTURE_RT|BGFX_SAMPLER_U_CLAMP|BGFX_SAMPLER_V_CLAMP);
    const auto depth=bgfx::createTexture2D(size,size,false,1,bgfx::TextureFormat::D32F,BGFX_TEXTURE_RT);
    if(!bgfx::isValid(transmission) || !bgfx::isValid(depth)) {
      if(bgfx::isValid(transmission)) bgfx::destroy(transmission);
      if(bgfx::isValid(depth)) bgfx::destroy(depth);
      return;
    }
    const bgfx::TextureHandle attachments[]={transmission,depth};
    interior_aperture_fb_=bgfx::createFrameBuffer(2,attachments,true);
    if(!bgfx::isValid(interior_aperture_fb_)) {bgfx::destroy(transmission);bgfx::destroy(depth);return;}
    interior_aperture_tex_=transmission;
  }
  float center[3]{};
  float radius = 1;
  for (const auto &instance : instances_) {
    if (!instance.geometry || !instance.geometry->ground_polygons)
      continue;
    const auto &geo = *instance.geometry;
    const float scale = geo.position_scale;
    auto c =
        bx::mul({(geo.info.bbox_min[0] + geo.info.bbox_max[0]) * scale * .5f,
                 (geo.info.bbox_min[1] + geo.info.bbox_max[1]) * scale * .5f,
                 -(geo.info.bbox_min[2] + geo.info.bbox_max[2]) * scale * .5f},
                instance.transform.data());
    center[0] = c.x;
    center[1] = c.y;
    center[2] = c.z;
    radius = std::max(radius,
                      std::hypot(geo.info.bbox_max[0] - geo.info.bbox_min[0],
                                 geo.info.bbox_max[2] - geo.info.bbox_min[2]) *
                              scale * .5f +
                          4);
    break;
  }
  // A metre-scale interior field, independent of the outdoor kilometre splits.
  const float travel[3] = {interior_sun_.direction[0],
                           interior_sun_.direction[1],
                           -interior_sun_.direction[2]};
  const auto *caps = bgfx::getCaps();
  const auto projection =
      shadow_projection(center, travel, radius, size, caps->homogeneousDepth,
                        caps->originBottomLeft);
  interior_sun_matrix_ = projection.sample;
  auto casters = collect_interior_casters();
  auto& stamps = casters.stamps;
  interior_sun_active_ = true;
  if (was_active && interior_sun_mask_ == window_texture.idx &&
      interior_sun_cached_matrix_ == interior_sun_matrix_ &&
      stamps == interior_sun_casters_)
    return;
  constexpr uint16_t view = 65;
  bgfx::setViewFrameBuffer(view, interior_sun_fb_);
  bgfx::setViewRect(view, 0, 0, size, size);
  bgfx::setViewClear(view, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
  bgfx::setViewTransform(view, projection.view.data(),
                         projection.projection.data());
  enc()->touch(view);
  std::array<std::array<float, 16>, 32> matrices{};
  std::array<std::array<float, 4>, 32> uvs{}, edges{};
  for (size_t i = 0; i < apertures.size(); ++i) {
    matrices[i] = apertures[i].inverse;
    uvs[i] = apertures[i].uv;
    edges[i] = apertures[i].edge;
  }
  draw_interior_casters(view, casters, nullptr, nullptr, true);
  for (const auto* item : casters.objects) {
    if (item->vehicle_material || item->gpu_skin) continue;
    const auto &part = instance_meshes_.at(item->geometry.get());
    if (!bgfx::isValid(part.vbh) || !bgfx::isValid(part.ibh))
      continue;
    // The overlay and the wall may be coincident. Cut only the shell within
    // 8 cm of the actual window plane, never furniture or the opposite wall.
    const float aperture_params[4] = {
        part.geo.ground_polygons ? float(apertures.size()) : 0.f, .08f, 0, 0};
    for (const auto &group : part.geo.groups) {
      const auto surface = scx_surface(part.geo.info.version, group);
      if (surface.blend && group.name != "ablak")
        continue;
      const bool window = surface.blend && group.name == "ablak" &&
          group.texture_index < part.geo.textures.size() &&
          tex_for_osd_icon(part.geo.textures[group.texture_index]).idx == window_texture.idx;
      const float threshold = surface.blend     ? (window ? .5f : -1.f)
                              : !surface.cutout ? -1.f
                              : part.geo.info.version == 4
                                  ? group.alpha_reference / 255.f
                                  : .5f;
      const float params[4] = {0, threshold, float(group.base_map.channel), 0};
      set_shadow_caster_params(params, aperture_params);
      if (part.geo.ground_polygons) {
        enc()->setUniform(u_aperture_matrices_, matrices.data(),
                         uint16_t(apertures.size()));
        enc()->setUniform(u_aperture_uv_, uvs.data(),
                         uint16_t(apertures.size()));
        enc()->setUniform(u_aperture_edge_, edges.data(),
                         uint16_t(apertures.size()));
      }
      enc()->setTexture(1, s_aperture_, window_texture,
                       BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
      const auto slot = group.texture_index;
      enc()->setTexture(0, s_tex_,
                       window ? window_texture
                       : surface.blend ? white_tex_
                       : slot < part.tex.size() && bgfx::isValid(part.tex[slot])
                           ? part.tex[slot]
                           : white_tex_);
      enc()->setTransform(item->transform.data());
      enc()->setVertexBuffer(0, part.vbh);
      enc()->setIndexBuffer(part.ibh, group.index_start, group.index_count);
      enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
      submit_counted(view, static_shadow_program_);
    }
  }
  // Only authored apertures may admit direct sunlight into this interior.
  // Store their light-space depth as well as transmission, so a window
  // behind the receiver cannot illuminate it. The regular depth field still
  // supplies occlusion by frames, roof, walls, vehicles and furniture.
  bgfx::setViewFrameBuffer(66,interior_aperture_fb_);
  bgfx::setViewRect(66,0,0,size,size);
  bgfx::setViewClear(66,BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH,uint32_t(0),1.f);
  bgfx::setViewTransform(66,projection.view.data(),projection.projection.data());
  enc()->touch(66);
  for(const auto& stamp:stamps) {
    const auto& part=instance_meshes_.at(stamp.source);
    for(const auto& group:part.geo.groups) {
      if(group.name!="ablak" || !scx_surface(part.geo.info.version,group).blend ||
         group.texture_index>=part.geo.textures.size() ||
         tex_for_osd_icon(part.geo.textures[group.texture_index]).idx!=window_texture.idx) continue;
      bind_baked_light(&group);
      const float mode[4]={0,4,0,0};
      enc()->setUniform(u_alpha_test_,mode);
      enc()->setTexture(0,s_tex_,window_texture);
      enc()->setTransform(stamp.transform.data());
      enc()->setVertexBuffer(0,part.vbh);enc()->setIndexBuffer(part.ibh,group.index_start,group.index_count);
      enc()->setState(BGFX_STATE_WRITE_RGB|BGFX_STATE_WRITE_Z|BGFX_STATE_DEPTH_TEST_LESS);
      submit_counted(66,program_);
    }
  }
  interior_sun_mask_ = window_texture.idx;
  interior_sun_casters_ = std::move(stamps);
  interior_sun_cached_matrix_ = interior_sun_matrix_;
}

void LibBgfxBackend::update_static_shadow(const float *eye, const VideoOptions &video) {
  ++light_uniform_revision_;
  update_static_shadow_inner(eye, video);
}

namespace {
constexpr uint64_t kSunDepthFlags = BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;

// Vulkan supports copies between these single-sample D32F targets. Keep
// the existing path on other renderers and above a 64 MiB atlas.
bool sun_depth_copy(uint16_t size) {
  return size <= 4096 && bgfx::getRendererType() == bgfx::RendererType::Vulkan &&
         bgfx::isTextureValid(0, false, 1, bgfx::TextureFormat::D32F, kSunDepthFlags | BGFX_TEXTURE_BLIT_DST);
}

// CPU-posed actors and animated cues share the live depth layer with
// GPU-skinned walkers. Their transforms or vertices change every frame.
bool live_sun_caster(const SceneInstance& instance) {
  return instance.animated_cue || instance.geometry->pose_only;
}

// A CPU pose can extend beyond the bounds of its bind mesh. Measure
// the positions sent to the vertex buffer, including the mesh scale.
float posed_extent(const ScxGeometry& mesh) {
  float extent = 0.f;
  for (float v : mesh.positions) {
    if (!std::isfinite(v)) return -1.f;
    extent = std::max(extent, std::abs(v));
  }
  return extent * std::abs(mesh.position_scale);
}

// vs_skin normalizes nonnegative weights, so every vertex is inside
// the union's bounding box, including unweighted rest positions. Bound
// each bone's image of the rest cube. Account for the instance transform
// after skinning and fall back to a full restore on unbounded input.
float actor_shadow_radius(const SceneInstance& actor, float extent) {
  constexpr float full = std::numeric_limits<float>::infinity();
  const auto& m = actor.transform;
  if (!(extent >= 0.f) ||
      m[3] != 0.f || m[7] != 0.f || m[11] != 0.f || m[15] != 1.f) return full;
  const auto row_norm = [](const float* p) {
    return std::abs(p[0]) + std::abs(p[4]) + std::abs(p[8]);
  };
  float local = extent;
  const int bones = actor.gpu_skin ? 48 : 0;
  for (int i = 0; i < bones; ++i) {
    for (int axis = 0; axis < 3; ++axis) {
      const auto* row = actor.skin.data() + 16 * i + axis;
      const float bound = std::abs(row[12]) + extent * row_norm(row);
      if (!std::isfinite(bound)) return full;
      local = std::max(local, bound);
    }
  }
  float length2 = 0.f;
  for (int axis = 0; axis < 3; ++axis) {
    const float d = local * row_norm(m.data() + axis);
    length2 += d * d;
  }
  return std::isfinite(length2) ? std::sqrt(length2) : full;
}

bool ensure_sun_atlas(uint16_t size, bgfx::FrameBufferHandle& fb, bgfx::TextureHandle& tex) {
  if (bgfx::isValid(fb)) return true;
  const auto depth = bgfx::createTexture2D(size, size, false, 1, bgfx::TextureFormat::D32F,
      kSunDepthFlags | (sun_depth_copy(size) ? BGFX_TEXTURE_BLIT_DST : 0));
  if (!bgfx::isValid(depth)) return false;
  fb = bgfx::createFrameBuffer(1, &depth, true);
  if (!bgfx::isValid(fb)) {
    bgfx::destroy(depth);
    return false;
  }
  tex = depth;
  return true;
}
} // namespace

// #371: after a sun step, the atlas of the previous direction stays as it
// was (with the matrices its tiles were drawn with) and the receivers fade
// from it to the new atlas over frame_debug().shadow_crossfade seconds, so
// a step moves the shadows smoothly. The two atlases swap; the new one is
// drawn in full. A crossfade starts only from a complete atlas of the
// previous frame, and stops if the shadow origin rebases (the previous
// matrices are relative to the old origin).
void LibBgfxBackend::update_shadow_crossfade(const std::array<float, 3>& sun_direction,
                                             const std::array<float, 3>& previous_eye, uint16_t size) {
  const float duration = std::clamp(frame_debug().shadow_crossfade, 0.f, 5.f);
  const double now = env_.seconds;
  const bool stepped = atlas_sun_valid_ && sun_direction != atlas_sun_direction_;
  const bool complete = sun_cascade_frame_ == frames_ - 1 && shadow_cached_origin_ == shadow_origin_ &&
                        std::all_of(cascade_tile_valid_.begin(), cascade_tile_valid_.end(),
                                    [](bool valid) { return valid; });
  if (stepped && duration > 0.f && complete) {
    if (ensure_sun_atlas(size, static_shadow_prev_fb_, static_shadow_prev_tex_)) {
      sun_backdrop_valid_ = false;
      std::swap(static_shadow_fb_, static_shadow_prev_fb_);
      std::swap(static_shadow_tex_, static_shadow_prev_tex_);
      shadow_cascade_prev_matrices_ = shadow_cascade_matrices_;
      // The last displayed eye is covered by every tile. Preserve its
      // exact splits, including any travel since the last redraw.
      shadow_prev_eye_ = previous_eye;
      shadow_blend_start_ = now;
      shadow_blending_ = true;
      cascade_tile_valid_.fill(false);
      shadow_cache_valid_ = false;
    }
  }
  atlas_sun_direction_ = sun_direction;
  atlas_sun_valid_ = true;
  float weight = 0.f;
  if (shadow_blending_) {
    weight = duration > 0.f ? 1.f - float((now - shadow_blend_start_) / duration) : 0.f;
    if (weight <= 0.f || shadow_cached_origin_ != shadow_origin_) {
      shadow_blending_ = false;
      weight = 0.f;
    }
  }
  shadow_blend_ = weight;
}

// #359: the map props of the sun's outer frustum, reused across frames.
// They are static map placements, so the collection depends only on the
// frustum: it is made over the outer box widened by kSunBatchMargin and kept
// while the camera stays within half that margin of where it was made, the
// held sun direction (#371), the world and the shadow origin are unchanged,
// for at most kSunBatchFrames frames (prop LOD follows the main camera). Each
// cascade still culls the placements against its own frustum, so the cached
// superset draws exactly what a fresh collection would.
std::shared_ptr<const std::vector<SceneBatch>> LibBgfxBackend::sun_prop_batches(
    const float* relative_focus, const float* direction, uint16_t resolution) {
  constexpr float kSunBatchMargin = 40.f;
  constexpr int32_t kSunBatchFrames = 60;
  const std::array<float, 3> focus{relative_focus[0] + shadow_origin_[0], relative_focus[1] + shadow_origin_[1],
                                   relative_focus[2] + shadow_origin_[2]};
  const std::array<float, 3> light{direction[0], direction[1], direction[2]};
  const float moved = std::hypot(focus[0] - sun_batch_focus_[0], focus[1] - sun_batch_focus_[1],
                                 focus[2] - sun_batch_focus_[2]);
  const float outer_radius = cascade_radii(frame_debug()).back();
  if (sun_batch_cache_ && frame_debug().sun_batch_cache && moved <= kSunBatchMargin * .5f &&
      shadow_cached_settings_.outer_radius == outer_radius &&
      light == sun_batch_direction_ && sun_batch_world_ == scene_instances_world() &&
      sun_batch_origin_ == shadow_origin_ && frames_ - sun_batch_frame_ >= 0 &&
      frames_ - sun_batch_frame_ < kSunBatchFrames)
    return sun_batch_cache_;
  const auto* caps = bgfx::getCaps();
  const auto wide = shadow_projection(relative_focus, direction, outer_radius + kSunBatchMargin,
                                      resolution, caps->homogeneousDepth, caps->originBottomLeft);
  auto world_view = wide.view;
  for (int row = 0; row < 3; ++row)
    for (int axis = 0; axis < 3; ++axis) world_view[12 + row] -= wide.view[axis * 4 + row] * shadow_origin_[axis];
  const auto frustum = view_frustum(world_view.data(), wide.projection.data());
  // A fresh vector: the cascade jobs of earlier frames may still read the
  // previous one.
  static auto& t_collect = dbg::stat("Render/Sun casters/Prop batches/Collect", dbg::Kind::Time, {},
                                     "Batched map props of the widened outer box");
  static auto& t_far = dbg::stat("Render/Sun casters/Prop batches/Far LOD swap", dbg::Kind::Time, {},
                                 "Near meshes replaced by their far LOD for cascades 2 and 3 (#613)");
  auto batches = std::make_shared<std::vector<SceneBatch>>();
  {
    dbg::Timer timer(t_collect);
    scene_instances_collect_batches(&frustum, *batches);
  }
  dbg::Timer far_timer(t_far);
  // The coarse cascades (#613) draw each near mesh of a LOD chain as its far
  // LOD: their texels (0.4 m and 1 m) do not resolve the near mesh's leaves,
  // and a near tree costs about ten of its far meshes.
  // The host thread gives each near batch its far slot and its range there
  // (#669); the jobs then place the instances, in the serial order.
  auto swapped_batches = std::make_shared<std::vector<SceneBatch>>();
  std::unordered_map<const ScxGeometry*, size_t> far_slots;
  struct FarMove {
    const SceneBatch* source;
    size_t slot, offset;
    std::array<float, 16> relative;
  };
  std::vector<FarMove> moves;
  std::vector<size_t> fill;
  for (const auto& batch : *batches) {
    SceneShadowProxy proxy;
    if (!batch.geometry || !scene_instances_shadow_proxy(batch.geometry.get(), proxy)) {
      swapped_batches->push_back(batch);
      fill.push_back(0);
      continue;
    }
    const auto [slot, added] = far_slots.try_emplace(proxy.geometry.get(), swapped_batches->size());
    if (added) {
      SceneBatch swapped;
      swapped.geometry = proxy.geometry;
      swapped.lighting = batch.lighting;
      swapped_batches->push_back(std::move(swapped));
      fill.push_back(0);
    }
    moves.push_back({&batch, slot->second, fill[slot->second], proxy.relative});
    fill[slot->second] += batch.instances.size();
  }
  for (const auto& move : moves) {
    auto& target = (*swapped_batches)[move.slot].instances;
    if (target.size() < fill[move.slot]) target.resize(fill[move.slot]);
  }
  jobs_parallel_for(moves.size(), [&](size_t index) {
    const auto& move = moves[index];
    auto* target = (*swapped_batches)[move.slot].instances.data() + move.offset;
    for (const auto& instance : move.source->instances)
      *target++ = {part_matrix_multiply(instance.transform, move.relative), instance.color};
  });
  sun_far_batch_cache_ = std::move(swapped_batches);
  sun_batch_cache_ = std::move(batches);
  sun_batch_focus_ = focus;
  sun_batch_direction_ = light;
  sun_batch_world_ = scene_instances_world();
  sun_batch_origin_ = shadow_origin_;
  sun_batch_frame_ = frames_;
  return sun_batch_cache_;
}

// #371: a sun direction that rotates every frame (the game clock advances
// it continuously) rotates the cascade light basis by a tiny angle each
// frame; texel snapping only absorbs translation, so caster edges flip
// texels everywhere. Hold the direction until the sun has moved a few
// hundredths of a degree: a shadow then shifts by millimetres at once,
// every few seconds, and a still camera can reuse the cached atlas.
std::array<float, 3> LibBgfxBackend::shadow_sun_direction(const SceneSun& sun) {
  std::array<float, 3> current{sun.direction[0], sun.direction[1], sun.direction[2]};
  const float length = std::sqrt(current[0] * current[0] + current[1] * current[1] +
                                 current[2] * current[2]);
  if (length > 1e-6f)
    for (auto& axis : current) axis /= length;
  const float step = std::clamp(frame_debug().shadow_sun_step, 0.f, 5.f);
  if (shadow_sun_valid_ && step > 0.f) {
    const float cosine = current[0] * shadow_sun_direction_[0] + current[1] * shadow_sun_direction_[1] +
                         current[2] * shadow_sun_direction_[2];
    if (cosine >= std::cos(step * 3.14159265f / 180.f)) return shadow_sun_direction_;
  }
  shadow_sun_direction_ = current;
  shadow_sun_valid_ = true;
  return current;
}

// Static depth cells (#613). The sun cascades and the AO prepass drew the map
// props as instanced batches: about one draw per visible distinct mesh, ~900
// draws a day frame on Valo City. Depth needs no texture for opaque sections,
// so fixed placements are merged by cell in world space, positions only.
// Cutouts and meshes with movable placements still draw from the batches
// (draw_prop_batches skip_cell_opaque).
struct LibBgfxBackend::DepthBuild {
  struct Placed {
    const ScxGeometry* geometry;
    const DepthCellMesh* opaque;
    const float* transform;
  };
  struct Cell {
    std::vector<Placed> placed;
    size_t vertices = 0, indices = 0;
    size_t bytes() const {
      return vertices * 3 * sizeof(float) +
             indices * (vertices <= UINT16_MAX ? sizeof(uint16_t) : sizeof(uint32_t));
    }
  };
  std::vector<SceneBatch> batches;
  std::unordered_map<const ScxGeometry*, DepthCellMesh> meshes;
  std::vector<Cell> cells;
  size_t next = 0;
};

void LibBgfxBackend::destroy_depth_cells() {
  for (auto& cell : depth_cells_) {
    if (bgfx::isValid(cell.vbh)) bgfx::destroy(cell.vbh);
    if (bgfx::isValid(cell.ibh)) bgfx::destroy(cell.ibh);
  }
  depth_cells_.clear();
  depth_build_.reset();
  depth_cell_meshes_.clear();
  depth_cells_world_ = nullptr;
  depth_cell_storage_ = {};
}

void LibBgfxBackend::ensure_depth_cells() {
  void* const world = scene_instances_world();
  auto change = scene_instances_refresh_prop_shells(depth_cell_shells_);
  if (world != depth_cells_world_) change = ScenePropChange::Layout;
  if (change != ScenePropChange::Unchanged) {
    sun_batch_cache_.reset();
    sun_far_batch_cache_.reset();
    shadow_cache_valid_ = sun_backdrop_valid_ = sun_scenery_stable_ = false;
    cascade_tile_valid_.fill(false);
  }
  // Loose props use ordinary batches. Waking or settling one changes
  // the sun draws but leaves the static world-space cells intact.
  if (change != ScenePropChange::Layout) {
    if (depth_build_) create_depth_cells();
    return;
  }
  // Even a partial bake must go if its shell moved within the world.
  destroy_depth_cells();
  ao_history_.valid = false;
  if (!world || !bgfx::isValid(depth_program_)) return;
  depth_cells_world_ = world;
  if (depth_cell_shells_.empty()) return;
  auto build = std::make_shared<DepthBuild>();
  auto& all = build->batches;
  scene_instances_collect_depth_batches(all);
  if (all.empty()) return;
  // On Valo, 256 m keeps cascade submissions below the original
  // 128 m grid even with movable props in separate draws (#746).
  constexpr float kCell = 256.f;
  std::unordered_map<uint64_t, DepthBuild::Cell> cells;
  // Reserve the table before dispatch. Each job writes a distinct mesh.
  std::vector<std::pair<const ScxGeometry*, DepthCellMesh*>> unique;
  for (const auto& batch : all) {
    if (!batch.geometry || batch.instances.empty()) continue;
    auto [entry, fresh] = build->meshes.try_emplace(batch.geometry.get());
    if (fresh) unique.emplace_back(entry->first, &entry->second);
  }
  jobs_parallel_for(unique.size(), [&](size_t i) {
    const auto& geo = *unique[i].first;
    std::vector<uint32_t> raw;
    if (geo.groups.empty()) {
      raw = geo.indices;
    } else {
      for (const auto& group : geo.groups) {
        const auto surface = scx_surface(geo.info.version, group);
        if (surface.blend || surface.cutout) continue;
        if (uint64_t(group.index_start) + group.index_count > geo.indices.size()) continue;
        raw.insert(raw.end(), geo.indices.begin() + group.index_start,
                   geo.indices.begin() + group.index_start + group.index_count);
      }
    }
    *unique[i].second = weld_depth_positions(geo.positions, std::move(raw));
  });
  size_t source_vertices = 0, welded_vertices = 0;
  for (const auto& batch : all) {
    if (!batch.geometry || batch.instances.empty()) continue;
    const auto& geo = *batch.geometry;
    const auto& opaque = build->meshes.at(&geo);
    if (opaque.indices.empty()) continue;
    source_vertices += batch.instances.size() * opaque.source_vertices;
    welded_vertices += batch.instances.size() * opaque.vertices.size();
    depth_cell_meshes_.insert(&geo);
    for (const auto& instance : batch.instances) {
      const auto& m = instance.transform;
      const auto cx = int32_t(std::floor(m[12] / kCell)), cz = int32_t(std::floor(m[14] / kCell));
      auto& cell = cells[(uint64_t(uint32_t(cx)) << 32) | uint32_t(cz)];
      // Cut only at placement boundaries. A single larger mesh keeps
      // 32-bit indices without widening all its neighbours.
      if (cell.vertices && cell.vertices + opaque.vertices.size() > UINT16_MAX) {
        build->cells.push_back(std::move(cell));
        cell = {};
      }
      cell.placed.push_back({&geo, &opaque, m.data()});
      cell.vertices += opaque.vertices.size();
      cell.indices += opaque.indices.size();
    }
  }
  std::printf("[render] static depth positions: %zu -> %zu vertices, %zu bytes saved\n",
              source_vertices, welded_vertices, (source_vertices - welded_vertices) * 3 * sizeof(float));
  build->cells.reserve(build->cells.size() + cells.size());
  for (auto& [key, cell] : cells)
    if (cell.vertices) build->cells.push_back(std::move(cell));
  depth_build_ = std::move(build);
  create_depth_cells();
}

void LibBgfxBackend::create_depth_cells() {
  constexpr size_t kBytesPerFrame = 8u << 20;
  auto& build = *depth_build_;
  const size_t first = build.next;
  size_t spent = 0;
  while (build.next < build.cells.size()) {
    const auto bytes = build.cells[build.next].bytes();
    // A single oversized cell must still make progress.
    if (spent && spent + bytes > kBytesPerFrame) break;
    spent += bytes;
    ++build.next;
  }
  std::vector<PendingDepthCell> slice(build.next - first);
  jobs_parallel_for(slice.size(), [&](size_t c) {
    auto& cell = slice[c];
    const auto& planned = build.cells[first + c];
    const auto& placements = planned.placed;
    const size_t vertex_total = planned.vertices, index_total = planned.indices;
    // The dense remap guarantees base + index < vertex_total. Leave 0xffff
    // unused for restart. A small cell can still have more than 65535 indices.
    const bool narrow = vertex_total <= UINT16_MAX;
    cell.positions.reserve(vertex_total * 3);
    if (narrow) cell.indices16.reserve(index_total);
    else cell.indices32.reserve(index_total);
    for (const auto& placed : placements) {
      const auto& geo = *placed.geometry;
      const float unit = geo.position_scale;
      const float* m = placed.transform;
      const uint32_t base = uint32_t(cell.positions.size() / 3);
      for (uint32_t v : placed.opaque->vertices) {
        // upload_part's vertex: scaled, Z reflected; then the placement.
        const float x = geo.positions[v * 3] * unit, y = geo.positions[v * 3 + 1] * unit,
                    z = -geo.positions[v * 3 + 2] * unit;
        for (int row = 0; row < 3; ++row) {
          const float w = m[row] * x + m[4 + row] * y + m[8 + row] * z + m[12 + row];
          cell.positions.push_back(w);
          cell.lower[row] = std::min(cell.lower[row], w);
          cell.upper[row] = std::max(cell.upper[row], w);
        }
      }
      if (narrow) {
        for (uint32_t index : placed.opaque->indices) cell.indices16.push_back(uint16_t(base + index));
      } else {
        for (uint32_t index : placed.opaque->indices) cell.indices32.push_back(base + index);
      }
    }
  });
  auto& storage = depth_cell_storage_;
  for (auto& cell : slice) {
    const bool narrow = !cell.indices16.empty();
    const size_t count = narrow ? cell.indices16.size() : cell.indices32.size();
    const size_t bytes = cell.positions.size() * sizeof(float) +
                         count * (narrow ? sizeof(uint16_t) : sizeof(uint32_t));
    DepthCell out;
    out.index_count = uint32_t(count);
    out.vbh = bgfx::createVertexBuffer(owned_bgfx_memory(std::move(cell.positions)), depth_layout_);
    out.ibh = narrow ? bgfx::createIndexBuffer(owned_bgfx_memory(std::move(cell.indices16)))
                     : bgfx::createIndexBuffer(owned_bgfx_memory(std::move(cell.indices32)), BGFX_BUFFER_INDEX32);
    if (!bgfx::isValid(out.vbh) || !bgfx::isValid(out.ibh)) {
      if (bgfx::isValid(out.vbh)) bgfx::destroy(out.vbh);
      if (bgfx::isValid(out.ibh)) bgfx::destroy(out.ibh);
      // Enabling a partial set would hide the missing cell's original
      // opaque batches. Use them all until the next layout change.
      destroy_depth_cells();
      depth_cells_world_ = scene_instances_world();
      return;
    }
    std::copy(std::begin(cell.lower), std::end(cell.lower), out.lower);
    std::copy(std::begin(cell.upper), std::end(cell.upper), out.upper);
    storage.bytes += bytes;
    if (narrow) {
      ++storage.cells16;
      storage.indices16 += count;
    } else {
      storage.indices32 += count;
    }
    depth_cells_.push_back(out);
  }
  if (build.next < build.cells.size()) return;
  depth_build_.reset();
  std::printf("[render] static depth cells: %zu cells, %zu meshes, %.1f MB "
              "(%zu bytes, 16-bit: %zu cells / %zu indices, 32-bit: %zu cells / %zu indices, %zu bytes saved)\n",
              depth_cells_.size(), depth_cell_meshes_.size(), storage.bytes / 1048576., storage.bytes,
              storage.cells16, storage.indices16, depth_cells_.size() - storage.cells16, storage.indices32,
              storage.indices16 * (sizeof(uint32_t) - sizeof(uint16_t)));
}

void LibBgfxBackend::draw_depth_cells(uint16_t view_id, const SceneFrustum& frustum,
                                      const float* offset, uint64_t state) {
  float transform[16];
  bx::mtxIdentity(transform);
  if (offset)
    for (int axis = 0; axis < 3; ++axis) transform[12 + axis] = -offset[axis];
  set_draw_kind(DrawKind::Batched);
  for (const auto& cell : depth_cells_) {
    float center[3], extent[3];
    for (int i = 0; i < 3; ++i) {
      center[i] = (cell.lower[i] + cell.upper[i]) * .5f;
      extent[i] = (cell.upper[i] - cell.lower[i]) * .5f;
    }
    bool visible = true;
    for (const auto& p : frustum)
      if (p[0] * center[0] + p[1] * center[1] + p[2] * center[2] + p[3] <
          -(std::abs(p[0]) * extent[0] + std::abs(p[1]) * extent[1] + std::abs(p[2]) * extent[2])) {
        visible = false;
        break;
      }
    if (!visible) continue;
    enc()->setTransform(transform);
    enc()->setVertexBuffer(0, cell.vbh);
    enc()->setIndexBuffer(cell.ibh, 0, cell.index_count);
    enc()->setState(state);
    submit_counted(view_id, depth_program_);
  }
}

void LibBgfxBackend::draw_sun_skins(uint16_t view, const std::vector<SunSkinCaster>& skins,
                                    size_t cascade, const std::array<float, 3>& origin, bool conservative) {
  std::vector<SkinBatch> batches;
  for (const auto& caster : skins)
    if (cascade >= caster.first_cascade) collect_skin(batches, *caster.instance);
  draw_skin_batches(batches, origin.data(), [&](const SceneInstance& instance, const SkinDraw* draw) {
    const auto& part = instance_meshes_.at(instance.geometry.get());
    auto relative = instance.transform;
    for (int axis = 0; axis < 3; ++axis) relative[12 + axis] -= origin[axis];
    for (const auto& group : part.shadow_groups) {
      const auto surface = scx_surface(part.geo.info.version, group);
      if (surface.blend) continue;
      const float threshold = !surface.cutout ? -1.f
                              : part.geo.info.version == 4 ? group.alpha_reference / 255.f : .5f;
      const float params[4] = {0.f, threshold, static_cast<float>(group.base_map.channel), 0.f};
      set_shadow_caster_params(params);
      const auto slot = group.texture_index;
      enc()->setTexture(0, s_tex_, slot < part.tex.size() && bgfx::isValid(part.tex[slot])
                                    ? part.tex[slot] : white_tex_);
      bind_skin(instance, relative.data(), draw);
      enc()->setVertexBuffer(0, part.skin_vbh);
      enc()->setIndexBuffer(part.shadow_ibh(), group.index_start, group.index_count);
      enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS |
                      (conservative ? BGFX_STATE_CONSERVATIVE_RASTER : 0));
      set_draw_kind(DrawKind::Ped);
      submit_counted(view, draw ? skin_inst_depth_program_ : ao_skin_depth_program_);
    }
  });
}

void LibBgfxBackend::update_static_shadow_inner(const float *eye,
                                          const VideoOptions &video) {
  const uint16_t point_shadow_tile=local_shadow_resolution(frame_debug(), frame_graphics());
  const uint16_t point_shadow_width=point_shadow_tile*3,point_shadow_height=point_shadow_tile*2;
  const uint16_t resolution=scenery_shadow_resolution(frame_debug(), frame_graphics());
  perf::Scope perf_scope(perf::Zone::Shadows);
  perf::Scope detail_scope(perf::Zone::SunShadows);
  static_shadow_active_ = false;
  static_shadow_local_ = false;
  shadow_cascades_active_ = false;
  shadow_meshes_.clear();
  point_shadow_active_ = false;
  shadow_blend_ = 0.f;
  // Worker jobs have joined by the next frame. Never retain a partial
  // draw if a different encoder used up the transient instance buffer.
  if (sun_submission_incomplete_.exchange(false, std::memory_order_relaxed)) {
    shadow_cache_valid_ = false;
    sun_backdrop_valid_ = false;
    cascade_tile_valid_.fill(false);
  }
  if (point_light_ && point_light_->valid() && point_light_->casts_shadows &&
      video.shadows != 0 && debug_overlay_.render_options().map_shadows &&
      bgfx::isValid(static_shadow_program_)) {
    sun_backdrop_valid_ = false;
    const auto &light = *point_light_;
    if (!bgfx::isValid(static_shadow_fb_) ||
        static_shadow_size_ != point_shadow_width) {
      shadow_cache_valid_ = false;
      if (bgfx::isValid(static_shadow_fb_))
        bgfx::destroy(static_shadow_fb_);
      static_shadow_fb_ = BGFX_INVALID_HANDLE;
      static_shadow_tex_ = BGFX_INVALID_HANDLE;
      destroy_extra_sun_atlases();
      const auto depth = bgfx::createTexture2D(
          point_shadow_width, point_shadow_height, false, 1,
          bgfx::TextureFormat::D32F,
          BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
      if (!bgfx::isValid(depth))
        return;
      static_shadow_fb_ = bgfx::createFrameBuffer(1, &depth, true);
      if (!bgfx::isValid(static_shadow_fb_)) {
        bgfx::destroy(depth);
        return;
      }
      static_shadow_tex_ = depth;
      static_shadow_size_ = point_shadow_width;
    }
    shadow_origin_ = light.position;
    shadow_origin_world_ = scene_instances_world();
    auto casters = collect_interior_casters();
    auto& stamps = casters.stamps;
    for (const auto& stamp : stamps) shadow_meshes_.insert(stamp.source);
    static_shadow_active_ = true;
    static_shadow_local_ = true;
    point_shadow_active_ = true;
    static_shadow_eye_ = light.position;
    static_shadow_distance_ = light.range;
    // Colour/intensity/ambient updates do not change the depth field.
    const bool same_light = cached_point_light_ &&
                            cached_point_light_->position == light.position &&
                            cached_point_light_->range == light.range;
    if (shadow_cache_valid_ && same_light && stamps == shadow_cached_casters_ &&
        frame_debug().shadow_caching)
      return;
    const auto *caps = bgfx::getCaps();
    for (unsigned face = 0; face < 6; ++face) {
      const auto projection = point_shadow_projection(
          face, light.range, caps->homogeneousDepth, caps->originBottomLeft);
      point_shadow_matrices_[face] = projection.sample;
      const auto frustum =
          view_frustum(projection.view.data(), projection.projection.data());
      const auto view = point_shadow_views[face];
      bgfx::setViewFrameBuffer(view, static_shadow_fb_);
      bgfx::setViewRect(view, uint16_t(face % 3 * point_shadow_tile),
                        uint16_t(face / 3 * point_shadow_tile),
                        point_shadow_tile, point_shadow_tile);
      bgfx::setViewClear(view, BGFX_CLEAR_DEPTH, uint32_t(0), 1.f, 0);
      bgfx::setViewTransform(view, projection.view.data(),
                             projection.projection.data());
      enc()->touch(view);
      draw_interior_casters(view, casters, &frustum, light.position.data());
    }
    static_shadow_matrix_ = point_shadow_matrices_[3];
    cached_point_light_ = point_light_;
    shadow_cached_casters_ = std::move(stamps);
    shadow_cache_valid_ = true;
    ++shadow_atlas_revision_;
    return;
  }
  if (cached_point_light_)
    shadow_cache_valid_ = false;
  cached_point_light_.reset();
  // outdoor_lighting_: the collection's scene_instances_outdoor (#676).
  if (!eye || video.shadows == 0 || !outdoor_lighting_) {
    shadow_cache_valid_ = false;
    if (bgfx::isValid(static_shadow_fb_)) bgfx::destroy(static_shadow_fb_);
    static_shadow_fb_ = BGFX_INVALID_HANDLE;
    static_shadow_tex_ = BGFX_INVALID_HANDLE;
    destroy_extra_sun_atlases();
    atlas_sun_valid_ = false;
    sun_batch_cache_.reset();  // let an unloaded world's props go
    return;
  }
  if (!debug_overlay_.render_options().map_shadows || !bgfx::isValid(static_shadow_program_))
    return;
  // The selected world's light is independent of visible terrain geometry.
  // Dealers/addons may contain only ordinary SCX meshes, or no ground in view.
  const auto &sun = env_.light;
  if (!sun.has_direction) return;
  const auto sun_direction = shadow_sun_direction(sun);
  if (sun_direction[1] >= 0.02f) return;
  const uint16_t size = resolution * 2;
  const bool conservative =
      (bgfx::getCaps()->supported & BGFX_CAPS_CONSERVATIVE_RASTER) != 0;
  if (size != static_shadow_size_ && bgfx::isValid(static_shadow_fb_)) {
    shadow_cache_valid_ = false;
    bgfx::destroy(static_shadow_fb_);
    static_shadow_fb_ = BGFX_INVALID_HANDLE;
    static_shadow_tex_ = BGFX_INVALID_HANDLE;
    destroy_extra_sun_atlases();
  }
  if (!bgfx::isValid(static_shadow_fb_)) {
    if (!ensure_sun_atlas(size, static_shadow_fb_, static_shadow_tex_)) return;
    static_shadow_size_ = size;
    cascade_tile_valid_.fill(false);
  }
  const auto *caps = bgfx::getCaps();
  const float focus[3] = {eye[0], eye[1], -eye[2]};
  const float direction[3] = {sun_direction[0], sun_direction[1],
                              -sun_direction[2]};
  const auto& debug = frame_debug();
  const auto radii = cascade_radii(debug);
  const auto previous_eye = static_shadow_eye_;
  static_shadow_eye_ = {focus[0], focus[1], focus[2]};
  const bool new_world = shadow_origin_world_ != scene_instances_world();
  if (new_world) {
    shadow_origin_world_ = scene_instances_world();
    shadow_origin_ = static_shadow_eye_;
  }
  shadow_rebase_origin(shadow_origin_, focus, direction, resolution);
  const bool previous_frame = sun_cascade_frame_ == frames_ - 1;
  const bool continuous = previous_frame && shadow_cached_origin_ == shadow_origin_;
  const bool gap = !previous_frame && sun_cascade_frame_ != frames_;
  const bool new_layout = new_world || shadow_cached_origin_ != shadow_origin_ ||
                          shadow_cached_settings_.outer_radius != radii.back() ||
                          shadow_cached_settings_.cascades != debug.sun_cascades;
  // A gap or layout change also makes the previous angle unsuitable for
  // blending. A second evaluation in the same frame is not a gap.
  if (new_layout || gap) {
    cascade_tile_valid_.fill(false);
    shadow_cache_valid_ = sun_backdrop_valid_ = shadow_blending_ = false;
  }
  const bool same_sun = atlas_sun_valid_ && sun_direction == atlas_sun_direction_;
  update_shadow_crossfade(sun_direction, previous_eye, size);

  // Keep the exact texel lattice and depth origin of a complete atlas.
  // Only the light projections follow this centre. Receiver splits,
  // character selection and the floating origin still follow the live eye.
  const bool can_layer = std::all_of(debug.sun_cascades.begin(), debug.sun_cascades.end(),
                                    [](bool on) { return on; }) && sun_depth_copy(size);
  const bool moving_cache = debug.shadow_caching && debug.shadow_sun_step > 0.f && can_layer;
  const float alternate_step = std::min(4.f, shadow_focus_travel(radii[2], resolution));
  const auto moved = [&](const std::array<float, 3>& from) {
    return std::hypot(focus[0] - from[0], focus[1] - from[1], focus[2] - from[2]);
  };
  const float step = moved(previous_eye);
  const bool tracking = continuous && moving_cache && step <= shadow_focus_travel(radii[0], resolution);
  // A far tile can keep its centre much longer than the near tile.
  // Hold each inside its own guard band instead of refreshing all four
  // whenever the nearest tile needs new scenery.
  auto centres = shadow_centres_;
  std::array<float, 4> travel{};
  for (size_t i = 0; i < radii.size(); ++i) {
    travel[i] = moving_cache ? shadow_focus_travel(radii[i], resolution) : 0.f;
    if (i >= 2 && debug.cascade_alternation) travel[i] = std::max(travel[i], alternate_step);
    if (!tracking || !same_sun || !shadow_cache_valid_ ||
        shadow_cached_settings_.travel[i] != travel[i] || !(moved(centres[i]) <= travel[i]))
      centres[i] = static_shadow_eye_;
  }
  // All four light volumes are nested even at opposite travel limits.
  // Collect the scene once around the actual outer projection.
  const auto relative_to_origin = [&](const std::array<float,3>& centre) {
    return std::array<float,3>{centre[0] - shadow_origin_[0], centre[1] - shadow_origin_[1],
                               centre[2] - shadow_origin_[2]};
  };
  const auto outer_focus = relative_to_origin(centres.back());
  const float* relative_focus = outer_focus.data();
  const auto outer = shadow_projection(relative_focus,direction,radii.back(),resolution,
      caps->homogeneousDepth,caps->originBottomLeft);
  auto outer_world_view=outer.view;
  for(int row=0;row<3;++row) for(int axis=0;axis<3;++axis)
    outer_world_view[12+row]-=outer.view[axis*4+row]*shadow_origin_[axis];
  const auto outer_frustum=view_frustum(outer_world_view.data(),outer.projection.data());
  // One scene traversal; nested light volumes reuse these immutable draw records.
  // Shared with the cascade jobs (#359), which may run on worker encoders
  // after this function returns; nothing writes them after collection.
  struct SunCasters {
    std::vector<SceneInstance> casters;
    std::shared_ptr<const std::vector<SceneBatch>> batches;
    std::shared_ptr<const std::vector<SceneBatch>> far_batches;  // cascades 2 and 3
    std::vector<SunSkinCaster> skinned;
  };
  const auto sun_casters=std::make_shared<SunCasters>();
  // Keep the preceding lists alive if sun_prop_batches replaces them below.
  const auto previous_batches = sun_batch_cache_;
  const auto previous_far_batches = sun_far_batch_cache_;
  {
    perf::Scope collect_scope(perf::Zone::SunCollect);
    static auto& t_instances=dbg::stat("Render/Sun casters/Instances",dbg::Kind::Time,{},
        "World instances and unbatched map props of the outer frustum");
    static auto& t_batches=dbg::stat("Render/Sun casters/Prop batches",dbg::Kind::Time,{},
        "Batched map props, collected again when the cached set expires");
    static auto& t_count=dbg::stat("Render/Sun casters/Instances kept",dbg::Kind::Count,"instances");
    {
      dbg::Timer timer(t_instances);
      sun_casters->casters=scene_instances_collect_casters(&outer_frustum);
    }
    t_count.add(double(sun_casters->casters.size()));
    dbg::Timer timer(t_batches);
    sun_casters->batches=sun_prop_batches(relative_focus,direction,resolution);
    sun_casters->far_batches=frame_debug().cascade_far_lod && sun_far_batch_cache_ ? sun_far_batch_cache_
                                                                                     : sun_casters->batches;
  }
  const auto& casters=sun_casters->casters;
  const auto& outer_batches=*sun_casters->batches;
  for(const auto& instance:casters) {
    if(!instance.geometry || instance.sky || instance.vehicle_material || instance.occupant ||
       instance.gpu_skin || instance.light_flags || instance.emissive_overlay) continue;
    shadow_meshes_.insert(instance.geometry.get());
    cache_scene_mesh(instance.geometry,nullptr,false);
  }
  for(const auto& batch:outer_batches) if(batch.geometry) {
    shadow_meshes_.insert(batch.geometry.get());cache_scene_mesh(batch.geometry,nullptr,true);
  }
  if(sun_casters->far_batches!=sun_casters->batches)
    for(const auto& batch:*sun_casters->far_batches) if(batch.geometry) {
      shadow_meshes_.insert(batch.geometry.get());cache_scene_mesh(batch.geometry,nullptr,true);
    }
  // The frozen list also carries secondary poses outside the camera.
  // The driver stays out of the sun atlas like the other cabin parts.
  auto& skinned_casters=sun_casters->skinned;
  if (bgfx::isValid(ao_skin_depth_program_) && frame_debug().skinned_casters) {
    for (const auto& instance : instances_) {
      if (!instance.geometry || !instance.gpu_skin || instance.occupant || instance.skin.size() < 48u * 16u ||
          instance.light_flags || instance.emissive_overlay || instance.opacity < .99f) continue;
      const float dx = instance.transform[12] - focus[0], dy = instance.transform[13] - focus[1],
                  dz = instance.transform[14] - focus[2];
      const float distance2 = dx*dx + dy*dy + dz*dz;
      if (distance2 > kSkinnedShadowRange * kSkinnedShadowRange) continue;
      const auto found = instance_meshes_.find(instance.geometry.get());
      if (found == instance_meshes_.end() || !bgfx::isValid(found->second.skin_vbh) ||
          !bgfx::isValid(found->second.ibh)) continue;
      // A split bounds receivers. In low sun a caster outside it
      // can still shadow the road inside. Test the closest point of
      // the forward light ray to the eye, allowing for animated limbs.
      const float toward = std::min(0.f, dx*direction[0] + dy*direction[1] + dz*direction[2]);
      const float nearest2 = distance2 - toward*toward;
      uint8_t first = 0;
      while (first < radii.size() && nearest2 > (radii[first] + 3.f) * (radii[first] + 3.f)) ++first;
      skinned_casters.push_back({&instance, first});
    }
  }
  std::array<ShadowProjection,4> projections;
  std::array<bool,4> unchanged{};
  bool same_projection = shadow_cached_origin_ == shadow_origin_;
  for (size_t i = 0; i < radii.size(); ++i) {
    const auto at = relative_to_origin(centres[i]);
    projections[i] = i == radii.size() - 1 ? outer :
        shadow_projection(at.data(), direction, radii[i], resolution,
                          caps->homogeneousDepth, caps->originBottomLeft);
    // Even a move that happens to snap to the same matrix can change
    // which casters are wholly inside the next finer split.
    unchanged[i] = centres[i] == shadow_centres_[i] && projections[i].sample == shadow_cascade_matrices_[i];
    same_projection = same_projection && unchanged[i];
  }
  // First daylight has no preceding camera step. Save its fresh scenery
  // now so the next pose can reuse it. Fast camera jumps between
  // consecutive sun frames still take the direct path.
  const bool start_cache = gap && moving_cache;
  const bool record_casters = same_projection || tracking || start_cache;
  std::vector<ShadowCasterStamp> stamps;
  std::vector<SunBatchMeshStamp> batch_stamps;
  std::vector<ShadowCasterStamp> moving;
  const bool use_far_batches = sun_casters->far_batches != sun_casters->batches;
  if (record_casters) {
    stamps.reserve(casters.size());
    moving.reserve(shadow_cached_moving_.size());
    for (const auto& instance : casters) {
      const auto& geo = instance.geometry;
      if (!geo || instance.sky || instance.vehicle_material || instance.occupant || instance.gpu_skin ||
          instance.light_flags || instance.emissive_overlay) continue;
      const auto& part = instance_meshes_.at(geo.get());
      auto& list = live_sun_caster(instance) ? moving : stamps;
      list.push_back({geo.get(), geo->revision, part.vbh.idx, part.ibh.idx, instance.transform});
    }
    batch_stamps.reserve(outer_batches.size() + (use_far_batches ? sun_casters->far_batches->size() : 0));
    const auto stamp_batches = [&](const std::vector<SceneBatch>& batches) {
      for (const auto& batch : batches) {
        if (!batch.geometry || batch.instances.empty()) continue;
        const auto& part = instance_meshes_.at(batch.geometry.get());
        batch_stamps.push_back({batch.geometry.get(), batch.geometry->revision,
                                part.vbh.idx, part.ibh.idx, part.shadow_ibh().idx});
      }
    };
    stamp_batches(outer_batches);
    if (use_far_batches) stamp_batches(*sun_casters->far_batches);
  }
  const SunCasterSettings settings{radii.back(), travel, debug.sun_cascades,
                                   depth_cells_ready(), debug.cascade_caster_skip, use_far_batches, ground_culling_};
  const bool same_scene = record_casters && shadow_cache_valid_ && same_sun && debug.shadow_caching &&
      settings == shadow_cached_settings_ && stamps == shadow_cached_casters_ &&
      batch_stamps == shadow_cached_batch_meshes_ &&
      same_sun_placements(previous_batches, sun_casters->batches) &&
      (!use_far_batches || same_sun_placements(previous_far_batches, sun_casters->far_batches));
  const bool same_scenery = same_scene && same_projection;
  // One change to the prop list used to cost two full draws. A new
  // backdrop on the mandatory draw can also serve the next walking
  // pose. Stop seeding if the scenery keeps changing every frame.
  const bool reseed = sun_backdrop_valid_ && sun_scenery_stable_ && tracking;
  sun_scenery_stable_ = same_scene;
  const bool was_empty = shadow_cached_skins_.empty() && shadow_cached_moving_.empty();
  const bool clean_live = same_scenery && was_empty;
  const bool has_live = !skinned_casters.empty() || !moving.empty();
  const bool no_actors = !has_live && was_empty;
  bool same_actors = moving == shadow_cached_moving_ &&
                     shadow_cached_skins_.size() == skinned_casters.size();
  if (record_casters) {
    shadow_cached_skins_.resize(skinned_casters.size());
    for (size_t i = 0; i < skinned_casters.size(); ++i) {
      const auto& skin = *skinned_casters[i].instance;
      const auto& part = instance_meshes_.at(skin.geometry.get());
      const ShadowCasterStamp mesh{skin.geometry.get(), skin.geometry->revision,
                                   part.skin_vbh.idx, part.shadow_ibh().idx, skin.transform};
      auto& stamp = shadow_cached_skins_[i];
      const size_t bytes = stamp.bones.size() * sizeof(float);
      if (stamp.mesh != mesh || stamp.first_cascade != skinned_casters[i].first_cascade ||
          std::memcmp(stamp.bones.data(), skin.skin.data(), bytes) != 0) {
        same_actors = false;
        stamp.mesh = mesh;
        stamp.first_cascade = skinned_casters[i].first_cascade;
        std::memcpy(stamp.bones.data(), skin.skin.data(), bytes);
      }
    }
  }
  sun_cascade_frame_ = frames_;
  if (same_scenery && same_actors) {
    static_shadow_active_ = shadow_cascades_active_ = true;
    return;
  }
  // Seed clean depth on a mandatory recenter or sun step. Restore the
  // old silhouettes even when the last character has just disappeared.
  const bool seed = start_cache || (tracking && !same_projection);
  const bool layered = (seed || reseed || (continuous && same_scenery)) &&
      (has_live || (same_scene && sun_backdrop_valid_ && !no_actors)) && can_layer &&
      ensure_sun_atlas(size, sun_backdrop_fb_, sun_backdrop_tex_);
  // The first character can arrive after a recenter without a
  // backdrop. With identical scenery the live atlas is clean. Keep
  // it as the backdrop and copy it into the new live target once.
  if (layered && !sun_backdrop_valid_ && clean_live) {
    std::swap(static_shadow_fb_, sun_backdrop_fb_);
    std::swap(static_shadow_tex_, sun_backdrop_tex_);
    sun_skin_rect_.fill({0, 0, resolution, resolution});
    sun_backdrop_valid_ = true;
  }
  const bool reuse_tiles = same_scene && (layered ? sun_backdrop_valid_ : no_actors);
  sun_backdrop_valid_ = layered;
  if (layered) {
    // Live depth outside the preceding silhouettes is already clean.
    // A new projection or changed scenery still copies the entire tile.
    const SunSkinRect full{0, 0, resolution, resolution};
    for (uint16_t i = 0; i < radii.size(); ++i) {
      const auto& rect = reuse_tiles && unchanged[i] ? sun_skin_rect_[i] : full;
      if (rect.x0 >= rect.x1 || rect.y0 >= rect.y1) continue;
      const auto x = uint16_t(i % 2 * resolution + rect.x0);
      const auto y = uint16_t(i / 2 * resolution + rect.y0);
      const auto w = uint16_t(rect.x1 - rect.x0), h = uint16_t(rect.y1 - rect.y0);
      bgfx::TextureRegion src, dst;
      src.init(sun_backdrop_tex_, x, y, w, h);
      dst.init(static_shadow_tex_, x, y, w, h);
      bgfx::blit(shadow_views.front(), dst, src);
    }
    // Bound each actor once, then project its sphere through the exact
    // snapped matrices of the tiles it writes. Four extra texels cover
    // floating-point error, rounding and conservative rasterization.
    sun_skin_rect_.fill({});
    const auto include_caster = [&](const SceneInstance& actor, float extent, size_t first) {
      const float bound = actor_shadow_radius(actor, extent);
      const float root[4] = {actor.transform[12] - shadow_origin_[0], actor.transform[13] - shadow_origin_[1],
                             actor.transform[14] - shadow_origin_[2], 1.f};
      for (size_t i = first; i < radii.size(); ++i) {
        auto& rect = sun_skin_rect_[i];
        float tex[4];
        bx::vec4MulMtx(tex, root, projections[i].sample.data());
        const float x = tex[0] * resolution, y = tex[1] * resolution;
        const float pad = bound * resolution / (2.2f * radii[i]) + 4.f;
        if (!std::isfinite(pad) || !std::isfinite(x) || !std::isfinite(y)) {
          rect = full;
          continue;
        }
        // Clamping an off-tile actor first would stretch a visible
        // actor's restore rectangle all the way to the tile edge.
        if (x + pad <= 0.f || y + pad <= 0.f || x - pad >= resolution || y - pad >= resolution)
          continue;
        const auto coord = [resolution](float v) { return int(std::clamp(v, 0.f, float(resolution))); };
        rect.x0 = std::min(rect.x0, coord(x - pad));
        rect.y0 = std::min(rect.y0, coord(y - pad));
        rect.x1 = std::max(rect.x1, coord(std::ceil(x + pad)));
        rect.y1 = std::max(rect.y1, coord(std::ceil(y + pad)));
      }
    };
    for (const auto& caster : skinned_casters) {
      const auto& skin = *caster.instance;
      const auto& part = instance_meshes_.at(skin.geometry.get());
      include_caster(skin, part.skin_extent, caster.first_cascade);
    }
    for (const auto& instance : casters)
      if (instance.geometry && live_sun_caster(instance))
        include_caster(instance, posed_extent(*instance.geometry), 0);
  }
  // #361: the direct path can alternate the far tiles for ordinary
  // motion. A teleport, new sun or departure from a held centre needs
  // the complete set with its current matrices.
  const bool alternate = debug.cascade_alternation && !record_casters && same_sun &&
                         step <= alternate_step && settings == shadow_cached_settings_;
  for (size_t cascade = 0; cascade < radii.size(); ++cascade) {
    if (alternate && cascade >= 2 && cascade_tile_valid_[cascade] &&
        shadow_centres_[cascade] == previous_eye && ((size_t(frames_) + cascade) & 1u)) continue;
    const bool keep = reuse_tiles && unchanged[cascade];
    if (keep && !layered) continue;
    const auto centre = centres[cascade];
    shadow_centres_[cascade] = centre;
    const auto& projection=projections[cascade];
    shadow_cascade_matrices_[cascade] = projection.sample;
    auto world_view=projection.view;
    for(int row=0;row<3;++row) for(int axis=0;axis<3;++axis)
      world_view[12+row]-=projection.view[axis*4+row]*shadow_origin_[axis];
    const auto frustum=view_frustum(world_view.data(),projection.projection.data());
    const auto setup = [&](uint16_t view, bgfx::FrameBufferHandle target, uint16_t clear) {
      bgfx::setViewFrameBuffer(view, target);
      bgfx::setViewRect(view, uint16_t(cascade % 2 * resolution), uint16_t(cascade / 2 * resolution),
                        resolution, resolution);
      bgfx::setViewClear(view, clear, 0, 1.f, 0);
      bgfx::setViewTransform(view, projection.view.data(), projection.projection.data());
    };
    const auto origin = shadow_origin_;
    const float cascade_radius = radii[cascade];
    const uint16_t live = shadow_views[cascade];
    if (layered) setup(live, static_shadow_fb_, BGFX_CLEAR_NONE);
    const uint16_t view_id = layered ? uint16_t(kSunBackdropView + cascade) : live;
    if (!keep) setup(view_id, layered ? sun_backdrop_fb_ : static_shadow_fb_, BGFX_CLEAR_DEPTH);
    // Debug toggle (#243): an off cascade stays cleared (fully lit).
    if (!frame_debug().sun_cascades[cascade]) {
      enc()->touch(view_id);
      cascade_tile_valid_[cascade]=false;
      continue;
    }
    cascade_tile_valid_[cascade]=true;
    // One job per cascade view (#359): culling and submission may run on a
    // worker encoder, like the car lamp tiles (#270). The view setup above
    // stays on the API thread; the job only reads the shared casters, the
    // mesh cache (filled above, before any job runs) and its own copies.
    // Receivers nearer than 85 % of the finer cascade's radius never read
    // this one (#613): casters whose shadow stays there are skipped.
    const float finer_radius = cascade > 0 && debug.cascade_caster_skip ? radii[cascade - 1] : 0.f;
    const float allowance = travel[cascade];
    const std::array<float,3> sun_at{direction[0],direction[1],direction[2]};
    queue_or_run([this, sun_casters, frustum, view_id, origin, cascade_radius, conservative,
                  finer_radius, centre, allowance, sun_at, cascade, layered, live, keep] {
    const auto covered=[&](const ScxGeometry& geometry,const std::array<float,16>& transform) {
      return finer_radius>0.f &&
             shadow_inside_finer_cascade(geometry,transform,centre.data(),sun_at.data(),finer_radius,allowance);
    };
    const auto& casters=sun_casters->casters;
    const auto& outer_batches=cascade>=2 ? *sun_casters->far_batches : *sun_casters->batches;
    // The backdrop views run before the restore blit and the live
    // views, even when a single encoder submits both sets of draws.
    if (layered) {
      enc()->touch(live);
      draw_sun_skins(live, sun_casters->skinned, cascade, origin, conservative);
    }
    if (!keep) enc()->touch(view_id);
    for (const auto &instance : casters) {
      // Vehicles retain their separate nearby depth map. The scenery depth
      // shader has no skin palette; skinned casters need their own path.
      // Ground POLY also contains buildings, stairs and track structures.
      // It must cast as well as receive; receiver-plane bias handles
      // self-shadow.
      if (!instance.geometry || instance.sky || instance.vehicle_material || instance.occupant ||
          instance.gpu_skin || instance.light_flags ||
          instance.emissive_overlay)
        continue;
      const bool overlay = layered && live_sun_caster(instance);
      if (keep && !overlay) continue;
      if(!shadow_bounds_visible(*instance.geometry,instance.transform,frustum) ||
         covered(*instance.geometry,instance.transform)) continue;
      const auto found = instance_meshes_.find(instance.geometry.get());
      if (found == instance_meshes_.end())
        continue;
      const auto &part = found->second;
      if (!bgfx::isValid(part.vbh) || !bgfx::isValid(part.ibh))
        continue;
      const bool ground = part.ground && ground_culling_;
      // Allow two shadow texels for conservative coverage and the atlas
      // border. Test the original world transform before the origin shift.
      const auto local = ground ? ground_local_frustum(frustum, instance.transform.data(),
          8.f * cascade_radius / std::max(1.f, float(static_shadow_size_))) : SceneFrustum{};
      auto relative = instance.transform;
      for (int axis = 0; axis < 3; ++axis) relative[12 + axis] -= origin[axis];
      for (const auto &group : part.shadow_groups) {
        const auto surface = scx_surface(part.geo.info.version, group);
        if (surface.blend)
          continue;
        // Opaque sun casters need neither an aperture nor an alpha test.
        // The cell program uses the same position and split model/view
        // transform as vs_shadow, with no UVs or fragment discard.
        const bool depth_only = !surface.cutout && bgfx::isValid(depth_program_);
        const auto draw = [&](uint32_t first, uint32_t count) {
          if (!depth_only) {
            const auto slot = group.texture_index;
            const auto tex = slot < part.tex.size() && bgfx::isValid(part.tex[slot])
                                 ? part.tex[slot] : white_tex_;
            const float threshold = !surface.cutout ? -1.f
                                    : part.geo.info.version == 4 ? group.alpha_reference / 255.f
                                                                 : .5f;
            const float params[4] = {0.f, threshold, static_cast<float>(group.base_map.channel), 0.f};
            set_shadow_caster_params(params);
            enc()->setTexture(0, s_tex_, tex);
          }
          enc()->setTransform(relative.data());
          enc()->setVertexBuffer(0, part.vbh);
          enc()->setIndexBuffer(part.shadow_ibh(), first, count);
          // Preserve narrow casters that overlap a texel without covering its
          // centre.
          const uint64_t coverage =
              conservative ? BGFX_STATE_CONSERVATIVE_RASTER : 0;
          enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS |
                         coverage);
          set_draw_kind(&instance);
          submit_counted(overlay ? live : view_id, depth_only ? depth_program_ : static_shadow_program_);
        };
        if (ground) part.ground->depth.visible(group.index_start, group.index_count, local, 2048, draw);
        else draw(group.index_start, group.index_count);
      }
    }
    if (keep) return;
    const bool cells = depth_cells_ready();
    std::vector<SceneBatch> shadow_batches;
    for(const auto& batch:outer_batches) {
      // draw_prop_batches skips opaque sections already in the depth cells.
      // Check the selected LOD's shadow groups before testing and copying
      // every placement. A mixed mesh still needs its cutout sections.
      if (cells && depth_cell_meshes_.contains(batch.geometry.get())) {
        const auto found = instance_meshes_.find(batch.geometry.get());
        if (found == instance_meshes_.end() || !found->second.shadow_cutout) continue;
      }
      SceneBatch filtered;filtered.geometry=batch.geometry;filtered.lighting=batch.lighting;
      for(const auto& instance:batch.instances)
        if(shadow_bounds_visible(*batch.geometry,instance.transform,frustum) &&
           !covered(*batch.geometry,instance.transform)) filtered.instances.push_back(instance);
      if(!filtered.instances.empty()) shadow_batches.push_back(std::move(filtered));
    }
    if (cells)
      draw_depth_cells(view_id, frustum, origin.data(),
                       BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS |
                           (conservative ? BGFX_STATE_CONSERVATIVE_RASTER : 0));
    // Not a lamp-local field: pass that explicitly rather than reading
    // static_shadow_local_ from a worker (#270 rule).
    draw_prop_batches(view_id, shadow_batches, true, conservative, false, 0, cells);
    if (!layered)
      draw_sun_skins(view_id, sun_casters->skinned, cascade, origin, conservative);
    });
  }
  ++shadow_atlas_revision_;
  shadow_cached_casters_ = std::move(stamps);
  shadow_cached_moving_ = std::move(moving);
  shadow_cached_batch_meshes_ = std::move(batch_stamps);
  shadow_cached_settings_ = settings;
  shadow_cached_origin_ = shadow_origin_;
  shadow_cache_valid_ = record_casters;
  static_shadow_distance_ = radii.back();
  static_shadow_matrix_ = shadow_cascade_matrices_[0];
  static_shadow_active_ = true;
  shadow_cascades_active_ = true;
}

void LibBgfxBackend::update_car_depth(const float* position, const VideoOptions& video) {
  perf::Scope perf_scope(perf::Zone::Shadows);
  perf::Scope detail_scope(perf::Zone::CarDepth);
  car_depth_active_ = false;
  if (!position || video.shadows == 0 || !debug_overlay_.render_options().shadows ||
      !bgfx::isValid(static_shadow_program_)) return;

  const uint16_t size=scenery_shadow_resolution(frame_debug(), frame_graphics());
  if(bgfx::isValid(car_depth_fb_) && car_depth_size_!=size) {
    bgfx::destroy(car_depth_fb_);car_depth_fb_=BGFX_INVALID_HANDLE;car_depth_tex_=BGFX_INVALID_HANDLE;
  }
  car_depth_size_=size;
  if (!bgfx::isValid(car_depth_fb_)) {
    const auto texture = bgfx::createTexture2D(size, size, false, 1, bgfx::TextureFormat::D32F,
        BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP |
        BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT);
    if (!bgfx::isValid(texture)) return;
    car_depth_fb_ = bgfx::createFrameBuffer(1, &texture, true);
    if (!bgfx::isValid(car_depth_fb_)) {
      bgfx::destroy(texture);
      return;
    }
    car_depth_tex_ = texture;
  }

  const auto &sun = env_.light;
  // The same held direction as the cascades (#371): the car map would
  // otherwise flicker on its own as the sun moves.
  const auto sun_direction = sun.has_direction ? shadow_sun_direction(sun)
                                               : std::array<float, 3>{0.f, -1.f, 0.f};
  const bx::Vec3 direction{sun_direction[0], sun_direction[1], -sun_direction[2]};
  const auto travel = bx::normalize(direction);
  if (travel.y >= 0.02f) return;
  const bx::Vec3 centre{position[0], position[1], -position[2]};
  const bx::Vec3 up = std::abs(travel.y) > .98f ? bx::Vec3{0,0,1} : bx::Vec3{0,1,0};
  const auto* caps = bgfx::getCaps();
  float view[16], proj[16], clip[16];
  bx::mtxLookAt(view, bx::sub(centre, bx::mul(travel, 20.f)), centre, up);
  bx::mtxOrtho(proj, -14.f, 14.f, -14.f, 14.f, 0.f, 48.f, 0.f, caps->homogeneousDepth);
  bx::mtxMul(clip, view, proj);
  const float crop[16] = {
      .5f, 0.f, 0.f, 0.f, 0.f, caps->originBottomLeft ? .5f : -.5f, 0.f, 0.f,
      0.f, 0.f, caps->homogeneousDepth ? .5f : 1.f, 0.f, .5f, .5f,
      caps->homogeneousDepth ? .5f : 0.f, 1.f};
  bx::mtxMul(car_depth_matrix_.data(), clip, crop);
  constexpr uint16_t id = kVehicleShadowFirst;
  bgfx::setViewFrameBuffer(id, car_depth_fb_);
  bgfx::setViewRect(id, 0, 0, size, size);
  bgfx::setViewClear(id, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
  bgfx::setViewTransform(id, view, proj);
  enc()->touch(id);

  // The map covers 28 m around the followed car: the other cars of the frame
  // (all the visible traffic) used to be drawn into it as well. With car
  // instancing on, parts outside its box are culled and a batch's visible
  // members go in one submit per section.
  const bool reduce = frame_debug().car_instancing;
  const auto frustum = view_frustum(view, proj);
  const bool batched = reduce && bgfx::isValid(inst_shadow_program_);
  std::vector<const SceneInstance*> members;
  for (size_t index = 0; index < instances_.size(); ++index) {
    const auto& instance = instances_[index];
    if (!instance.vehicle_material || instance.light_flags || !instance.geometry) continue;
    const auto found = instance_meshes_.find(instance.geometry.get());
    if (found == instance_meshes_.end()) continue;
    const auto& part = found->second;
    if (!bgfx::isValid(part.vbh) || !bgfx::isValid(part.ibh)) continue;
    const auto* batch = batched ? car_batch_at(index) : nullptr;
    members.clear();
    if (batch) {
      if (batch->leader != index) continue;
      for (const uint32_t member : batch->members) {
        const auto& other = instances_[member];
        if (shadow_bounds_visible(*other.geometry, other.transform, frustum))
          members.push_back(&other);
      }
      if (members.empty()) continue;
    } else if (reduce && !shadow_bounds_visible(*instance.geometry, instance.transform, frustum)) {
      continue;
    }
    bgfx::InstanceDataBuffer idb{};
    if (batch && !car_instance_data(idb, members.data(), members.size(), nullptr, false)) continue;
    for (const auto& group : part.geo.groups) {
      if ((group.material_flags & 0x40000000u) || group.diffuse[3] < .99f) continue;
      const float opaque[4] = {0.f, -1.f, 0.f, 0.f};
      set_shadow_caster_params(opaque);
      enc()->setTexture(0, s_tex_, white_tex_);
      if (batch) enc()->setInstanceDataBuffer(&idb, 0, idb.num);
      else enc()->setTransform(instance.transform.data());
      enc()->setVertexBuffer(0, part.vbh);
      enc()->setIndexBuffer(part.ibh, group.index_start, group.index_count);
      enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
      set_draw_kind(DrawKind::Car);
      submit_counted(id, batch ? inst_shadow_program_ : static_shadow_program_);
    }
  }
  car_depth_active_ = true;
}

// Smoke shadows (#454): what the tyre smoke lets through of the sun, in an
// orthographic map seen from the sun and fitted every frame to all the
// smoke (at most 200 m a side). RGB multiplies to the transmittance of
// every puff in a texel's column; alpha keeps, by MIN, the light depth of
// the puffs' fronts nearest the sun, so only receivers below the smoke
// darken (scene_shadow.sh smokeShadowTransmit, in fs_mesh and fs_vehicle).
// Debris casts nothing. No sorting: both blends are order-independent.
void LibBgfxBackend::update_smoke_shadow(const VideoOptions& video) {
  smoke_shadow_active_ = false;
  const auto& list = draws_.particles;
  const auto& clouds = draws_.clouds;
  if (list.empty() || !bgfx::isValid(particle_program_) || video.shadows == 0 ||
      !debug_overlay_.render_options().shadows)
    return;
  const auto &sun = env_.light;
  if (!sun.has_direction) return;
  // The cascades' held direction (#371), into render space.
  const auto held = shadow_sun_direction(sun);
  const bx::Vec3 t = bx::normalize(bx::Vec3{held[0], held[1], -held[2]});
  if (t.y >= -.02f) return;  // the sun below the horizon casts nothing
  const bx::Vec3 up_hint = std::abs(t.y) > .98f ? bx::Vec3{0, 0, 1} : bx::Vec3{0, 1, 0};
  const bx::Vec3 right = bx::normalize(bx::cross(up_hint, t));
  const bx::Vec3 up = bx::cross(t, right);
  // The light-space box of every cloud particle.
  std::vector<uint32_t> chosen;
  chosen.reserve(list.size());
  float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
  for (uint32_t i = 0; i < list.size() && chosen.size() < 16000; ++i) {
    const auto& p = list[i];
    if (p.cloud >= clouds.size() || clouds[p.cloud].type == 1) continue;
    const float life = std::clamp(p.age / p.life, 0.f, 1.f);
    const float radius = particle_width(p) * .5f;
    const bx::Vec3 c{p.position[0], p.position[1], -p.position[2]};
    const float axis[3] = {bx::dot(c, right), bx::dot(c, up), bx::dot(c, t)};
    for (int k = 0; k < 3; ++k) {
      lo[k] = std::min(lo[k], axis[k] - radius);
      hi[k] = std::max(hi[k], axis[k] + radius);
    }
    chosen.push_back(i);
  }
  if (chosen.empty()) return;
  constexpr float kMaxSide = 200.f;
  float half[2];
  float mid[2];
  for (int k = 0; k < 2; ++k) {
    mid[k] = (lo[k] + hi[k]) * .5f;
    half[k] = std::clamp((hi[k] - lo[k]) * .5f + 1.f, 2.f, kMaxSide * .5f);
  }
  const float depth = std::max(hi[2] - lo[2] + 2.f, 4.f);
  const bx::Vec3 eye = bx::add(bx::add(bx::mul(right, mid[0]), bx::mul(up, mid[1])),
                               bx::mul(t, lo[2] - 1.f));
  const auto* caps = bgfx::getCaps();
  float view[16], proj[16], clip[16];
  bx::mtxLookAt(view, eye, bx::add(eye, t), up);
  bx::mtxOrtho(proj, -half[0], half[0], -half[1], half[1], 0.f, depth, 0.f, caps->homogeneousDepth);
  bx::mtxMul(clip, view, proj);
  const float crop[16] = {
      .5f, 0.f, 0.f, 0.f, 0.f, caps->originBottomLeft ? .5f : -.5f, 0.f, 0.f,
      0.f, 0.f, caps->homogeneousDepth ? .5f : 1.f, 0.f, .5f, .5f,
      caps->homogeneousDepth ? .5f : 0.f, 1.f};
  bx::mtxMul(smoke_shadow_matrix_.data(), clip, crop);
  smoke_shadow_depth_scale_ = 1.f / depth;

  constexpr uint16_t kSize = 1024;
  if (!bgfx::isValid(smoke_shadow_fb_)) {
    smoke_shadow_tex_ = bgfx::createTexture2D(kSize, kSize, false, 1, bgfx::TextureFormat::RGBA16F,
        BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(smoke_shadow_tex_)) return;
    smoke_shadow_fb_ = bgfx::createFrameBuffer(1, &smoke_shadow_tex_, true);
    if (!bgfx::isValid(smoke_shadow_fb_)) {
      bgfx::destroy(smoke_shadow_tex_);
      smoke_shadow_tex_ = BGFX_INVALID_HANDLE;
      return;
    }
  }
  const uint32_t n = static_cast<uint32_t>(chosen.size());
  if (bgfx::getAvailTransientVertexBuffer(n * 4, layout_) < n * 4 ||
      bgfx::getAvailTransientIndexBuffer(n * 6) < n * 6) return;
  bgfx::TransientVertexBuffer vb;
  bgfx::TransientIndexBuffer ib;
  bgfx::allocTransientVertexBuffer(&vb, n * 4, layout_);
  bgfx::allocTransientIndexBuffer(&ib, n * 6);
  auto* out = reinterpret_cast<MeshVertex*>(vb.data);
  auto* index = reinterpret_cast<uint16_t*>(ib.data);
  static constexpr float kCorner[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};
  for (uint32_t j = 0; j < n; ++j) {
    const auto& p = list[chosen[j]];
    const float life = std::clamp(p.age / p.life, 0.f, 1.f);
    const float radius = particle_width(p) * .5f;
    // The same alpha as draw_particles.
    const float alpha = std::clamp((p.alpha0 + (p.alpha1 - p.alpha0) * std::pow(life, 1.5f)) *
                                       std::clamp(p.age / .15f, 0.f, 1.f), 0.f, 1.f);
    const uint32_t rgba = 0x00ffffffu | static_cast<uint32_t>(std::lround(alpha * 255.f)) << 24;
    for (int k = 0; k < 4; ++k) {
      MeshVertex v{};
      const float u = kCorner[k][0], w = kCorner[k][1];
      v.x = p.position[0] + (right.x * u + up.x * w) * radius;
      v.y = p.position[1] + (right.y * u + up.y * w) * radius;
      v.z = -p.position[2] + (right.z * u + up.z * w) * radius;
      v.u = u;
      v.v = w;
      v.u2 = radius;
      v.v2 = p.seed;
      v.v3 = 3.f;  // fs_particle: the smoke shadow mode
      v.rgba = rgba;
      out[j * 4 + k] = v;
    }
    const uint16_t base = static_cast<uint16_t>(j * 4);
    const uint16_t tri[6] = {base, uint16_t(base + 1), uint16_t(base + 2),
                             uint16_t(base + 1), uint16_t(base + 3), uint16_t(base + 2)};
    std::copy(std::begin(tri), std::end(tri), index + j * 6);
  }
  bgfx::setViewFrameBuffer(kSmokeShadowView, smoke_shadow_fb_);
  bgfx::setViewRect(kSmokeShadowView, 0, 0, kSize, kSize);
  bgfx::setViewClear(kSmokeShadowView, BGFX_CLEAR_COLOR, 0xffffffffu);
  bgfx::setViewTransform(kSmokeShadowView, view, proj);
  float identity[16];
  bx::mtxIdentity(identity);
  static const auto start = std::chrono::steady_clock::now();
  const float time = static_cast<float>(std::fmod(
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), 600.0));
  // y: light depth per metre of the fitted box.
  const float params[4] = {time, smoke_shadow_depth_scale_, 0.f, 0.f};
  enc()->setUniform(u_particle_params_, params);
  enc()->setTransform(identity);
  enc()->setVertexBuffer(0, &vb);
  enc()->setIndexBuffer(&ib);
  enc()->setTexture(0, s_tex_, white_tex_);
  enc()->setTexture(1, s_particle_depth_, white_tex_);
  enc()->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
                  BGFX_STATE_BLEND_FUNC_SEPARATE(BGFX_STATE_BLEND_DST_COLOR, BGFX_STATE_BLEND_ZERO,
                                                 BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE) |
                  BGFX_STATE_BLEND_EQUATION_SEPARATE(BGFX_STATE_BLEND_EQUATION_ADD,
                                                     BGFX_STATE_BLEND_EQUATION_MIN));
  submit_counted(kSmokeShadowView, particle_program_);
  smoke_shadow_active_ = true;
}

}  // namespace slrr
