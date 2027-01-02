#include "slrr/atomic_ref.hpp"
#include "slrr/game_path.hpp"
#include "slrr/host_clock.hpp"
#include "slrr/gc_roots.hpp"
#include "slrr/frame_profiler.hpp"
#include "slrr/scene_instances.hpp"
#include "slrr/scene_reflection.hpp"
#include "slrr/debug_stats.hpp"
#include "slrr/legacy_neon.hpp"
#include "slrr/light_resource.hpp"

#include "slrr/paint_texture.hpp"
#include "slrr/ptx_image.hpp"
#include "slrr/scene_collision.hpp"
#include <chrono>
#include <limits>
#include "slrr/gameref.hpp"
#include "slrr/job_system.hpp"
#include "slrr/object.hpp"
#include "slrr/part_config.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/race_runtime.hpp"
#include "slrr/rpk_index.hpp"
#include "slrr/scene_ambience.hpp"
#include "slrr/script_lights.hpp"
#include "slrr/skeleton.hpp"
#include "slrr/vehicle_dynamics.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <span>
#include "slrr/float_chars.hpp"
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <shared_mutex>

namespace slrr {
namespace {
const RpkIndex *g_resources = nullptr;
void *g_world = nullptr;
bool g_world_frame_valid = false;  // g_world_frame matches the world list (#676)
// The frozen world the calling thread's world queries read, or null for the
// live one (#676, step 2b).
thread_local const SceneWorldSnapshot* t_bound_world = nullptr;
const std::vector<SceneInstance>& bound_world_list();
void* bound_world_root();
// Waits for a submission that may still read a frozen world (#676).
void (*g_submission_join)() = nullptr;
void join_submission() {
  if (g_submission_join) g_submission_join();
}
// Per thread: the collection sets it around its own queries.
thread_local SceneSizeFilter g_size_filter = nullptr;
thread_local void* g_size_filter_user = nullptr;
void *g_sky = nullptr;
bool g_preview_lamps = false;
SceneEnvironment g_environment_kind = SceneEnvironment::Automatic;
uint32_t g_environment = 0;
struct ShadowInfo {
  uint32_t flags = 0;
  SceneShadowDecal decal;
};
std::unordered_map<uint32_t, ShadowInfo> g_shadow_info;
std::unordered_map<uint32_t, std::shared_ptr<const ScxGeometry>> g_meshes;
std::unordered_map<uint32_t, std::shared_ptr<const ScxGeometry>> g_overrides;
// Guards g_meshes, g_overrides and g_shadow_proxies: the collection, the game
// thread and the submission all look meshes up (#676, step 2b).
std::shared_mutex g_mesh_mutex;
// Counts the changes that can swap the mesh of an id already cached (a
// clear, an override); adding a missing id does not count (#642).
uint32_t g_mesh_generation = 0;
std::unordered_map<uint32_t, std::string> g_texture_paths;
struct StaticMesh {
  std::vector<float> positions;
  std::vector<uint32_t> indices;
  float scale = 0.01f;
  float cell_size = 2.f;
  std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
  std::vector<uint32_t> large_triangles;
  // Ground surfaces (#452), as in ScxGeometry: per triangle, into `surfaces`.
  std::vector<uint16_t> triangle_surfaces;
  std::vector<GroundSurface> surfaces;
  // With surfaces, each cell list's triangles' surface ids, one per triangle
  // in the list's order (cells hold vertex triples, not triangle ids).
  std::unordered_map<uint64_t, std::vector<uint16_t>> surface_cells;
  std::vector<uint16_t> large_surfaces;
  GroundSurface surface(uint16_t s) const {
    return s < surfaces.size() ? surfaces[s] : GroundSurface{};
  }
  // The surface ids parallel to `list` (a cell list or large_triangles of
  // this mesh), or null when the mesh has none.
  const std::vector<uint16_t>* surfaces_for(const std::vector<uint32_t>& list,
                                            uint64_t cell) const {
    if (triangle_surfaces.empty()) return nullptr;
    if (&list == &large_triangles) return &large_surfaces;
    const auto found = surface_cells.find(cell);
    return found == surface_cells.end() ? nullptr : &found->second;
  }
};
std::vector<StaticMesh> g_static;
bool g_static_enabled = true;
uint64_t floor_cell(int32_t x, int32_t z) {
  return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) |
         static_cast<uint32_t>(z);
}
struct GroundPropBatch {
  uint32_t render_id = 0;
  std::vector<uint32_t> indices;
  uint32_t slot = 0;  // index in GroundPropMap::batch_ids (#260)
};
struct GroundProp {
  uint32_t render_id;
  PartMatrix pose;
  uint32_t color;
  std::array<float, 3> center{};
  float radius = 0.f;
  bool batched = false;
  bool hidden = false;   // replaced by a live loose body
  int32_t dormant = -1;  // index into GroundPropMap::dormant, or -1
  bool night_only = false;
  int32_t night_slot = -1;  // GroundPropMap::night_ids index of a night-only prop (#264)
  bool signal = false;
  RoadPoint signal_position{};
  int8_t lod_min = -1, lod_max = -1;  // stock `lod first last`; -1 always drawn
  int32_t lod_index = -1;             // GroundPropMap::lods entry of its placement
  uint32_t world_slot = 0;  // immutable index in each shell's placements
};
// One per placement with a LOD chain (#252): shell-local centre and radius
// covering all its LOD renders, the type's thresholds and the level chosen
// by the main view (-1 until first chosen).
struct PlacementLod {
  std::array<float, 3> center{};
  float radius = 0.f;
  std::vector<float> sizes;
  int level = -1;
  float size = 0.f;  // published together with level by epoch
  uint64_t epoch = 0;  // g_lod_epoch of the update that chose `level` (#257)
};
// `hidden` changes on the game thread while a submission may read it (#676).
bool prop_hidden(const GroundProp& prop) {
  return AtomicRef<bool>(const_cast<bool&>(prop.hidden)).load(std::memory_order_relaxed);
}

struct GroundPropCell {
  std::vector<GroundProp> props;
  std::vector<GroundPropBatch> batches;
  // Indices of the props neither batched nor signal, ascending (#669):
  // scene_instances_collect reads only these instead of every placement.
  std::vector<uint32_t> unbatched;
  std::array<float, 3> center{};
  float radius = 0.f;
  uint32_t world_slot = 0;
};
// A frame may use a different transform of the same map, even while a
// previous submission is reading it. Publish the whole placement cache
// together. A stationary shell shares one copy across views and frames.
struct PlacedProp {
  std::array<float, 3> center;
  PartMatrix render_matrix;  // S * shell * pose * S
  uint32_t color;
};
struct ShellPlacements {
  struct Cell {
    std::array<float, 3> center;
    float radius;
  };
  PartMatrix shell;
  std::vector<Cell> cells;
  std::vector<PlacedProp> props;
};
// A positive-mass placement stays an instanced render prop until a car comes
// close. Only then does it become a live loose body, so a map with thousands of
// small props costs nothing per tick while they lie undisturbed.
struct DormantProp {
  std::shared_ptr<const PartConfig> config;
  PartMatrix pose{};
  int32_t seed = 0;
  std::array<float, 3> local_lower{}, local_upper{};  // collision bounds, object frame
  std::array<float, 3> lower{}, upper{};  // shell-local bounds, padded
  bool promoted = false;
  void* live = nullptr;     // the loose body's node while promoted
  PartMatrix live_shell{};  // its ground shell's world frame, captured on promotion
  std::vector<std::pair<GroundPropCell*, uint32_t>> props;  // render instances to hide
};
struct GroundPropMap {
  uint32_t render_id = 0;
  uint64_t generation = 0;
  uint64_t prop_revision = 0;
  // The props are stable after the map bake. Retain cell and prop order
  // for the signal overlay without visiting every prop on a phase change.
  std::vector<const GroundProp*> signals;
  std::shared_ptr<const ScxGeometry> signal_geometry;
  uint64_t signal_stamp=0;
  std::vector<DormantProp> dormant;
  std::unordered_map<uint64_t, std::vector<uint32_t>> dormant_grid;
  std::unordered_map<uint64_t, GroundPropCell> cells;
  // The cells with unbatched props, in `cells` order (#669); filled once the
  // map's cells are complete (no cell is added afterwards).
  std::vector<const GroundPropCell*> unbatched_cells;
  std::vector<uint32_t> resources;
  // Shell-local, merged and indexed at load. Bumped when they change.
  std::vector<StaticMesh> collision_meshes;
  uint64_t collision_stamp = 0;
  collision::StaticIndex collision_shapes;
  // Type-13 `render` children of the placements, shell-local (#237). Each
  // new shell of this map attaches the same list to the light registry.
  SceneryLightList lights;
  std::vector<PlacementLod> lods;
  size_t prop_count = 0;
  std::shared_ptr<const ShellPlacements> placements;
  // Persistent batch layout (#260): one slot per batchable mesh of the map.
  std::vector<uint32_t> batch_ids;
  std::vector<std::shared_ptr<const ScxGeometry>> batch_geometry;
  std::unordered_set<const ScxGeometry*> movable_meshes;
  // The same for the night-only meshes, instanced as night overlays (#264).
  std::vector<uint32_t> night_ids;
  std::vector<std::shared_ptr<const ScxGeometry>> night_geometry;
};
ScenePropLodView g_lod_view;
// Bumped by every updating LOD view (one per main-view collection), so each
// placement's level is computed once per frame and reused by both of its
// chain members and by both collection paths (#257).
uint64_t g_lod_epoch = 1;
std::unordered_map<uint32_t, GroundPropMap> g_ground_props;
// Maps whose shells were spawned since the main view last showed a world (#744).
std::vector<uint32_t> g_spawned_maps;
// Assigned on the game thread, including when a map id is loaded again.
uint64_t g_prop_generation = 0;
// The map is cached per render id and outlives its GroundRef: each visit to a
// city builds a new GroundRef, so the one to parent a promoted prop to is
// taken from the shell that woke it, never stored with the placement.
struct PendingDormant {
  GroundPropMap* map = nullptr;
  uint32_t index = 0;
  void* ground = nullptr;
  PartMatrix shell{};
};
std::vector<PendingDormant> g_pending_dormant;
std::unordered_map<void*, std::pair<GroundPropMap*, uint32_t>> g_live_dormant;

struct GroundCollisionWorld {
  PartMatrix matrix{};
  PartMatrix inverse{};
  const GroundPropMap* source = nullptr;
  uint64_t source_stamp = 0;
  // The world-space collision: the map's own meshes for a shell at the
  // identity, else `owned`, transformed copies.
  std::vector<const StaticMesh*> meshes;
  std::vector<StaticMesh> owned;
  std::array<float, 3> bounds_min{};
  std::array<float, 3> bounds_max{};
  bool has_bounds = false;
};
std::unordered_map<void*, GroundCollisionWorld> g_ground_collision;
collision::StaticIndex g_script_collision_shapes;

struct PrimitiveSource {
  PhysicsShape shape = PhysicsShape::None;
  std::array<float, 3> size{};
  std::shared_ptr<const ScxGeometry> geometry;
};
std::unordered_map<void*, PrimitiveSource> g_primitive_sources;

struct NativeCollisionData {
  bool dynamic = false;
  // Sum and centre of the positive-mass collision bodies, object frame.
  float mass = 0.f;
  std::array<float, 3> center{};
  // SCX bodies baked into the native object's local frame, in metres.
  std::shared_ptr<const ScxGeometry> mesh;
  // Primitive bodies keep their local poses until each placement is known.
  std::vector<PartBody> primitives;
};
std::unordered_map<uint32_t, NativeCollisionData> g_native_collision;
bool ground_prop_config(const RpkIndex& rpk, uint32_t type, PartConfig& out);
const NativeCollisionData& native_collision_data(
    const RpkIndex& rpk, uint32_t type, const PartConfig* parsed = nullptr);
constexpr float kPropCellSize = 64.f;
constexpr float kDormantCell = 16.f;

int32_t prop_cell(float value) {
  return static_cast<int32_t>(std::floor(value / kPropCellSize));
}
int32_t cell_coordinate(double position, const StaticMesh& mesh) {
  return static_cast<int32_t>(std::floor(position / mesh.cell_size));
}

// A ground shell's collision mesh (the map's `collision`), with its floor
// baked and indexed once at load in the shell's own space (#701).
struct CollisionOverride {
  std::shared_ptr<const ScxGeometry> geometry;
  std::shared_ptr<const StaticMesh> local;
};
std::unordered_map<uint32_t, CollisionOverride> g_collision_overrides;

constexpr std::array<float, 16> kIdentityMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
struct FloorMesh {
  std::shared_ptr<const ScxGeometry> source;
  std::array<float, 16> matrix{};
  // Baked for this node, or the shared local bake when the node's matrix is
  // the identity.
  std::shared_ptr<const StaticMesh> mesh;
  std::vector<void *> ancestors;
};
std::unordered_map<void *, FloorMesh> g_floor_meshes;
bool g_floor_prepared = false;
uint64_t g_floor_builds = 0;
uint64_t g_floor_revision = 1;
// The map's own collision (#660): a section load, a world change, a ground
// shell rebuilt or gone. A floor mesh that moves (a knocked prop, a loose
// part) changes only g_floor_revision.
uint64_t g_static_revision = 1;
using FloorCells = std::unordered_map<uint64_t, std::vector<uint32_t>>;
using SurfaceCells = std::unordered_map<uint64_t, std::vector<uint16_t>>;
// Indexes triangles [first, last) of the mesh into cells and large.
// With surfaces, surface_cells and large_surfaces get each listed
// triangle's surface id in the same order.
void index_triangles(const StaticMesh& mesh, size_t first, size_t last, FloorCells& cells,
                     std::vector<uint32_t>& large, SurfaceCells& surface_cells,
                     std::vector<uint16_t>& large_surfaces) {
  const bool surfaces = !mesh.triangle_surfaces.empty();
  for (size_t i = first * 3; i + 2 < mesh.indices.size() && i < last * 3; i += 3) {
    float min_x = 0, max_x = 0, min_z = 0, max_z = 0;
    bool valid = true;
    for (int k = 0; k < 3; ++k) {
      const auto vertex = static_cast<size_t>(mesh.indices[i + k]) * 3;
      if (vertex + 2 >= mesh.positions.size()) {
        valid = false;
        break;
      }
      float x = mesh.positions[vertex] * mesh.scale,
            z = mesh.positions[vertex + 2] * mesh.scale;
      if (!std::isfinite(x) || !std::isfinite(z)) {
        valid = false;
        break;
      }
      if (!k) {
        min_x = max_x = x;
        min_z = max_z = z;
      } else {
        min_x = std::min(min_x, x);
        max_x = std::max(max_x, x);
        min_z = std::min(min_z, z);
        max_z = std::max(max_z, z);
      }
    }
    if (!valid)
      continue;
    const uint16_t surface = surfaces && i / 3 < mesh.triangle_surfaces.size()
                                 ? mesh.triangle_surfaces[i / 3] : uint16_t(0xffff);
    const int32_t x0 = cell_coordinate(min_x, mesh), x1 = cell_coordinate(max_x, mesh);
    const int32_t z0 = cell_coordinate(min_z, mesh), z1 = cell_coordinate(max_z, mesh);
    if ((int64_t(x1) - x0 + 1) * (int64_t(z1) - z0 + 1) > 4096) {
      large.insert(large.end(), mesh.indices.begin() + i, mesh.indices.begin() + i + 3);
      if (surfaces) large_surfaces.push_back(surface);
      continue;
    }
    for (int32_t x = x0; x <= x1; ++x)
      for (int32_t z = z0; z <= z1; ++z) {
        const uint64_t key = floor_cell(x, z);
        auto &cell = cells[key];
        cell.insert(cell.end(), mesh.indices.begin() + i,
                    mesh.indices.begin() + i + 3);
        if (surfaces) surface_cells[key].push_back(surface);
      }
  }
}

// From this size a mesh is indexed on the job pool (a map's merged
// collision has hundreds of thousands of triangles).
constexpr size_t kPoolFloorTriangles = 32768;

bool pool_floor_index(const StaticMesh& mesh) {
  return mesh.indices.size() / 3 >= kPoolFloorTriangles;
}

void index_floor(StaticMesh &mesh) {
  // Static garage triangles are indexed once in script space. Physics asks
  // for several support samples per 120 Hz substep; rescanning the whole shell
  // for every wheel/corner is unnecessary.
  const size_t triangles = mesh.indices.size() / 3;
  const size_t workers = pool_floor_index(mesh) && !jobs_inside() ? jobs_concurrency() : 1;
  if (workers < 2) {
    index_triangles(mesh, 0, triangles, mesh.cells, mesh.large_triangles, mesh.surface_cells,
                    mesh.large_surfaces);
    return;
  }
  // Each job indexes a contiguous run of triangles. Appending the runs in
  // order gives every cell the triangle order of a serial pass.
  struct Run {
    FloorCells cells;
    std::vector<uint32_t> large;
    SurfaceCells surface_cells;
    std::vector<uint16_t> large_surfaces;
  };
  std::vector<Run> runs(std::min(workers * 2, triangles / 4096 + 1));
  jobs_parallel_for(runs.size(), [&](size_t r) {
    index_triangles(mesh, triangles * r / runs.size(), triangles * (r + 1) / runs.size(),
                    runs[r].cells, runs[r].large, runs[r].surface_cells, runs[r].large_surfaces);
  });
  // The runs are merged in parallel too: each job owns the cells whose key
  // falls in its shard. A serial merge of a city's 67,000 cells took 47 ms of
  // the first frame in Valo City (#699).
  const size_t shards = runs.size();
  std::vector<FloorCells> cell_shards(shards);
  std::vector<SurfaceCells> surface_shards(shards);
  const auto shard_of = [shards](uint64_t key) {
    return static_cast<size_t>((key * 0x9E3779B97F4A7C15ull) >> 32) % shards;
  };
  jobs_parallel_for(shards, [&](size_t k) {
    auto& cells = cell_shards[k];
    auto& surfaces = surface_shards[k];
    for (auto& run : runs) {
      for (auto& [key, list] : run.cells) {
        if (shard_of(key) != k) continue;
        auto& cell = cells[key];
        if (cell.empty())
          cell = std::move(list);
        else
          cell.insert(cell.end(), list.begin(), list.end());
      }
      for (auto& [key, list] : run.surface_cells) {
        if (shard_of(key) != k) continue;
        auto& cell = surfaces[key];
        cell.insert(cell.end(), list.begin(), list.end());
      }
    }
  });
  size_t cell_count = 0, surface_count = 0;
  for (size_t k = 0; k < shards; ++k) {
    cell_count += cell_shards[k].size();
    surface_count += surface_shards[k].size();
  }
  mesh.cells.reserve(mesh.cells.size() + cell_count);
  mesh.surface_cells.reserve(mesh.surface_cells.size() + surface_count);
  for (size_t k = 0; k < shards; ++k) {
    for (auto& [key, list] : cell_shards[k]) mesh.cells.emplace(key, std::move(list));
    for (auto& [key, list] : surface_shards[k]) mesh.surface_cells.emplace(key, std::move(list));
  }
  for (auto& run : runs) {
    mesh.large_surfaces.insert(mesh.large_surfaces.end(), run.large_surfaces.begin(),
                               run.large_surfaces.end());
    mesh.large_triangles.insert(mesh.large_triangles.end(), run.large.begin(), run.large.end());
  }
  // Freeing the runs' small vectors cost as much as the merge: free them
  // on the pool as well.
  jobs_parallel_for(shards, [&](size_t k) {
    runs[k] = {};
    cell_shards[k] = {};
    surface_shards[k] = {};
  });
}

// index = false leaves the cells empty, for a caller that indexes later.
StaticMesh bake_static_mesh(const ScxGeometry& geo, const PartMatrix& matrix,
                            bool index = true) {
  StaticMesh mesh;
  mesh.scale = 1.f;
  if (geo.indices.size() > 100000) mesh.cell_size = 8.f;
  mesh.indices = geo.indices;
  mesh.triangle_surfaces = geo.triangle_surfaces;
  mesh.surfaces = geo.surfaces;
  mesh.positions.resize(geo.positions.size());
  for (size_t i = 0; i + 2 < geo.positions.size(); i += 3) {
    const float x = geo.positions[i] * geo.position_scale;
    const float y = geo.positions[i + 1] * geo.position_scale;
    const float z = geo.positions[i + 2] * geo.position_scale;
    mesh.positions[i] = matrix[0] * x + matrix[4] * y + matrix[8] * z + matrix[12];
    mesh.positions[i + 1] = matrix[1] * x + matrix[5] * y + matrix[9] * z + matrix[13];
    mesh.positions[i + 2] = matrix[2] * x + matrix[6] * y + matrix[10] * z + matrix[14];
  }
  if (index) index_floor(mesh);
  return mesh;
}

StaticMesh transform_static_mesh(const StaticMesh& source, const PartMatrix& matrix,
                                 bool index = true) {
  StaticMesh mesh;
  mesh.scale = 1.f;
  mesh.cell_size = source.cell_size;
  mesh.indices = source.indices;
  mesh.triangle_surfaces = source.triangle_surfaces;
  mesh.surfaces = source.surfaces;
  mesh.positions.resize(source.positions.size());
  for (size_t i = 0; i + 2 < source.positions.size(); i += 3) {
    const float x = source.positions[i] * source.scale;
    const float y = source.positions[i + 1] * source.scale;
    const float z = source.positions[i + 2] * source.scale;
    mesh.positions[i] = matrix[0] * x + matrix[4] * y + matrix[8] * z + matrix[12];
    mesh.positions[i + 1] = matrix[1] * x + matrix[5] * y + matrix[9] * z + matrix[13];
    mesh.positions[i + 2] = matrix[2] * x + matrix[6] * y + matrix[10] * z + matrix[14];
  }
  if (index) index_floor(mesh);
  return mesh;
}

void merge_static_meshes(std::vector<StaticMesh>& meshes) {
  if (meshes.size() < 2) return;
  StaticMesh combined;
  combined.scale = 1.f;
  // Size the buffers once (growing them by one mesh at a time copied the
  // whole buffer per placement: 12.5 s of a Valo City load), then copy each
  // mesh to its own range on the job pool.
  std::vector<size_t> position_at(meshes.size() + 1), index_at(meshes.size() + 1);
  for (size_t m = 0; m < meshes.size(); ++m) {
    position_at[m + 1] = position_at[m] + meshes[m].positions.size();
    index_at[m + 1] = index_at[m] + meshes[m].indices.size();
  }
  combined.positions.resize(position_at.back());
  combined.indices.resize(index_at.back());
  jobs_parallel_for(meshes.size(), [&](size_t m) {
    const auto& source = meshes[m];
    const auto first = static_cast<uint32_t>(position_at[m] / 3);
    std::transform(source.positions.begin(), source.positions.end(),
                   combined.positions.begin() + static_cast<std::ptrdiff_t>(position_at[m]),
                   [scale = source.scale](float value) { return value * scale; });
    std::transform(source.indices.begin(), source.indices.end(),
                   combined.indices.begin() + static_cast<std::ptrdiff_t>(index_at[m]),
                   [first](uint32_t index) { return first + index; });
  });
  // Surfaces follow their triangles, each table appended after the last.
  if (std::any_of(meshes.begin(), meshes.end(),
                  [](const StaticMesh& m) { return !m.triangle_surfaces.empty(); })) {
    combined.triangle_surfaces.assign(combined.indices.size() / 3, 0xffff);
    for (size_t m = 0; m < meshes.size(); ++m) {
      const auto& source = meshes[m];
      const size_t base = combined.surfaces.size();
      combined.surfaces.insert(combined.surfaces.end(), source.surfaces.begin(),
                               source.surfaces.end());
      for (size_t t = 0; t < source.triangle_surfaces.size() && t < source.indices.size() / 3; ++t)
        if (source.triangle_surfaces[t] < source.surfaces.size() && base + source.triangle_surfaces[t] < 0xffff)
          combined.triangle_surfaces[index_at[m] / 3 + t] =
              static_cast<uint16_t>(base + source.triangle_surfaces[t]);
    }
  }
  if (combined.indices.size() > 100000) combined.cell_size = 8.f;
  index_floor(combined);
  meshes.clear();
  meshes.push_back(std::move(combined));
}

std::shared_ptr<const ScxGeometry> primitive_geometry(GameRefState& node) {
  const std::array<float, 3> size = {node.physics_size[0], node.physics_size[1],
                                     node.physics_size[2]};
  auto& cached = g_primitive_sources[node.key];
  if (cached.geometry && cached.shape == node.physics_shape && cached.size == size)
    return cached.geometry;
  PartMatrix frame{};
  frame[0] = frame[5] = frame[10] = frame[15] = 1.f;
  std::shared_ptr<ScxGeometry> geometry;
  if (node.physics_shape == PhysicsShape::Box)
    geometry = std::make_shared<ScxGeometry>(
        collision::make_box_mesh(frame, {size[0], size[1], size[2]}));
  else if (node.physics_shape == PhysicsShape::Sphere)
    geometry = std::make_shared<ScxGeometry>(
        collision::make_sphere_mesh(frame, size[0], 16, 8));
  if (geometry && !geometry->info.ok) geometry.reset();
  cached.shape = node.physics_shape;
  cached.size = size;
  cached.geometry = geometry;
  return cached.geometry;
}

void identity(float *m) {
  std::fill(m, m + 16, 0.f);
  m[0] = m[5] = m[10] = m[15] = 1.f;
}
void multiply(float *out, const float *a, const float *b) {
  float result[16]{};
  for (int col = 0; col < 4; ++col)
    for (int row = 0; row < 4; ++row)
      for (int k = 0; k < 4; ++k)
        result[col * 4 + row] += a[k * 4 + row] * b[col * 4 + k];
  std::copy(result, result + 16, out);
}
void local_matrix(const GameRefState &n, float *m) {
  const auto pose = part_pose_matrix({{n.pos[0], n.pos[1], n.pos[2]},
                                     {n.ypr[0], n.ypr[1], n.ypr[2]}});
  std::copy(pose.begin(), pose.end(), m);
}

std::shared_ptr<const ScxGeometry> load_geometry(const RpkIndex& resources, uint32_t id) {
  std::shared_ptr<const ScxGeometry> result;
  const int pack = RpkIndex::pack_from_full(id);
  auto model = resources.model_for_resource(pack, id & 0xffffu);
  if (model.ok) {
    std::string source = model.source;
    std::replace(source.begin(), source.end(), '\\', '/');
    std::filesystem::path path =
        game_path(std::filesystem::path(resources.game_root()) / source);
    std::string ext = path.extension().string();
    for (char &c : ext)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".scy") {
      auto scx = path;
      scx.replace_extension(".scx");
      scx = game_path(scx);
      std::error_code error;
      if (std::filesystem::exists(scx, error))
        path = scx;
    }
    ext = path.extension().string();
    for (char &c : ext)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".scx" || ext == ".scy") {
      auto mesh =
          std::make_shared<ScxGeometry>(load_scx_geometry(path.string()));
      if (mesh->info.ok && !mesh->indices.empty()) {
        for (auto &texture : model.textures) {
          std::replace(texture.begin(), texture.end(), '\\', '/');
          if (!texture.empty() && std::filesystem::path(texture).is_relative())
            texture =
                (std::filesystem::path(resources.game_root()) / texture)
                    .string();
        }
        mesh->textures = std::move(model.textures);
        scx_resolve_baked_lightmaps(*mesh);
        adapt_legacy_neon_fixtures(*mesh);
        result = std::move(mesh);
        jobs_printf("[scene] resource=0x%x source=%s vertices=%d\n", id,
                    path.string().c_str(), result->info.vertices);
      }
    }
  }
  return result;
}

std::shared_ptr<const ScxGeometry> geometry(uint32_t id) {
  {
    std::shared_lock lock(g_mesh_mutex);
    if (auto over = g_overrides.find(id); over != g_overrides.end()) return over->second;
    if (auto found = g_meshes.find(id); found != g_meshes.end()) return found->second;
  }
  // Loaded outside the lock; a racing load of the same id keeps the first.
  auto mesh = load_geometry(*g_resources, id);
  std::unique_lock lock(g_mesh_mutex);
  return g_meshes.emplace(id, std::move(mesh)).first->second;
}

// Near mesh → far LOD for the coarse sun cascades (#613). Filled when a map's
// props load, read by the backend before its cascade jobs start; both on the
// thread that owns g_meshes. The weak pointer guards a reused address.
struct ShadowProxyEntry {
  std::weak_ptr<const ScxGeometry> near;
  SceneShadowProxy proxy;
};
std::unordered_map<const ScxGeometry*, ShadowProxyEntry> g_shadow_proxies;

void preload_meshes(const std::vector<uint32_t>& resources) {
  std::vector<uint32_t> missing;
  {
    std::shared_lock lock(g_mesh_mutex);
    for (const auto id : resources)
      if (!g_meshes.contains(id) && !g_overrides.contains(id)) missing.push_back(id);
  }
  if (missing.empty()) return;
  std::vector<std::shared_ptr<const ScxGeometry>> decoded(missing.size());
  const auto& index = *g_resources;
  // Workers only read assets. Publish the completed cache on the host thread,
  // while the loading screen is still up.
  jobs_parallel_for(missing.size(),
                    [&](size_t job) { decoded[job] = load_geometry(index, missing[job]); });
  std::unique_lock lock(g_mesh_mutex);
  for (size_t i = 0; i < missing.size(); ++i)
    g_meshes.emplace(missing[i], std::move(decoded[i]));
}

std::array<float, 3> transform_point(const PartMatrix& matrix, const std::array<float, 3>& p) {
  return {matrix[0] * p[0] + matrix[4] * p[1] + matrix[8] * p[2] + matrix[12],
          matrix[1] * p[0] + matrix[5] * p[1] + matrix[9] * p[2] + matrix[13],
          matrix[2] * p[0] + matrix[6] * p[1] + matrix[10] * p[2] + matrix[14]};
}

uint32_t rd32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}
float rdf(const uint8_t *p) {
  float f;
  std::memcpy(&f, p, 4);
  return f;
}

struct PolySection {
  uint32_t material = 0;
  std::vector<float> pos, nrm, uv0, uv1, uv2;
  std::vector<uint32_t> indices;
  std::vector<uint32_t> colors;
};

struct GroundWalk {
  std::unordered_set<uint32_t> walked_offsets;
  const std::vector<uint8_t> *file = nullptr;
  std::string params;
  // The whole value: render id, six numbers, the SCM path, the TRC path.
  std::string params_line;
  std::vector<PolySection> poly;
  std::vector<uint32_t> exterior_slots;
  ScxGeometry collision;
  std::vector<GroundMapData::Placement> placements;
};

void append_ground_placement(GroundWalk& walk, std::string_view text) {
  constexpr std::string_view type_prefix = "gametype 0x";
  if (!text.starts_with(type_prefix)) return;
  text.remove_prefix(type_prefix.size());
  GroundMapData::Placement placement;
  const auto end = text.data() + text.size();
  const auto type = std::from_chars(text.data(), end, placement.type, 16);
  if (type.ec != std::errc{}) return;
  text.remove_prefix(type.ptr - text.data());
  const auto params = text.find_first_not_of(std::string_view("\r\n\0", 3));
  if (params == std::string_view::npos) {
    // No params line: the native sits at the map origin. Track Wizard places
    // a track's render-only meshes this way (`gametype 0x...` alone).
    walk.placements.push_back(placement);
    return;
  }
  text.remove_prefix(params);
  constexpr std::string_view params_prefix = "params ";
  if (!text.starts_with(params_prefix)) return;
  text.remove_prefix(params_prefix.size());
  for (size_t i = 0; i < 6; ++i) {
    const auto start = text.find_first_not_of(" \t");
    if (start == std::string_view::npos) return;
    text.remove_prefix(start);
    float& value = i < 3 ? placement.position[i] : placement.rotation[i - 3];
    const auto parsed = float_chars::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || !std::isfinite(value)) return;
    text.remove_prefix(parsed.ptr - text.data());
    if (i < 5) {
      const auto comma = text.find_first_not_of(" \t");
      if (comma == std::string_view::npos || text[comma] != ',') return;
      text.remove_prefix(comma + 1);
    }
  }
  const auto tail = text.find_first_not_of(" \t");
  text.remove_prefix(tail == std::string_view::npos ? text.size() : tail);
  if (text.starts_with(',')) {
    text.remove_prefix(1);
    const auto start = text.find_first_not_of(" \t");
    if (start == std::string_view::npos) return;
    text.remove_prefix(start);
    const auto parsed = std::from_chars(text.data(), end, placement.seed);
    if (parsed.ec != std::errc{}) return;
    text.remove_prefix(parsed.ptr - text.data());
  }
  if (text.empty() || text.front() == '\r' || text.front() == '\n' || text.front() == '\0')
    walk.placements.push_back(placement);
}

void append_ground_collision(ScxGeometry& mesh, const uint8_t* data, size_t size) {
  if (size < 8) return;
  const uint32_t faces = rd32(data);
  if (faces > (size - 8) / 28) return;
  const size_t vertices_offset = 4 + static_cast<size_t>(faces) * 28;
  const uint32_t vertices = rd32(data + vertices_offset);
  if (vertices > (size - vertices_offset - 4) / 12) return;
  const uint32_t base = static_cast<uint32_t>(mesh.positions.size() / 3);
  const uint8_t* positions = data + vertices_offset + 4;
  for (size_t i = 0; i < static_cast<size_t>(vertices) * 3; ++i)
    mesh.positions.push_back(rdf(positions + i * 4));
  // A face: its SCM material index, three vertex indices and its normal
  // (#452). The material index is resolved once the SCM is read.
  for (uint32_t i = 0; i < faces; ++i) {
    const uint8_t* face = data + 4 + static_cast<size_t>(i) * 28;
    const uint32_t a = rd32(face + 4), b = rd32(face + 8), c = rd32(face + 12);
    if (a < vertices && b < vertices && c < vertices) {
      mesh.indices.insert(mesh.indices.end(), {base + a, base + b, base + c});
      const uint32_t material = rd32(face);
      mesh.triangle_surfaces.push_back(material < 0xffff ? static_cast<uint16_t>(material)
                                                         : uint16_t(0xffff));
    }
  }
}

void take_params(GroundWalk &w, const uint8_t *data, const uint8_t *end) {
  if (!w.params.empty() || !data)
    return;
  const uint8_t *s = data;
  while (s < end && *s != 0) {
    const uint8_t *line = s;
    while (s < end && *s != '\n' && *s != '\r' && *s != 0)
      ++s;
    std::string text(reinterpret_cast<const char *>(line),
                     static_cast<size_t>(s - line));
    while (s < end && (*s == '\n' || *s == '\r'))
      ++s;
    size_t a = 0;
    while (a < text.size() && (text[a] == ' ' || text[a] == '\t'))
      ++a;
    if (text.size() < a + 6)
      continue;
    std::string key = text.substr(a, 6);
    for (char &c : key)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (key != "params")
      continue;
    if (a + 6 < text.size() && text[a + 6] != ' ' && text[a + 6] != '\t')
      continue;
    size_t v = a + 6;
    while (v < text.size() && (text[v] == ' ' || text[v] == '\t'))
      ++v;
    size_t e = v;
    while (e < text.size() && text[e] != ' ' && text[e] != '\t' &&
           text[e] != ',')
      ++e;
    if (e > v) {
      w.params = text.substr(v, e - v);
      w.params_line = text.substr(v);
    }
  }
}

void walk_ground_node(GroundWalk &w, uint32_t offset, uint32_t size,
                      int depth, bool placement = false) {
  const std::vector<uint8_t> &file = *w.file;
  if (size < 8 || offset > file.size() || size > file.size() - offset)
    return;
  if (!w.walked_offsets.insert(offset).second) return;
  const uint8_t *base = file.data() + offset;
  const uint8_t *end = base + size;
  const uint32_t n0 = rd32(base);
  if (n0 > (size - 8) / 4)
    return;
  const uint8_t *p = base + 4 + 4 * static_cast<size_t>(n0);
  if (end - p < 4)
    return;
  const uint32_t child_count = rd32(p);
  p += 4;
  struct Kid {
    uint8_t restype;
    uint32_t off, sz;
    bool placement;
  };
  std::vector<Kid> kids;
  bool ok = true;
  for (uint32_t i = 0; i < child_count; ++i) {
    if (end - p < 0x17) {
      ok = false;
      break;
    }
    const uint8_t restype = p[8];
    const uint8_t flags = p[9];
    const uint32_t foff = rd32(p + 0xE);
    const uint32_t sz = rd32(p + 0x12);
    const size_t name_len = p[0x16];
    size_t rec = 0x17 + name_len;
    if (static_cast<size_t>(end - p) < rec) {
      ok = false;
      break;
    }
    if (flags & 1u) {
      if (static_cast<size_t>(end - p) < rec + 48) {
        ok = false;
        break;
      }
      rec += 48;
    }
    p += rec;
    kids.push_back(Kid{restype, foff, sz, (flags & 0x20u) != 0});
  }
  while (ok && end - p >= 8) {
    const uint32_t tag = rd32(p);
    const uint32_t csize = rd32(p + 4);
    const uint8_t *data = p + 8;
    if (tag == 0 && csize == 0) {
      if (end - p < 12)
        break;
      take_params(w, p + 12, end);
      break;
    }
    if (csize > static_cast<size_t>(end - data))
      break;
    if (tag == 0x00445352u) {
      if (!placement)
        take_params(w, data, data + csize);
      else
        append_ground_placement(w, {reinterpret_cast<const char*>(data), csize});
    } else if (tag == 0x50545845u && depth == 0) { // EXTP
      for (size_t i = 0; i + 4 <= csize; i += 4)
        w.exterior_slots.push_back(rd32(data + i));
    } else if (tag == 0x53594850u) { // PHYS
      append_ground_collision(w.collision, data, csize);
    } else if (tag == 0x594C4F50u && csize >= 8) {
      const uint32_t nsec = rd32(data + 4);
      const uint8_t *q = data + 8;
      const uint8_t *cend = data + csize;
      for (uint32_t s = 0; s < nsec; ++s) {
        if (cend - q < 12)
          break;
        const uint32_t mat = rd32(q);
        const uint32_t nv = rd32(q + 4);
        const uint32_t nt = rd32(q + 8);
        q += 12;
        if (nv > 200000u || nt > 200000u)
          break;
        const uint64_t need =
            static_cast<uint64_t>(nv) * 56u + static_cast<uint64_t>(nt) * 12u;
        if (need > static_cast<uint64_t>(cend - q))
          break;
        PolySection sec;
        sec.material = mat;
        sec.pos.resize(static_cast<size_t>(nv) * 3u);
        sec.nrm.resize(sec.pos.size());
        sec.colors.resize(nv);
        sec.uv0.resize(static_cast<size_t>(nv) * 2u);
        sec.uv1.resize(sec.uv0.size());
        sec.uv2.resize(sec.uv0.size());
        for (uint32_t vi = 0; vi < nv; ++vi) {
          const uint8_t *v = q + static_cast<size_t>(vi) * 56u;
          sec.pos[vi * 3] = rdf(v);
          sec.pos[vi * 3 + 1] = rdf(v + 4);
          sec.pos[vi * 3 + 2] = rdf(v + 8);
          sec.nrm[vi * 3] = rdf(v + 12);
          sec.nrm[vi * 3 + 1] = rdf(v + 16);
          sec.nrm[vi * 3 + 2] = rdf(v + 20);
          sec.colors[vi] = rd32(v + 24);
          sec.uv0[vi * 2] = rdf(v + 32);
          sec.uv0[vi * 2 + 1] = rdf(v + 36);
          sec.uv1[vi * 2] = rdf(v + 40);
          sec.uv1[vi * 2 + 1] = rdf(v + 44);
          sec.uv2[vi * 2] = rdf(v + 48);
          sec.uv2[vi * 2 + 1] = rdf(v + 52);
        }
        q += static_cast<size_t>(nv) * 56u;
        bool oob = false;
        sec.indices.resize(static_cast<size_t>(nt) * 3u);
        for (uint32_t ii = 0; ii < nt * 3u; ++ii) {
          sec.indices[ii] = rd32(q + static_cast<size_t>(ii) * 4u);
          if (sec.indices[ii] >= nv)
            oob = true;
        }
        q += static_cast<size_t>(nt) * 12u;
        if (!oob && nv && nt)
          w.poly.push_back(std::move(sec));
      }
    }
    p = data + csize;
  }
  if (depth >= 64)
    return;
  for (const Kid &k : kids)
    if (k.restype == 1)
      walk_ground_node(w, k.off, k.sz, depth + 1, k.placement);
}

struct GroundMat {
  uint16_t tex = 0xffff;
  uint16_t mix = 0xffff;
  int16_t lm = -1;
  uint16_t tex_channel = 0, mix_channel = 0;
  uint32_t flags = 0;
};

std::vector<GroundMat>
read_ground_materials(const std::filesystem::path &path) {
  std::vector<GroundMat> mats;
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in)
    return mats;
  const auto sz = static_cast<size_t>(in.tellg());
  if (sz < 16)
    return mats;
  in.seekg(0);
  std::vector<uint8_t> buf(sz);
  in.read(reinterpret_cast<char *>(buf.data()),
          static_cast<std::streamsize>(sz));
  if (!in || std::memcmp(buf.data(), "INVO", 4) != 0 ||
      rd32(buf.data() + 4) != 3)
    return {};
  size_t p = 8;
  while (p + 4 <= buf.size() && mats.size() < 4096) {
    const uint32_t hsz = rd32(buf.data() + p);
    if (hsz == 0)
      break;
    if (hsz < 46 || p + hsz + 8 > buf.size())
      break;
    // A material table steps over a zero vertex count and a zero face count.
    // A real mesh has geometry there; don't treat it as the table.
    if (rd32(buf.data() + p + hsz) != 0 || rd32(buf.data() + p + hsz + 4) != 0)
      return {};
    GroundMat m;
    m.tex = static_cast<uint16_t>(buf[p + 44] | (buf[p + 45] << 8));
    if (hsz > 0x39) {
      m.lm = static_cast<int16_t>(buf[p + 0x38] | (buf[p + 0x39] << 8));
    }
    m.flags = rd32(buf.data() + p + 40);
    if ((m.flags & 0x40u) && hsz >= 54)
      m.mix = static_cast<uint16_t>(buf[p + 52] | (buf[p + 53] << 8));
    if (hsz >= 74) {
      m.tex_channel = static_cast<uint16_t>(buf[p + 70] | (buf[p + 71] << 8));
      m.mix_channel = static_cast<uint16_t>(buf[p + 72] | (buf[p + 73] << 8));
    }
    mats.push_back(m);
    p += static_cast<size_t>(hsz) + 8;
  }
  return mats;
}
} // namespace

void scene_instances_preload(const std::vector<uint32_t>& resources) {
  if (!g_resources || resources.empty()) return;
  preload_meshes(resources);
}

void scene_instances_set_resources(const RpkIndex *resources) {
  part_physics_join();  // the collision caches below are read by a running batch
  join_submission();    // and the props and meshes by a submission (#676)
  character_forget_all();
  g_resources = resources;
  g_world = g_sky = nullptr;
  g_preview_lamps = false;
  g_environment_kind = SceneEnvironment::Automatic;
  {
    std::unique_lock lock(g_mesh_mutex);
    g_meshes.clear();
    g_overrides.clear();
  }
  g_shadow_info.clear();
  ++g_mesh_generation;
  g_collision_overrides.clear();
  g_ground_props.clear();
  g_spawned_maps.clear();
  g_world_frame_valid = false;
  scene_ambience_reset();
  g_pending_dormant.clear();
  g_live_dormant.clear();
  g_ground_collision.clear();
  g_native_collision.clear();
  g_script_collision_shapes.clear();
  g_primitive_sources.clear();
  g_texture_paths.clear();
  g_static.clear();
  g_floor_meshes.clear();
  g_floor_prepared = false;
  g_floor_builds = 0;
  ++g_floor_revision;
  ++g_static_revision;
  g_static_enabled = true;
  g_environment = 0;
}
void scene_instances_set_envmap(uint32_t resource) { g_environment = resource; }
bool scene_instances_shadow_proxy(const ScxGeometry* near, SceneShadowProxy& out) {
  std::unique_lock lock(g_mesh_mutex);
  const auto found = g_shadow_proxies.find(near);
  if (found == g_shadow_proxies.end()) return false;
  if (found->second.near.lock().get() != near) {
    g_shadow_proxies.erase(found);
    return false;
  }
  out = found->second.proxy;
  return true;
}

std::shared_ptr<const ScxGeometry> scene_instances_geometry(uint32_t resource) {
  return geometry(resource);
}
std::string scene_instances_daylight_flare_texture() {
  if (!g_resources) return {};
  const auto* pack = g_resources->pack_by_path("maps/skydome.rpk");
  return pack ? scene_instances_texture(RpkIndex::make_full_id(pack->pack_id, 0x100))
              : std::string{};
}

std::string scene_instances_texture(uint32_t resource) {
  if (!resource) return {};
  // Painter textures live in host memory; the renderer uploads them by id.
  if (paint_texture_exists(resource)) return paint_texture_path(resource);
  // ResourceRef.makeTexture/Decal names a file by a live native handle.
  if (const auto* live = gameref_find_live(static_cast<int32_t>(resource))) {
    const auto* owner = static_cast<Object*>(live->key);
    const auto path = owner->fields.find("_texpath");
    const auto type = owner->fields.find("typeof");
    if (type != owner->fields.end() && type->second.tag == ValueTag::Int && type->second.v.i == 7 &&
        path != owner->fields.end() && path->second.tag == ValueTag::Obj && path->second.v.o)
      return path->second.v.o->str;
  }
  if (!g_resources) return {};
  if (const auto it = g_texture_paths.find(resource); it != g_texture_paths.end())
    return it->second;
  auto path = g_resources->texture_path_for_id(resource);
  if (!path.empty()) g_texture_paths.emplace(resource, path);
  return path;
}
std::string scene_instances_envmap() {
  return g_resources ? g_resources->texture_path_for_id(g_environment)
                     : std::string{};
}
void scene_instances_select(void *world, void *skydome, bool preview_lamps,
                            SceneEnvironment environment) {
  if (auto *sky = gameref_get(skydome))
    sky->sky_render = true;
  // Called every frame. The free-running physics thread reads the collision
  // caches, so join it only for a real change (#380): an unconditional join
  // paused the thread for the rest of every frame. The physics sync prepares
  // the caches each frame anyway.
  if (g_world == world && g_sky == skydome && g_preview_lamps == preview_lamps &&
      g_environment_kind == environment)
    return;
  part_physics_join();
  if (g_world != world) {
    ++g_floor_revision;
    ++g_static_revision;
  }
  g_world = world;
  g_sky = skydome;
  g_preview_lamps = preview_lamps;
  g_environment_kind = environment;
  g_floor_prepared = false;
}

bool scene_instances_outdoor() {
  if (!g_world || g_preview_lamps) return false;
  if (g_environment_kind == SceneEnvironment::Interior) return false;
  if (g_environment_kind == SceneEnvironment::Exterior) return true;
  return scene_instances_has_ground_props();
}

bool chain_matrix(void *key, void *root, float *matrix, bool reflect,
                  bool drawn = false) {
  if (!key || !root || !matrix)
    return false;
  identity(matrix);
  // A parent cycle also ends here, after 128 links. This runs for every
  // render node several times per frame, so it does not allocate.
  size_t depth = 0;
  for (void *current = key; current;) {
    if (++depth > 128)
      return false;
    auto *n = gameref_get(current);
    if (!n || n->empty || (n->flags & kWorldTreeLeaf))
      return false;
    // Inventory items are independent worlds even though their roots have
    // an owning inventory parent. Never leak their meshes into the garage.
    if (current != root && (n->flags & kWorldTreeRoot))
      return false;
    float local[16];
    if (const float *pose = drawn ? gameref_render_matrix(*n) : nullptr)
      std::copy(pose, pose + 16, local);
    else if (n->matrix_override)
      std::copy(n->local_matrix, n->local_matrix + 16, local);
    else
      local_matrix(*n, local);
    void* bone_owner = nullptr;
    int bone_id = 0;
    if (character_linked_bone(current, &bone_owner, &bone_id) && bone_owner == n->parent) {
      float bone[16];
      if (character_bone_metres(bone_owner, bone_id, bone)) {
        float placed[16];
        multiply(placed, bone, local);
        std::copy(placed, placed + 16, local);
      }
    }
    multiply(matrix, local, matrix);
    if (current == root) {
      // Vertices are uploaded as S*v (S reflects Z). Instance matrix is S*M*S.
      if (reflect)
        for (int col = 0; col < 4; ++col)
          for (int row = 0; row < 4; ++row)
            if ((col == 2) != (row == 2))
              matrix[col * 4 + row] *= -1.f;
      return true;
    }
    current = n->parent;
  }
  return false;
}
bool scene_instance_transform(void *key, void *root, float *matrix) {
  return chain_matrix(key, root, matrix, true, true);
}
bool scene_instances_script_matrix(void *key, float *matrix) {
  return g_world && chain_matrix(key, g_world, matrix, false);
}
bool scene_instances_render_matrix(void *key, float *matrix) {
  return g_world && chain_matrix(key, g_world, matrix, false, true);
}

namespace {
// Shell-local bounds of a dormant placement at its current pose, padded so a
// car is found a little before its box touches the collision mesh.
void dormant_bounds(DormantProp& entry) {
  entry.lower.fill(std::numeric_limits<float>::infinity());
  entry.upper.fill(-std::numeric_limits<float>::infinity());
  for (int corner = 0; corner < 8; ++corner) {
    const auto world = transform_point(
        entry.pose, {corner & 1 ? entry.local_upper[0] : entry.local_lower[0],
                     corner & 2 ? entry.local_upper[1] : entry.local_lower[1],
                     corner & 4 ? entry.local_upper[2] : entry.local_lower[2]});
    for (int axis = 0; axis < 3; ++axis) {
      entry.lower[axis] = std::min(entry.lower[axis], world[axis] - .5f);
      entry.upper[axis] = std::max(entry.upper[axis], world[axis] + .5f);
    }
  }
}

template <typename Visit>
void dormant_cells(const DormantProp& entry, Visit&& visit) {
  const auto x0 = static_cast<int32_t>(std::floor(entry.lower[0] / kDormantCell));
  const auto x1 = static_cast<int32_t>(std::floor(entry.upper[0] / kDormantCell));
  const auto z0 = static_cast<int32_t>(std::floor(entry.lower[2] / kDormantCell));
  const auto z1 = static_cast<int32_t>(std::floor(entry.upper[2] / kDormantCell));
  for (int32_t x = x0; x <= x1; ++x)
    for (int32_t z = z0; z <= z1; ++z) visit(floor_cell(x, z));
}

void show_dormant(GroundPropMap& map, DormantProp& entry, bool shown) {
  bool batched = false;
  for (const auto& [cell, prop] : entry.props)
    if (prop < cell->props.size()) {  // read by the submission's queries (#676)
      AtomicRef<bool>(cell->props[prop].hidden).store(!shown, std::memory_order_relaxed);
      batched |= cell->props[prop].batched;
    }
  if (batched) ++map.prop_revision;
}
}  // namespace

void scene_instances_wake_dynamics(const float lower[3], const float upper[3]) {
  if (!lower || !upper) return;
  for (auto& [key, ground] : g_ground_collision) {
    auto* map = const_cast<GroundPropMap*>(ground.source);
    if (!map || map->dormant.empty()) continue;
    std::array<float, 3> lo, hi;
    lo.fill(std::numeric_limits<float>::infinity());
    hi.fill(-std::numeric_limits<float>::infinity());
    for (int corner = 0; corner < 8; ++corner) {
      const auto local = transform_point(
          ground.inverse, {corner & 1 ? upper[0] : lower[0], corner & 2 ? upper[1] : lower[1],
                           corner & 4 ? upper[2] : lower[2]});
      for (int axis = 0; axis < 3; ++axis) {
        lo[axis] = std::min(lo[axis], local[axis]);
        hi[axis] = std::max(hi[axis], local[axis]);
      }
    }
    const auto x0 = static_cast<int32_t>(std::floor(lo[0] / kDormantCell));
    const auto x1 = static_cast<int32_t>(std::floor(hi[0] / kDormantCell));
    const auto z0 = static_cast<int32_t>(std::floor(lo[2] / kDormantCell));
    const auto z1 = static_cast<int32_t>(std::floor(hi[2] / kDormantCell));
    if (static_cast<int64_t>(x1 - x0 + 1) * (z1 - z0 + 1) > 256) continue;
    for (int32_t x = x0; x <= x1; ++x)
      for (int32_t z = z0; z <= z1; ++z) {
        const auto cell = map->dormant_grid.find(floor_cell(x, z));
        if (cell == map->dormant_grid.end()) continue;
        for (const auto index : cell->second) {
          auto& entry = map->dormant[index];
          if (entry.promoted || entry.lower[0] > hi[0] || entry.upper[0] < lo[0] ||
              entry.lower[1] > hi[1] || entry.upper[1] < lo[1] || entry.lower[2] > hi[2] ||
              entry.upper[2] < lo[2])
            continue;
          const auto* shell = gameref_get(key);
          if (!shell || !shell->parent) continue;
          entry.promoted = true;
          g_pending_dormant.push_back({map, index, shell->parent, ground.matrix});
        }
      }
  }
}

void scene_instances_promote_dynamics() {
  if (g_pending_dormant.empty()) return;
  auto pending = std::move(g_pending_dormant);
  g_pending_dormant.clear();
  for (const auto& [map, index, ground, shell] : pending) {
    auto& entry = map->dormant[index];
    void* node = part_add_dynamic_native(*entry.config, entry.config->renders, entry.pose,
                                         ground, entry.seed);
    if (!node) {
      entry.promoted = false;
      continue;
    }
    // The loose body draws itself; hide the static instances it replaces.
    entry.live = node;
    // The frame the loose solver places the body in (see advance_loose_panels).
    if (!scene_instances_ground_frame(ground, entry.live_shell.data())) entry.live_shell = shell;
    g_live_dormant[node] = {map, index};
    show_dormant(*map, entry, false);
  }
}

bool scene_instances_settle_dynamic(void* node, const float* world_frame) {
  const auto found = g_live_dormant.find(node);
  if (found == g_live_dormant.end()) return false;
  auto [map, index] = found->second;
  g_live_dormant.erase(found);
  auto& entry = map->dormant[index];
  PartMatrix pose{}, delta{};
  bool moved = world_frame != nullptr;
  if (moved) {
    PartMatrix world;
    std::copy(world_frame, world_frame + 16, world.begin());
    pose = part_matrix_multiply(part_matrix_inverse_rigid(entry.live_shell), world);
    delta = part_matrix_multiply(pose, part_matrix_inverse_rigid(entry.pose));
    // Its instances stay in their cells, whose culling spheres grow to keep
    // them. A prop pushed further than a cell's width returns to its old pose
    // instead of making its cell visible from everywhere.
    for (const auto& [cell, prop_index] : entry.props) {
      if (prop_index >= cell->props.size()) continue;
      const auto center = transform_point(delta, cell->props[prop_index].center);
      moved = moved && std::hypot(center[0] - cell->center[0], center[1] - cell->center[1],
                                  center[2] - cell->center[2]) <= kPropCellSize;
    }
  }
  if (moved) {
    // Settlement changes both the pose and the enclosing cell's radius.
    // Frames already holding the old placements may finish reading them.
    map->placements.reset();
    for (const auto& [cell, prop_index] : entry.props) {
      if (prop_index >= cell->props.size()) continue;
      auto& prop = cell->props[prop_index];
      prop.pose = part_matrix_multiply(delta, prop.pose);
      prop.center = transform_point(delta, prop.center);
      const float reach = std::hypot(prop.center[0] - cell->center[0],
                                     prop.center[1] - cell->center[1],
                                     prop.center[2] - cell->center[2]) + prop.radius;
      cell->radius = std::max(cell->radius, reach);
    }
    dormant_cells(entry, [&](uint64_t cell) {
      auto grid = map->dormant_grid.find(cell);
      if (grid != map->dormant_grid.end()) std::erase(grid->second, index);
    });
    entry.pose = pose;
    dormant_bounds(entry);
    dormant_cells(entry, [&](uint64_t cell) { map->dormant_grid[cell].push_back(index); });
  }
  entry.live = nullptr;
  entry.promoted = false;
  show_dormant(*map, entry, true);
  return true;
}

void scene_instances_local_matrix(const GameRefState& node, float matrix[16]) {
  if (node.matrix_override)
    std::copy(node.local_matrix, node.local_matrix + 16, matrix);
  else
    local_matrix(node, matrix);
}

bool scene_instances_native_body(uint32_t type, std::shared_ptr<const ScxGeometry>& mesh,
                                 float& mass, float center[3]) {
  if (!g_resources || !type || !center) return false;
  const auto& native = native_collision_data(*g_resources, type);
  if (!native.mesh) return false;
  mesh = native.mesh;
  mass = native.mass;
  std::copy(native.center.begin(), native.center.end(), center);
  return true;
}

bool scene_instances_dynamic_type(uint32_t type) {
  if (!g_resources || !type) return false;
  const auto& native = native_collision_data(*g_resources, type);
  return native.dynamic && native.mesh && std::isfinite(native.mass);
}

bool scene_instances_ground_frame(void *ground, float *matrix) {
  if (!ground || !matrix) return false;
  const auto* parent = gameref_get(ground);
  if (!parent) return false;
  for (auto* child : parent->children) {
    const auto* shell = gameref_get(child);
    if (!shell || !g_ground_props.contains(static_cast<uint32_t>(shell->type_id))) continue;
    if (const auto found = g_ground_collision.find(child); found != g_ground_collision.end()) {
      std::copy(found->second.matrix.begin(), found->second.matrix.end(), matrix);
      return true;
    }
    return scene_instances_script_matrix(child, matrix);
  }
  return false;
}

namespace {
void collect_render_nodes(GameRefState* node, std::vector<GameRefState*>& out,
                          unsigned depth = 0, bool physics = false) {
  if (!node || node->empty || node->streamed_hidden || (node->flags & kWorldTreeLeaf) ||
      (depth && (node->flags & kWorldTreeRoot)) || depth >= 128)
    return;
  const bool render = node->kind == GameRefKind::RenderRef &&
                      (node->type_id || node->line_geometry);
  const bool physical = node->physics_shape != PhysicsShape::None ||
                        (node->collision_active && node->type_id);
  if (render || (physics && physical)) out.push_back(node);
  for (auto* child : node->children)
    collect_render_nodes(gameref_get(child), out, depth + 1, physics);
}

std::vector<GameRefState*> render_nodes_in_world(void* root, bool physics = false) {
  std::vector<GameRefState*> nodes;
  collect_render_nodes(gameref_get(root), nodes, 0, physics);
  return nodes;
}

// A render node with its drawn matrix (before the Z reflection) and the
// product of its own and its ancestors' fade.
struct PosedNode {
  GameRefState* node;
  std::array<float, 16> matrix;
  float fade;
  const void* chassis;
  bool vehicle_subtree;
};
// collect_render_nodes with chain_matrix(drawn) built top-down in the same
// pass (#638): the world list ran chain_matrix for every node, which walked
// and rebuilt every ancestor's matrix again (about 2300 nodes per frame).
void collect_posed(GameRefState* node, const float* parent, float parent_fade,
                   std::vector<PosedNode>& out, unsigned depth = 0,
                   PartRenderOwner owner = {}, bool vehicle_subtree = false) {
  if (!node || node->empty || node->streamed_hidden || (node->flags & kWorldTreeLeaf) ||
      (depth && (node->flags & kWorldTreeRoot)) || depth >= 128)
    return;
  float local[16];
  if (const float* pose = gameref_render_matrix(*node))
    std::copy(pose, pose + 16, local);
  else if (node->matrix_override)
    std::copy(node->local_matrix, node->local_matrix + 16, local);
  else
    local_matrix(*node, local);
  void* bone_owner = nullptr;
  int bone_id = 0;
  if (character_linked_bone(node->key, &bone_owner, &bone_id) && bone_owner == node->parent) {
    float bone[16];
    if (character_bone_metres(bone_owner, bone_id, bone)) {
      float placed[16];
      multiply(placed, bone, local);
      std::copy(placed, placed + 16, local);
    }
  }
  float world[16];
  if (parent)
    multiply(world, parent, local);
  else
    std::copy(local, local + 16, world);
  const float fade = parent_fade * node->fade;
  owner = part_render_link(node->key, owner);
  vehicle_subtree = vehicle_subtree || node->vehicle_material || owner.part;
  if (node->kind == GameRefKind::RenderRef && (node->type_id || node->line_geometry)) {
    auto& posed = out.emplace_back();
    posed.node = node;
    std::copy(world, world + 16, posed.matrix.begin());
    posed.fade = fade;
    posed.chassis = owner.chassis;
    posed.vehicle_subtree = vehicle_subtree;
  }
  for (auto* child : node->children)
    collect_posed(gameref_get(child), world, fade, out, depth + 1, owner, vehicle_subtree);
}

// One triangle of a floor query, already in script space: keeps the highest
// surface under (x, z) that is not above `below` (+5 cm).
// `surface` is the triangle's; `surface_out` receives it when it wins.
void floor_test(const float (&v)[3][3], float x, float z, float below, float &best,
                bool &hit, float *normal, const GroundSurface &surface,
                GroundSurface *surface_out) {
  const float x0 = v[0][0], z0 = v[0][2], x1 = v[1][0], z1 = v[1][2];
  const float x2 = v[2][0], z2 = v[2][2];
  const float denom = (z1 - z2) * (x0 - x2) + (x2 - x1) * (z0 - z2);
  if (std::fabs(denom) < 1e-8f)
    return;
  const float a = ((z1 - z2) * (x - x2) + (x2 - x1) * (z - z2)) / denom;
  const float b = ((z2 - z0) * (x - x2) + (x0 - x2) * (z - z2)) / denom;
  const float c = 1.f - a - b;
  if (a < -1e-4f || b < -1e-4f || c < -1e-4f)
    return;
  const float y = a * v[0][1] + b * v[1][1] + c * v[2][1];
  if (y > below + 0.05f)
    return;
  if (!hit || y > best) {
    best = y;
    hit = true;
    if (surface_out) *surface_out = surface;
    if (normal) {
      const float ax = v[1][0] - v[0][0], ay = v[1][1] - v[0][1],
                  az = v[1][2] - v[0][2];
      const float bx = v[2][0] - v[0][0], by = v[2][1] - v[0][1],
                  bz = v[2][2] - v[0][2];
      float nx = ay * bz - az * by, ny = az * bx - ax * bz,
            nz = ax * by - ay * bx;
      const float size = std::sqrt(nx * nx + ny * ny + nz * nz);
      const float sign = ny < 0 ? -1.f : 1.f;
      normal[0] = nx / size * sign;
      normal[1] = ny / size * sign;
      normal[2] = nz / size * sign;
    }
  }
}

// Triangle t (an offset in idx) transformed by m, with its X/Z bounds. False
// for an index outside the positions.
bool floor_triangle(const float *m, const std::vector<float> &pos,
                    const std::vector<uint32_t> &idx, size_t t, float scale,
                    float (&v)[3][3], float (&bounds)[4]) {
  for (int k = 0; k < 3; ++k) {
    const uint32_t vi = idx[t + static_cast<size_t>(k)];
    if (static_cast<size_t>(vi) * 3 + 2 >= pos.size())
      return false;
    const float vx = pos[vi * 3] * scale;
    const float vy = pos[vi * 3 + 1] * scale;
    const float vz = pos[vi * 3 + 2] * scale;
    v[k][0] = m[0] * vx + m[4] * vy + m[8] * vz + m[12];
    v[k][1] = m[1] * vx + m[5] * vy + m[9] * vz + m[13];
    v[k][2] = m[2] * vx + m[6] * vy + m[10] * vz + m[14];
    if (k == 0) {
      bounds[0] = bounds[1] = v[0][0];
      bounds[2] = bounds[3] = v[0][2];
    } else {
      bounds[0] = std::min(bounds[0], v[k][0]);
      bounds[1] = std::max(bounds[1], v[k][0]);
      bounds[2] = std::min(bounds[2], v[k][2]);
      bounds[3] = std::max(bounds[3], v[k][2]);
    }
  }
  return true;
}

// The triangles of `idx` (a cell list of `mesh`, or its large triangles),
// in script space. `surfaces` lists their surface ids, or is null.
void floor_triangles(const StaticMesh &mesh, const std::vector<uint32_t> &idx,
                     const std::vector<uint16_t> *surfaces, float x, float z,
                     float below, float &best, bool &hit, float *normal,
                     GroundSurface *surface_out) {
  if (idx.size() < 3 || mesh.positions.size() < 9)
    return;
  float eye[16];
  identity(eye);
  for (size_t t = 0; t + 2 < idx.size(); t += 3) {
    float v[3][3], bounds[4];
    if (!floor_triangle(eye, mesh.positions, idx, t, mesh.scale, v, bounds) ||
        x < bounds[0] || x > bounds[1] || z < bounds[2] || z > bounds[3])
      continue;
    const GroundSurface surface =
        surfaces && t / 3 < surfaces->size() ? mesh.surface((*surfaces)[t / 3]) : GroundSurface{};
    floor_test(v, x, z, below, best, hit, normal, surface, surface_out);
  }
}

// The cell under (x, z) and the large triangles of one mesh.
void floor_mesh(const StaticMesh &mesh, float x, float z, float below, float &best,
                bool &hit, float *normal, GroundSurface *surface_out) {
  const uint64_t key = floor_cell(cell_coordinate(x, mesh), cell_coordinate(z, mesh));
  const auto cell = mesh.cells.find(key);
  if (cell != mesh.cells.end())
    floor_triangles(mesh, cell->second, mesh.surfaces_for(cell->second, key), x, z, below,
                    best, hit, normal, surface_out);
  floor_triangles(mesh, mesh.large_triangles, mesh.surfaces_for(mesh.large_triangles, 0), x,
                  z, below, best, hit, normal, surface_out);
}
} // namespace

bool scene_shadow_projection(const float *frame, const SceneFloorHit &hit,
                             float *matrix) {
  const float n[3] = {hit.normal[0], hit.normal[1], -hit.normal[2]};
  const float d[3] = {-.35f, -.85f, .45f};
  const float dot = n[0] * d[0] + n[1] * d[1] + n[2] * d[2];
  if (!std::isfinite(dot) || std::fabs(dot) <= .1f)
    return false;
  const float distance =
      n[0] * frame[12] + n[1] * hit.height - n[2] * frame[14] + .012f;
  std::fill(matrix, matrix + 16, 0.f);
  for (int c = 0; c < 3; ++c)
    for (int r = 0; r < 3; ++r)
      matrix[c * 4 + r] = (r == c ? 1.f : 0.f) - d[r] * n[c] / dot;
  for (int r = 0; r < 3; ++r)
    matrix[12 + r] = d[r] * distance / dot;
  matrix[15] = 1;
  return true;
}
bool scene_shadow_info(uint32_t type_id, uint32_t *flags,
                       SceneShadowDecal *decal) {
  if (flags)
    *flags = 0;
  if (decal)
    *decal = {};
  if (!type_id || !g_resources)
    return false;
  auto found = g_shadow_info.find(type_id);
  if (found == g_shadow_info.end()) {
    ShadowInfo info;
    const auto flag_lines = g_resources->payload_props(type_id, "flags");
    if (!flag_lines.empty())
      info.flags = static_cast<uint32_t>(
          std::strtoul(flag_lines.front().c_str(), nullptr, 0));
    float center[3]{}, axis_u[3]{}, axis_v[3]{};
    auto parse3 = [](const std::string &text, float *out) {
      return std::sscanf(text.c_str(), "%f %f %f", out, out + 1, out + 2) == 3;
    };
    parse3(g_resources->payload_prop(type_id, "shd_center"), center);
    const bool have_u =
        parse3(g_resources->payload_prop(type_id, "shd_diru"), axis_u);
    const bool have_v =
        parse3(g_resources->payload_prop(type_id, "shd_dirv"), axis_v);
    const float ulen = axis_u[0] * axis_u[0] + axis_u[1] * axis_u[1] +
                       axis_u[2] * axis_u[2];
    const float vlen = axis_v[0] * axis_v[0] + axis_v[1] * axis_v[1] +
                       axis_v[2] * axis_v[2];
    const std::string tex = g_resources->payload_prop(type_id, "shd_texture");
    if (!tex.empty() && have_u && have_v && ulen > 1e-8f && vlen > 1e-8f) {
      const uint32_t rid =
          static_cast<uint32_t>(std::strtoul(tex.c_str(), nullptr, 0));
      const uint32_t full = g_resources->resolve_embedded_id(
          RpkIndex::pack_from_full(type_id), rid);
      info.decal.texture = g_resources->texture_path_for_id(full);
      if (!info.decal.texture.empty()) {
        info.decal.present = true;
        std::memcpy(info.decal.center, center, sizeof(center));
        std::memcpy(info.decal.axis_u, axis_u, sizeof(axis_u));
        std::memcpy(info.decal.axis_v, axis_v, sizeof(axis_v));
        float uv[4];
        const std::string uvs = g_resources->payload_prop(type_id, "shd_uv");
        if (std::sscanf(uvs.c_str(), "%f %f %f %f", uv, uv + 1, uv + 2,
                        uv + 3) == 4)
          std::memcpy(info.decal.uv, uv, sizeof(uv));
      }
    }
    found = g_shadow_info.emplace(type_id, std::move(info)).first;
  }
  if (flags)
    *flags = found->second.flags;
  if (decal)
    *decal = found->second.decal;
  return true;
}
bool scene_instances_floor(float x, float z, float below, void *ignore,
                           float *height) {
  if (!height)
    return false;
  SceneFloorHit hit;
  if (!scene_instances_sample_floor(x, z, below, ignore, hit))
    return false;
  *height = hit.height;
  return true;
}
void scene_instances_prepare_physics() {
  part_physics_join();
  gameref_process_collision_requests();
  g_script_collision_shapes.clear();
  std::unordered_set<void *> active;
  std::unordered_set<void *> active_ground;
  // Moved or new collision is rebuilt after the walk, on the job pool: each
  // rebuild only reads its source mesh and writes its own cache slot.
  struct MeshRebuild {
    StaticMesh* out;
    const StaticMesh* source;    // a map's merged prop collision, or
    const ScxGeometry* geometry; // a render node's mesh
    const PartMatrix* matrix;
  };
  std::vector<MeshRebuild> rebuilds;
  std::vector<std::pair<GroundCollisionWorld*, const GroundPropMap*>> rebuilt_grounds;
  if (g_world)
    for (auto *n : render_nodes_in_world(g_world, true)) {
      if (!n || n->empty || n->sky_render || n->vehicle_material || n->line_geometry ||
          n->dynamic_native || n->physics_simulated ||
          n->trigger_shape != TriggerShape::None)
        continue;
      // A skinned character is not landscape. Its bind mesh was becoming a
      // solid obstacle, offset from the drawn body, and it destroyed the car.
      if (n->alias == "pedestrian" || n->alias == "driver") continue;
      std::array<float, 16> m;
      if (!chain_matrix(n->key, g_world, m.data(), false))
        continue;
      const auto id = static_cast<uint32_t>(n->type_id);
      // RenderRef creates a visual, not a physics body. Ground shells and
      // explicitly registered collision meshes retain their collision source.
      if (n->kind == GameRefKind::RenderRef && !n->collision_active &&
          n->physics_shape == PhysicsShape::None &&
          g_ground_props.find(id) == g_ground_props.end() &&
          g_collision_overrides.find(id) == g_collision_overrides.end())
        continue;
      if (n->kind == GameRefKind::RenderRef) {
        const auto ground = g_ground_props.find(id);
        if (ground != g_ground_props.end()) {
          active_ground.insert(n->key);
          auto& cached = g_ground_collision[n->key];
          const bool source_changed = cached.source != &ground->second ||
                                      cached.source_stamp != ground->second.collision_stamp;
          cached.source = &ground->second;
          cached.source_stamp = ground->second.collision_stamp;
          if (source_changed || cached.matrix != m) {
            cached.matrix = m;
            cached.inverse = part_matrix_inverse_rigid(m);
            const auto &sources = ground->second.collision_meshes;
            cached.meshes.clear();
            cached.owned.clear();
            // A shell at the identity uses the map's load-time meshes as
            // they are: copying and indexing Valo City's two (263,000
            // triangles) took 28 ms of the first traffic frame on four
            // efficiency cores (#709).
            if (m == kIdentityMatrix) {
              for (const auto &source : sources)
                cached.meshes.push_back(&source);
            } else {
              cached.owned.assign(sources.size(), {});
              for (size_t k = 0; k < sources.size(); ++k) {
                rebuilds.push_back({&cached.owned[k], &sources[k], nullptr, &cached.matrix});
                cached.meshes.push_back(&cached.owned[k]);
              }
            }
            rebuilt_grounds.emplace_back(&cached, &ground->second);
            ++g_floor_builds;
            ++g_floor_revision;
            ++g_static_revision;
          }
        }
      }
      std::shared_ptr<const ScxGeometry> geo;
      std::shared_ptr<const StaticMesh> local;
      if (n->physics_shape == PhysicsShape::Box ||
          n->physics_shape == PhysicsShape::Sphere) {
        geo = primitive_geometry(*n);
        if (n->physics_shape == PhysicsShape::Box)
          g_script_collision_shapes.add_box(
              m, {n->physics_size[0], n->physics_size[1], n->physics_size[2]}, n->key);
        else
          g_script_collision_shapes.add_sphere(m, n->physics_size[0], n->key);
      } else if (g_resources && (n->physics_shape == PhysicsShape::Resource ||
                                 (n->kind != GameRefKind::RenderRef && n->collision_active))) {
        const auto& native = native_collision_data(*g_resources, id);
        // Native CFG bodies are authoritative. In particular, an object with
        // no body (or `nocollision`) must not inherit its render mesh.
        geo = native.mesh;
        for (const auto& body : native.primitives) {
          const auto frame = part_matrix_multiply(m, part_pose_matrix(body.pose));
          if (body.shape == PartBodyShape::Box)
            g_script_collision_shapes.add_box(
                frame, {body.box_half[0], body.box_half[1], body.box_half[2]}, n->key);
          else if (body.shape == PartBodyShape::Sphere)
            g_script_collision_shapes.add_sphere(frame, body.sphere_radius, n->key);
        }
      } else {
        const auto collision = g_collision_overrides.find(id);
        if (collision != g_collision_overrides.end()) {
          geo = collision->second.geometry;
          local = collision->second.local;
        } else {
          geo = geometry(id);
        }
      }
      if (!geo || !geo->skin_weights.empty())
        continue;
      active.insert(n->key);
      auto &cached = g_floor_meshes[n->key];
      if (cached.source != geo || cached.matrix != m) {
        cached.source = geo;
        cached.matrix = m;
        // A shell at the identity uses its load-time bake: indexing a city's
        // collision here took 86 ms of the first frame in Valo City (#701).
        if (local && m == kIdentityMatrix) {
          cached.mesh = local;
        } else {
          auto mesh = std::make_shared<StaticMesh>();
          rebuilds.push_back({mesh.get(), nullptr, geo.get(), &cached.matrix});
          cached.mesh = std::move(mesh);
        }
        ++g_floor_builds;
        ++g_floor_revision;
      }
      cached.ancestors.clear();
      void *parent = n->key;
      for (int guard = 0; parent && guard < 32; ++guard) {
        cached.ancestors.push_back(parent);
        auto *node = gameref_get(parent);
        parent = node ? node->parent : nullptr;
      }
    }
  jobs_parallel_for(rebuilds.size(), [&](size_t i) {
    const auto& task = rebuilds[i];
    *task.out = task.geometry ? bake_static_mesh(*task.geometry, *task.matrix, false)
                              : transform_static_mesh(*task.source, *task.matrix, false);
    if (!pool_floor_index(*task.out)) index_floor(*task.out);
  });
  // A large mesh is indexed after the batch, one at a time across the pool.
  for (const auto& task : rebuilds)
    if (pool_floor_index(*task.out)) index_floor(*task.out);
  for (const auto& [rebuilt, source] : rebuilt_grounds) {
    auto& cached = *rebuilt;
    const auto& m = cached.matrix;
    cached.has_bounds = false;
    for (const auto* mesh : cached.meshes) {
      for (size_t i = 0; i + 2 < mesh->positions.size(); i += 3) {
        for (int axis = 0; axis < 3; ++axis) {
          const float value = mesh->positions[i + axis] * mesh->scale;
          if (!cached.has_bounds) {
            cached.bounds_min[axis] = cached.bounds_max[axis] = value;
          } else {
            cached.bounds_min[axis] = std::min(cached.bounds_min[axis], value);
            cached.bounds_max[axis] = std::max(cached.bounds_max[axis], value);
          }
        }
        cached.has_bounds = true;
      }
    }
    // Coarse sphere meshes can be smaller than their analytic shape.
    // Union exact primitive bounds before using the shell AABB as a
    // conservative rejection test.
    if (const auto analytic = source->collision_shapes.bounds()) {
      for (unsigned corners = 0; corners < 8; ++corners) {
        const double x = (corners & 1) ? analytic->maximum.x : analytic->minimum.x;
        const double y = (corners & 2) ? analytic->maximum.y : analytic->minimum.y;
        const double z = (corners & 4) ? analytic->maximum.z : analytic->minimum.z;
        const float world[3] = {
            static_cast<float>(m[0] * x + m[4] * y + m[8] * z + m[12]),
            static_cast<float>(m[1] * x + m[5] * y + m[9] * z + m[13]),
            static_cast<float>(m[2] * x + m[6] * y + m[10] * z + m[14])};
        for (int axis = 0; axis < 3; ++axis) {
          if (!cached.has_bounds) {
            cached.bounds_min[axis] = cached.bounds_max[axis] = world[axis];
          } else {
            cached.bounds_min[axis] = std::min(cached.bounds_min[axis], world[axis]);
            cached.bounds_max[axis] = std::max(cached.bounds_max[axis], world[axis]);
          }
        }
        cached.has_bounds = true;
      }
    }
  }
  for (auto it = g_floor_meshes.begin(); it != g_floor_meshes.end();)
    if (!active.count(it->first)) {
      ++g_floor_revision;
      it = g_floor_meshes.erase(it);
    } else
      ++it;
  for (auto it = g_ground_collision.begin(); it != g_ground_collision.end();)
    if (!active_ground.count(it->first)) {
      ++g_floor_revision;
      ++g_static_revision;
      it = g_ground_collision.erase(it);
    } else
      ++it;
  for (auto it = g_primitive_sources.begin(); it != g_primitive_sources.end();)
    if (!active.count(it->first))
      it = g_primitive_sources.erase(it);
    else
      ++it;
  g_floor_prepared = true;
}
bool scene_instances_floor_prepared() { return g_floor_prepared; }
uint64_t scene_instances_floor_builds() { return g_floor_builds; }
uint64_t scene_instances_floor_revision() { return g_floor_revision; }

namespace {
using physics::Vec3;

Vec3 closest_on_edge(Vec3 p, Vec3 a, Vec3 b) {
  const Vec3 edge = b - a;
  const double length2 = edge.dot(edge);
  return length2 > 0.0
             ? a + edge * std::clamp((p - a).dot(edge) / length2, 0.0, 1.0)
             : a;
}

Vec3 closest_on_triangle(Vec3 point, const Vec3 (&v)[3], Vec3 normal) {
  const Vec3 projected = point - normal * (point - v[0]).dot(normal);
  Vec3 closest = projected;
  double edge_distance2 = std::numeric_limits<double>::infinity();
  for (int j = 0; j < 3; ++j) {
    const Vec3 a = v[j], b = v[(j + 1) % 3];
    if ((b - a).cross(projected - a).dot(normal) >= 0) continue;
    const Vec3 edge = closest_on_edge(projected, a, b);
    const Vec3 offset = edge - projected;
    const double distance2 = offset.dot(offset);
    if (distance2 < edge_distance2) {
      closest = edge;
      edge_distance2 = distance2;
    }
  }
  return closest;
}

bool triangle_vertices(const std::vector<float>& positions,
                       const std::vector<uint32_t>& indices, size_t first,
                       double scale, Vec3 (&v)[3]) {
  for (int j = 0; j < 3; ++j) {
    const size_t offset = static_cast<size_t>(indices[first + j]) * 3;
    if (offset + 2 >= positions.size()) return false;
    const float* p = positions.data() + offset;
    v[j] = Vec3{p[0], p[1], p[2]} * scale;
  }
  return true;
}

void sweep_triangles(const std::vector<float>& positions, double scale,
                     const std::vector<uint32_t> &indices,
                     Vec3 start, Vec3 delta, double radius, SceneSphereHit &hit,
                     float max_vertical_normal) {
  const Vec3 end = start + delta;
  for (size_t i = 0; i + 2 < indices.size(); i += 3) {
    Vec3 v[3];
    if (!triangle_vertices(positions, indices, i, scale, v) ||
        std::min({v[0].y, v[1].y, v[2].y}) > std::max(start.y, end.y) + radius ||
        std::max({v[0].y, v[1].y, v[2].y}) < std::min(start.y, end.y) - radius)
      continue;
    const Vec3 n = (v[1] - v[0]).cross(v[2] - v[0]).normalized();
    if (n.dot(n) < 0.5 || std::abs(n.y) > max_vertical_normal) continue;

    double t = 0.0;
    // Conservative advancement against the face, edges and vertices.
    for (int step = 0; step < 12 && t < hit.fraction; ++step) {
      const Vec3 p = start + delta * t;
      const Vec3 offset = p - closest_on_triangle(p, v, n);
      const double distance = offset.length();
      const Vec3 normal = distance > 1e-8 ? offset / distance
                                         : (delta.dot(n) > 0.0 ? -n : n);
      const double closing = -delta.dot(normal);
      if (closing <= 1e-8) break;
      if (distance <= radius + 1e-5) {
        if (std::abs(normal.y) > max_vertical_normal) break;
        hit.fraction = static_cast<float>(t);
        hit.normal[0] = static_cast<float>(normal.x);
        hit.normal[1] = static_cast<float>(normal.y);
        hit.normal[2] = static_cast<float>(normal.z);
        hit.penetration = static_cast<float>(std::max(0., radius - distance));
        break;
      }
      t += (distance - radius) / closing;
    }
  }
}
} // namespace

bool scene_mesh_sweep_sphere(const ScxGeometry& mesh, Vec3 start, Vec3 movement,
                             double radius, SceneSphereHit& hit) {
  const Vec3 end = start + movement * hit.fraction;
  const double a[]{start.x, start.y, start.z}, b[]{end.x, end.y, end.z};
  for (int axis = 0; axis < 3; ++axis)
    if (std::min(a[axis], b[axis]) > mesh.info.bbox_max[axis] * mesh.position_scale + radius ||
        std::max(a[axis], b[axis]) < mesh.info.bbox_min[axis] * mesh.position_scale - radius)
      return false;
  const auto fraction = hit.fraction;
  sweep_triangles(mesh.positions, mesh.position_scale, mesh.indices, start, movement,
                  radius, hit, 1.f);
  return hit.fraction < fraction;
}

double scene_mesh_nearest(const ScxGeometry& mesh, Vec3 point, Vec3& closest) {
  double best = std::numeric_limits<double>::infinity();
  for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
    Vec3 v[3];
    if (!triangle_vertices(mesh.positions, mesh.indices, i, mesh.position_scale, v)) continue;
    const Vec3 normal = (v[1] - v[0]).cross(v[2] - v[0]).normalized();
    if (normal.dot(normal) < .5) continue;
    const Vec3 candidate = closest_on_triangle(point, v, normal);
    const Vec3 offset = point - candidate;
    const double distance2 = offset.dot(offset);
    if (distance2 < best) {
      best = distance2;
      closest = candidate;
    }
  }
  return std::sqrt(best);
}

bool scene_instances_sweep_sphere(const float start[3], const float delta[3],
                                  float radius, SceneSphereHit &hit,
                                  float max_vertical_normal) {
  const Vec3 from{start[0], start[1], start[2]};
  const Vec3 movement{delta[0], delta[1], delta[2]};
  if (!from.finite() || !movement.finite() || movement.dot(movement) < 1e-12)
    return false;
  if (!g_floor_prepared) scene_instances_prepare_physics();
  hit = {};
  const Vec3 to = from + movement;
  const auto sweep_mesh = [&](const StaticMesh &mesh) {
    const int32_t x0 = cell_coordinate(std::min(from.x, to.x) - radius, mesh);
    const int32_t x1 = cell_coordinate(std::max(from.x, to.x) + radius, mesh);
    const int32_t z0 = cell_coordinate(std::min(from.z, to.z) - radius, mesh);
    const int32_t z1 = cell_coordinate(std::max(from.z, to.z) + radius, mesh);
    for (int32_t x = x0; x <= x1; ++x)
      for (int32_t z = z0; z <= z1; ++z) {
        const auto cell = mesh.cells.find(floor_cell(x, z));
        if (cell != mesh.cells.end())
          sweep_triangles(mesh.positions, mesh.scale, cell->second, from, movement, radius, hit,
                          max_vertical_normal);
      }
    sweep_triangles(mesh.positions, mesh.scale, mesh.large_triangles, from, movement, radius, hit,
                    max_vertical_normal);
  };
  if (g_static_enabled)
    for (const auto &mesh : g_static) sweep_mesh(mesh);
  for (const auto& [key, ground] : g_ground_collision)
    for (const auto* mesh : ground.meshes) sweep_mesh(*mesh);
  for (const auto &entry : g_floor_meshes) sweep_mesh(*entry.second.mesh);
  return hit.fraction < 1.f;
}

bool scene_instances_contact_box(const float frame[16], const float half[3],
                                 SceneBodyContact& contact, const void* ignore) {
  contact = {};
  if (!frame || !half) return false;
  PartMatrix moving{};
  std::copy(frame, frame + 16, moving.begin());
  const physics::Vec3 extents{half[0], half[1], half[2]};
  std::array<float, 3> moving_min{}, moving_max{};
  for (int axis = 0; axis < 3; ++axis) {
    float radius = 0.f;
    for (int local = 0; local < 3; ++local)
      radius += std::fabs(moving[local * 4 + axis]) * half[local];
    moving_min[axis] = moving[12 + axis] - radius;
    moving_max[axis] = moving[12 + axis] + radius;
  }
  std::optional<collision::Contact> best;
  const GroundCollisionWorld* best_ground = nullptr;
  const auto consider = [&](const std::optional<collision::Contact>& candidate,
                            const GroundCollisionWorld* ground = nullptr) {
    if (candidate && (!best || candidate->penetration > best->penetration)) {
      best = candidate;
      best_ground = ground;
    }
  };
  for (const auto& [key, ground] : g_ground_collision) {
    if (!ground.source) continue;
    bool separated = false;
    if (ground.has_bounds)
      for (int axis = 0; axis < 3; ++axis)
        separated = separated || moving_max[axis] < ground.bounds_min[axis] ||
                    moving_min[axis] > ground.bounds_max[axis];
    if (separated) continue;
    const auto local = part_matrix_multiply(ground.inverse, moving);
    consider(ground.source->collision_shapes.overlap_box(local, extents, ignore), &ground);
  }
  consider(g_script_collision_shapes.overlap_box(moving, extents, ignore));
  if (!best) return false;
  contact.owner = const_cast<void*>(best->owner);
  contact.penetration = static_cast<float>(best->penetration);
  physics::Vec3 normal = best->normal;
  physics::Vec3 point = best->point;
  if (best_ground) {
    const auto& m = best_ground->matrix;
    normal = {m[0] * normal.x + m[4] * normal.y + m[8] * normal.z,
              m[1] * normal.x + m[5] * normal.y + m[9] * normal.z,
              m[2] * normal.x + m[6] * normal.y + m[10] * normal.z};
    point = {m[0] * point.x + m[4] * point.y + m[8] * point.z + m[12],
             m[1] * point.x + m[5] * point.y + m[9] * point.z + m[13],
             m[2] * point.x + m[6] * point.y + m[10] * point.z + m[14]};
  }
  contact.normal[0] = static_cast<float>(normal.x);
  contact.normal[1] = static_cast<float>(normal.y);
  contact.normal[2] = static_cast<float>(normal.z);
  contact.point[0] = static_cast<float>(point.x);
  contact.point[1] = static_cast<float>(point.y);
  contact.point[2] = static_cast<float>(point.z);
  return true;
}

bool scene_instances_contact_walls(const float frame[16], const float half[3],
                                   SceneBodyContact& contact, float max_vertical_normal) {
  contact = {};
  if (!frame || !half) return false;
  PartMatrix matrix{};
  std::copy(frame, frame + 16, matrix.begin());
  collision::Box box;
  if (!collision::make_box(matrix, {half[0], half[1], half[2]}, box)) return false;
  float lower[3], upper[3];
  for (int axis = 0; axis < 3; ++axis) {
    float radius = 0.f;
    for (int local = 0; local < 3; ++local)
      radius += std::fabs(matrix[local * 4 + axis]) * half[local];
    lower[axis] = matrix[12 + axis] - radius;
    upper[axis] = matrix[12 + axis] + radius;
  }
  std::optional<collision::Contact> best;
  const auto test = [&](const StaticMesh& mesh, const std::vector<uint32_t>& indices) {
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
      std::array<physics::Vec3, 3> triangle;
      bool inside = true;
      float tri_lower[3], tri_upper[3];
      for (int k = 0; k < 3; ++k) {
        const size_t offset = static_cast<size_t>(indices[i + k]) * 3;
        if (offset + 2 >= mesh.positions.size()) {
          inside = false;
          break;
        }
        const float* p = mesh.positions.data() + offset;
        triangle[k] = {p[0] * mesh.scale, p[1] * mesh.scale, p[2] * mesh.scale};
        for (int axis = 0; axis < 3; ++axis) {
          const float value = p[axis] * mesh.scale;
          tri_lower[axis] = k ? std::min(tri_lower[axis], value) : value;
          tri_upper[axis] = k ? std::max(tri_upper[axis], value) : value;
        }
      }
      if (!inside) continue;
      for (int axis = 0; axis < 3 && inside; ++axis)
        inside = tri_upper[axis] >= lower[axis] && tri_lower[axis] <= upper[axis];
      if (!inside) continue;
      const physics::Vec3 face =
          (triangle[1] - triangle[0]).cross(triangle[2] - triangle[0]).normalized();
      if (face.dot(face) < .5 || std::abs(face.y) > max_vertical_normal) continue;
      const auto candidate = collision::overlap_triangle(box, triangle);
      if (!candidate || std::abs(candidate->normal.y) > max_vertical_normal) continue;
      if (!best || candidate->penetration > best->penetration) best = candidate;
    }
  };
  const auto test_mesh = [&](const StaticMesh& mesh) {
    const int32_t x0 = cell_coordinate(lower[0], mesh), x1 = cell_coordinate(upper[0], mesh);
    const int32_t z0 = cell_coordinate(lower[2], mesh), z1 = cell_coordinate(upper[2], mesh);
    if (static_cast<int64_t>(x1 - x0 + 1) * (z1 - z0 + 1) > 256) return;
    for (int32_t x = x0; x <= x1; ++x)
      for (int32_t z = z0; z <= z1; ++z) {
        const auto cell = mesh.cells.find(floor_cell(x, z));
        if (cell != mesh.cells.end()) test(mesh, cell->second);
      }
    test(mesh, mesh.large_triangles);
  };
  // The same triangle sets as scene_instances_sweep_sphere: map collision
  // (fences and walls included), native placements and activated objects.
  if (!g_floor_prepared) scene_instances_prepare_physics();
  if (g_static_enabled)
    for (const auto& mesh : g_static) test_mesh(mesh);
  for (const auto& [key, ground] : g_ground_collision) {
    (void)key;
    bool separated = false;
    if (ground.has_bounds)
      for (int axis = 0; axis < 3; ++axis)
        separated = separated || upper[axis] < ground.bounds_min[axis] ||
                    lower[axis] > ground.bounds_max[axis];
    if (separated) continue;
    for (const auto* mesh : ground.meshes) test_mesh(*mesh);
  }
  for (const auto& entry : g_floor_meshes) test_mesh(*entry.second.mesh);
  if (!best) return false;
  for (int axis = 0; axis < 3; ++axis) {
    contact.normal[axis] = static_cast<float>(axis == 0 ? best->normal.x
                                              : axis == 1 ? best->normal.y : best->normal.z);
    contact.point[axis] = static_cast<float>(axis == 0 ? best->point.x
                                             : axis == 1 ? best->point.y : best->point.z);
  }
  contact.penetration = static_cast<float>(best->penetration);
  return true;
}

bool scene_instances_sample_floor(float x, float z, float below, void *ignore,
                                  SceneFloorHit &sample) {
  if (!g_floor_prepared) scene_instances_prepare_physics();
  float best = 0.f;
  bool hit = false;
  GroundSurface surface;
  // Preloaded garage shells are drawn at identity with unflipped script XZ.
  if (g_static_enabled)
    for (const auto &mesh : g_static)
      floor_mesh(mesh, x, z, below, best, hit, sample.normal, &surface);
  for (const auto& [key, ground] : g_ground_collision)
    for (const auto* mesh : ground.meshes)
      floor_mesh(*mesh, x, z, below, best, hit, sample.normal, &surface);
  for (const auto &entry : g_floor_meshes) {
    const auto &cached = entry.second;
    if (ignore && std::find(cached.ancestors.begin(), cached.ancestors.end(),
                            ignore) != cached.ancestors.end())
      continue;
    floor_mesh(*cached.mesh, x, z, below, best, hit, sample.normal, &surface);
  }
  if (!hit)
    return false;
  sample.height = best;
  sample.surface = surface;
  return true;
}

namespace {
constexpr float kPatchCell = .5f;  // metres
constexpr int kPatchCells = 64;    // per axis at most
}  // namespace

void scene_instances_floor_patch(float x0, float z0, float x1, float z1, void *ignore,
                                 SceneFloorPatch &patch) {
  if (!g_floor_prepared) scene_instances_prepare_physics();
  patch.triangles.clear();
  patch.start.clear();
  patch.list.clear();
  patch.ignore = ignore;
  patch.revision = g_floor_revision;
  patch.x0 = x0;
  patch.z0 = z0;
  patch.x1 = x1;
  patch.z1 = z1;
  patch.nx = patch.nz = 0;
  if (!(x1 >= x0 && z1 >= z0) || x1 - x0 > kPatchCell * kPatchCells ||
      z1 - z0 > kPatchCell * kPatchCells)
    return;  // no grid: every query falls back
  float eye[16];
  identity(eye);
  // The meshes in the order scene_instances_sample_floor tests them; each
  // mesh's cell triangles before its large ones.
  const auto add_list = [&](const StaticMesh &mesh, const std::vector<uint32_t> &idx,
                            uint64_t key) {
    if (idx.size() < 3 || mesh.positions.size() < 9) return;
    const auto *surfaces = mesh.surfaces_for(idx, key);
    for (size_t t = 0; t + 2 < idx.size(); t += 3) {
      SceneFloorPatch::Triangle tri;
      if (!floor_triangle(eye, mesh.positions, idx, t, mesh.scale, tri.v, tri.bounds) ||
          tri.bounds[1] < x0 || tri.bounds[0] > x1 || tri.bounds[3] < z0 || tri.bounds[2] > z1)
        continue;
      // index_triangles puts this face in every mesh cell touched by its
      // bounds. Only its first cell inside the patch should expand it into
      // the fine grid. Keep the visit order for equal-height floor hits.
      if (&idx != &mesh.large_triangles &&
          key != floor_cell(cell_coordinate(std::max(x0, tri.bounds[0]), mesh),
                            cell_coordinate(std::max(z0, tri.bounds[2]), mesh)))
        continue;
      if (surfaces && t / 3 < surfaces->size()) tri.surface = mesh.surface((*surfaces)[t / 3]);
      patch.triangles.push_back(tri);
    }
  };
  const auto add_mesh = [&](const StaticMesh &mesh) {
    const int32_t cx0 = cell_coordinate(x0, mesh), cx1 = cell_coordinate(x1, mesh);
    const int32_t cz0 = cell_coordinate(z0, mesh), cz1 = cell_coordinate(z1, mesh);
    for (int32_t cx = cx0; cx <= cx1; ++cx)
      for (int32_t cz = cz0; cz <= cz1; ++cz) {
        const uint64_t key = floor_cell(cx, cz);
        const auto cell = mesh.cells.find(key);
        if (cell != mesh.cells.end()) add_list(mesh, cell->second, key);
      }
    add_list(mesh, mesh.large_triangles, 0);
  };
  if (g_static_enabled)
    for (const auto &mesh : g_static) add_mesh(mesh);
  for (const auto &[key, ground] : g_ground_collision)
    for (const auto *mesh : ground.meshes) add_mesh(*mesh);
  for (const auto &entry : g_floor_meshes) {
    const auto &cached = entry.second;
    if (ignore && std::find(cached.ancestors.begin(), cached.ancestors.end(), ignore) !=
                      cached.ancestors.end())
      continue;
    add_mesh(*cached.mesh);
  }
  // A grid of kPatchCell cells over the rectangle, each listing its
  // triangles in the order above (counted, then filled).
  patch.nx = std::clamp(static_cast<int>(std::ceil((x1 - x0) / kPatchCell)), 1, kPatchCells);
  patch.nz = std::clamp(static_cast<int>(std::ceil((z1 - z0) / kPatchCell)), 1, kPatchCells);
  const auto column = [&](float x) {
    return std::clamp(static_cast<int>(std::floor((x - x0) / kPatchCell)), 0, patch.nx - 1);
  };
  const auto row = [&](float z) {
    return std::clamp(static_cast<int>(std::floor((z - z0) / kPatchCell)), 0, patch.nz - 1);
  };
  patch.start.assign(static_cast<size_t>(patch.nx * patch.nz) + 1, 0);
  for (int pass = 0; pass < 2; ++pass) {
    if (pass == 1) {
      for (size_t c = 1; c < patch.start.size(); ++c) patch.start[c] += patch.start[c - 1];
      patch.list.resize(patch.start.back());
    }
    for (uint32_t t = 0; t < patch.triangles.size(); ++t) {
      const auto &b = patch.triangles[t].bounds;
      const int cx0 = column(b[0]), cx1 = column(b[1]), cz0 = row(b[2]), cz1 = row(b[3]);
      for (int cz = cz0; cz <= cz1; ++cz)
        for (int cx = cx0; cx <= cx1; ++cx) {
          const size_t c = static_cast<size_t>(cz * patch.nx + cx);
          if (pass == 0) ++patch.start[c + 1];
          else patch.list[patch.start[c]++] = t;
        }
    }
  }
  // The fill advanced each start to the next cell's: shift them back.
  for (size_t c = patch.start.size() - 1; c > 0; --c) patch.start[c] = patch.start[c - 1];
  patch.start[0] = 0;
}

bool scene_instances_floor_patch_covers(const SceneFloorPatch &patch, float x0, float z0,
                                        float x1, float z1, void *ignore) {
  return patch.nx && g_floor_prepared && patch.revision == g_floor_revision &&
         patch.ignore == ignore && x0 >= patch.x0 && x1 <= patch.x1 && z0 >= patch.z0 &&
         z1 <= patch.z1;
}

bool scene_instances_sample_floor(const SceneFloorPatch &patch, float x, float z,
                                  float below, SceneFloorHit &sample) {
  if (!patch.nx || !(x >= patch.x0 && x <= patch.x1 && z >= patch.z0 && z <= patch.z1))
    return scene_instances_sample_floor(x, z, below, patch.ignore, sample);
  const int cx = std::clamp(static_cast<int>(std::floor((x - patch.x0) / kPatchCell)), 0,
                            patch.nx - 1);
  const int cz = std::clamp(static_cast<int>(std::floor((z - patch.z0) / kPatchCell)), 0,
                            patch.nz - 1);
  const size_t c = static_cast<size_t>(cz * patch.nx + cx);
  float best = 0.f;
  bool hit = false;
  GroundSurface surface;
  for (uint32_t i = patch.start[c]; i < patch.start[c + 1]; ++i) {
    const auto &tri = patch.triangles[patch.list[i]];
    if (x < tri.bounds[0] || x > tri.bounds[1] || z < tri.bounds[2] || z > tri.bounds[3])
      continue;
    floor_test(tri.v, x, z, below, best, hit, sample.normal, tri.surface, &surface);
  }
  if (!hit)
    return false;
  sample.height = best;
  sample.surface = surface;
  return true;
}

bool scene_instances_supports(void *root,
                              std::vector<std::array<float, 3>> &points) {
  points.clear();
  if (!g_world || !root)
    return false;
  for (auto *n : render_nodes_in_world(root)) {
    if (!n || n->empty || n->sky_render || n->line_geometry)
      continue;
    bool under = false;
    void *p = n->key;
    for (int guard = 0; p && guard < 32; ++guard) {
      if (p == root) {
        under = true;
        break;
      }
      auto *s = gameref_get(p);
      p = s ? s->parent : nullptr;
    }
    if (!under)
      continue;
    float m[16];
    if (!chain_matrix(n->key, g_world, m, false))
      continue;
    auto geo = geometry(static_cast<uint32_t>(n->type_id));
    if (!geo || geo->positions.size() < 3)
      continue;
    const float scale = geo->position_scale;
    bool any = false;
    float best = 0.f, bx = 0.f, bz = 0.f;
    for (size_t i = 0; i + 2 < geo->positions.size(); i += 3) {
      const float vx = geo->positions[i] * scale;
      const float vy = geo->positions[i + 1] * scale;
      const float vz = geo->positions[i + 2] * scale;
      const float y = m[1] * vx + m[5] * vy + m[9] * vz + m[13];
      if (any && y >= best)
        continue;
      best = y;
      bx = m[0] * vx + m[4] * vy + m[8] * vz + m[12];
      bz = m[2] * vx + m[6] * vy + m[10] * vz + m[14];
      any = true;
    }
    if (any)
      points.push_back({bx, best, bz});
  }
  return !points.empty();
}

namespace {
// The world's light before the day cycle, and whether the cycle applies.
SceneSun base_light(void* root, bool* cycle) {
  SceneSun selected=scene_sun();int newest=0;
  for(auto* node:gameref_directional_lights()) {
    if(!node->directional_light.set || node->live_id<=newest)continue;
    float frame[16];
    // chain_matrix rejects inventory world roots and hidden subtrees.
    if(!chain_matrix(node->key,root,frame,false))continue;
    selected=node->directional_light;newest=node->live_id;
    const auto& d=node->directional_light.direction;
    for(int i=0;i<3;++i)selected.direction[i]=frame[i]*d[0]+frame[4+i]*d[1]+frame[8+i]*d[2];
  }
  *cycle = root == g_world && scene_instances_outdoor();
  return selected;
}
float luminance(const float* rgb) {
  return rgb[0] * 0.2126f + rgb[1] * 0.7152f + rgb[2] * 0.0722f;
}
}  // namespace

SceneSun scene_instances_light(void* root) {
  if(!root)root=g_world;
  bool cycle=false;
  SceneSun selected=base_light(root,&cycle);
  if (cycle)
    scene_sun_apply_day_cycle(selected);
  return selected;
}

SceneSunState scene_instances_sun_state() {
  SceneSunState state;
  bool cycle=false;
  const SceneSun base=base_light(g_world,&cycle);
  SceneSun now=base, noon=base;
  if (cycle) {
    scene_sun_apply_day_cycle(now);
    scene_sun_apply_day_cycle_at(noon, 12.f * 3600.f);
  }
  const float length=std::sqrt(now.direction[0]*now.direction[0]+now.direction[1]*now.direction[1]+
                               now.direction[2]*now.direction[2]);
  // The direction is where the light travels: a sun above the horizon points down.
  state.elevation = now.has_direction && length > 1e-6f
      ? std::asin(std::clamp(-now.direction[1] / length, -1.f, 1.f)) : 0.f;
  state.diffuse = now.set ? luminance(now.diffuse) : 0.f;
  state.noon = noon.set ? luminance(noon.diffuse) : 0.f;
  // update_static_shadow casts no sun shadow from a direction with y >= 0.02.
  state.shadowing = now.has_direction && now.direction[1] < 0.02f && state.diffuse > 0.f;
  state.direct = state.noon > 1e-4f ? std::clamp(state.diffuse / state.noon, 0.f, 1.f) : 0.f;
  state.night = scene_sun_night_factor(state.direct);
  return state;
}
namespace {
constexpr int kSkinBones = 48;

// False when the clip gives no bones; the instance then keeps the CPU pose.
// Safe on the job pool for distinct characters (#268): it writes only the
// instance and the prepared character.
bool skin_palette_prepared(SceneInstance& instance, void* prepared) {
  instance.skin.assign(static_cast<size_t>(kSkinBones) * 16, 0.f);
  for (int bone = 0; bone < kSkinBones; ++bone) {
    float* m = instance.skin.data() + static_cast<size_t>(bone) * 16;
    m[0] = m[5] = m[10] = m[15] = 1.f;
  }
  const int count = character_skin_palette_prepared(prepared, instance.skin.data(), kSkinBones);
  if (count <= 0) {
    instance.skin.clear();
    instance.gpu_skin = false;
    return false;
  }
  // Vertices are uploaded as position_scale * (x, y, -z). The palette
  // has to land in that space: F*M*F, then scale the translation.
  const float scale = instance.geometry->position_scale > 0.f
      ? instance.geometry->position_scale : 0.01f;
  for (int bone = 0; bone < kSkinBones; ++bone) {
    float* m = instance.skin.data() + static_cast<size_t>(bone) * 16;
    m[2] = -m[2];
    m[6] = -m[6];
    m[10] = -m[10];
    m[14] = -m[14];
    m[8] = -m[8];
    m[9] = -m[9];
    m[10] = -m[10];
    m[11] = -m[11];
    m[12] *= scale;
    m[13] *= scale;
    m[14] *= scale;
  }
  instance.gpu_skin = true;
  return true;
}
bool skin_palette(SceneInstance& instance, void* key, int32_t type_id) {
  return skin_palette_prepared(instance, character_skin_prepare(key, type_id, *g_resources));
}

// Lowercase texture path without extension or game/ prefix: the mesh list
// may prefer a DDS sidecar while the resource names the original image.
std::string texture_key(std::string path) {
  std::replace(path.begin(), path.end(), '\\', '/');
  for (char &c : path)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const auto slash = path.find_last_of('/');
  const auto dot = path.find_last_of('.');
  if (dot != std::string::npos &&
      (slash == std::string::npos || dot > slash))
    path.resize(dot);
  const auto game = path.rfind("game/");
  if (game != std::string::npos)
    path = path.substr(game + 5);
  return path;
}

// texture_key of every texture of a mesh, kept per mesh and revision (#268):
// a painted or retextured part matched them string by string every frame.
// The weak pointer catches a freed mesh whose address was reused. Host
// thread only.
const std::vector<std::string>& mesh_texture_keys(const std::shared_ptr<const ScxGeometry>& mesh) {
  struct Entry {
    std::weak_ptr<const ScxGeometry> owner;
    uint32_t revision = 0;
    std::vector<std::string> keys;
  };
  static std::unordered_map<const ScxGeometry*, Entry> cache;
  static size_t prune_at = 256;
  if (cache.size() >= prune_at) {
    std::erase_if(cache, [](const auto& item) { return item.second.owner.expired(); });
    prune_at = std::max<size_t>(256, cache.size() * 2);
  }
  auto& entry = cache[mesh.get()];
  if (entry.owner.lock() != mesh || entry.revision != mesh->revision ||
      entry.keys.size() != mesh->textures.size()) {
    entry.owner = mesh;
    entry.revision = mesh->revision;
    entry.keys.clear();
    for (const auto& texture : mesh->textures) entry.keys.push_back(texture_key(texture));
  }
  return entry.keys;
}

// Rectangle.setMatrix already projected this instance into the 2D OSD.
// Cursor/OSD cameras must not draw the unscaled template mesh again.
// Keep hidden/retired UI rectangles out too: their visibility is owned
// by the OSD registry, not by the surviving resource instance.
bool osd_rectangle(const GameRefState* n) {
  static const std::string kRectField = "_rect", kWidgetField = "_osd_wi";
  // Only a Rectangle's constructor sets `_rect` (#666): the other nodes skip
  // the script object's field lookups, a cache miss each.
  if (!n->osd_rect) return false;
  const auto* script = static_cast<Object*>(n->script);
  if (!script) return false;
  const auto rect = script->fields.find(kRectField);
  const auto widget = script->fields.find(kWidgetField);
  return rect != script->fields.end() && rect->second.tag == ValueTag::Int &&
         rect->second.v.i != 0 && widget != script->fields.end() &&
         widget->second.tag == ValueTag::Int;
}

// Whether a render node draws this frame.
bool node_drawn(const GameRefState* n, void* root, bool osd) {
  if (osd) return false;
  // Source scripts replace Scene.skydome; a superseded handle may remain
  // alive until script cleanup. Never render it as ordinary foreground.
  if (n->sky_render && n->key != g_sky) return false;
  if (n->light_flags &&
      !part_lamp_lit(n->parent, n->light_flags, root == g_world && g_preview_lamps))
    return false;
  return true;
}

// A new car or scene brings many meshes at once: read them on the job pool
// instead of one by one. Lamp renders keep their lazy load, as they are only
// drawn while lit.
template <typename NodeAt>
void preload_missing(const std::vector<uint8_t>& osd, NodeAt node_at) {
  std::vector<uint32_t> missing;
  for (size_t i = 0; i < osd.size(); ++i) {
    const auto* n = node_at(i);
    if ((n->sky_render && n->key != g_sky) || n->light_flags || n->line_geometry ||
        (n->deformed_geometry && n->deformed_type == n->type_id) || osd[i])
      continue;
    const auto id = static_cast<uint32_t>(n->type_id);
    std::shared_lock lock(g_mesh_mutex);
    if (!g_meshes.contains(id) && !g_overrides.contains(id)) missing.push_back(id);
  }
  if (missing.size() > 1) {
    std::sort(missing.begin(), missing.end());
    missing.erase(std::unique(missing.begin(), missing.end()), missing.end());
    preload_meshes(missing);
  }
}

void preload_missing(const std::vector<PosedNode>& posed, const std::vector<uint8_t>& osd) {
  preload_missing(osd, [&](size_t i) { return posed[i].node; });
}

// Script drivers of other cars ("driver" RenderRefs, TestTrack's police
// bot) and the player's seated render.
bool seated_occupant(const GameRefState& node) {
  return node.occupant || node.alias == "driver";
}

// Texture keys of paint and replacement sources, per resource id: every
// part of a traffic car names the same few (#625). Cleared per collection.
thread_local std::unordered_map<uint32_t, std::string> t_source_keys, t_texture_paths;
const std::string& cached_source_key(uint32_t id) {
  auto [found, fresh] = t_source_keys.try_emplace(id);
  if (fresh) found->second = texture_key(scene_instances_texture(id));
  return found->second;
}
const std::string& cached_texture_path(uint32_t id) {
  auto [found, fresh] = t_texture_paths.try_emplace(id);
  if (fresh) found->second = scene_instances_texture(id);
  return found->second;
}

// The mesh a node draws before any character pose.
std::shared_ptr<const ScxGeometry> source_geometry(const GameRefState* n) {
  if (n->line_geometry) return n->line_geometry;
  return n->deformed_geometry && n->deformed_type == n->type_id
      ? n->deformed_geometry : geometry(static_cast<uint32_t>(n->type_id));
}

// The drawn matrix (chain_matrix's reflection: vertices are uploaded as S*v,
// S reflecting Z, so the instance matrix is S*M*S) and the fade (#620).
void place_instance(SceneInstance& instance, const PosedNode& posed) {
  instance.transform = posed.matrix;
  for (int col = 0; col < 4; ++col)
    for (int row = 0; row < 4; ++row)
      if ((col == 2) != (row == 2))
        instance.transform[col * 4 + row] *= -1.f;
  instance.fade = posed.fade;
  instance.chassis = posed.chassis;
  instance.vehicle_subtree = posed.vehicle_subtree;
}

// Legacy resource cues (flags 640, e.g. finishObject) animate independently
// of the script pose. Host timing/opacity defaults are documented in
// docs/scripting/runtime.md; original per-bit semantics are not established.
void animate_cue(SceneInstance& instance) {
  instance.animated_cue = true;
  const float t = gameref_now();
  const float c = std::cos(t), s = std::sin(t);
  auto& m = instance.transform;
  for (int row = 0; row < 3; ++row) {
    const float x = m[row], z = m[8 + row];
    m[row] = c * x - s * z;
    m[8 + row] = s * x + c * z;
  }
  m[13] += .5f * std::sin(2.f * t);
  instance.opacity = .65f;
}

// How a kept world list entry follows its node between frames (#642).
enum class WorldRefresh : uint8_t {
  Place,    // matrix, fade and lighting only
  Pose,     // also the character pose of its skinned mesh
  Rebuild,  // rebuilt every frame: a line mesh edited in place, a skin
            // palette, a flags-640 cue
};

// A drawn node's instance; false when it has nothing to draw. `refresh` says
// what may change while the node's inputs stay the same; `bind` receives the
// mesh a Pose entry poses.
bool build_instance(GameRefState* n, const PosedNode& posed, void* root, bool defer_skin,
                    const SceneSun& lighting, SceneInstance& instance, WorldRefresh& refresh,
                    std::shared_ptr<const ScxGeometry>* bind = nullptr) {
  instance = SceneInstance{};
  if (bind) bind->reset();
  refresh = n->line_geometry ? WorldRefresh::Rebuild : WorldRefresh::Place;
  instance.lighting = lighting;
  place_instance(instance, posed);
  if (n->line_geometry && n->line_geometry->indices.empty()) return false;
  instance.geometry = source_geometry(n);
  if (!instance.geometry)
    return false;
  // Pedestrians share the bind mesh. The bone palette is a uniform, so the
  // vertex buffer stays put while the clip advances.
  if (!n->line_geometry && g_resources && n->alias == "pedestrian" &&
      !instance.geometry->skin_weights.empty()) {
    // A deferred palette is filled per view, only for walkers in its frustum.
    if (defer_skin) instance.gpu_skin = true;
    else skin_palette(instance, n->key, n->type_id);
  }
  // A skinned mesh follows its clip: a palette or a CPU pose changes every
  // frame. A deferred walker keeps its bind mesh; its palette is filled per
  // view.
  if (!instance.geometry->skin_weights.empty() && refresh == WorldRefresh::Place) {
    if (!instance.skin.empty()) refresh = WorldRefresh::Rebuild;
    else if (!instance.gpu_skin) refresh = WorldRefresh::Pose;
  }
  if (refresh == WorldRefresh::Pose && bind) *bind = instance.geometry;
  if (!instance.gpu_skin && !n->line_geometry && g_resources) {
    if (auto pose = character_posed(n->key, n->type_id, instance.geometry.get(), *g_resources))
      instance.geometry = std::move(pose);
  }
  uint32_t resource_flags = 0;
  scene_shadow_info(static_cast<uint32_t>(n->type_id), &resource_flags, nullptr);
  if (root == g_world && n->kind == GameRefKind::RenderRef && !n->vehicle_material &&
      (resource_flags & 0x280u) == 0x280u) {
    // Rebuilt every frame, which also follows a change of render owner.
    refresh = WorldRefresh::Rebuild;
    if (!part_render_owner(n->key)) animate_cue(instance);
  }
  instance.cull_backfaces = instance.geometry->ground_polygons;
  instance.key = n->key;
  instance.deformed = n->deformed_geometry && n->deformed_geometry.get() == instance.geometry.get();
  instance.type_id = n->type_id;
  instance.sky = n->key == g_sky;
  instance.color = n->color;
  instance.vehicle_material = n->vehicle_material;
  instance.occupant = seated_occupant(*n);
  instance.light_flags = n->light_flags;
  instance.glass_crack = n->glass_crack;
  instance.glass_seed = n->glass_seed;
  instance.glass_opaque = n->glass_opaque;
  if (n->paint_source || !n->texture_replacements.empty() || !n->texture_file_replacements.empty()) {
    // Match paths without the extension (texture_key); the mesh side is
    // cached per mesh (#268).
    const auto& keys = mesh_texture_keys(instance.geometry);
    const auto& paint = cached_source_key(n->paint_source);
    if (!paint.empty()) {
      for (size_t i = 0; i < keys.size(); ++i) {
        if (keys[i] == paint) {
          instance.paint_slot = static_cast<int>(i);
          break;
        }
      }
    }
    for (const auto& [from, to] : n->texture_replacements) {
      const auto& source = cached_source_key(from);
      if (source.empty()) continue;
      for (size_t i = 0; i < keys.size(); ++i)
        if (source == keys[i])
          instance.texture_replacements.emplace_back(i, cached_texture_path(to));
    }
    for (const auto& [from, path] : n->texture_file_replacements) {
      const auto& source = cached_source_key(from);
      if (source.empty()) continue;
      for (size_t i = 0; i < keys.size(); ++i)
        if (source == keys[i])
          instance.texture_replacements.emplace_back(i, path);
    }
    if (n->paint_texture)
      instance.paint_texture = cached_texture_path(n->paint_texture);
  }
  return true;
}

std::vector<SceneInstance> collect_root(void *root, bool defer_skin) {
  std::vector<SceneInstance> out;
  if (!g_resources || !root)
    return out;
  const auto lighting=scene_instances_light(root);
  // Matrices and fades come with the nodes, built top-down (#638).
  thread_local std::vector<PosedNode> posed;
  posed.clear();
  collect_posed(gameref_get(root), nullptr, 1.f, posed);
  out.reserve(posed.size());  // SceneInstance is large; one allocation (#268)
  // Two field lookups per node: decided once for both loops below (#625).
  thread_local std::vector<uint8_t> osd;
  osd.resize(posed.size());
  for (size_t i = 0; i < posed.size(); ++i) osd[i] = osd_rectangle(posed[i].node) ? 1 : 0;
  preload_missing(posed, osd);
  t_source_keys.clear();
  t_texture_paths.clear();
  for (size_t i = 0; i < posed.size(); ++i) {
    auto* n = posed[i].node;
    if (!node_drawn(n, root, osd[i])) continue;
    SceneInstance instance;
    WorldRefresh refresh{};
    if (build_instance(n, posed[i], root, defer_skin, lighting, instance, refresh))
      out.push_back(std::move(instance));
  }
  return out;
}

// The frame's world list, kept between frames (#642). Each drawn render node
// keeps the inputs its instance was built from. While the node sequence and
// the drawn nodes are unchanged, an unchanged instance only gets this
// frame's matrix, fade and lighting, in place. Otherwise the list is
// relinked: each instance whose node and inputs are unchanged is moved into
// the new list, and only the others are built.
struct WorldEntry {
  GameRefState* node = nullptr;
  int32_t out = -1;  // index in the list; -1 when not drawn or without a mesh
  bool drawn = false;
  WorldRefresh refresh = WorldRefresh::Place;
  std::shared_ptr<const ScxGeometry> bind;  // the mesh a Pose entry poses
  void* key = nullptr;
  GameRefKind kind{};
  const ScxGeometry* geometry = nullptr;
  uint32_t geometry_revision = 0;
  // The mesh came from the cache of its type_id, at this cache generation.
  bool from_mesh = false;
  uint32_t mesh_generation = 0;
  int32_t type_id = 0, deformed_type = 0;
  uint32_t color = 0, paint_source = 0, paint_texture = 0, light_flags = 0;
  bool vehicle_material = false, occupant = false, glass_opaque = false, sky = false;
  std::array<float, 4> glass_crack{};
  float glass_seed = 0;
  std::string alias;
  std::vector<std::pair<uint32_t, uint32_t>> replacements;
  std::vector<std::pair<uint32_t, std::string>> file_replacements;
};
std::vector<WorldEntry> g_world_entries;
std::vector<SceneInstance> g_world_list;
// The entry that owns each g_world_list instance (#664).
std::vector<uint32_t> g_world_owner;
void* g_world_list_root = nullptr;

void record_inputs(WorldEntry& e, const GameRefState& n, const ScxGeometry* source) {
  e.key = n.key;
  e.kind = n.kind;
  e.geometry = source;
  e.geometry_revision = source ? source->revision : 0;
  e.from_mesh = !n.line_geometry && !(n.deformed_geometry && n.deformed_type == n.type_id);
  e.mesh_generation = g_mesh_generation;
  e.type_id = n.type_id;
  e.deformed_type = n.deformed_type;
  e.color = n.color;
  e.paint_source = n.paint_source;
  e.paint_texture = n.paint_texture;
  e.light_flags = n.light_flags;
  e.vehicle_material = n.vehicle_material;
  e.occupant = n.occupant;
  e.glass_opaque = n.glass_opaque;
  e.sky = n.key == g_sky;
  e.glass_crack = n.glass_crack;
  e.glass_seed = n.glass_seed;
  e.alias = n.alias;
  e.replacements = n.texture_replacements;
  e.file_replacements = n.texture_file_replacements;
}

// The instance can be kept: same node, drawn last frame with these inputs.
bool reusable(const WorldEntry& e, const GameRefState& n, const ScxGeometry* source) {
  return e.out >= 0 && e.refresh != WorldRefresh::Rebuild && e.key == n.key && e.kind == n.kind &&
         e.geometry == source && source && e.geometry_revision == source->revision &&
         e.type_id == n.type_id && e.deformed_type == n.deformed_type && e.color == n.color &&
         e.paint_source == n.paint_source && e.paint_texture == n.paint_texture &&
         e.light_flags == n.light_flags && e.vehicle_material == n.vehicle_material &&
         e.occupant == n.occupant && e.glass_opaque == n.glass_opaque &&
         e.sky == (n.key == g_sky) && e.glass_crack == n.glass_crack &&
         e.glass_seed == n.glass_seed && e.alias == n.alias &&
         e.replacements == n.texture_replacements &&
         e.file_replacements == n.texture_file_replacements;
}

// source_geometry without the cache lookups when the entry's mesh is known
// to be current; `holder` keeps a looked-up mesh alive.
const ScxGeometry* current_source(const WorldEntry* e, const GameRefState* n,
                                  std::shared_ptr<const ScxGeometry>& holder) {
  if (n->line_geometry) return n->line_geometry.get();
  if (n->deformed_geometry && n->deformed_type == n->type_id) return n->deformed_geometry.get();
  if (e && e->out >= 0 && e->from_mesh && e->mesh_generation == g_mesh_generation &&
      e->type_id == n->type_id)
    return e->geometry;
  holder = source_geometry(n);
  return holder.get();
}

void refresh_instance(SceneInstance& instance, const WorldEntry& e, const PosedNode& posed,
                      const SceneSun& lighting) {
  instance.lighting = lighting;
  place_instance(instance, posed);
  if (e.refresh == WorldRefresh::Pose) {
    auto pose = character_posed(e.key, e.type_id, e.bind.get(), *g_resources);
    instance.geometry = pose ? std::move(pose) : e.bind;
  }
}

void update_world_list(void* root) {
  using K = dbg::Kind;
  static auto& t_relinks = dbg::stat("Render/World list/Relinks", K::Count, "relinks",
                                     "The node sequence or the drawn nodes changed (#642)");
  static auto& t_built = dbg::stat("Render/World list/Entries built", K::Count, "entries",
                                     "Nodes whose render inputs changed, skinned meshes, cues");
  static auto& t_kept = dbg::stat("Render/World list/Entries kept", K::Count, "entries");
  static auto& t_collect = dbg::stat("Render/World list/Collect posed", K::Time, {},
                                     "Walk of the world tree with each node's matrix");
  static auto& t_scan = dbg::stat("Render/World list/Drawn scan", K::Time, {},
                                  "OSD and lamp tests, sequence check");
  static auto& t_in_place = dbg::stat("Render/World list/In place", K::Time, {},
                                      "Entries kept or rebuilt in place");
  static auto& t_relink = dbg::stat("Render/World list/Relink", K::Time, {},
                                    "List rebuilt from last frame's entries by node");
  if (!g_resources || !root) {
    g_world_list.clear();
    g_world_entries.clear();
    g_world_owner.clear();
    g_world_list_root = nullptr;
    return;
  }
  const auto lighting = scene_instances_light(root);
  thread_local std::vector<PosedNode> posed;
  posed.clear();
  {
    dbg::Timer timer(t_collect);
    collect_posed(gameref_get(root), nullptr, 1.f, posed);
  }
  std::optional<dbg::Timer> phase(std::in_place, t_scan);
  thread_local std::vector<uint8_t> osd, drawn;
  osd.resize(posed.size());
  drawn.resize(posed.size());
  bool same = root == g_world_list_root && posed.size() == g_world_entries.size();
  for (size_t i = 0; i < posed.size(); ++i) {
    auto* n = posed[i].node;
    osd[i] = osd_rectangle(n) ? 1 : 0;
    drawn[i] = node_drawn(n, root, osd[i]) ? 1 : 0;
    if (same && g_world_entries[i].node != n) same = false;
  }
  t_source_keys.clear();
  t_texture_paths.clear();
  size_t built = 0, kept = 0;
  phase.emplace(t_in_place);
  if (same) {
    // In place, while the node sequence is unchanged. A lamp switching on or
    // off (every brake light of the traffic, #664) adds or removes one
    // instance instead of relinking the list: the list's order is not the
    // node order then, and no consumer needs it to be.
    for (size_t i = 0; i < posed.size() && same; ++i) {
      auto& e = g_world_entries[i];
      if (e.drawn != (drawn[i] != 0)) {
        e.drawn = drawn[i] != 0;
        if (!e.drawn && e.out >= 0) {
          const auto last = g_world_list.size() - 1;
          if (size_t(e.out) != last) {
            g_world_list[size_t(e.out)] = std::move(g_world_list[last]);
            g_world_owner[size_t(e.out)] = g_world_owner[last];
            g_world_entries[g_world_owner[last]].out = e.out;
          }
          g_world_list.pop_back();
          g_world_owner.pop_back();
        }
        e.out = -1;
      }
      if (!e.drawn) continue;
      auto* n = posed[i].node;
      std::shared_ptr<const ScxGeometry> holder;
      const auto* source = current_source(&e, n, holder);
      if (e.out < 0) {
        SceneInstance instance;
        if (build_instance(n, posed[i], root, true, lighting, instance, e.refresh, &e.bind)) {
          record_inputs(e, *n, source);
          e.out = static_cast<int32_t>(g_world_list.size());
          g_world_list.push_back(std::move(instance));
          g_world_owner.push_back(static_cast<uint32_t>(i));
          ++built;
        }
        continue;
      }
      auto& instance = g_world_list[size_t(e.out)];
      if (reusable(e, *n, source)) {
        refresh_instance(instance, e, posed[i], lighting);
        ++kept;
        continue;
      }
      if (!build_instance(n, posed[i], root, true, lighting, instance, e.refresh, &e.bind)) {
        same = false;
        break;
      }
      record_inputs(e, *n, source);
      ++built;
    }
    if (same) {
      t_built.add(double(built));
      t_kept.add(double(kept));
      return;
    }
    built = kept = 0;
  }
  phase.emplace(t_relink);
  t_relinks.add(1);
  preload_missing(posed, osd);
  // Last frame's entries by node; a node keeps its instance when its inputs
  // are unchanged.
  thread_local std::vector<WorldEntry> old_entries;
  thread_local std::vector<SceneInstance> old_list;
  old_entries.swap(g_world_entries);
  old_list.swap(g_world_list);
  thread_local std::unordered_map<const GameRefState*, size_t> old_index;
  old_index.clear();
  if (root == g_world_list_root)
    for (size_t i = 0; i < old_entries.size(); ++i)
      if (old_entries[i].out >= 0) old_index.emplace(old_entries[i].node, i);
  g_world_list.clear();
  g_world_list.reserve(posed.size());
  g_world_owner.clear();
  g_world_entries.clear();
  g_world_entries.resize(posed.size());
  for (size_t i = 0; i < posed.size(); ++i) {
    auto& e = g_world_entries[i];
    auto* n = posed[i].node;
    e.node = n;
    e.drawn = drawn[i] != 0;
    if (!e.drawn) continue;
    WorldEntry* previous = nullptr;
    if (i < old_entries.size() && old_entries[i].node == n && old_entries[i].out >= 0)
      previous = &old_entries[i];
    else if (const auto found = old_index.find(n); found != old_index.end())
      previous = &old_entries[found->second];
    std::shared_ptr<const ScxGeometry> holder;
    const auto* source = current_source(previous, n, holder);
    if (previous && reusable(*previous, *n, source)) {
      const auto from = size_t(previous->out);
      e = std::move(*previous);
      previous->out = -1;  // a node listed twice keeps one instance
      e.out = static_cast<int32_t>(g_world_list.size());
      e.drawn = true;
      g_world_list.push_back(std::move(old_list[from]));
      g_world_owner.push_back(static_cast<uint32_t>(i));
      refresh_instance(g_world_list.back(), e, posed[i], lighting);
      ++kept;
      continue;
    }
    SceneInstance instance;
    if (!build_instance(n, posed[i], root, true, lighting, instance, e.refresh, &e.bind)) continue;
    record_inputs(e, *n, source);
    e.out = static_cast<int32_t>(g_world_list.size());
    g_world_list.push_back(std::move(instance));
    g_world_owner.push_back(static_cast<uint32_t>(i));
    ++built;
  }
  g_world_list_root = root;
  old_entries.clear();
  old_list.clear();
  t_built.add(double(built));
  t_kept.add(double(kept));
}
}  // namespace

std::vector<SceneInstance> scene_instances_collect_root(void *root) {
  return collect_root(root, false);
}

namespace {
// The instance a pick tests (#668): build_instance's nodes and meshes (a
// walker's bind mesh when its palette builds, else the CPU pose a character
// gets), without the lighting, matrices and textures only drawing needs.
bool pick_instance(GameRefState* n, SceneInstance& instance) {
  instance = SceneInstance{};
  if (n->line_geometry && n->line_geometry->indices.empty()) return false;
  instance.geometry = source_geometry(n);
  if (!instance.geometry) return false;
  // A walker whose palette builds keeps its bind mesh; the palette itself
  // (about 5 us a walker, a thousand walker meshes in a busy career) is
  // not needed.
  if (!n->line_geometry && g_resources && n->alias == "pedestrian" &&
      !instance.geometry->skin_weights.empty())
    instance.gpu_skin = character_skin_palette_ready(
        character_skin_prepare(n->key, n->type_id, *g_resources), kSkinBones);
  if (!instance.gpu_skin && !n->line_geometry && g_resources) {
    if (auto pose = character_posed(n->key, n->type_id, instance.geometry.get(), *g_resources))
      instance.geometry = std::move(pose);
  }
  instance.key = n->key;
  instance.deformed = n->deformed_geometry && n->deformed_geometry.get() == instance.geometry.get();
  instance.type_id = n->type_id;
  instance.sky = n->key == g_sky;
  instance.vehicle_material = n->vehicle_material;
  instance.occupant = seated_occupant(*n);
  return true;
}

// Lamp posts, signs and trees do not hide a car: only meshes 6 m across
// or more (buildings, walls, the ground) occlude.
bool large_occluder(const ScxGeometry& geometry) {
  const auto& info = geometry.info;
  const float scale = geometry.position_scale;
  const float dx = (info.bbox_max[0] - info.bbox_min[0]) * scale;
  const float dy = (info.bbox_max[1] - info.bbox_min[1]) * scale;
  const float dz = (info.bbox_max[2] - info.bbox_min[2]) * scale;
  return std::sqrt(dx * dx + dy * dy + dz * dz) >= 6.f;
}

enum class PickSet { All, TrafficOccluders };

std::vector<SceneInstance> collect_pick_root(void* root, PickSet set) {
  std::vector<SceneInstance> out;
  if (!g_resources || !root)
    return out;
  // pick_surface_in reads script matrices at ray time. Visit the same
  // nodes in the same order as collect_posed, without building draw poses.
  thread_local std::vector<GameRefState*> nodes;
  nodes.clear();
  collect_render_nodes(gameref_get(root), nodes);
  if (set == PickSet::TrafficOccluders) {
    // Filter after traversal: a child may occlude even if its parent cannot.
    std::erase_if(nodes, [](const GameRefState* n) {
      return n->vehicle_material || seated_occupant(*n) || n->key == g_sky;
    });
  }
  out.reserve(nodes.size());
  thread_local std::vector<uint8_t> osd;
  osd.resize(nodes.size());
  for (size_t i = 0; i < nodes.size(); ++i) osd[i] = osd_rectangle(nodes[i]) ? 1 : 0;
  preload_missing(osd, [&](size_t i) { return nodes[i]; });
  for (size_t i = 0; i < nodes.size(); ++i) {
    auto* n = nodes[i];
    if (!node_drawn(n, root, osd[i])) continue;
    SceneInstance instance;
    if (!pick_instance(n, instance)) continue;
    if (set == PickSet::TrafficOccluders && (instance.gpu_skin || !large_occluder(*instance.geometry)))
      continue;
    out.push_back(std::move(instance));
  }
  return out;
}
}  // namespace
void* scene_instances_world() { return t_bound_world ? bound_world_root() : g_world; }

namespace {
bool g_frame_cache = false;
bool g_frame_world_valid = false;
void* g_frame_world_root = nullptr;
// Palettes (or CPU poses) already built this frame, shared by every view.
struct FrameCharacter {
  std::vector<float> skin;
  std::shared_ptr<const ScxGeometry> geometry;
  bool gpu_skin = false;
  bool pending = false;  // reserved by a palette batch, not built yet (#268)
};
std::unordered_map<void*, FrameCharacter> g_frame_characters;

// Outside a frame scope the caller's `local` receives a fresh collection.
const std::vector<SceneInstance>& world_instances(std::vector<SceneInstance>& local) {
  if (t_bound_world) return bound_world_list();
  if (!g_frame_cache) {
    local = scene_instances_collect_root(g_world);
    return local;
  }
  if (!g_frame_world_valid || g_frame_world_root != g_world) {
    perf::Scope scope(perf::Zone::WorldList);
    update_world_list(g_world);
    g_frame_world_root = g_world;
    g_frame_world_valid = true;
    g_world_frame_valid = false;
  }
  return g_world_list;
}
// A walker's bind mesh with a metre of slack for the swinging limbs.
bool character_in_view(const SceneInstance& instance, const SceneFrustum& frustum) {
  const auto& info = instance.geometry->info;
  const float scale = instance.geometry->position_scale > 0.f
      ? instance.geometry->position_scale : 0.01f;
  float local[3], half[3];
  for (int axis = 0; axis < 3; ++axis) {
    local[axis] = (info.bbox_min[axis] + info.bbox_max[axis]) * .5f * scale;
    half[axis] = (info.bbox_max[axis] - info.bbox_min[axis]) * .5f * scale;
  }
  local[2] = -local[2];
  const auto& m = instance.transform;
  float centre[3];
  for (int axis = 0; axis < 3; ++axis)
    centre[axis] = m[axis] * local[0] + m[4 + axis] * local[1] + m[8 + axis] * local[2] +
                   m[12 + axis];
  const float radius = std::hypot(half[0], half[1], half[2]) + 1.f;
  for (const auto& plane : frustum)
    if (plane[0] * centre[0] + plane[1] * centre[1] + plane[2] * centre[2] + plane[3] < -radius)
      return false;
  return true;
}

void complete_skin(SceneInstance& instance) {
  auto [found, fresh] = g_frame_characters.try_emplace(instance.key);
  auto& cached = found->second;
  if (fresh) {
    if (!skin_palette(instance, instance.key, instance.type_id))
      if (auto posed = character_posed(instance.key, instance.type_id,
                                       instance.geometry.get(), *g_resources))
        instance.geometry = std::move(posed);
    cached = {instance.skin, instance.geometry, instance.gpu_skin};
    return;
  }
  instance.skin = cached.skin;
  instance.geometry = cached.geometry;
  instance.gpu_skin = cached.gpu_skin;
}
}  // namespace

void scene_instances_frame_cache(bool enabled) {
  g_frame_cache = enabled;
  g_frame_world_valid = false;
  g_world_frame_valid = false;
  g_frame_characters.clear();
  if (!enabled) g_frame_world_root = nullptr;
}

void scene_instances_prepare_secondary_pose(SceneInstance& instance) {
  if (t_bound_world || !g_resources || !g_frame_cache || !instance.geometry ||
      !instance.gpu_skin || !instance.skin.empty()) return;
  instance.secondary_only = true;
  complete_skin(instance);
}

void scene_instances_set_size_filter(SceneSizeFilter test, void* user) {
  g_size_filter = test;
  g_size_filter_user = user;
}

void scene_instances_set_lod_view(const ScenePropLodView& view) {
  g_lod_view = view;
  if (view.update) ++g_lod_epoch;
}

int scene_prop_lod_level(int current, float size, const std::vector<float>& thresholds,
                         float hysteresis) {
  const int count = static_cast<int>(thresholds.size());
  if (!std::isfinite(size)) return count;
  if (current < 0 || current > count) {
    int level = 0;
    while (level < count && size >= thresholds[static_cast<size_t>(level)]) ++level;
    return level;
  }
  const float h = std::max(hysteresis, 1.f);
  int level = current;
  while (level < count && size >= thresholds[static_cast<size_t>(level)] * h) ++level;
  while (level > 0 && size < thresholds[static_cast<size_t>(level - 1)] / h) --level;
  return level;
}

size_t scene_instances_lod_placements() {
  size_t count = 0;
  for (const auto& [id, map] : g_ground_props) count += map.lods.size();
  return count;
}

namespace {
std::shared_ptr<const ScxGeometry> signal_lens(int state) {
  static std::array<std::shared_ptr<const ScxGeometry>, 3> lenses;
  if (state < 0 || state > 2)
    return {};
  if (lenses[state])
    return lenses[state];
  auto geo = std::make_shared<ScxGeometry>();
  geo->info.ok = true;
  geo->info.version = 4;
  geo->position_scale = 1;
  float y = state == 0 ? .32f : state == 1 ? -.005f : -.335f;
  geo->positions = {1, y, .17f};
  geo->normals = {0, 0, 1};
  geo->uvs = {.5f, .5f};
  for (int i = 0; i <= 16; ++i) {
    float a = 6.2831853f * i / 16;
    geo->positions.insert(geo->positions.end(), {1 + .11f * std::cos(a),
                                                 y + .11f * std::sin(a), .17f});
    geo->normals.insert(geo->normals.end(), {0, 0, 1});
    geo->uvs.insert(geo->uvs.end(),
                    {.5f + .5f * std::cos(a), .5f + .5f * std::sin(a)});
    if (i)
      geo->indices.insert(geo->indices.end(),
                          {0u, uint32_t(i), uint32_t(i + 1)});
  }
  ScxGroup group;
  group.index_count = uint32_t(geo->indices.size());
  group.diffuse[0] = group.diffuse[1] = group.diffuse[2] = 0;
  group.emission_color[0] = state == 0 ? 1 : state == 1 ? 1 : .05f;
  group.emission_color[1] = state == 0 ? .01f : state == 1 ? .65f : 1;
  group.emission_color[2] = state == 2 ? .03f : 0;
  geo->groups.push_back(group);
  geo->info.bbox_min[0] = .89f;
  geo->info.bbox_max[0] = 1.11f;
  geo->info.bbox_min[1] = y - .11f;
  geo->info.bbox_max[1] = y + .11f;
  geo->info.bbox_min[2] = geo->info.bbox_max[2] = .17f;
  return lenses[state] = geo;
}
std::shared_ptr<const ScxGeometry> signal_geometry(GroundPropMap &map) {
  const auto stamp = race_signal_revision();
  if (map.signal_stamp == stamp && map.signal_geometry)
    return map.signal_geometry;
  // Group the heads first, so we can write each lens directly into the
  // new mesh. The previous mesh may still belong to a frozen frame.
  std::array<std::vector<const GroundProp*>, 3> colors;
  size_t lit = 0;
  for (const auto* prop : map.signals) {
    const int state = race_signal_at(prop->signal_position);
    if (state < 0 || state > 2) continue;
    colors[state].push_back(prop);
    ++lit;
  }
  auto merged = std::make_shared<ScxGeometry>();
  merged->info.ok = true;
  merged->info.version = 4;
  merged->position_scale = 1;
  if (lit) {
    const auto lens = signal_lens(0);
    merged->positions.reserve(lit * lens->positions.size());
    merged->normals.reserve(lit * lens->normals.size());
    merged->uvs.reserve(lit * lens->uvs.size());
    merged->indices.reserve(lit * lens->indices.size());
  }
  for (int state = 0; state < 3; ++state) {
    const auto &color = colors[state];
    if (color.empty())
      continue;
    auto lens = signal_lens(state);
    ScxGroup group = lens->groups.front();
    group.name = "traffic signal";
    group.index_start = uint32_t(merged->indices.size());
    group.index_count = uint32_t(color.size() * lens->indices.size());
    for (const auto* prop : color) {
      const auto &pose = prop->pose;
      const uint32_t offset = uint32_t(merged->positions.size() / 3);
      for (size_t i = 0; i < lens->positions.size(); i += 3) {
        const auto point = transform_point(pose, {lens->positions[i],
                                                  lens->positions[i + 1],
                                                  lens->positions[i + 2]});
        merged->positions.insert(merged->positions.end(), point.begin(), point.end());
        merged->normals.insert(merged->normals.end(), {pose[8], pose[9], pose[10]});
      }
      merged->uvs.insert(merged->uvs.end(), lens->uvs.begin(), lens->uvs.end());
      for (auto index : lens->indices)
        merged->indices.push_back(offset + index);
    }
    merged->groups.push_back(group);
  }
  for (size_t i = 0; i < merged->positions.size(); i += 3)
    for (int axis = 0; axis < 3; ++axis) {
      float value = merged->positions[i + axis];
      if (i == 0)
        merged->info.bbox_min[axis] = merged->info.bbox_max[axis] = value;
      else {
        merged->info.bbox_min[axis] =
            std::min(merged->info.bbox_min[axis], value);
        merged->info.bbox_max[axis] =
            std::max(merged->info.bbox_max[axis], value);
      }
    }
  map.signal_stamp = stamp;
  return map.signal_geometry = merged;
}
bool night_props_visible() { return scene_sun_is_night(); }

// Brings the map's world cache to `shell` (#260). Ground shells do not move,
// so this runs once per shell instead of a matrix product per placement and
// frame.
std::shared_ptr<const ShellPlacements> shell_placements(GroundPropMap& map, const PartMatrix& shell) {
  if (map.placements && map.placements->shell == shell) return map.placements;
  auto placed = std::make_shared<ShellPlacements>();
  placed->shell = shell;
  placed->cells.resize(map.cells.size());
  placed->props.resize(map.prop_count);
  for (const auto& [key, cell] : map.cells) {
    placed->cells[cell.world_slot] = {transform_point(shell, cell.center), cell.radius};
    for (const auto& prop : cell.props) {
      auto& world = placed->props[prop.world_slot];
      world.center = transform_point(shell, prop.center);
      world.render_matrix = part_matrix_multiply(shell, prop.pose);
      world.color = prop.color;
      for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
          if ((col == 2) != (row == 2)) world.render_matrix[col * 4 + row] *= -1.f;
    }
  }
  map.placements = std::move(placed);
  return map.placements;
}

// Frustum test of a script-space sphere (planes are render space).
bool sphere_visible(const SceneFrustum* frustum, const std::array<float, 3>& world, float radius) {
  if (!frustum) return true;
  for (const auto& plane : *frustum)
    if (plane[0] * world[0] + plane[1] * world[1] - plane[2] * world[2] + plane[3] < -radius)
      return false;
  return true;
}

// Use the hysteresis band as a continuous transition in the main colour
// view. Neighbouring bands can meet but must never overlap. Quantise the
// cut to 1/256 so both members encode exactly the same threshold even if
// they use different materials or one goes through the single mesh path.
float lod_transition(const PlacementLod& lod, int boundary, float size) {
  if (boundary < 0 || boundary >= int(lod.sizes.size())) return 0;
  const float t = lod.sizes[boundary];
  if (!(t > 0 && std::isfinite(t))) return 0;
  float lo = t / 1.1f, hi = t * 1.1f;
  if (boundary > 0) lo = std::max(lo, .5f * (t + lod.sizes[boundary - 1]));
  if (boundary + 1 < int(lod.sizes.size())) hi = std::min(hi, .5f * (t + lod.sizes[boundary + 1]));
  if (!(size > lo && size < hi && lo < t && t < hi)) return 0;
  const float weight = .5f + .5f * (size - t) / (size < t ? t - lo : hi - t);
  return std::clamp(std::round(weight * 256.f), 1.f, 255.f) / 256.f;
}

// Whether `prop` draws at its placement's current LOD (#252).
// The batch loop calls this from several jobs at once (#266). A placement's
// level and epoch are read and written through atomic_ref: two jobs may meet
// the same placement (both chain members), and scene_prop_lod_level is
// idempotent (the level it returns maps to itself for the same size), so a
// job that reads a level another job has just stored still gets the same
// answer, and the frame's choices match a serial loop's.
bool prop_lod_visible(GroundPropMap& map, const GroundProp& prop, const PartMatrix& shell,
                      const ScenePropLodView& view, float& cut) {
  cut = 0;
  if (prop.lod_min < 0 || prop.lod_index < 0 ||
      static_cast<size_t>(prop.lod_index) >= map.lods.size())
    return true;
  auto& entry = map.lods[static_cast<size_t>(prop.lod_index)];
  int level = static_cast<int>(entry.sizes.size());
  if (view.valid && !view.force_highest) {
    AtomicRef<int> stored_level(entry.level);
    AtomicRef<float> stored_size(entry.size);
    float size;
    AtomicRef<uint64_t> stored_epoch(entry.epoch);
    const uint64_t epoch = stored_epoch.load(std::memory_order_acquire);
    const int previous = stored_level.load(std::memory_order_relaxed);
    if (previous >= 0 && (!view.update || epoch == g_lod_epoch)) {
      // Chosen this frame (the other chain member, the other collection
      // path) or a non-updating pass reusing the main view's choice.
      level = previous;
      size = stored_size.load(std::memory_order_relaxed);
    } else {
      const auto world = transform_point(shell, entry.center);
      const float dx = world[0] - view.eye[0], dy = world[1] - view.eye[1],
                  dz = world[2] - view.eye[2];
      const float distance = std::sqrt(dx * dx + dy * dy + dz * dz) *
                             std::clamp(view.bias, .1f, 10.f);
      size = entry.radius / std::max(distance, .01f);
      level = scene_prop_lod_level(previous, size, entry.sizes);
      if (view.update) {
        stored_level.store(level, std::memory_order_relaxed);
        stored_size.store(size, std::memory_order_relaxed);
        stored_epoch.store(g_lod_epoch, std::memory_order_release);
      }
    }
    if (view.crossfade) {
      // A range shared between levels remains intact at the internal
      // boundaries, e.g. the stock low mesh spans levels 0 and 1.
      cut = lod_transition(entry, prop.lod_min - 1, size);
      if (!cut) cut = -lod_transition(entry, prop.lod_max, size);
      if (cut) return true;
      // At a shared edge of two tightly spaced bands the old hysteretic
      // level can lag by one. Only the middle mesh covers that exact edge.
      level = scene_prop_lod_level(-1, size, entry.sizes);
    }
  }
  return level >= prop.lod_min && level <= prop.lod_max;
}
}

namespace {
// The ground prop shells of this frame's world (#676, step 2a). Their script
// matrix, the traffic signal glow and the night flag are read from the game
// once, in the collection; the queries the passes run later in the
// submission read only this and the world list.
struct WorldShell {
  GroundPropMap* map = nullptr;
  std::shared_ptr<const ShellPlacements> placements;
  PartMatrix shell{};
  uint64_t prop_revision = 0;
  SceneSun lighting{};
  std::shared_ptr<const ScxGeometry> glow;
};
struct WorldFrame {
  bool night = false;
  std::vector<WorldShell> shells;
};
WorldFrame g_world_frame;
}  // namespace

// A frame's world for the submission (#676, step 2b): copies of the world
// list and its shells, and the prop LOD view the passes reuse.
struct SceneWorldSnapshot {
  std::vector<SceneInstance> list;
  WorldFrame frame;
  ScenePropLodView lod;
  void* world = nullptr;  // scene_instances_world() for the bound thread
  // Walker palettes built this frame by the collection, read-only on the
  // bound thread (#676): a walker missing here keeps an empty palette.
  std::unordered_map<void*, FrameCharacter> characters;
};

namespace {
const std::vector<SceneInstance>& bound_world_list() { return t_bound_world->list; }
void* bound_world_root() { return t_bound_world->world; }
const ScenePropLodView& active_lod_view() { return t_bound_world ? t_bound_world->lod : g_lod_view; }

void build_world_frame(const std::vector<SceneInstance>& bases, WorldFrame& frame) {
  frame.night = night_props_visible();
  frame.shells.clear();
  if (g_ground_props.empty()) return;
  for (const auto& base : bases) {
    const auto found = g_ground_props.find(static_cast<uint32_t>(base.type_id));
    if (found == g_ground_props.end()) continue;
    WorldShell entry;
    if (!scene_instances_script_matrix(base.key, entry.shell.data())) continue;
    entry.placements = shell_placements(found->second, entry.shell);
    entry.prop_revision = found->second.prop_revision;
    entry.map = &found->second;
    entry.lighting = base.lighting;
    entry.glow = signal_geometry(found->second);
    frame.shells.push_back(std::move(entry));
  }
}

// Inside a frame scope, the frame's shells, built once from the world list
// (`bases` starts with it). Outside, a fresh build into `local`.
const WorldFrame& world_frame(const std::vector<SceneInstance>& bases, WorldFrame& local) {
  if (t_bound_world) return t_bound_world->frame;
  if (!g_frame_cache) {
    build_world_frame(bases, local);
    return local;
  }
  if (!g_world_frame_valid) {
    build_world_frame(bases, g_world_frame);
    g_world_frame_valid = true;
  }
  return g_world_frame;
}

std::shared_ptr<const SceneWorldSnapshot> freeze_world(bool passes_only) {
  if (!g_frame_cache || t_bound_world) return nullptr;
  static auto& t_freeze = dbg::stat("CPU/Main thread/Render flush/World snapshot", dbg::Kind::Time, {},
                                    "Copying the world list and prop shells for the submission (#676)");
  dbg::Timer timer(t_freeze);
  std::vector<SceneInstance> local;
  WorldFrame unused;
  const auto& list = world_instances(local);
  const auto& frame = world_frame(list, unused);
  auto snapshot = std::make_shared<SceneWorldSnapshot>();
  if (passes_only) {
    // Both static_caster and reflection_capture_visible reject vehicles.
    // Keep the sky for the probe's sky decision. Shells above use every
    // base, and a vehicle's unmarked children may still cast shadows.
    snapshot->list.reserve(list.size());
    for (const auto& instance : list)
      if (!instance.vehicle_material || instance.sky) snapshot->list.push_back(instance);
  } else {
    snapshot->list = list;
  }
  snapshot->frame = frame;
  snapshot->lod = g_lod_view;
  snapshot->lod.update = false;  // the passes reuse the main view's choices
  snapshot->world = g_world;
  // The palettes the game thread built for this frame, including secondary
  // views: the submission's collections copy
  // them and build none (the host thread clears the frame's map when the
  // collection ends, while the submission runs).
  snapshot->characters.reserve(g_frame_characters.size());
  for (const auto& [key, character] : g_frame_characters)
    if (!character.pending) snapshot->characters.emplace(key, character);
  return snapshot;
}
}  // namespace

std::shared_ptr<const SceneWorldSnapshot> scene_instances_freeze_world() {
  return freeze_world(false);
}

std::shared_ptr<const SceneWorldSnapshot> scene_instances_freeze_passes() {
  return freeze_world(true);
}

void scene_instances_bind_world(const SceneWorldSnapshot* world) { t_bound_world = world; }

bool scene_instances_vehicle_subtree(void* key) {
  if (part_render_owner(key)) return true;
  for (int depth = 0; key && depth < 32; ++depth) {
    const auto* node = gameref_get(key);
    if (!node) break;
    if (node->vehicle_material) return true;
    key = node->parent;
  }
  return false;
}
void scene_instances_set_submission_join(void (*join)()) { g_submission_join = join; }

bool scene_instances_has_ground_props() {
  const auto* world = gameref_get(g_world);
  if (!world || g_ground_props.empty()) return false;
  for (auto* child : world->children)
    if (const auto* shell = gameref_get(child);
        shell && g_ground_props.contains(static_cast<uint32_t>(shell->type_id)))
      return true;
  return false;
}

void scene_instances_note_ground_shell(uint32_t render_id) {
  if (std::find(g_spawned_maps.begin(), g_spawned_maps.end(), render_id) == g_spawned_maps.end())
    g_spawned_maps.push_back(render_id);
}

void scene_instances_spawned_map_resources(std::vector<std::shared_ptr<const ScxGeometry>>& out) {
  out.clear();
  for (const auto id : g_spawned_maps) {
    // The shell's POLY terrain and facades are separate from the placed
    // prop list. They are already decoded when the shell is announced.
    // Include maps without any props, and never load an unrelated mesh
    // for a shell whose override was retired during the transition.
    std::shared_lock lock(g_mesh_mutex);
    if (const auto shell = g_overrides.find(id); shell != g_overrides.end() &&
        shell->second && shell->second->ground_polygons)
      out.push_back(shell->second);
  }
  for (const auto id : g_spawned_maps)
    if (const auto found = g_ground_props.find(id); found != g_ground_props.end())
      for (const auto resource : found->second.resources)
        if (auto mesh = geometry(resource)) out.push_back(std::move(mesh));
}

void scene_instances_spawned_actor_resources(std::vector<std::shared_ptr<const ScxGeometry>>& out,
                                           std::vector<std::string>& preview_files) {
  out.clear();
  preview_files.clear();
  if (!g_resources || g_spawned_maps.empty()) return;
  // A section can still have the outgoing world's camera. Find the
  // incoming roots from their actual shell parents on this frame.
  std::unordered_set<void*> roots;
  std::vector<GameRefState*> nodes;
  for (const auto* shell : gameref_render_nodes()) {
    if (!shell->parent || std::find(g_spawned_maps.begin(), g_spawned_maps.end(),
                                    uint32_t(shell->type_id)) == g_spawned_maps.end())
      continue;
    if (roots.insert(shell->parent).second)
      collect_render_nodes(gameref_get(shell->parent), nodes);
  }
  std::vector<uint32_t> ids;
  for (const auto* node : nodes) {
    if (node->light_flags || node->line_geometry || node->sky_render || node->osd_rect ||
        node->deformed_geometry || node->occupant || node->alias == "driver")
      continue;
    ids.push_back(uint32_t(node->type_id));
  }
  part_preload_pedestrians(ids);
  std::sort(ids.begin(), ids.end());
  ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
  preload_meshes(ids);
  for (const auto id : ids)
    if (auto mesh = geometry(id); mesh && !mesh->ground_polygons)
      out.push_back(std::move(mesh));

  // A preview may use one mesh for many tiles, each with a different
  // resource substitution. File overrides and live paint can still
  // change, so leave them to the normal draw path.
  nodes.clear();
  for (const auto* camera : gameref_active_cameras()) {
    const auto* vp = gameref_get(camera->viewport);
    if (!vp || vp->vp_w <= 0 || vp->vp_h <= 0 || !camera->parent ||
        camera->parent == g_world || !roots.insert(camera->parent).second)
      continue;
    collect_render_nodes(gameref_get(camera->parent), nodes);
  }
  for (const auto* node : nodes) {
    if (node->light_flags || node->osd_rect) continue;
    for (const auto& [from, to] : node->texture_replacements) {
      if (!from || !to || paint_texture_exists(to) || gameref_find_live(int32_t(to))) continue;
      auto path = scene_instances_texture(to);
      if (!path.empty()) preview_files.push_back(std::move(path));
    }
  }
  std::sort(preview_files.begin(), preview_files.end());
  preview_files.erase(std::unique(preview_files.begin(), preview_files.end()), preview_files.end());
}

void scene_instances_spawned_map_ids(std::vector<uint32_t>& out) {
  out.clear();
  for (const auto id : g_spawned_maps)
    if (g_ground_props.contains(id)) out.push_back(id);
  std::sort(out.begin(), out.end());
}

bool scene_instances_forget_shown_maps() {
  if (const auto* world = gameref_get(g_world))
    for (auto* child : world->children)
      if (const auto* shell = gameref_get(child))
        std::erase(g_spawned_maps, static_cast<uint32_t>(shell->type_id));
  return g_spawned_maps.empty();
}

void scene_instances_forget_spawned_maps() { g_spawned_maps.clear(); }

// Fewer visible cells than this keep the batch loop on the host thread (#266).
constexpr size_t kParallelCellMin = 16;
constexpr size_t kParallelThreadMin = 4;
// Fewer new walker palettes than this are built on the host thread (#268).
constexpr size_t kParallelSkinMin = 8;
// Placements below which collect_batches merges on the calling thread (#359).
constexpr size_t kParallelMergeMin = 8192;

namespace {
bool static_caster(const SceneInstance& instance) {
  return instance.geometry && !instance.sky && !instance.vehicle_material && !instance.occupant &&
         !instance.gpu_skin && !instance.light_flags && !instance.emissive_overlay;
}

std::vector<SceneInstance> collect_scene(const SceneFrustum* frustum,
                                         std::vector<std::shared_ptr<const ScxGeometry>>* resident_props,
                                         bool complete_character_palettes,
                                         std::vector<SceneBatch>* night_batches, bool casters_only,
                                         bool props_only = false) {
  std::vector<SceneInstance> out;
  // Night layout (#264): entries keep their instance vectors' capacity.
  size_t night_total = 0;
  if (night_batches)
    for (auto& batch : *night_batches) batch.instances.clear();
  // Copying the frame's world list measured at ~0 in the harness (#260):
  // taking it instead would make later collections (reflections, shadows)
  // rebuild it, so it is copied.
  // The ground props below hang from world instances that the caster filter
  // may drop: they are read from `bases`, the unfiltered list.
  std::vector<SceneInstance> local;
  const std::vector<SceneInstance>* bases = &out;
  if (props_only) {
    bases = &world_instances(local);
  } else if (casters_only) {
    const auto& world = world_instances(local);
    bases = &world;
    perf::Scope scope(perf::Zone::WorldCopy);
    size_t kept = 0;
    for (const auto& instance : world) kept += static_caster(instance) ? 1 : 0;
    out.reserve(kept);
    for (const auto& instance : world)
      if (static_caster(instance)) out.push_back(instance);
  } else if (const auto& world = world_instances(out); &world != &out) {
    perf::Scope scope(perf::Zone::WorldCopy);
    out = world;
  }
  // Walkers outside this view keep an empty palette; the renderer skips them.
  if (complete_character_palettes && t_bound_world) {
    // The submission (#676): the frame's palettes from the snapshot. It
    // builds none, so it reads no walker pose and leaves the host thread's
    // g_frame_characters alone.
    for (auto& instance : out) {
      if (!instance.gpu_skin || !instance.skin.empty() ||
          (frustum && !character_in_view(instance, *frustum)))
        continue;
      const auto found = t_bound_world->characters.find(instance.key);
      if (found == t_bound_world->characters.end()) continue;
      instance.skin = found->second.skin;
      instance.geometry = found->second.geometry;
      instance.gpu_skin = found->second.gpu_skin;
    }
  } else if (complete_character_palettes) {
    perf::Scope skin_scope(perf::Zone::CollectSkins);
    // Palettes new this frame are built on the job pool (#268): the host
    // thread finds or loads each character first, every job then rebuilds a
    // different character into its own instance, and the host thread
    // publishes them in order. Other views copy the frame's palette.
    struct Fresh {
      SceneInstance* instance;
      void* prepared;
      bool skinned = false;
    };
    static std::vector<Fresh> fresh;  // host thread only, capacity kept
    // The palette phases (#671).
    static auto& skin_scan = dbg::stat("CPU/Main thread/Render flush/Scene collection/Scene instances/Walker palettes/Scan", dbg::Kind::Time);
    static auto& skin_build = dbg::stat("CPU/Main thread/Render flush/Scene collection/Scene instances/Walker palettes/Build", dbg::Kind::Time);
    static auto& skin_publish = dbg::stat("CPU/Main thread/Render flush/Scene collection/Scene instances/Walker palettes/Publish", dbg::Kind::Time);
    static auto& skin_count = dbg::stat("CPU/Main thread/Render flush/Scene collection/Scene instances/Walker palettes/New palettes", dbg::Kind::Count);
    int64_t skin_mark = dbg::now_ns();
    const auto skin_lap = [&skin_mark](dbg::Stat& stat) {
      const int64_t now = dbg::now_ns();
      stat.add(double(now - skin_mark) * 1e-6);
      skin_mark = now;
    };
    fresh.clear();
    std::vector<SceneInstance*> repeats;
    for (auto& instance : out) {
      if (!instance.gpu_skin || !instance.skin.empty() ||
          (frustum && !character_in_view(instance, *frustum)))
        continue;
      auto [found, added] = g_frame_characters.try_emplace(instance.key);
      if (!added) {
        if (found->second.pending) repeats.push_back(&instance);
        else {
          instance.skin = found->second.skin;
          instance.geometry = found->second.geometry;
          instance.gpu_skin = found->second.gpu_skin;
        }
        continue;
      }
      found->second.pending = true;
      fresh.push_back({&instance, character_skin_prepare(instance.key, instance.type_id,
                                                         *g_resources)});
    }
    skin_lap(skin_scan);
    skin_count.add(double(fresh.size()));
    const auto build = [&](size_t i) {
      fresh[i].skinned = skin_palette_prepared(*fresh[i].instance, fresh[i].prepared);
    };
    if (fresh.size() >= kParallelSkinMin && jobs_concurrency() >= kParallelThreadMin)
      jobs_parallel_for(fresh.size(), build);
    else
      for (size_t i = 0; i < fresh.size(); ++i) build(i);
    skin_lap(skin_build);
    for (auto& item : fresh) {
      auto& instance = *item.instance;
      if (!item.skinned)
        if (auto posed = character_posed(instance.key, instance.type_id,
                                         instance.geometry.get(), *g_resources))
          instance.geometry = std::move(posed);
      g_frame_characters[instance.key] = {instance.skin, instance.geometry, instance.gpu_skin};
    }
    for (auto* instance : repeats) complete_skin(*instance);
    skin_lap(skin_publish);
  }
  if (g_ground_props.empty()) {
    if (night_batches) night_batches->clear();
    return out;
  }
  WorldFrame local_frame;
  const auto& frame = world_frame(*bases, local_frame);
  for (const auto& entry : frame.shells) {
    auto& map = *entry.map;
    const PartMatrix& shell = entry.shell;
    if (resident_props)
      for (const auto id : map.resources)
        if (auto mesh = geometry(id)) resident_props->push_back(std::move(mesh));
    const SceneSun lighting = entry.lighting;
    const size_t night_offset = night_total;
    if (night_batches) {
      const auto& meshes = map.night_geometry;
      night_total += meshes.size();
      if (night_batches->size() < night_total) night_batches->resize(night_total);
      for (size_t slot = 0; slot < meshes.size(); ++slot) {
        auto& batch = (*night_batches)[night_offset + slot];
        if (batch.geometry != meshes[slot]) batch.geometry = meshes[slot];
        batch.lighting = lighting;
      }
    }
    auto glow = casters_only ? nullptr : entry.glow;
    if (glow && !glow->indices.empty()) {
      SceneInstance instance;
      instance.geometry = std::move(glow);
      instance.emissive_overlay = true;
      instance.lighting = lighting;
      instance.transform = shell;
      for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
          if ((col == 2) != (row == 2))
            instance.transform[col * 4 + row] *= -1;
      out.push_back(std::move(instance));
    }
    for (const auto* cell_ptr : map.unbatched_cells) {
        const auto& cell = *cell_ptr;
        const auto& bounds = entry.placements->cells[cell.world_slot];
        if (!sphere_visible(frustum, bounds.center, bounds.radius)) continue;
        if (g_size_filter &&
            !g_size_filter(bounds.center.data(), bounds.radius, g_size_filter_user)) continue;
        for (const auto index : cell.unbatched) {
          const auto& prop = cell.props[index];
          if (prop_hidden(prop) || (prop.night_only && !frame.night)) continue;
          float cut;
          if (!prop_lod_visible(map, prop, shell, active_lod_view(), cut)) continue;
          const auto& world = entry.placements->props[prop.world_slot];
          if (!sphere_visible(frustum, world.center, prop.radius)) continue;
          if (g_size_filter &&
              !g_size_filter(world.center.data(), prop.radius, g_size_filter_user)) continue;
          if (casters_only && prop.night_only) continue;  // emissive, never a caster
          if (night_batches && prop.night_only && prop.night_slot >= 0) {
            auto& batch = (*night_batches)[night_offset + static_cast<size_t>(prop.night_slot)];
            if (batch.geometry) batch.instances.push_back({world.render_matrix, prop.color, cut});
            continue;
          }
          auto mesh = geometry(prop.render_id);
          if (!mesh) continue;
          SceneInstance instance;
          instance.cull_backfaces = true;
          instance.ground_prop = true;
          instance.lod_cut = cut;
          instance.type_id = static_cast<int32_t>(prop.render_id);
          instance.color = prop.color;
          instance.emissive_overlay = prop.night_only;
          instance.lighting = lighting;
          instance.geometry = std::move(mesh);
          instance.transform = world.render_matrix;
          out.push_back(std::move(instance));
        }
      }
  }
  if (night_batches) night_batches->resize(night_total);
  return out;
}
}  // namespace

std::vector<SceneInstance> scene_instances_collect(
    const SceneFrustum* frustum,
    std::vector<std::shared_ptr<const ScxGeometry>>* resident_props,
    bool complete_character_palettes, std::vector<SceneBatch>* night_batches) {
  return collect_scene(frustum, resident_props, complete_character_palettes, night_batches, false);
}

std::vector<SceneInstance> scene_instances_collect_casters(const SceneFrustum* frustum) {
  return collect_scene(frustum, nullptr, false, nullptr, true);
}

std::vector<SceneInstance> scene_instances_collect_prop_casters(const SceneFrustum* frustum) {
  return collect_scene(frustum, nullptr, false, nullptr, true, true);
}


void scene_instances_world_map_ids(std::vector<uint32_t>& out) {
  out.clear();
  if (g_ground_props.empty()) return;
  std::vector<SceneInstance> local;
  WorldFrame local_frame;
  for (const auto& entry : world_frame(world_instances(local), local_frame).shells)
    out.push_back(entry.map->render_id);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
}

ScenePropChange scene_instances_refresh_prop_shells(std::vector<ScenePropShell>& previous) {
  if (!scene_instances_world() || g_ground_props.empty()) {
    const bool changed = !previous.empty();
    previous.clear();
    return changed ? ScenePropChange::Layout : ScenePropChange::Unchanged;
  }
  std::vector<SceneInstance> local;
  WorldFrame local_frame;
  const auto& shells = world_frame(world_instances(local), local_frame).shells;
  bool layout = previous.size() != shells.size(), batches = false;
  previous.resize(shells.size());
  for (size_t i = 0; i < shells.size(); ++i) {
    const auto& shell = shells[i];
    auto& old = previous[i];
    layout |= old.generation != shell.map->generation || old.transform != shell.shell;
    batches |= old.revision != shell.prop_revision;
    old = {shell.shell, shell.map->generation, shell.prop_revision};
  }
  if (layout) return ScenePropChange::Layout;
  return batches ? ScenePropChange::Batches : ScenePropChange::Unchanged;
}

void scene_instances_map_batch_meshes(const std::vector<uint32_t>& maps,
                                      std::vector<std::shared_ptr<const ScxGeometry>>& out) {
  out.clear();
  std::unordered_set<const ScxGeometry*> seen;
  for (const auto id : maps)
    if (const auto found = g_ground_props.find(id); found != g_ground_props.end())
      for (const auto& mesh : found->second.batch_geometry)
        if (mesh && seen.insert(mesh.get()).second) out.push_back(mesh);
}

// The main and depth views keep their single-frustum loop and parallel
// merge. Probe faces share the layout, LOD and size checks, with a mask of
// the faces that can see each cell and each hit in that cell.
template<bool cube>
static void collect_batches(const SceneFrustum* frustum, std::vector<SceneBatch>& out,
                            const float* reflection_origin, std::span<SceneReflectionFace> faces) {
  if (g_ground_props.empty()) {
    if constexpr (cube) {
      for (auto& face : faces) face.batches.clear();
    } else {
      out.clear();
    }
    return;
  }
  std::vector<SceneInstance> local;
  // Persistent layout (#260): one entry per batchable mesh and shell, in
  // shell order, kept in `out` across frames (its instance vectors keep their
  // capacity). Entries may be empty; consumers skip empty batches.
  struct Shell {
    GroundPropMap* map;
    PartMatrix shell;
    const SceneSun* lighting;
    const ShellPlacements* placements;
    size_t offset;
  };
  std::vector<Shell> shells;
  size_t total = 0;
  WorldFrame local_frame;
  const auto& frame = world_frame(world_instances(local), local_frame);
  for (const auto& entry : frame.shells) {
    shells.push_back({entry.map, entry.shell, &entry.lighting, entry.placements.get(), total});
    total += entry.map->batch_ids.size();
  }
  const auto prepare = [&](std::vector<SceneBatch>& batches) {
    bool same_layout = batches.size() == total;
    for (size_t s = 0; same_layout && s < shells.size(); ++s)
      for (size_t slot = 0; slot < shells[s].map->batch_geometry.size(); ++slot)
        if (batches[shells[s].offset + slot].geometry != shells[s].map->batch_geometry[slot]) {
          same_layout = false;
          break;
        }
    if (!same_layout) {
      batches.resize(total);
      for (const auto& entry : shells)
        for (size_t slot = 0; slot < entry.map->batch_geometry.size(); ++slot)
          batches[entry.offset + slot].geometry = entry.map->batch_geometry[slot];
    }
    for (const auto& entry : shells)
      for (size_t slot = 0; slot < entry.map->batch_geometry.size(); ++slot) {
        auto& draw = batches[entry.offset + slot];
        draw.instances.clear();
        draw.lighting = *entry.lighting;
      }
  };
  if constexpr (cube) {
    for (auto& face : faces) prepare(face.batches);
  } else {
    prepare(out);
  }
  const auto visible_faces = [&](uint32_t mask, const std::array<float, 3>& centre, float radius) {
    if constexpr (!cube) {
      return sphere_visible(frustum, centre, radius) ? 1u : 0u;
    } else {
      uint32_t result = 0;
      while (mask) {
        const auto index = std::countr_zero(mask);
        if (sphere_visible(&faces[index].frustum, centre, radius)) result |= 1u << index;
        mask &= mask - 1;
      }
      return result;
    }
  };
  const uint32_t all_faces = cube ? (1u << faces.size()) - 1u : 1u;
  // The size filter and the bound submission world are thread-local. Read
  // them here so pool jobs use the same view as the caller, even when the
  // host has already set up the next camera (#266, #676).
  const auto size_filter = g_size_filter;
  auto* const size_filter_user = g_size_filter_user;
  const auto lod_view = active_lod_view();
  // Visible cells in serial order (#266). The placement loop runs on the
  // job pool over contiguous runs of this list, and the runs are appended in
  // order, so every batch lists its placements as the serial loop did.
  struct VisibleCell {
    const Shell* shell;
    const GroundPropCell* cell;
    uint32_t face_mask;
  };
  // Per calling thread (collection or submission), capacity kept (#676).
  static thread_local std::vector<VisibleCell> t_cells;
  auto& cells = t_cells;
  cells.clear();
  for (const auto& entry : shells)
    for (const auto& [key, cell] : entry.map->cells) {
      (void)key;
      if (cell.batches.empty()) continue;
      const auto& bounds = entry.placements->cells[cell.world_slot];
      const uint32_t mask = visible_faces(all_faces, bounds.center, bounds.radius);
      if (!mask) continue;
      if (size_filter &&
          !size_filter(bounds.center.data(), bounds.radius, size_filter_user)) continue;
      cells.push_back({&entry, &cell, mask});
    }
  if (cells.empty()) return;
  const bool night = frame.night;
  // A few runs per thread balance uneven cells. Tiny lists, and machines with
  // fewer than kParallelThreadMin threads (the bgfx render thread and the
  // walker stepper need theirs; on two cores the pool was slower), stay on
  // this thread.
  const size_t threads = jobs_concurrency();
  const size_t runs = cells.size() < kParallelCellMin || threads < kParallelThreadMin
      ? 1 : std::min(cells.size(), threads * 4);
  const auto run_cells = [&](size_t run) {
    return std::pair<size_t, size_t>{cells.size() * run / runs, cells.size() * (run + 1) / runs};
  };
  // Placements past the per-placement flags, as the serial loop tested them.
  const auto each_candidate = [&](const VisibleCell& visible, auto&& visit) {
    const auto& map = *visible.shell->map;
    for (const auto& batch : visible.cell->batches) {
      if (batch.slot >= map.batch_geometry.size()) continue;
      const auto& draw = out[visible.shell->offset + batch.slot];
      if (!draw.geometry) continue;
      for (const auto index : batch.indices) {
        if (index >= visible.cell->props.size()) continue;
        const auto& prop = visible.cell->props[index];
        if (prop_hidden(prop) || (prop.night_only && !night)) continue;
        visit(batch, draw, prop);
      }
    }
  };
  struct Hit {
    uint32_t slot;
    uint32_t face_mask_or_pos;  // single views assign a batch index in the merge
    const PlacedProp* prop;
    float cut;
  };
  static thread_local std::vector<std::vector<Hit>> t_hit_runs;
  auto& hit_runs = t_hit_runs;  // the jobs below must see the caller's
  if (hit_runs.size() < runs) hit_runs.resize(runs);
  jobs_parallel_for(runs, [&](size_t run) {
    auto& list = hit_runs[run];
    list.clear();
    const auto [first, last] = run_cells(run);
    for (size_t i = first; i < last; ++i) {
      const auto& visible = cells[i];
      each_candidate(visible, [&](const GroundPropBatch& batch, const SceneBatch& draw,
                                  const GroundProp& prop) {
        // LOD first (#257): the non-selected chain member costs one cached
        // lookup instead of a frustum test.
        float cut;
        if (!prop_lod_visible(*visible.shell->map, prop, visible.shell->shell, lod_view, cut)) return;
        const auto& world = visible.shell->placements->props[prop.world_slot];
        const uint32_t mask = visible_faces(visible.face_mask, world.center, prop.radius);
        if (!mask) return;
        if (size_filter &&
            !size_filter(world.center.data(), prop.radius, size_filter_user)) return;
        if (reflection_origin) {
          const auto& c = world.center;
          if (!reflection_size_visible(*draw.geometry, world.render_matrix, {c[0], c[1], -c[2]},
                                       reflection_origin)) return;
        }
        list.push_back({static_cast<uint32_t>(visible.shell->offset + batch.slot), mask, &world, cut});
      });
    }
  });
  if constexpr (cube) {
    // Each face has only a few hundred hits. Replay the runs in order
    // after joining the pool, including every face at a cube edge.
    for (size_t run = 0; run < runs; ++run)
      for (const auto& hit : hit_runs[run]) {
        uint32_t mask = hit.face_mask_or_pos;
        while (mask) {
          auto& batch = faces[std::countr_zero(mask)].batches[hit.slot];
          batch.instances.push_back({hit.prop->render_matrix, hit.prop->color, hit.cut});
          mask &= mask - 1;
        }
      }
    return;
  }
  // Merge. A few thousand placements (the main view, about 3,000 in the
  // city; reflection faces, about 200) are cheapest copied in order on this
  // thread. The outer sun-cascade frustum lists about 21,000: there (#359)
  // every hit is numbered within its batch in run order, each batch is sized
  // once and the copies run on the pool. Either way each batch lists its
  // placements in exactly the serial order.
  size_t hit_total = 0;
  for (size_t run = 0; run < runs; ++run) hit_total += hit_runs[run].size();
  if (runs == 1 || hit_total < kParallelMergeMin) {
    for (size_t run = 0; run < runs; ++run)
      for (const auto& hit : hit_runs[run])
        out[hit.slot].instances.push_back({hit.prop->render_matrix, hit.prop->color, hit.cut});
    return;
  }
  static thread_local std::vector<uint32_t> t_slot_fill;
  auto& slot_fill = t_slot_fill;
  slot_fill.assign(out.size(), 0);
  for (size_t run = 0; run < runs; ++run)
    for (auto& hit : hit_runs[run]) hit.face_mask_or_pos = slot_fill[hit.slot]++;
  for (size_t slot = 0; slot < out.size(); ++slot)
    if (slot_fill[slot]) out[slot].instances.resize(slot_fill[slot]);
  jobs_parallel_for(runs, [&](size_t run) {
    for (const auto& hit : hit_runs[run]) {
      auto& instance = out[hit.slot].instances[hit.face_mask_or_pos];
      instance.transform = hit.prop->render_matrix;
      instance.color = hit.prop->color;
      instance.lod_cut = hit.cut;
    }
  });
}

void scene_instances_collect_batches(const SceneFrustum* frustum, std::vector<SceneBatch>& out,
                                     const float* reflection_origin) {
  collect_batches<false>(frustum, out, reflection_origin, {});
}

void scene_instances_collect_depth_batches(std::vector<SceneBatch>& out) {
  scene_instances_collect_batches(nullptr, out);
  if (out.empty()) return;
  std::vector<SceneInstance> local;
  WorldFrame local_frame;
  const auto& shells = world_frame(world_instances(local), local_frame).shells;
  // The depth passes skip a whole mesh once its opaque sections are
  // baked. Leave it on the normal path if *any* shell can move a copy.
  std::erase_if(out, [&](const auto& batch) {
    return std::any_of(shells.begin(), shells.end(), [&](const auto& shell) {
      return shell.map->movable_meshes.contains(batch.geometry.get());
    });
  });
}

void scene_instances_collect_reflection_batches(std::span<SceneReflectionFace> faces,
                                                const std::array<float, 3>& origin) {
  if (faces.size() < 2 || faces.size() > 6) {
    for (auto& face : faces)
      scene_instances_collect_batches(&face.frustum, face.batches, origin.data());
    return;
  }
  collect_batches<true>(nullptr, faces.front().batches, origin.data(), faces);
}

void scene_instances_override_mesh(uint32_t id,
                                   std::shared_ptr<const ScxGeometry> geo) {
  if (id && geo) {
    std::unique_lock lock(g_mesh_mutex);
    g_overrides[id] = std::move(geo);
    ++g_mesh_generation;
    // Cached traffic occluders hold the previous mesh by shared pointer.
    ++g_static_revision;
  }
}
void scene_instances_enable_static_floor(bool enabled) {
  if (g_static_enabled == enabled) return;  // every frame: join only on a change
  part_physics_join();
  ++g_floor_revision;
  g_static_enabled = enabled;
}
void scene_instances_add_static_mesh(const ScxGeometry &geo) {
  part_physics_join();
  if (!geo.info.ok || geo.indices.size() < 3 || geo.positions.size() < 9)
    return;
  StaticMesh mesh;
  mesh.positions = geo.positions;
  mesh.indices = geo.indices;
  mesh.scale = geo.position_scale;
  index_floor(mesh);
  ++g_floor_revision;
  g_static.push_back(std::move(mesh));
}

void scene_instances_override_collision(uint32_t id,
                                        std::shared_ptr<const ScxGeometry> geo) {
  part_physics_join();
  if (!id || !geo) return;
  // Baked and indexed here, behind the loading screen, in the shell's own
  // space; the floor cache shares it while the shell sits at the identity.
  auto local = std::make_shared<const StaticMesh>(bake_static_mesh(*geo, kIdentityMatrix));
  g_collision_overrides[id] = {std::move(geo), std::move(local)};
}

// The map SCM's surfaces for the collision faces (#452). The SCM is the
// 8th field of the ground native's params; its material i is the SCY's
// material i, whose texture names a surface the SCM leaves unset.
// Config.ground_friction when the ground native ran (natives_resref).
static std::atomic<float> g_ground_friction{1.f};

// The average colour (ARGB) of a ground texture, decoded once on the CPU, or 0
// when it cannot be read: the dust a tyre raises from that ground (#454).
static uint32_t ground_texture_color(const std::string &absolute) {
  static std::unordered_map<std::string, uint32_t> cache;
  if (const auto it = cache.find(absolute); it != cache.end()) return it->second;
  uint32_t colour = 0;
  PaintImage image;
  if (paint_image_from_texture(load_texture_file(absolute), &image) && image.valid()) {
    double sum[3] = {};
    double count = 0;
    const size_t pixels = size_t(image.width) * image.height;
    const size_t step = std::max<size_t>(1, pixels / 4096);
    for (size_t i = 0; i < pixels; i += step) {
      for (int k = 0; k < 3; ++k) sum[k] += image.rgba[i * 4 + k];
      ++count;
    }
    if (count > 0)
      colour = 0xff000000u | uint32_t(std::lround(sum[0] / count)) << 16 |
               uint32_t(std::lround(sum[1] / count)) << 8 | uint32_t(std::lround(sum[2] / count));
  }
  cache.emplace(absolute, colour);
  return colour;
}

static void attach_ground_surfaces(const RpkIndex &rpk, int32_t pack, const std::string &params,
                            const std::vector<GroundMat> &mats,
                            const RpkIndex::ModelRef &model, ScxGeometry &collision) {
  std::string path;
  {
    size_t field = 0, start = 0;
    for (size_t i = 0; i <= params.size(); ++i)
      if (i == params.size() || params[i] == ',') {
        if (field++ == 7) {
          path = params.substr(start, i - start);
          break;
        }
        start = i + 1;
      }
  }
  while (!path.empty() && std::isspace(static_cast<unsigned char>(path.back()))) path.pop_back();
  while (!path.empty() && std::isspace(static_cast<unsigned char>(path.front()))) path.erase(0, 1);
  std::vector<GroundMaterialEntry> entries;
  if (!path.empty()) {
    std::replace(path.begin(), path.end(), '\\', '/');
    std::ifstream in(game_path(std::filesystem::path(rpk.game_root()) / path), std::ios::binary);
    if (in)
      entries = parse_ground_materials(
          {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
  }
  std::vector<std::string> textures(mats.size());
  for (size_t i = 0; i < mats.size(); ++i)
    if (model.ok && mats[i].tex < model.textures.size()) textures[i] = model.textures[mats[i].tex];
  // Without an SCM the SCY material count still lets the texture names speak.
  if (entries.empty()) entries.resize(mats.size());
  collision.surfaces = ground_surfaces(entries, textures, g_ground_friction.load());
  // Loose ground: its texture's colour for the dust.
  for (size_t i = 0; i < collision.surfaces.size() && i < textures.size(); ++i)
    if (collision.surfaces[i].rolling > 0 && !textures[i].empty()) {
      std::string relative = textures[i];
      std::replace(relative.begin(), relative.end(), '\\', '/');
      collision.surfaces[i].dust_color =
          ground_texture_color((std::filesystem::path(rpk.game_root()) / relative).string());
    }
  // skid_SFX names a sound in the ground pack's dependency slots.
  for (auto &surface : collision.surfaces)
    if (surface.slide_sound)
      surface.slide_sound = (surface.slide_sound >> 16) == 0xffff
                                ? 0
                                : rpk.resolve_embedded_id(pack, surface.slide_sound);
  // skid_PS and skid_SM (#454) too, except the name fallbacks' local ids of
  // particles.rpk. 0 stays 0: the effects use the stock defaults.
  const RpkPack *particles = rpk.pack_by_name("particles.rpk");
  const auto resolve_effect = [&](uint32_t id) -> uint32_t {
    if (!id) return 0;
    if ((id & 0xffff0000u) == kParticlesLocal)
      return particles ? RpkIndex::make_full_id(particles->pack_id, id) : 0;
    return rpk.resolve_embedded_id(pack, id);
  };
  for (auto &surface : collision.surfaces) {
    surface.skid_particles = resolve_effect(surface.skid_particles);
    surface.skid_mark = resolve_effect(surface.skid_mark);
  }
  // The materials off the road, with their texture: what to check in game.
  std::string soft;
  size_t count = 0;
  for (size_t i = 0; i < collision.surfaces.size(); ++i) {
    const auto &surface = collision.surfaces[i];
    if (surface.friction == 1.f && surface.rolling == 0.f && surface.bounce == .2f &&
        !surface.mark_color && !surface.slide_sound && !surface.skid_particles &&
        !surface.skid_mark)
      continue;
    if (++count > 16) continue;
    char line[160];
    std::snprintf(line, sizeof line, " %zu:%s(%s) %.2f/%.3f", i, entries[i].name.c_str(),
                  std::filesystem::path(textures[i]).filename().string().c_str(),
                  surface.friction, surface.rolling);
    soft += line;
    if (surface.bounce != .2f || surface.mark_color || surface.slide_sound) {
      std::snprintf(line, sizeof line, "[bounce %.2f mark %08x sfx %08x]", surface.bounce,
                    surface.mark_color, surface.slide_sound);
      soft += line;
    }
    if (surface.skid_particles || surface.skid_mark) {
      std::snprintf(line, sizeof line, "[ps %08x sm %08x dust %08x]", surface.skid_particles,
                    surface.skid_mark, surface.dust_color);
      soft += line;
    }
  }
  jobs_printf("[scene] ground surfaces %s: %zu materials, %zu not road%s\n",
              path.empty() ? "(no scm)" : path.c_str(), collision.surfaces.size(), count,
              soft.c_str());
}

void scene_instances_set_ground_friction(float friction) {
  g_ground_friction.store(std::isfinite(friction) && friction > 0 ? friction : 1.f);
}

GroundMapData scene_instances_ground_map(const RpkIndex &rpk, uint32_t ground_id) {
  GroundMapData map;
  const RpkEntry *entry = rpk.resolve(ground_id);
  if (!entry || entry->typeof_ != 1 || entry->size < 8)
    return map;
  const int32_t pack = RpkIndex::pack_from_full(ground_id);
  const std::string disk = rpk.disk_path_for_pack(pack);
  std::ifstream in(disk, std::ios::binary | std::ios::ate);
  if (!in)
    return map;
  const auto sz = static_cast<std::streamoff>(in.tellg());
  if (sz <= 0)
    return map;
  in.seekg(0);
  std::vector<uint8_t> file(static_cast<size_t>(sz));
  in.read(reinterpret_cast<char *>(file.data()), sz);
  if (!in)
    return map;

  GroundWalk walk;
  walk.file = &file;
  walk_ground_node(walk, entry->offset, entry->size, 0);
  if (walk.params.size() < 3)
    return map;
  char *end = nullptr;
  const unsigned long local = std::strtoul(walk.params.c_str(), &end, 0);
  if (!end || end == walk.params.c_str() || local == 0)
    return map;
  map.render_id = rpk.resolve_embedded_id(pack, static_cast<uint32_t>(local));
  for (auto& placement : walk.placements)
    placement.type = rpk.resolve_embedded_id(pack, placement.type);
  map.placements = std::move(walk.placements);
  if (const auto* owner = rpk.pack_by_id(pack)) {
    for (uint32_t slot : walk.exterior_slots)
      for (const auto& dep : owner->deps)
        if ((dep.id >> 16) == slot)
          if (const auto* exterior = rpk.pack_by_path(dep.path))
            map.exterior_maps.push_back(RpkIndex::make_full_id(exterior->pack_id, 1));
  }
  const RpkIndex::ModelRef model = rpk.model_for_resource(
      RpkIndex::pack_from_full(map.render_id), map.render_id & 0xffffu);
  std::filesystem::path table;
  if (model.ok && !model.source.empty()) {
    std::string source = model.source;
    std::replace(source.begin(), source.end(), '\\', '/');
    table = game_path(std::filesystem::path(rpk.game_root()) / source);
  }
  const std::vector<GroundMat> mats = read_ground_materials(table);
  if (!walk.collision.indices.empty()) {
    walk.collision.position_scale = 1.f;
    attach_ground_surfaces(rpk, pack, walk.params_line, mats, model, walk.collision);
    map.collision = std::make_shared<ScxGeometry>(std::move(walk.collision));
  }
  if (walk.poly.empty())
    return map;

  auto geo = std::make_shared<ScxGeometry>();
  geo->ground_polygons = true;
  geo->position_scale = 1.f;
  geo->info.ok = true;
  geo->info.version = 3;
  geo->info.path = table.string();
  if (model.ok) {
    geo->textures = model.textures;
    for (auto &texture : geo->textures) {
      std::replace(texture.begin(), texture.end(), '\\', '/');
      if (!texture.empty() && std::filesystem::path(texture).is_relative())
        texture = (std::filesystem::path(rpk.game_root()) / texture).string();
    }
  }
  // The city SCY tables use this slot for black-backed window emission.
  // Multiplying the façade by either atlas erases the unlit wall.
  std::vector<bool> emission_slots(geo->textures.size());
  for (size_t i = 0; i < geo->textures.size(); ++i) {
    auto name = std::filesystem::path(geo->textures[i]).stem().string();
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    emission_slots[i] = name == "f_light" || name == "n_light";
  }
  for (const PolySection &sec : walk.poly) {
    const bool known = sec.material < mats.size();
    ScxGroup group;
    group.index_start = static_cast<uint32_t>(geo->indices.size());
    group.index_count = static_cast<uint32_t>(sec.indices.size());
    group.texture_index = known ? mats[sec.material].tex : 0xffff;
    if (known) {
      group.base_map.channel = mats[sec.material].tex_channel;
      group.mix_index = mats[sec.material].mix;
      group.mix_map.channel = mats[sec.material].mix_channel;
    }
    const int illumination = known ? mats[sec.material].lm : -1;
    const bool has_illumination = illumination >= 0 &&
        static_cast<size_t>(illumination) < emission_slots.size();
    group.mix_vertex_color = has_illumination && emission_slots[illumination];
    if (has_illumination && !group.mix_vertex_color) {
      group.lightmap_index = static_cast<uint16_t>(illumination);
      group.lightmap_map.channel = 1;
    }
    if (known && ((mats[sec.material].flags & 1u) ||
                  (mats[sec.material].flags & 0x20000000u)))
      group.material_flags = 1;
    if (known) group.material_flags |= mats[sec.material].flags & 0x02000000u;
    const uint32_t base = static_cast<uint32_t>(geo->positions.size() / 3);
    geo->positions.insert(geo->positions.end(), sec.pos.begin(), sec.pos.end());
    geo->normals.insert(geo->normals.end(), sec.nrm.begin(), sec.nrm.end());
    geo->uvs.insert(geo->uvs.end(), sec.uv0.begin(), sec.uv0.end());
    geo->uv2.insert(geo->uv2.end(), sec.uv1.begin(), sec.uv1.end());
    geo->uv3.insert(geo->uv3.end(), sec.uv2.begin(), sec.uv2.end());
    geo->vertex_colors.insert(geo->vertex_colors.end(), sec.colors.begin(), sec.colors.end());
    for (uint32_t index : sec.indices)
      geo->indices.push_back(base + index);
    geo->groups.push_back(std::move(group));
    geo->info.vertices += static_cast<int32_t>(sec.pos.size() / 3);
    geo->info.triangles += static_cast<int32_t>(sec.indices.size() / 3);
  }
  geo->info.groups = static_cast<int32_t>(geo->groups.size());
  if (geo->indices.empty())
    return map;
  // POLY positions are already in script metres. The SCY is only a material
  // table, so no SCX decoder supplies bounds for this assembled map mesh.
  // Shadow cascades must cull the geometry, not a zero-size box at its origin.
  for (int axis = 0; axis < 3; ++axis) {
    geo->info.bbox_min[axis] = geo->info.bbox_max[axis] = geo->positions[axis];
    for (size_t i = 3 + axis; i < geo->positions.size(); i += 3) {
      geo->info.bbox_min[axis] = std::min(geo->info.bbox_min[axis], geo->positions[i]);
      geo->info.bbox_max[axis] = std::max(geo->info.bbox_max[axis], geo->positions[i]);
    }
  }
  jobs_printf("[scene] ground poly 0x%x tris=%d materials=%zu\n", map.render_id,
              geo->info.triangles, mats.size());
  map.poly = std::move(geo);
  return map;
}

namespace {
bool ground_prop_config(const RpkIndex& rpk, uint32_t type, PartConfig& out) {
  std::string subtype;
  std::string cfg = rpk.native_config(type, &subtype);
  if (cfg.empty()) return false;
  if (subtype != "object" && subtype != "trlight" && subtype != "building") return false;
  // Several stock lane supports have a malformed yaw token on their second render.
  constexpr std::string_view joined_yaw = "-1.570.000000";
  for (size_t pos = cfg.find(joined_yaw); pos != std::string::npos;
       pos = cfg.find(joined_yaw, pos + 6))
    cfg.replace(pos, joined_yaw.size(), "-1.570");
  out = parse_part_config(cfg, &rpk, RpkIndex::pack_from_full(type));
  out.resource = type;
  out.native_kind = subtype;
  return true;
}

// Reads files only, so map loading builds several types on the job pool.
NativeCollisionData build_native_collision(const RpkIndex& rpk, const PartConfig& parsed) {
  NativeCollisionData data;
  auto mesh = std::make_shared<ScxGeometry>();
  mesh->position_scale = 1.f;
  mesh->info.ok = true;
  bool bounds = false;
  const auto append = [&](const ScxGeometry& source, const PartMatrix& frame) {
    const auto first = static_cast<uint32_t>(mesh->positions.size() / 3);
    for (size_t i = 0; i + 2 < source.positions.size(); i += 3) {
      for (int axis = 0; axis < 3; ++axis) {
        const float value = frame[12 + axis] + source.position_scale *
            (frame[axis] * source.positions[i] +
             frame[4 + axis] * source.positions[i + 1] +
             frame[8 + axis] * source.positions[i + 2]);
        mesh->positions.push_back(value);
        if (!bounds) {
          mesh->info.bbox_min[axis] = mesh->info.bbox_max[axis] = value;
        } else {
          mesh->info.bbox_min[axis] = std::min(mesh->info.bbox_min[axis], value);
          mesh->info.bbox_max[axis] = std::max(mesh->info.bbox_max[axis], value);
        }
      }
      bounds = true;
    }
    for (uint32_t index : source.indices) mesh->indices.push_back(first + index);
  };
  PartMatrix identity_frame{};
  identity_frame[0] = identity_frame[5] = identity_frame[10] = identity_frame[15] = 1.f;
  bool positive_mass = false, zero_mass = false;
  for (const auto& body : parsed.bodies) {
    if (!body.collision) continue;
    if (body.mass > 0.f) {
      positive_mass = true;
      data.mass += body.mass;
      for (int axis = 0; axis < 3; ++axis)
        data.center[axis] += body.pose.position[axis] * body.mass;
    } else {
      zero_mass = true;
    }
  }
  if (data.mass > 0.f)
    for (auto& value : data.center) value /= data.mass;
  // Promote only an entirely positive-mass placement. A mixed placement keeps
  // every body static instead of moving one while baking another. A dynamic
  // type still builds its geometry: map loading uses its bounds to find the
  // dormant placement, and only static placements enter the ground caches.
  data.dynamic = positive_mass && !zero_mass;
  for (const auto& body : parsed.bodies) {
    if (!body.collision) continue;
    const auto frame = part_pose_matrix(body.pose);
    if (body.shape == PartBodyShape::Box) {
      data.primitives.push_back(body);
      append(collision::make_box_mesh(
                 frame, {body.box_half[0], body.box_half[1], body.box_half[2]}),
             identity_frame);
      continue;
    }
    if (body.shape == PartBodyShape::Sphere) {
      data.primitives.push_back(body);
      append(collision::make_sphere_mesh(frame, body.sphere_radius, 12, 6),
             identity_frame);
      continue;
    }
    if (body.shape != PartBodyShape::Mesh || body.collision_mesh.empty()) continue;
    std::string relative = body.collision_mesh;
    std::replace(relative.begin(), relative.end(), '\\', '/');
    const auto source = load_scx_geometry(
        (std::filesystem::path(rpk.game_root()) / relative).string());
    if (!source.info.ok || source.indices.empty()) continue;
    append(source, frame);
  }
  mesh->info.vertices = static_cast<int32_t>(mesh->positions.size() / 3);
  mesh->info.triangles = static_cast<int32_t>(mesh->indices.size() / 3);
  if (mesh->info.triangles) data.mesh = std::move(mesh);
  return data;
}

const NativeCollisionData& native_collision_data(
    const RpkIndex& rpk, uint32_t type, const PartConfig* parsed) {
  static const NativeCollisionData empty;
  if (!type) return empty;
  auto [cached, added] = g_native_collision.try_emplace(type);
  if (!added) return cached->second;
  PartConfig loaded;
  if (!parsed) {
    if (!ground_prop_config(rpk, type, loaded)) return cached->second;
    parsed = &loaded;
  }
  cached->second = build_native_collision(rpk, *parsed);
  return cached->second;
}

bool ground_prop_is_mesh(const RpkIndex& rpk, uint32_t resource) {
  const auto* entry = rpk.resolve(resource);
  return entry && (entry->typeof_ == 14 || entry->typeof_ == 5);
}

bool ground_prop_is_night(const RpkIndex& rpk, uint32_t resource) {
  const auto* entry = rpk.resolve(resource);
  if (!entry) return false;
  std::string alias = entry->alias;
  for (char& c : alias)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  constexpr std::string_view separators = "/\\ _-.";
  for (auto word = alias.find("night"); word != std::string::npos;
       word = alias.find("night", word + 5)) {
    if ((word == 0 || separators.find(alias[word - 1]) != std::string_view::npos) &&
        (word + 5 == alias.size() || separators.find(alias[word + 5]) != std::string_view::npos))
      return true;
  }
  return false;
}

bool prop_mesh_batchable(const ScxGeometry& mesh) {
  const bool v4 = mesh.info.version == 4;
  const bool v3 = mesh.info.version == 3;
  if (mesh.groups.empty() || mesh.ground_polygons || (!v4 && !v3)) return false;
  for (const auto& group : mesh.groups) {
    const bool blend = scx_surface(mesh.info.version, group).blend;
    // Blended sections are drawn after the opaque world, one by one.
    // Alpha-tested foliage, vertex-coloured walls and ColorMixTex facades
    // (fs_mesh mixes the instance colour under the texture) draw instanced.
    if (blend) return false;
  }
  return true;
}

void build_prop_batches(GroundPropCell& cell, const std::unordered_set<uint32_t>& batchable) {
  std::unordered_map<uint32_t, std::vector<uint32_t>> groups;
  for (uint32_t index = 0; index < cell.props.size(); ++index) {
    const auto id = cell.props[index].render_id;
    if (cell.props[index].signal || !batchable.contains(id)) continue;
    groups[id].push_back(index);
  }
  cell.batches.clear();
  // A single placement is batched too: collection merges the same mesh from
  // every visible cell into one instanced draw.
  for (auto& [id, indices] : groups) {
    for (const auto index : indices) cell.props[index].batched = true;
    cell.batches.push_back({id, std::move(indices)});
  }
  cell.unbatched.clear();
  for (uint32_t index = 0; index < cell.props.size(); ++index)
    if (!cell.props[index].signal && !cell.props[index].batched) cell.unbatched.push_back(index);
}
}

SceneryLightList scene_instances_ground_lights(uint32_t render_id) {
  const auto found = g_ground_props.find(render_id);
  return found == g_ground_props.end() ? nullptr : found->second.lights;
}

// Large, populated POLY meshes can take several milliseconds to index on
// first sight. Build alongside the prop types and publish at the same join.
struct PickGrid;
static std::shared_ptr<const PickGrid> build_pick_grid(const ScxGeometry& mesh);
static bool needs_ground_pick_grid(const std::shared_ptr<const ScxGeometry>& mesh);
static void publish_ground_pick_grid(const std::shared_ptr<const ScxGeometry>& mesh,
                                     std::shared_ptr<const PickGrid> grid);

void scene_instances_add_ground_props(const GroundMapData& map) {
  join_submission();  // a frozen world may point into these maps (#676)
  if (!g_resources || map.placements.empty()) return;
  const bool index_ground = needs_ground_pick_grid(map.poly);
  if (g_ground_props.contains(map.render_id)) {
    // A reloaded map can reuse its props but supply a new POLY mesh.
    if (index_ground) publish_ground_pick_grid(map.poly, build_pick_grid(*map.poly));
    return;
  }
  part_physics_join();
  auto& props_map = g_ground_props[map.render_id];
  props_map.render_id = map.render_id;
  auto& cells = props_map.cells;
  std::unordered_map<uint32_t, PartConfig> object_types;
  std::unordered_map<uint32_t, std::shared_ptr<const PartConfig>> dormant_types;
  std::unordered_map<uint32_t, bool> visible_resources;
  const auto is_visible = [&](uint32_t resource) {
    if (!resource) return false;
    auto [visible, unseen] = visible_resources.try_emplace(resource, false);
    if (unseen) visible->second = ground_prop_is_mesh(*g_resources, resource);
    return visible->second;
  };
  size_t props = 0;
  std::unordered_set<uint32_t> used_resources;
  // Light children per object type, in the object's frame (#237). The RPK
  // entry's typeof (13) marks a light; the mesh filter below would drop them.
  std::unordered_map<uint32_t, std::vector<SceneryLight>> type_lights;
  std::unordered_map<uint32_t, std::optional<LightResource>> light_resources;
  {
    // A type's CFG and collision meshes only read packs and files. Prepare
    // the map's types on the job pool, then place them in map order.
    std::vector<uint32_t> types;
    for (const auto& placement : map.placements)
      if (object_types.try_emplace(placement.type).second) types.push_back(placement.type);
    std::vector<PartConfig> configs(types.size());
    std::vector<NativeCollisionData> collisions(types.size());
    std::vector<char> build(types.size());
    for (size_t i = 0; i < types.size(); ++i)
      build[i] = types[i] && !g_native_collision.contains(types[i]);
    std::shared_ptr<const PickGrid> ground_grid;
    jobs_parallel_for(types.size() + size_t(index_ground), [&](size_t slot) {
      if (index_ground && slot == 0) {
        ground_grid = build_pick_grid(*map.poly);
        return;
      }
      const size_t i = slot - size_t(index_ground);
      ground_prop_config(*g_resources, types[i], configs[i]);
      if (build[i]) collisions[i] = build_native_collision(*g_resources, configs[i]);
    });
    if (index_ground) publish_ground_pick_grid(map.poly, std::move(ground_grid));
    for (size_t i = 0; i < types.size(); ++i) {
      if (build[i]) g_native_collision.emplace(types[i], std::move(collisions[i]));
      auto& renders = (object_types[types[i]] = std::move(configs[i])).renders;
      for (const auto& render : renders) {
        if (!render.variants.empty() || !is_light_resource(*g_resources, render.resource))
          continue;
        auto [cached, unseen] = light_resources.try_emplace(render.resource);
        if (unseen) cached->second = load_light_resource(*g_resources, render.resource);
        if (!cached->second) continue;
        const auto& resource = *cached->second;
        const auto frame = part_pose_matrix(render.pose);
        SceneryLight light;
        light.position = transform_point(frame, resource.position);
        const auto& d = resource.direction;
        light.direction = {frame[0] * d[0] + frame[4] * d[1] + frame[8] * d[2],
                           frame[1] * d[0] + frame[5] * d[1] + frame[9] * d[2],
                           frame[2] * d[0] + frame[6] * d[1] + frame[10] * d[2]};
        light.color = resource.diffuse;
        light.range = resource.range;
        light.attenuation = resource.attenuation;
        light.group = render.flags;
        light.resource = render.resource;
        light.lights_scene = light_resource_lights_scene(resource.type);
        light.spot = resource.type == LightResourceType::Spot ||
                     resource.type == LightResourceType::FakeSpot;
        type_lights[types[i]].push_back(light);
      }
      std::erase_if(renders, [&](const PartRender& render) {
        return render.variants.empty() ? !is_visible(render.resource)
            : std::none_of(render.variants.begin(), render.variants.end(), is_visible);
      });
      // A type with stock `lods` thresholds keeps its whole LOD chain (#252);
      // one with `lod` lines but no thresholds keeps only its highest LOD.
      if (!object_types[types[i]].lod_sizes.empty()) continue;
      const auto score = [](const PartRender& render) {
        return std::pair{render.lod_level + render.lod_last, render.lod_last};
      };
      const auto best = std::max_element(renders.begin(), renders.end(),
          [&](const PartRender& a, const PartRender& b) { return score(a) < score(b); });
      if (best != renders.end() && best->lod_level >= 0) {
        const auto best_index = static_cast<size_t>(best - renders.begin());
        for (size_t r = renders.size(); r-- > 0;)
          if (r != best_index && renders[r].lod_level >= 0)
            renders.erase(renders.begin() + r);
      }
    }
  }
  // Static collision meshes in placement order, baked on the job pool below.
  struct CollisionBake {
    const ScxGeometry* mesh;
    PartMatrix pose;
  };
  std::vector<CollisionBake> bakes;
  std::vector<SceneryLight> lights;
  struct ProxyPair {
    uint32_t far_id = 0;
    PartMatrix relative{};
    bool conflict = false;
  };
  std::unordered_map<uint32_t, ProxyPair> proxy_pairs;
  for (const auto& placement : map.placements) {
    const auto type = object_types.find(placement.type);
    const auto pose = part_pose_matrix({placement.position, placement.rotation});
    // A dynamic placement's light stays at the authored pose when it is
    // knocked over; lights do not follow promoted bodies.
    if (const auto found = type_lights.find(placement.type); found != type_lights.end())
      for (auto light : found->second) {
        const auto& d = light.direction;
        light.direction = {pose[0] * d[0] + pose[4] * d[1] + pose[8] * d[2],
                           pose[1] * d[0] + pose[5] * d[1] + pose[9] * d[2],
                           pose[2] * d[0] + pose[6] * d[1] + pose[10] * d[2]};
        light.position = transform_point(pose, light.position);
        lights.push_back(light);
      }
    const auto& collision = native_collision_data(*g_resources, placement.type,
                                                  &type->second);
    const auto& p = placement.position;
    // The native object uses one seed for all render slots and palettes.
    const float sum = (p[0] + p[1]) + p[2];
    const auto fallback = std::isfinite(sum)
        ? static_cast<int32_t>(std::fmod(static_cast<double>(sum), 2147483648.)) : 0;
    const uint32_t seed = static_cast<uint32_t>(placement.seed >= 0 ? placement.seed : fallback)
                          & 0x7fffffffu;
    int32_t dormant_index = -1;
    if (collision.dynamic) {
      // Rendered as a plain instanced prop until a car comes close; see
      // scene_instances_wake_dynamics.
      auto& shared = dormant_types[placement.type];
      if (!shared) shared = std::make_shared<const PartConfig>(type->second);
      DormantProp entry;
      entry.config = shared;
      entry.pose = pose;
      entry.seed = static_cast<int32_t>(seed);
      if (collision.mesh) {
        for (int axis = 0; axis < 3; ++axis) {
          entry.local_lower[axis] = collision.mesh->info.bbox_min[axis];
          entry.local_upper[axis] = collision.mesh->info.bbox_max[axis];
        }
        dormant_bounds(entry);
        dormant_index = static_cast<int32_t>(props_map.dormant.size());
        dormant_cells(entry, [&](uint64_t cell) {
          props_map.dormant_grid[cell].push_back(static_cast<uint32_t>(dormant_index));
        });
        props_map.dormant.push_back(std::move(entry));
      }
    } else if (collision.mesh) {
      bakes.push_back({collision.mesh.get(), pose});
    }
    if (!collision.dynamic)
      for (const auto& body : collision.primitives) {
        const auto frame = part_matrix_multiply(pose, part_pose_matrix(body.pose));
        if (body.shape == PartBodyShape::Box)
          props_map.collision_shapes.add_box(
              frame, {body.box_half[0], body.box_half[1], body.box_half[2]});
        else if (body.shape == PartBodyShape::Sphere)
          props_map.collision_shapes.add_sphere(frame, body.sphere_radius);
      }
    if (type->second.renders.empty()) continue;
    // Shadow proxy (#613): a chain with one render at its nearest level and
    // one at its farthest.
    if (!type->second.lod_sizes.empty()) {
      const PartRender* nearest = nullptr;
      const PartRender* farthest = nullptr;
      int nearest_count = 0, farthest_count = 0;
      for (const auto& render : type->second.renders) {
        if (render.lod_level < 0) continue;
        if (!nearest || render.lod_level > nearest->lod_level) nearest = &render, nearest_count = 0;
        if (render.lod_level == nearest->lod_level) ++nearest_count;
        if (!farthest || render.lod_level < farthest->lod_level) farthest = &render, farthest_count = 0;
        if (render.lod_level == farthest->lod_level) ++farthest_count;
      }
      if (nearest && farthest && farthest->lod_level < nearest->lod_level && nearest_count == 1 &&
          farthest_count == 1) {
        const auto pick = [&](const PartRender& render) {
          return render.variants.empty() ? render.resource : render.variants[seed % render.variants.size()];
        };
        const auto relative = part_matrix_multiply(part_matrix_inverse_rigid(part_pose_matrix(nearest->pose)),
                                                   part_pose_matrix(farthest->pose));
        const auto [found, added] = proxy_pairs.try_emplace(pick(*nearest), ProxyPair{pick(*farthest), relative});
        if (!added && (found->second.far_id != pick(*farthest) || found->second.relative != relative))
          found->second.conflict = true;
      }
    }
    int32_t lod_index = -1;
    for (const auto& render : type->second.renders) {
      const auto resource = render.variants.empty() ? render.resource
          : render.variants[seed % render.variants.size()];
      if (!is_visible(resource)) continue;
      const bool lod_render = render.lod_level >= 0 && !type->second.lod_sizes.empty();
      if (lod_render && lod_index < 0) {
        lod_index = static_cast<int32_t>(props_map.lods.size());
        PlacementLod entry;
        entry.center = {pose[12], pose[13], pose[14]};
        entry.sizes = type->second.lod_sizes;
        props_map.lods.push_back(std::move(entry));
      }
      const auto color = render.colors.empty() ? 0xffffffu : render.colors[seed % render.colors.size()];
      const auto transform = part_matrix_multiply(pose, part_pose_matrix(render.pose));
      auto& render_cell = cells[floor_cell(prop_cell(transform[12]), prop_cell(transform[14]))];
      render_cell.props.push_back({resource, transform, color});
      render_cell.props.back().dormant = dormant_index;
      render_cell.props.back().night_only = ground_prop_is_night(*g_resources, resource);
      if (lod_render) {
        render_cell.props.back().lod_min = static_cast<int8_t>(std::clamp(render.lod_level, 0, 127));
        render_cell.props.back().lod_max =
            static_cast<int8_t>(std::clamp(std::max(render.lod_last, render.lod_level), 0, 127));
        render_cell.props.back().lod_index = lod_index;
      }
      if(type->second.native_kind=="trlight"){
        render_cell.props.push_back({resource,pose,0xffffff});auto&glow=render_cell.props.back();glow.signal=true;glow.signal_position=placement.position;
      }
      used_resources.insert(resource);
      ++props;
    }
  }
  {
    const size_t first = props_map.collision_meshes.size();
    props_map.collision_meshes.resize(first + bakes.size());
    jobs_parallel_for(bakes.size(), [&](size_t i) {
      props_map.collision_meshes[first + i] = bake_static_mesh(*bakes[i].mesh, bakes[i].pose);
    });
  }
  props_map.resources.assign(used_resources.begin(), used_resources.end());
  if (!lights.empty()) {
    props_map.lights = std::make_shared<const std::vector<SceneryLight>>(std::move(lights));
    jobs_printf("[scene] ground 0x%x scenery lights=%zu\n", map.render_id,
                props_map.lights->size());
  }
  preload_meshes(props_map.resources);
  for (const auto& [near_id, pair] : proxy_pairs) {
    if (pair.conflict) continue;
    const auto near_mesh = geometry(near_id);
    auto far_mesh = geometry(pair.far_id);
    if (!near_mesh || !far_mesh || near_mesh == far_mesh) continue;
    // Render-space matrices mirror Z: flip the terms that mix Z with X/Y.
    auto relative = pair.relative;
    for (int col = 0; col < 4; ++col)
      for (int row = 0; row < 4; ++row)
        if ((col == 2) != (row == 2)) relative[col * 4 + row] *= -1.f;
    std::unique_lock lock(g_mesh_mutex);
    g_shadow_proxies[near_mesh.get()] = {near_mesh, {std::move(far_mesh), relative}};
  }
  for (auto& [key, cell] : cells) {
    std::array<float, 3> lower, upper;
    lower.fill(std::numeric_limits<float>::infinity());
    upper.fill(-std::numeric_limits<float>::infinity());
    std::erase_if(cell.props, [](const GroundProp& prop) { return !geometry(prop.render_id); });
    for (uint32_t index = 0; index < cell.props.size(); ++index)
      if (cell.props[index].dormant >= 0)
        props_map.dormant[static_cast<size_t>(cell.props[index].dormant)].props.push_back(
            {&cell, index});
    for (auto& prop : cell.props) {
      const auto mesh = geometry(prop.render_id);
      std::array<float, 3> center{}, half{};
      for (int axis = 0; axis < 3; ++axis) {
        center[axis] = (mesh->info.bbox_min[axis] + mesh->info.bbox_max[axis]) * mesh->position_scale * .5f;
        half[axis] = (mesh->info.bbox_max[axis] - mesh->info.bbox_min[axis]) * mesh->position_scale * .5f;
      }
      prop.center = transform_point(prop.pose, center);
      prop.radius = std::hypot(half[0], half[1], half[2]);
      for (int axis = 0; axis < 3; ++axis) {
        lower[axis] = std::min(lower[axis], prop.center[axis] - prop.radius);
        upper[axis] = std::max(upper[axis], prop.center[axis] + prop.radius);
      }
    }
    // LOD radius of each placement: the sphere around its origin that holds
    // every one of its LOD renders, so all its levels switch together.
    for (const auto& prop : cell.props) {
      if (prop.lod_index < 0) continue;
      auto& entry = props_map.lods[static_cast<size_t>(prop.lod_index)];
      const float dx = prop.center[0] - entry.center[0], dy = prop.center[1] - entry.center[1],
                  dz = prop.center[2] - entry.center[2];
      entry.radius = std::max(entry.radius, std::sqrt(dx * dx + dy * dy + dz * dz) + prop.radius);
    }
    if (cell.props.empty()) continue;
    for (int axis = 0; axis < 3; ++axis) cell.center[axis] = (lower[axis] + upper[axis]) * .5f;
    cell.radius = .5f * std::hypot(upper[0] - lower[0], upper[1] - lower[1], upper[2] - lower[2]);
  }
  std::unordered_set<uint32_t> batchable;
  for (const auto id : props_map.resources) {
    const auto mesh = geometry(id);
    if (mesh && !ground_prop_is_night(*g_resources, id) && prop_mesh_batchable(*mesh))
      batchable.insert(id);
  }
  std::vector<GroundPropCell*> jobs;
  jobs.reserve(cells.size());
  for (auto& [key, cell] : cells)
    if (!cell.props.empty()) jobs.push_back(&cell);
  jobs_parallel_for(jobs.size(), [&](size_t job) { build_prop_batches(*jobs[job], batchable); });
  props_map.unbatched_cells.clear();
  for (const auto& [key, cell] : cells)
    if (!cell.unbatched.empty()) props_map.unbatched_cells.push_back(&cell);
  // Persistent batch layout (#260): a slot per batchable mesh of this map.
  {
    std::unordered_map<uint32_t, uint32_t> slot_of;
    for (auto& [key, cell] : cells)
      for (auto& batch : cell.batches) {
        const auto [found, added] =
            slot_of.try_emplace(batch.render_id, static_cast<uint32_t>(props_map.batch_ids.size()));
        if (added) {
          props_map.batch_ids.push_back(batch.render_id);
          props_map.batch_geometry.push_back(geometry(batch.render_id));
        }
        batch.slot = found->second;
        if (std::any_of(batch.indices.begin(), batch.indices.end(),
                        [&](uint32_t i) { return cell.props[i].dormant >= 0; }))
          props_map.movable_meshes.insert(props_map.batch_geometry[batch.slot].get());
      }
    std::unordered_map<uint32_t, uint32_t> night_slot_of;
    for (auto& [key, cell] : cells)
      for (auto& prop : cell.props) {
        if (prop.signal) {
          props_map.signals.push_back(&prop);
          continue;
        }
        if (!prop.night_only) continue;
        const auto [found, added] = night_slot_of.try_emplace(
            prop.render_id, static_cast<uint32_t>(props_map.night_ids.size()));
        if (added) {
          props_map.night_ids.push_back(prop.render_id);
          props_map.night_geometry.push_back(geometry(prop.render_id));
        }
        prop.night_slot = static_cast<int32_t>(found->second);
      }
  }
  std::erase_if(cells, [](const auto& entry) { return entry.second.props.empty(); });
  props_map.placements.reset();
  props_map.generation = ++g_prop_generation;
  props_map.prop_count = 0;
  uint32_t cell_slot = 0;
  for (auto& [key, cell] : cells) {
    cell.world_slot = cell_slot++;
    for (auto& prop : cell.props)
      prop.world_slot = static_cast<uint32_t>(props_map.prop_count++);
  }
  merge_static_meshes(props_map.collision_meshes);
  ++props_map.collision_stamp;
  if (!props_map.collision_meshes.empty() || props_map.collision_shapes.size()) {
    ++g_floor_revision;
    g_floor_prepared = false;
  }
  std::printf("[scene] ground props 0x%x placements=%zu renders=%zu "
              "collisionMeshes=%zu collisionShapes=%zu\n",
              map.render_id, map.placements.size(), props,
              props_map.collision_meshes.size(), props_map.collision_shapes.size());
}

bool invert_columns(const float *m, float inv[9]) {
  const float a00 = m[0], a10 = m[1], a20 = m[2];
  const float a01 = m[4], a11 = m[5], a21 = m[6];
  const float a02 = m[8], a12 = m[9], a22 = m[10];
  const float det = a00 * (a11 * a22 - a21 * a12) -
                    a01 * (a10 * a22 - a20 * a12) +
                    a02 * (a10 * a21 - a20 * a11);
  if (std::fabs(det) < 1e-12f)
    return false;
  const float id = 1.f / det;
  inv[0] = (a11 * a22 - a21 * a12) * id;
  inv[1] = (a20 * a12 - a10 * a22) * id;
  inv[2] = (a10 * a21 - a20 * a11) * id;
  inv[3] = (a21 * a02 - a01 * a22) * id;
  inv[4] = (a00 * a22 - a20 * a02) * id;
  inv[5] = (a20 * a01 - a00 * a21) * id;
  inv[6] = (a01 * a12 - a11 * a02) * id;
  inv[7] = (a10 * a02 - a00 * a12) * id;
  inv[8] = (a00 * a11 - a10 * a01) * id;
  return true;
}

bool ray_triangle(const float o[3], const float d[3], const float a[3],
                  const float b[3], const float c[3], float &t) {
  const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
  const float e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
  const float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2],
                      d[0] * e2[1] - d[1] * e2[0]};
  const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
  if (std::fabs(det) < 1e-8f)
    return false;
  const float inv = 1.f / det;
  const float s[3] = {o[0] - a[0], o[1] - a[1], o[2] - a[2]};
  const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
  if (u < 0.f || u > 1.f)
    return false;
  const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2],
                      s[0] * e1[1] - s[1] * e1[0]};
  const float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
  if (v < 0.f || u + v > 1.f)
    return false;
  t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
  return t > 1e-4f;
}

// Ray picks over big meshes (#620). scene_instances_pick tested every
// triangle of each mesh whose box the ray crosses: the Valo City ground
// (about 450,000 triangles over two shells) on every ray, about 6 ms each,
// and traffic casts some every frame to keep new cars out of sight. A mesh
// past kPickGridTriangles gets a grid over its local X/Z, built on its first
// pick or during map loading. A ray tests the cells it crosses, nearest first.
struct PickGrid {
  float lower[2] = {}, cell = 1.f;
  int columns = 1, rows = 1;
  std::vector<uint32_t> start;     // per cell, into triangles; columns * rows + 1
  std::vector<uint32_t> triangles; // first index of each triangle in the mesh
};
constexpr size_t kPickGridTriangles = 4096;
std::mutex g_pick_grid_mutex;
std::unordered_map<const ScxGeometry*,
                   std::pair<std::weak_ptr<const ScxGeometry>, std::shared_ptr<const PickGrid>>>
    g_pick_grids;

std::shared_ptr<const PickGrid> pick_grid(const std::shared_ptr<const ScxGeometry>& mesh) {
  if (!mesh || mesh->indices.size() / 3 < kPickGridTriangles) return nullptr;
  std::lock_guard lock(g_pick_grid_mutex);
  auto& entry = g_pick_grids[mesh.get()];
  // A rejected grid uses direct picks for this mesh's entire lifetime.
  if (entry.first.lock() == mesh) return entry.second;
  entry = {mesh, build_pick_grid(*mesh)};
  return entry.second;
}

static bool needs_ground_pick_grid(const std::shared_ptr<const ScxGeometry>& mesh) {
  // Small tracks and garages can keep lazy picks. At 64K triangles
  // the first ray alone can already cost more than 2 ms.
  constexpr size_t kWarmTriangles = 65536;
  if (!mesh || !mesh->ground_polygons || mesh->indices.size() / 3 < kWarmTriangles ||
      !large_occluder(*mesh)) return false;
  std::lock_guard lock(g_pick_grid_mutex);
  std::erase_if(g_pick_grids, [](const auto& item) { return item.second.first.expired(); });
  return !g_pick_grids.contains(mesh.get());
}

static void publish_ground_pick_grid(const std::shared_ptr<const ScxGeometry>& mesh,
                                     std::shared_ptr<const PickGrid> grid) {
  std::lock_guard lock(g_pick_grid_mutex);
  g_pick_grids[mesh.get()] = {mesh, std::move(grid)};
}

// Pure construction. A worker sees only the immutable mesh and its own
// buffers. The cache and the resources belong to the caller.
static std::shared_ptr<const PickGrid> build_pick_grid(const ScxGeometry& mesh) {
  const auto& pos = mesh.positions;
  const auto& idx = mesh.indices;
  const float scale = mesh.position_scale;
  const size_t count = idx.size() / 3;
  if (idx.size() > UINT32_MAX) return nullptr;
  auto grid = std::make_shared<PickGrid>();
  constexpr float max_coord = std::numeric_limits<float>::max();
  float lo[2] = {max_coord, max_coord}, hi[2] = {-max_coord, -max_coord};
  for (size_t v = 0; v + 2 < pos.size(); v += 3) {
    const float x = pos[v] * scale, z = pos[v + 2] * scale;
    if (!std::isfinite(x) || !std::isfinite(z)) return nullptr;
    lo[0] = std::min(lo[0], x), hi[0] = std::max(hi[0], x);
    lo[1] = std::min(lo[1], z), hi[1] = std::max(hi[1], z);
  }
  if (pos.size() < 3 || !std::isfinite(hi[0] - lo[0]) || !std::isfinite(hi[1] - lo[1]))
    return nullptr;
  // About eight triangles per cell, at most a million cells.
  const float area = std::max((hi[0] - lo[0]) * (hi[1] - lo[1]), 1.f);
  grid->cell = std::max(std::sqrt(area * 8.f / float(count)), .5f);
  if (!std::isfinite(grid->cell)) return nullptr;
  // Limit the dimensions before conversion to int. An area test alone
  // misses long, thin meshes and the extra rows at cell boundaries.
  const auto dimension = [&](int axis) {
    return std::floor(double((hi[axis] - lo[axis]) / grid->cell)) + 1.;
  };
  while (dimension(0) * dimension(1) > 1e6) grid->cell *= 1.5f;
  grid->lower[0] = lo[0];
  grid->lower[1] = lo[1];
  grid->columns = int(dimension(0));
  grid->rows = int(dimension(1));
  const auto span = [&](size_t t, int out[4]) {
    float a[2] = {max_coord, max_coord}, b[2] = {-max_coord, -max_coord};
    for (int k = 0; k < 3; ++k) {
      const size_t vi = size_t(idx[t * 3 + k]) * 3;
      if (vi + 2 >= pos.size()) return false;
      a[0] = std::min(a[0], pos[vi] * scale), b[0] = std::max(b[0], pos[vi] * scale);
      a[1] = std::min(a[1], pos[vi + 2] * scale), b[1] = std::max(b[1], pos[vi + 2] * scale);
    }
    out[0] = std::clamp(int((a[0] - grid->lower[0]) / grid->cell), 0, grid->columns - 1);
    out[1] = std::clamp(int((b[0] - grid->lower[0]) / grid->cell), 0, grid->columns - 1);
    out[2] = std::clamp(int((a[1] - grid->lower[1]) / grid->cell), 0, grid->rows - 1);
    out[3] = std::clamp(int((b[1] - grid->lower[1]) / grid->cell), 0, grid->rows - 1);
    return true;
  };
  grid->start.assign(size_t(grid->columns) * grid->rows + 1, 0);
  // Overlapping giant faces can cover every cell. Bound the expansion
  // before allocating it or overflowing a 32-bit prefix sum. Direct picks
  // still test every face when the index would dwarf the mesh.
  const uint64_t limit = std::min<uint64_t>(UINT32_MAX, std::max<uint64_t>(1u << 20, 32ull * count));
  uint64_t references = 0;
  int cells[4];
  for (size_t t = 0; t < count; ++t) {
    if (!span(t, cells)) continue;
    references += uint64_t(cells[1] - cells[0] + 1) * (cells[3] - cells[2] + 1);
    if (references > limit) return nullptr;
    for (int z = cells[2]; z <= cells[3]; ++z)
      for (int x = cells[0]; x <= cells[1]; ++x) ++grid->start[size_t(z) * grid->columns + x + 1];
  }
  for (size_t c = 1; c < grid->start.size(); ++c) grid->start[c] += grid->start[c - 1];
  grid->triangles.resize(grid->start.back());
  std::vector<uint32_t> fill(grid->start.begin(), grid->start.end() - 1);
  for (size_t t = 0; t < count; ++t)
    if (span(t, cells))
      for (int z = cells[2]; z <= cells[3]; ++z)
        for (int x = cells[0]; x <= cells[1]; ++x)
          grid->triangles[fill[size_t(z) * grid->columns + x]++] = uint32_t(t * 3);
  return grid;
}

// Calls test(first index) for the triangles of the cells the local ray
// o + d t, t in [t0, t1], crosses, cell by cell from the origin. Stops once
// `best` (updated by test) lies within the cells already tested: nothing
// farther can be nearer.
template <class Test>
void pick_grid_walk(const PickGrid& grid, const float o[3], const float d[3], float t0, float t1,
                    const float& best, Test&& test) {
  t0 = std::max(t0, 0.f);
  if (t0 > t1) return;
  const float px = o[0] + d[0] * t0, pz = o[2] + d[2] * t0;
  int x = std::clamp(int(std::floor((px - grid.lower[0]) / grid.cell)), 0, grid.columns - 1);
  int z = std::clamp(int(std::floor((pz - grid.lower[1]) / grid.cell)), 0, grid.rows - 1);
  const int step_x = d[0] > 0 ? 1 : -1, step_z = d[2] > 0 ? 1 : -1;
  const float inf = std::numeric_limits<float>::infinity();
  const auto boundary = [&](int cell, int step, float lower, float origin, float direction) {
    if (std::fabs(direction) < 1e-12f) return inf;
    const float edge = lower + float(cell + (step > 0 ? 1 : 0)) * grid.cell;
    return (edge - origin) / direction;
  };
  float next_x = boundary(x, step_x, grid.lower[0], o[0], d[0]);
  float next_z = boundary(z, step_z, grid.lower[1], o[2], d[2]);
  const float delta_x = std::fabs(d[0]) < 1e-12f ? inf : grid.cell / std::fabs(d[0]);
  const float delta_z = std::fabs(d[2]) < 1e-12f ? inf : grid.cell / std::fabs(d[2]);
  for (;;) {
    const size_t c = size_t(z) * grid.columns + x;
    for (uint32_t i = grid.start[c]; i < grid.start[c + 1]; ++i) test(grid.triangles[i]);
    const float exit = std::min(next_x, next_z);
    if (best <= exit || exit >= t1) return;
    if (next_x < next_z) {
      x += step_x;
      next_x += delta_x;
      if (x < 0 || x >= grid.columns) return;
    } else {
      z += step_z;
      next_z += delta_z;
      if (z < 0 || z >= grid.rows) return;
    }
  }
}

bool scene_instances_pointer_ray(int px, int py, int width, int height,
                                 float origin[3], float direction[3]) {
  if (width <= 0 || height <= 0) return false;
  float at[3], fov = 60.f, zn, zf;
  if (!gameref_world_camera(origin, at, &fov, &zn, &zf)) return false;
  float fx = at[0] - origin[0], fy = at[1] - origin[1], fz = at[2] - origin[2];
  const float fl = std::sqrt(fx*fx + fy*fy + fz*fz);
  if (fl < 1e-4f) return false;
  fx /= fl; fy /= fl; fz /= fl;
  float rx = -fz, rz = fx;
  const float rl = std::sqrt(rx*rx + rz*rz);
  if (rl < 1e-4f) { rx = 1.f; rz = 0.f; }
  else { rx /= rl; rz /= rl; }
  const float tangent = std::tan(fov * 3.14159265f / 360.f);
  const float x = (2.f*px/width - 1.f) * tangent * width/height;
  const float y = (1.f - 2.f*py/height) * tangent;
  direction[0] = fx + rx*x - rz*fy*y;
  direction[1] = fy + (rz*fx - rx*fz)*y;
  direction[2] = fz + rz*x + rx*fy*y;
  const float dl = std::sqrt(direction[0]*direction[0] + direction[1]*direction[1] + direction[2]*direction[2]);
  if (dl < 1e-6f) return false;
  for (int i = 0; i < 3; ++i) direction[i] /= dl;
  return true;
}
void *scene_instances_pick(const float origin[3], const float direction[3], float* point) {
  ScenePickSurface surface;
  if (!scene_instances_pick_surface(origin, direction, &surface))
    return nullptr;
  if (point)
    std::copy(surface.world, surface.world + 3, point);
  return surface.key;
}

namespace {
// The nearest surface of list along the ray (scene_instances_pick_surface).
bool pick_surface_in(const std::vector<SceneInstance> &list, const float origin[3],
                     const float direction[3], ScenePickSurface *surface,
                     float max_distance = 1e9f,
                     std::vector<ScenePicker::Frame> *frames = nullptr) {
  if (!origin || !direction || !surface)
    return false;
  *surface = ScenePickSurface{};
  float screen_up[3] = {0.f, 1.f, 0.f}, eye[3], at[3];
  if (gameref_world_camera(eye, at, nullptr, nullptr, nullptr, screen_up)) {
    float f[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    const float fl2 = f[0]*f[0] + f[1]*f[1] + f[2]*f[2];
    if (fl2 > 1e-8f) {
      const float d = (f[0]*screen_up[0] + f[1]*screen_up[1] + f[2]*screen_up[2]) / fl2;
      for (int k = 0; k < 3; ++k) screen_up[k] -= f[k] * d;
    }
  }
  float best = max_distance;
  void *hit = nullptr;
  for (size_t index = 0; index < list.size(); ++index) {
    const SceneInstance &instance = list[index];
    if (instance.sky || !instance.geometry || !instance.key)
      continue;
    float local_matrix[16];
    float local_inv[9];
    const float *matrix = local_matrix, *inv = local_inv;
    if (frames) {
      // A picker's later rays reuse the matrices of its first (#668).
      auto &frame = (*frames)[index];
      if (!frame.state)
        frame.state = scene_instances_script_matrix(instance.key, frame.matrix) &&
                              invert_columns(frame.matrix, frame.inverse)
                          ? 1 : 2;
      if (frame.state != 1)
        continue;
      matrix = frame.matrix;
      inv = frame.inverse;
    } else if (!scene_instances_script_matrix(instance.key, local_matrix) ||
               !invert_columns(local_matrix, local_inv)) {
      continue;
    }
    const float scale = instance.geometry->position_scale;
    const ScxMeshInfo &info = instance.geometry->info;
    const float lx = origin[0] - matrix[12];
    const float ly = origin[1] - matrix[13];
    const float lz = origin[2] - matrix[14];
    const float o[3] = {inv[0] * lx + inv[3] * ly + inv[6] * lz,
                        inv[1] * lx + inv[4] * ly + inv[7] * lz,
                        inv[2] * lx + inv[5] * ly + inv[8] * lz};
    const float d[3] = {
        inv[0] * direction[0] + inv[3] * direction[1] + inv[6] * direction[2],
        inv[1] * direction[0] + inv[4] * direction[1] + inv[7] * direction[2],
        inv[2] * direction[0] + inv[5] * direction[1] + inv[8] * direction[2]};
    float tmin = -1e9f, tmax = 1e9f;
    bool miss = false;
    for (int axis = 0; axis < 3 && !miss; ++axis) {
      float lo = info.bbox_min[axis] * scale - 0.015f;
      float hi = info.bbox_max[axis] * scale + 0.015f;
      if (lo > hi)
        std::swap(lo, hi);
      if (std::fabs(d[axis]) < 1e-8f) {
        miss = o[axis] < lo || o[axis] > hi;
        continue;
      }
      float t1 = (lo - o[axis]) / d[axis];
      float t2 = (hi - o[axis]) / d[axis];
      if (t1 > t2)
        std::swap(t1, t2);
      tmin = std::max(tmin, t1);
      tmax = std::min(tmax, t2);
      miss = tmin > tmax;
    }
    // The chassis box contains the doors and the wheels. Rejecting on the
    // box entry kept every child behind the body. The surface decides.
    if (miss || tmax < 0.f || tmin >= best)
      continue;
    const auto &pos = instance.geometry->positions;
    const auto &idx = instance.geometry->indices;
    bool triangle = false;
    const auto test = [&](size_t i) {
      if (i + 2 >= idx.size()) return;
      float v[3][3];
      for (int k = 0; k < 3; ++k) {
        const size_t vi = static_cast<size_t>(idx[i + k]) * 3;
        if (vi + 2 >= pos.size()) return;
        v[k][0] = pos[vi] * scale;
        v[k][1] = pos[vi + 1] * scale;
        v[k][2] = pos[vi + 2] * scale;
      }
      float t = 0.f;
      if (ray_triangle(o, d, v[0], v[1], v[2], t) && t < best) {
        best = t;
        hit = instance.key;
        triangle = true;
        // Face normal turned toward the viewer: winding is not a reliable
        // side once the render reflection and mirrored parts are involved.
        const float e1[3] = {v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]};
        const float e2[3] = {v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]};
        float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                      e1[0] * e2[1] - e1[1] * e2[0]};
        const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        const float side = n[0] * d[0] + n[1] * d[1] + n[2] * d[2] > 0.f ? -1.f : 1.f;
        surface->geometry = instance.geometry;
        surface->paint_slot = instance.paint_slot;
        surface->mirrored = matrix[0] * (matrix[5]*matrix[10] - matrix[6]*matrix[9])
                          - matrix[4] * (matrix[1]*matrix[10] - matrix[2]*matrix[9])
                          + matrix[8] * (matrix[1]*matrix[6] - matrix[2]*matrix[5]) < 0.f;
        for (int k = 0; k < 3; ++k) {
          surface->screen_up[k] = inv[k] * screen_up[0] + inv[3+k] * screen_up[1] + inv[6+k] * screen_up[2];
          surface->world_up[k] = screen_up[k];
          surface->local[k] = o[k] + d[k] * t;
          surface->normal[k] = nl > 0.f ? side * n[k] / nl : 0.f;
        }
        for (int k = 0; k < 3; ++k)
          surface->world_normal[k] = matrix[k] * surface->normal[0] +
                                     matrix[4 + k] * surface->normal[1] +
                                     matrix[8 + k] * surface->normal[2];
      }
    };
    if (const auto grid = pick_grid(instance.geometry))
      pick_grid_walk(*grid, o, d, tmin, tmax, best, test);
    else
      for (size_t i = 0; i + 2 < idx.size(); i += 3) test(i);
    if (!triangle && idx.empty() && tmin >= 0.f && tmin < best) {
      best = tmin;
      hit = instance.key;
      surface->geometry = nullptr;
      surface->paint_slot = -1;
    }
  }
  if (!hit)
    return false;
  surface->key = hit;
  for (int i = 0; i < 3; ++i) surface->world[i] = origin[i] + direction[i] * best;
  return true;
}

// The static occluders for traffic's view rays (#620): the world list without
// cars, characters and meshes under 6 m across, collected again only when the world or its collision
// changes. Collecting the world for each ray cost about 3 ms.
// The map's collision changing collects it again at once; a floor mesh
// moving (a knocked prop, a loose part: every frame in a busy career, #660)
// at most every 2 s, so a large moving object is not left out for long.
struct StaticPickList {
  void *world = nullptr;
  uint64_t static_revision = UINT64_MAX, floor_revision = UINT64_MAX;
  double collected = -1e9;  // host_clock_seconds() (#772)
  std::vector<SceneInstance> list;
} g_static_pick;
}  // namespace

bool scene_instances_pick_surface(const float origin[3], const float direction[3],
                                  ScenePickSurface *surface) {
  return pick_surface_in(scene_instances_collect_root(g_world), origin, direction, surface);
}

void *ScenePicker::pick(const float origin[3], const float direction[3], float max_distance,
                        float *point) {
  if (!collected_) {
    list_ = collect_pick_root(g_world, PickSet::All);
    frames_.assign(list_.size(), {});
    collected_ = true;
  }
  ScenePickSurface surface;
  if (!pick_surface_in(list_, origin, direction, &surface, max_distance, &frames_))
    return nullptr;
  if (point)
    std::copy(surface.world, surface.world + 3, point);
  return surface.key;
}

void *scene_instances_pick_static(const float origin[3], const float direction[3], float *point) {
  const double now = host_clock_seconds();
  if (g_static_pick.world != g_world || g_static_pick.static_revision != g_static_revision ||
      (g_static_pick.floor_revision != g_floor_revision &&
       now - g_static_pick.collected >= 2)) {
    g_static_pick.list = collect_pick_root(g_world, PickSet::TrafficOccluders);
    g_static_pick.world = g_world;
    g_static_pick.static_revision = g_static_revision;
    g_static_pick.floor_revision = g_floor_revision;
    g_static_pick.collected = now;
  }
  ScenePickSurface surface;
  if (!pick_surface_in(g_static_pick.list, origin, direction, &surface))
    return nullptr;
  if (point)
    std::copy(surface.world, surface.world + 3, point);
  return surface.key;
}

std::vector<ScenePaintTarget> scene_instances_paint_targets(const float world[3], float radius) {
  std::vector<ScenePaintTarget> out;
  if (!world)
    return out;
  for (const SceneInstance &instance : scene_instances_collect_root(g_world)) {
    if (instance.sky || !instance.geometry || !instance.key || instance.paint_slot < 0)
      continue;
    ScenePaintTarget target;
    if (!scene_instances_script_matrix(instance.key, target.matrix) ||
        !invert_columns(target.matrix, target.inverse))
      continue;
    const float *m = target.matrix, *inv = target.inverse;
    const float p[3] = {world[0] - m[12], world[1] - m[13], world[2] - m[14]};
    const float scale = instance.geometry->position_scale;
    const ScxMeshInfo &info = instance.geometry->info;
    bool near = true;
    for (int k = 0; k < 3 && near; ++k) {
      const float local = inv[k] * p[0] + inv[3 + k] * p[1] + inv[6 + k] * p[2];
      float lo = info.bbox_min[k] * scale, hi = info.bbox_max[k] * scale;
      if (lo > hi)
        std::swap(lo, hi);
      near = local >= lo - radius && local <= hi + radius;
    }
    if (!near)
      continue;
    target.key = instance.key;
    target.geometry = instance.geometry;
    target.paint_slot = instance.paint_slot;
    target.mirrored = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[4] * (m[1] * m[10] - m[2] * m[9]) +
                      m[8] * (m[1] * m[6] - m[2] * m[5]) < 0.f;
    out.push_back(std::move(target));
  }
  return out;
}

void scene_visit_gc_roots(const GcRootVisitor& visit) {
  visit(g_world); visit(g_sky);
}
} // namespace slrr
