// Map prop LOD (#252): stock `lod`/`lods` parsing, level selection with
// hysteresis, per-placement LOD in collection, and Valo City statistics.
// Run the stock cases only when local game assets are available.
#include "rpk_fixture.hpp"
#include "slrr/gameref.hpp"
#include "slrr/part_config.hpp"
#include "slrr/scene_instances.hpp"
#include "slrr/scene_reflection.hpp"
#include "standalone_test.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <set>
#include <span>
#include <string_view>

namespace slrr {
void spawn_ground_shell(Jvm &, const RpkIndex &, Object *);
}
using namespace slrr;

namespace {
SLRR_TEST(level_selection_and_hysteresis) {
  const std::vector<float> t{.01f, .025f};
  // Without a current level: the number of thresholds reached.
  SLRR_REQUIRE(scene_prop_lod_level(-1, .005f, t) == 0);
  SLRR_REQUIRE(scene_prop_lod_level(-1, .01f, t) == 1);
  SLRR_REQUIRE(scene_prop_lod_level(-1, .03f, t) == 2);
  // From a level, a threshold must be passed by 10 %.
  SLRR_REQUIRE(scene_prop_lod_level(2, .024f, t) == 2);
  SLRR_REQUIRE(scene_prop_lod_level(2, .022f, t) == 1);
  SLRR_REQUIRE(scene_prop_lod_level(1, .0095f, t) == 1);
  SLRR_REQUIRE(scene_prop_lod_level(1, .0089f, t) == 0);
  SLRR_REQUIRE(scene_prop_lod_level(0, .0108f, t) == 0);
  SLRR_REQUIRE(scene_prop_lod_level(0, .0111f, t) == 1);
  SLRR_REQUIRE(scene_prop_lod_level(0, .03f, t) == 2);
  SLRR_REQUIRE(scene_prop_lod_level(0, .03f, {}) == 0);
  SLRR_REQUIRE(scene_prop_lod_level(1, NAN, t) == 2);
}

// Compare every ordered placement, including those crossing cube edges.
// Reuse the same lists across different face budgets and directions.
static std::array<size_t, 6> compare_probe_faces(const std::array<float, 3>& origin) {
  std::array<SceneReflectionFace, 6> faces;
  std::array<size_t, 6> totals{};
  for (int i = 0; i < 6; ++i) {
    auto& planes = faces[i].frustum;
    const int axis = i / 2;
    const float sign = i % 2 ? -1.f : 1.f;
    planes[0][axis] = sign;
    planes[0][3] = -.15f;
    planes[1][axis] = -sign;
    planes[1][3] = 150.f;
    for (int k = 0; k < 4; ++k) {
      planes[k + 2][axis] = sign * .70710678f;
      planes[k + 2][(axis + 1 + k / 2) % 3] = k % 2 ? -.70710678f : .70710678f;
    }
    for (auto& plane : planes)
      for (int k = 0; k < 3; ++k) plane[3] -= plane[k] * origin[k];
  }
  for (size_t budget : {6u, 3u, 1u, 6u}) {
    std::swap(faces[0].frustum, faces[1].frustum);
    auto active = std::span(faces).first(budget);
    scene_instances_collect_reflection_batches(active, origin);
    for (size_t i = 0; i < budget; ++i) {
      const auto& face = faces[i];
      std::vector<SceneBatch> plain;
      scene_instances_collect_batches(&face.frustum, plain, origin.data());
      SLRR_REQUIRE(plain.size() == face.batches.size());
      totals[i] = 0;
      for (size_t j = 0; j < plain.size(); ++j) {
        const auto& a = plain[j];
        const auto& b = face.batches[j];
        SLRR_REQUIRE(a.geometry == b.geometry && a.instances.size() == b.instances.size());
        SLRR_REQUIRE(a.lighting.set == b.lighting.set && a.lighting.has_direction == b.lighting.has_direction);
        for (int axis = 0; axis < 3; ++axis) {
          SLRR_REQUIRE(a.lighting.diffuse[axis] == b.lighting.diffuse[axis]);
          SLRR_REQUIRE(a.lighting.ambient[axis] == b.lighting.ambient[axis]);
          SLRR_REQUIRE(a.lighting.specular[axis] == b.lighting.specular[axis]);
          SLRR_REQUIRE(a.lighting.direction[axis] == b.lighting.direction[axis]);
        }
        for (size_t k = 0; k < a.instances.size(); ++k) {
          SLRR_REQUIRE(a.instances[k].transform == b.instances[k].transform);
          SLRR_REQUIRE(a.instances[k].color == b.instances[k].color);
        }
        totals[i] += a.instances.size();
      }
    }
  }
  return totals;
}

SLRR_TEST(batch_workers_use_the_callers_view) {
  Fixture f;
  write_pack(f.root / "props.rpk", {}, {
    {0, 1, "native object prop.cfg\n"}, {0, 2, "", 14}, {0, 3, "", 14},
    {0, 4, "", 14}
  });
  std::ofstream(f.root / "prop.cfg") << "lods 1 0.1\nrender 0x2\nlod 0\nrender 0x3\nlod 1\n";
  const auto pack = f.packs.open_lib("props.rpk");
  const auto id = [pack](uint32_t local) { return RpkIndex::make_full_id(pack, local); };
  scene_instances_set_resources(&f.packs);
  const auto mesh = [&](uint32_t local) {
    auto m = std::make_shared<ScxGeometry>();
    m->info.ok = true;
    m->info.version = 4;
    m->position_scale = 1.f;
    m->info.bbox_max[1] = 2.f;
    m->groups.emplace_back();
    scene_instances_override_mesh(id(local), m);
    return m;
  };
  const auto low = mesh(2), high = mesh(3);
  mesh(4);
  Object root, shell;
  gameref_upsert(&root);
  auto *node = gameref_upsert(&shell, GameRefKind::RenderRef);
  node->type_id = static_cast<int32_t>(id(4));
  node->empty = false;
  gameref_set_parent(&shell, &root);
  scene_instances_select(&root, nullptr, false);

  // Each 64 m cell passes the filter (centre x=16) with just one of its
  // two placements. Use enough cells to exercise the pool on larger hosts.
  constexpr size_t cells = 96;
  GroundMapData map;
  map.render_id = id(4);
  for (size_t i = 0; i < cells; ++i)
    for (float x : {8.f, 24.f})
      map.placements.push_back({id(1), 0, {x, 0.f, float(i) * 128.f}});
  scene_instances_add_ground_props(map);
  SLRR_REQUIRE(scene_instances_lod_placements() == 2 * cells);
  ScenePropLodView view;
  view.valid = view.force_highest = true;
  scene_instances_set_lod_view(view);
  scene_instances_frame_cache(true);
  const auto snapshot = scene_instances_freeze_world();
  SLRR_REQUIRE(snapshot);
  std::vector<ScenePropShell> sources;
  const auto refresh = [&] { return scene_instances_refresh_prop_shells(sources); };
  SLRR_REQUIRE(refresh() == ScenePropChange::Layout && sources.size() == 1);
  const auto original = sources;
  SLRR_REQUIRE(refresh() == ScenePropChange::Unchanged);
  // Build another frame of the same map after moving its shell. The
  // previous submission must keep its own culling centres and transforms.
  scene_instances_frame_cache(false);
  gameref_set_matrix(&shell, 40, 0, 0, 0, 0, 0);
  scene_instances_frame_cache(true);
  std::vector<SceneBatch> moved;
  scene_instances_collect_batches(nullptr, moved);
  SLRR_REQUIRE(refresh() == ScenePropChange::Layout && sources != original);
  size_t shifted = 0;
  for (const auto &batch : moved)
    for (const auto &item : batch.instances) {
      SLRR_REQUIRE(item.transform[12] == 48.f || item.transform[12] == 64.f);
      ++shifted;
    }
  SLRR_REQUIRE(shifted == 2 * cells);
  // The host's next camera selects the low mesh. The frozen submission must
  // still select the high mesh even on a worker that has no bound world.
  view.force_highest = false;
  view.eye[1] = 10000.f;
  scene_instances_set_lod_view(view);
  scene_instances_bind_world(snapshot.get());
  SLRR_REQUIRE(refresh() == ScenePropChange::Layout && sources == original);
  float limit = 12.f;
  scene_instances_set_size_filter([](const float center[3], float, void *user) {
    return center[0] > *static_cast<const float *>(user);
  }, &limit);
  std::vector<SceneBatch> frozen, live;
  scene_instances_collect_batches(nullptr, frozen);
  for (const auto &batch : frozen)
    for (const auto &item : batch.instances) SLRR_REQUIRE(item.transform[12] == 24.f);
  // Of x=8 and x=24, only the latter passes the size filter. Seen from
  // x=16, z=-8 it lies exactly on the +X and +Z seam.
  const auto views = compare_probe_faces({16.f, 1.f, -8.f});
  SLRR_REQUIRE(views[0] == 1 && views[1] == 0 && views[4] == 1);
  scene_instances_set_size_filter(nullptr, nullptr);
  scene_instances_bind_world(nullptr);
  scene_instances_frame_cache(false);
  gameref_set_matrix(&shell, 0, 0, 0, 0, 0, 0);
  scene_instances_frame_cache(true);
  scene_instances_collect_batches(nullptr, live);
  scene_instances_frame_cache(false);
  // Two-metre radius about the pivot. At 20 metres the first placement
  // in the first cell is exactly on its 0.1 boundary.
  view.crossfade = view.update = true;
  const auto transition = [&](float height) {
    view.eye = {8.f, height, 0.f};
    scene_instances_set_lod_view(view);
    std::vector<SceneBatch> draws;
    scene_instances_collect_batches(nullptr, draws);
    float hi = 0, lo = 0;
    int members = 0, depth = 0;
    for (const auto& batch : draws) {
      for (const auto& item : batch.instances) {
        if (item.transform[12] != 8.f || item.transform[14] != 0.f) continue;
        ++members;
        if (scene_prop_dominant(item.lod_cut)) ++depth;
        (batch.geometry == high ? hi : lo) = item.lod_cut;
      }
    }
    SLRR_REQUIRE(depth == 1 && hi == -lo);
    SLRR_REQUIRE(members == (hi != 0 ? 2 : 1));
    return hi;
  };
  SLRR_REQUIRE(transition(23.f) == 0);
  const float far_cut = transition(21.f);
  SLRR_REQUIRE(far_cut > 0 && far_cut < .5f);
  SLRR_REQUIRE(transition(20.f) == .5f);
  const float near_cut = transition(19.f);
  SLRR_REQUIRE(near_cut > .5f && near_cut < 1.f);
  SLRR_REQUIRE(transition(17.f) == 0);
  SLRR_REQUIRE(transition(21.f) == far_cut);
  view.crossfade = view.update = false;
  SLRR_REQUIRE(transition(20.f) == 0);
  view.crossfade = view.update = view.force_highest = true;
  SLRR_REQUIRE(transition(20.f) == 0);
  // Two shells referencing one map must also coexist in a single frame.
  Object second;
  auto *other = gameref_upsert(&second, GameRefKind::RenderRef);
  other->type_id = static_cast<int32_t>(id(4));
  other->empty = false;
  gameref_set_parent(&second, &root);
  gameref_set_matrix(&second, 40, 0, 0, 0, 0, 0);
  std::vector<SceneBatch> both;
  scene_instances_collect_batches(nullptr, both);
  SLRR_REQUIRE(refresh() == ScenePropChange::Layout && sources.size() == 2);
  SLRR_REQUIRE(sources[0].generation == sources[1].generation && sources[0].transform != sources[1].transform);
  SLRR_REQUIRE(refresh() == ScenePropChange::Unchanged);
  std::array<size_t, 2> halves{};
  for (const auto &batch : both)
    for (const auto &item : batch.instances)
      ++halves[item.transform[12] >= 40.f];
  SLRR_REQUIRE(halves[0] == 2 * cells && halves[1] == 2 * cells);
  gameref_remove(&second);
  SLRR_REQUIRE(refresh() == ScenePropChange::Layout && sources == original);
  scene_instances_set_lod_view({});
  gameref_remove(&shell);
  gameref_remove(&root);
  scene_instances_set_resources(nullptr);

  const auto count = [](const auto &batches, const auto &geometry) {
    const auto batch = std::find_if(batches.begin(), batches.end(),
        [&](const auto &b) { return b.geometry == geometry; });
    SLRR_REQUIRE(batch != batches.end());
    return batch->instances.size();
  };
  SLRR_REQUIRE(frozen.size() == 2 && live.size() == 2);
  SLRR_REQUIRE(count(frozen, high) == cells && count(frozen, low) == 0);
  SLRR_REQUIRE(count(live, low) == 2 * cells && count(live, high) == 0);
}

SLRR_TEST(reflection_uses_geometry_centre) {
  Fixture f;
  write_pack(f.root / "offset.rpk", {}, {
    {0, 1, "native object offset.cfg\n"}, {0, 2, "", 14}, {0, 3, "", 14}
  });
  std::ofstream(f.root / "offset.cfg") << "render 0x2\n";
  const auto pack = f.packs.open_lib("offset.rpk");
  const auto id = [pack](uint32_t local) { return RpkIndex::make_full_id(pack, local); };
  scene_instances_set_resources(&f.packs);
  auto mesh = std::make_shared<ScxGeometry>();
  mesh->info.ok = true;
  mesh->info.version = 4;
  mesh->position_scale = .01f;
  mesh->info.bbox_max[1] = 200.f;
  mesh->info.bbox_min[2] = mesh->info.bbox_max[2] = 12000.f;
  mesh->groups.emplace_back();
  scene_instances_override_mesh(id(2), mesh);
  scene_instances_override_mesh(id(3), std::make_shared<ScxGeometry>(*mesh));
  Object root, shell;
  gameref_upsert(&root);
  auto *node = gameref_upsert(&shell, GameRefKind::RenderRef);
  node->type_id = static_cast<int32_t>(id(3));
  node->empty = false;
  gameref_set_parent(&shell, &root);
  scene_instances_select(&root, nullptr, false);

  // Both models sit 120 m from their pivots. The probe is at script
  // Z=40, exactly on the first mesh and on the second mesh's pivot.
  GroundMapData map;
  map.render_id = id(3);
  for (float z : {-80.f, 40.f}) map.placements.push_back({id(1), 0, {0.f, 0.f, z}});
  scene_instances_add_ground_props(map);
  std::vector<SceneBatch> batches;
  scene_instances_collect_batches(nullptr, batches);
  SLRR_REQUIRE(batches.size() == 1 && batches[0].instances.size() == 2);
  const float origin[] = {0.f, 1.f, -40.f};
  scene_instances_collect_batches(nullptr, batches, origin);
  SLRR_REQUIRE(batches[0].instances.size() == 1);
  SLRR_REQUIRE(std::abs(batches[0].instances[0].transform[14] - 80.f) < .01f);
  gameref_remove(&shell);
  gameref_remove(&root);
  scene_instances_set_resources(nullptr);
}

struct Game {
  Fixture f;
  int32_t objects = 0;
  Game() {
    const auto root = fs::absolute("game");
    f.vm.set_game_root(root.string());
    f.packs.set_root(root.string());
    f.packs.open_all();
    const auto *pack = f.packs.pack_by_path("objects.rpk");
    SLRR_REQUIRE(pack);
    objects = pack->pack_id;
  }
  uint32_t object(uint32_t local) const { return RpkIndex::make_full_id(objects, local); }
  // A map object's ICFG text, parsed like the ground props do.
  PartConfig object_config(uint32_t local) const {
    const auto bytes = f.packs.read_payload(object(local));
    SLRR_REQUIRE(bytes.size() > 8 && std::memcmp(bytes.data(), "ICFG", 4) == 0);
    const auto separator = std::find(bytes.begin() + 8, bytes.end(), 0);
    SLRR_REQUIRE(separator != bytes.end());
    const std::string cfg(separator + 1, bytes.end());
    return parse_part_config(cfg, &f.packs, objects);
  }
};

SLRR_TEST(stock_lod_parsing) {
  Game g;
  const auto lamp = g.object_config(0x18e); // lamp_base
  std::printf("lamp_base: %zu renders, lods:", lamp.renders.size());
  for (const float v : lamp.lod_sizes) std::printf(" %g", v);
  std::printf(" errors=%zu\n", lamp.errors.size());
  SLRR_REQUIRE(lamp.lod_sizes == (std::vector<float>{.01f, .025f}));
  int hi = 0, lo = 0;
  for (const auto &render : lamp.renders) {
    if ((render.resource & 0xffff) == 0x118) {
      SLRR_REQUIRE(render.lod_level == 2 && render.lod_last == 2);
      ++hi;
    }
    if ((render.resource & 0xffff) == 0x13) {
      SLRR_REQUIRE(render.lod_level == 0 && render.lod_last == 1);
      ++lo;
    }
  }
  SLRR_REQUIRE(hi == 1 && lo == 1);
  const auto shop = g.object_config(0x42); // 06x5_shop
  SLRR_REQUIRE(shop.lod_sizes == (std::vector<float>{.001f, .0025f}));
  SLRR_REQUIRE(g.object_config(0x18c).lod_sizes.empty()); // kislampa
}

SLRR_TEST(placement_lod_in_collection) {
  Game g;
  Object root, shell;
  gameref_upsert(&root);
  auto *node = gameref_upsert(&shell, GameRefKind::RenderRef);
  node->type_id = static_cast<int32_t>(g.object(0x1ad));
  node->empty = false;
  gameref_set_parent(&shell, &root);
  scene_instances_set_resources(&g.f.packs);
  scene_instances_select(&root, nullptr, false);
  // One fa03a tree at the origin: hi 0xd8 (lod 2 2), lo 0x5d5 (lod 0 1),
  // lods 2 0.01 0.025.
  GroundMapData map;
  map.render_id = static_cast<uint32_t>(node->type_id);
  GroundMapData::Placement tree;
  tree.type = g.object(0x182);
  tree.seed = 0;
  map.placements.push_back(tree);
  scene_instances_add_ground_props(map);
  SLRR_REQUIRE(scene_instances_lod_placements() == 1);
  // hi = objects 0xd8, lo = objects 0x5d5 (told apart by mesh path below).
  const auto drawn = [&](float distance, bool update, bool force = false) {
    ScenePropLodView view;
    view.eye = {0.f, 2.f, distance};
    view.update = update;
    view.valid = true;
    view.force_highest = force;
    scene_instances_set_lod_view(view);
    // Single props report their resource id; batches carry their mesh path.
    std::vector<SceneBatch> batches;
    scene_instances_collect_batches(nullptr, batches);
    std::set<uint32_t> types;
    for (const auto &instance : scene_instances_collect(nullptr))
      if (instance.key != &shell && instance.type_id) types.insert(static_cast<uint32_t>(instance.type_id));
    std::vector<std::string> paths;
    for (const auto &batch : batches)
      if (!batch.instances.empty()) paths.push_back(batch.geometry->info.path);
    return std::pair{types, paths};
  };
  // Find which batch path belongs to which LOD from the two extremes.
  const auto near_set = drawn(3.f, true);
  const auto far_set = drawn(3000.f, true);
  std::printf("tree near: %zu instances %zu batches (%s); far: %zu instances %zu batches (%s)\n",
              near_set.first.size(), near_set.second.size(),
              near_set.second.empty() ? "-" : near_set.second.front().c_str(), far_set.first.size(),
              far_set.second.size(), far_set.second.empty() ? "-" : far_set.second.front().c_str());
  const auto one = [](const std::pair<std::set<uint32_t>, std::vector<std::string>> &s) {
    return s.first.size() + s.second.size() == 1;
  };
  SLRR_REQUIRE(one(near_set) && one(far_set));
  const auto label = [](const std::pair<std::set<uint32_t>, std::vector<std::string>> &s) {
    return s.second.empty() ? std::to_string(*s.first.begin()) : s.second.front();
  };
  const std::string hi_label = label(near_set), lo_label = label(far_set);
  SLRR_REQUIRE(hi_label != lo_label);

  // Walk away and back: exactly one LOD at every step, switching once each
  // way, farther on the way out than on the way back (hysteresis).
  float out_switch = 0.f, in_switch = 0.f;
  std::string previous = hi_label;
  drawn(3.f, true);
  for (float d = 3.f; d <= 1500.f; d *= 1.01f) {
    const auto s = drawn(d, true);
    SLRR_REQUIRE(one(s));
    const auto now = label(s);
    if (now != previous) {
      SLRR_REQUIRE(out_switch == 0.f && now == lo_label);
      out_switch = d;
    }
    previous = now;
  }
  for (float d = 1500.f; d >= 3.f; d /= 1.01f) {
    const auto s = drawn(d, true);
    SLRR_REQUIRE(one(s));
    const auto now = label(s);
    if (now != previous) {
      SLRR_REQUIRE(in_switch == 0.f && now == hi_label);
      in_switch = d;
    }
    previous = now;
  }
  std::printf("tree LOD switch: out at %.1f m, back at %.1f m\n", out_switch, in_switch);
  SLRR_REQUIRE(out_switch > in_switch && in_switch > 0.f);
  SLRR_REQUIRE(out_switch / in_switch > 1.15f && out_switch / in_switch < 1.3f);
  // Non-updating passes reuse the stored level; force_highest shows hi.
  drawn(3000.f, true);
  SLRR_REQUIRE(label(drawn(3.f, false)) == lo_label);
  SLRR_REQUIRE(label(drawn(3000.f, false, true)) == hi_label);
  scene_instances_set_lod_view({});
  SLRR_REQUIRE(label(drawn(3000.f, false, false)) == lo_label);
  scene_instances_set_lod_view({});
  gameref_remove(&shell);
  gameref_remove(&root);
  scene_instances_set_resources(nullptr);
}

SLRR_TEST(valo_city_lod_statistics) {
  Game g;
  scene_instances_set_resources(&g.f.packs);
  const auto pack = g.f.packs.open_lib("maps/city.rpk");
  const auto ground_id = RpkIndex::make_full_id(pack, 1);
  Object *root = g.f.vm.new_object("java.util.resource.GroundRef");
  gameref_upsert(root, GameRefKind::GroundRef)->type_id = static_cast<int32_t>(ground_id);
  spawn_ground_shell(g.f.vm, g.f.packs, root);
  scene_instances_select(root, nullptr, false);
  // Eye at the first ground shell origin, 2 m up: whole-city prop totals.
  float frame[16];
  SLRR_REQUIRE(scene_instances_ground_frame(root, frame));
  const auto totals = [&](bool force) {
    ScenePropLodView view;
    view.eye = {frame[12], frame[13] + 2.f, frame[14]};
    view.update = view.valid = true;
    view.force_highest = force;
    scene_instances_set_lod_view(view);
    uint64_t triangles = 0, placements = 0;
    std::vector<SceneBatch> batches;
    scene_instances_collect_batches(nullptr, batches);
    for (const auto &batch : batches) {
      triangles += uint64_t(batch.geometry->info.triangles) * batch.instances.size();
      placements += batch.instances.size();
    }
    for (const auto &instance : scene_instances_collect(nullptr))
      if (instance.geometry && !instance.geometry->ground_polygons) {
        triangles += uint64_t(instance.geometry->info.triangles);
        ++placements;
      }
    return std::pair{triangles, placements};
  };
  const auto highest = totals(true), lod = totals(false);
  const auto views = compare_probe_faces({frame[12], frame[13] + 2.f, -frame[14]});
  SLRR_REQUIRE(*std::max_element(views.begin(), views.end()) > 0);
  std::printf("Valo City: %zu placements with a LOD chain; whole-city prop triangles %llu -> %llu "
              "(drawn records %llu -> %llu)\n",
              scene_instances_lod_placements(), (unsigned long long)highest.first,
              (unsigned long long)lod.first, (unsigned long long)highest.second,
              (unsigned long long)lod.second);
  SLRR_REQUIRE(scene_instances_lod_placements() > 0 && lod.first < highest.first);
  {
    // #257: main-view collection time (instances + batches, LOD on) with a
    // street-level 60-degree frustum looking along +x (D3D depth 0..1).
    // Planes in render space (script Z flipped), inward normals, through the eye.
    const std::array<float, 3> eye{frame[12], frame[13] + 2.f, -frame[14]};
    const float h = std::atan(16.f / 9.f * std::tan(30.f * 3.14159265f / 180.f));
    const float v = 30.f * 3.14159265f / 180.f;
    const std::array<std::array<float, 3>, 4> sides{{{std::sin(h), 0.f, -std::cos(h)},
                                                     {std::sin(h), 0.f, std::cos(h)},
                                                     {std::sin(v), -std::cos(v), 0.f},
                                                     {std::sin(v), std::cos(v), 0.f}}};
    SceneFrustum frustum;
    for (size_t i = 0; i < 4; ++i)
      frustum[i] = {sides[i][0], sides[i][1], sides[i][2],
                    -(sides[i][0] * eye[0] + sides[i][1] * eye[1] + sides[i][2] * eye[2])};
    frustum[4] = {1.f, 0.f, 0.f, -(eye[0] + .05f)};
    frustum[5] = {-1.f, 0.f, 0.f, eye[0] + 5000.f};
    const auto time_collection = [&](bool force_highest) {
      ScenePropLodView view_lod;
      view_lod.eye = {frame[12], frame[13] + 2.f, frame[14]};
      view_lod.valid = true;
      view_lod.force_highest = force_highest;
      size_t records = 0;
      constexpr int runs = 60;
      double total = 0, checksum = 0;
      // As in the renderer: a frame cache around each frame and one batch
      // vector kept across frames (LibBgfxBackend::prop_batches_).
      std::vector<SceneBatch> batches;
      for (int i = 0; i < runs; ++i) {
        view_lod.update = true;  // one main-view collection per frame
        scene_instances_frame_cache(true);
        scene_instances_set_lod_view(view_lod);
        const auto start = std::chrono::steady_clock::now();
        // Renderer order (#260): batches, then instances.
        scene_instances_collect_batches(&frustum, batches);
        const auto instances = scene_instances_collect(&frustum);
        total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        scene_instances_frame_cache(false);
        records = instances.size();
        checksum = 0;
        for (const auto &instance : instances) checksum += instance.transform[12] + instance.transform[14];
        for (const auto &batch : batches) {
          records += batch.instances.size();
          for (const auto &placement : batch.instances)
            checksum += placement.transform[12] + 2.0 * placement.transform[14] + placement.transform[0];
        }
      }
      std::printf("  collection checksum %.6f\n", checksum);
      return std::pair{total / runs, records};
    };
    for (int round = 0; round < 2; ++round) {
      const auto highest_only = time_collection(true), with_lod = time_collection(false);
      std::printf("Valo City main-view collection: highest LOD only %.3f ms (%zu records), "
                  "LOD on %.3f ms (%zu records)\n", highest_only.first, highest_only.second,
                  with_lod.first, with_lod.second);
    }
  }
  // Far size cull as the renderer applies it at 2560x1440 (60 degree FOV):
  // projected box = radius * cot(30 deg) * 1440 / distance, everything kept
  // within 40 m. Distance stands in for view depth (all directions).
  struct Cull { std::array<float, 3> eye; float px; };
  static Cull cull;
  cull.eye = {frame[12], frame[13] + 2.f, frame[14]};
  const auto filter = [](const float center[3], float radius, void *) {
    const float d = std::hypot(center[0] - cull.eye[0], center[1] - cull.eye[1], center[2] - cull.eye[2]);
    if (d - radius < 40.f) return true;
    return radius * 1.7320508f * 1440.f / d >= cull.px;
  };
  for (const float px : {2.f, 4.f}) {
    cull.px = px;
    scene_instances_set_size_filter(filter, nullptr);
    const auto culled = totals(false);
    scene_instances_set_size_filter(nullptr, nullptr);
    std::printf("Valo City with LOD and far cull %.0f px: triangles %llu, drawn records %llu\n", px,
                (unsigned long long)culled.first, (unsigned long long)culled.second);
  }
  scene_instances_set_lod_view({});
  for (auto *child : std::vector<void *>(gameref_get(root)->children)) gameref_remove(child);
  gameref_remove(root);
  scene_instances_set_resources(nullptr);
}
} // namespace

int main(int argc, char **argv) {
  if (argc > 1 && std::string_view(argv[1]) == "--synthetic") {
    const standalone::Test tests[] = {level_selection_and_hysteresis, reflection_uses_geometry_centre,
                                      batch_workers_use_the_callers_view};
    return standalone::run("prop_lod", tests);
  }
  const standalone::Test tests[] = {level_selection_and_hysteresis, reflection_uses_geometry_centre,
                                    batch_workers_use_the_callers_view,
                                    stock_lod_parsing,
                                    placement_lod_in_collection, valo_city_lod_statistics};
  return standalone::run("prop_lod", tests);
}
