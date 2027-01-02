#include "../src/render/bgfx_lib_backend.hpp"
#include "../src/render/depth_cell_mesh.hpp"
#include "../src/render/ground_clusters.hpp"
#include "../src/render/prop_visibility.hpp"
#include "../src/render/scene_mesh_data.hpp"
#include "rpk_fixture.hpp"
#include "slrr/gameref.hpp"
#include "slrr/part_runtime.hpp"
#include <bx/math.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string_view>
#include <vector>
using namespace slrr;

static ScxGeometry fixture() {
  ScxGeometry g;
  g.info.ok = true;
  g.info.version = 4;
  g.info.groups = 3;
  g.position_scale = 1;
  g.ground_polygons = true;
  g.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  g.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1};
  g.uvs = {0, 0, 1, 0, 0, 1};
  g.uv2 = g.uvs;
  g.uv3 = g.uvs;
  g.vertex_colors = {0xffffffff, 0xff00ff00, 0xffff0000};
  g.skin_weights = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
  g.skin_bones.resize(12);
  g.indices = {0, 1, 2, 2, 1, 0, 1, 2, 0};
  for (uint32_t i = 0; i < 3; ++i) {
    ScxGroup group;
    group.index_start = i * 3;
    group.index_count = 3;
    group.texture_index = i == 1 ? 1 : 0;
    g.groups.push_back(group);
  }
  return g;
}
static void metadata_and_materials() {
  auto g = fixture();
  g.textures = {"maps/textures/CenTers.DDS", "maps\\textures\\Cross.dds",
                "crossing.dds", "parkolo01.dds", "grass.dds", "wall.dds"};
  const auto original = g.indices;
  auto plain = prepare_scene_mesh(g, false);
  SLRR_REQUIRE(plain.metadata.index_count == 9 &&
               plain.metadata.vertex_count == 3);
  SLRR_REQUIRE(&plain.indices(g) == &g.indices && plain.merged_indices.empty());
  auto merged = prepare_scene_mesh(g, true);
  SLRR_REQUIRE(merged.metadata.pavement == std::vector<float>({1, 1, 0, .55f, 0, 0}));
  SLRR_REQUIRE(plain.metadata.pavement == merged.metadata.pavement);
  auto prop = g;
  prop.ground_polygons = false;
  SLRR_REQUIRE(SceneMeshData(prop).pavement.empty());
  SLRR_REQUIRE(merged.metadata.groups.size() == 2);
  SLRR_REQUIRE(merged.indices(g) ==
               std::vector<uint32_t>({0, 1, 2, 1, 2, 0, 2, 1, 0}));
  SLRR_REQUIRE(merged.metadata.groups[0].index_count == 6 &&
               merged.metadata.groups[1].index_start == 6);
  SLRR_REQUIRE(g.indices == original && g.groups.size() == 3);
  for (auto version : {3u, 4u}) {
    g.info.version = version;
    g.groups[0].material_flags = version == 3 ? 0x101 : 0x40000000;
    auto blend = prepare_scene_mesh(g, true);
    SLRR_REQUIRE(blend.merged_indices.empty() &&
                 blend.metadata.groups.size() == 3);
    g.groups[0].material_flags = 0;
  }
  g.groups[1].index_count = 100;
  SLRR_REQUIRE(prepare_scene_mesh(g, true).merged_indices.empty());
}
static void shadow_material_ranges() {
  SceneMeshData implicit;implicit.index_count=3;
  const auto implicit_ranges=shadow_draw_groups(implicit);
  SLRR_REQUIRE(implicit_ranges.size()==1 && implicit_ranges[0].index_count==3);
  SLRR_REQUIRE(!shadow_has_cutout(implicit, implicit_ranges));
  ScxGeometry g;g.info.version=4;
  for(unsigned i=0;i<8;++i) {
    ScxGroup group;group.index_start=i*3;group.index_count=3;group.texture_index=uint16_t(i);
    if(i==2) group.material_flags=0x40000000u;
    if(i>=4){group.material_flags=0x20000000u;group.texture_index=2;group.alpha_reference=i<6?128:64;}
    if(i==7) group.base_map.channel=1;
    g.groups.push_back(group);
  }
  const auto ranges=shadow_draw_groups(SceneMeshData(g));
  SLRR_REQUIRE(ranges.size()==5);
  SLRR_REQUIRE(shadow_has_cutout(SceneMeshData(g), ranges));
  auto opaque = g;
  opaque.groups.resize(4);  // includes a blended section with no shadow
  const SceneMeshData solid(opaque);
  SLRR_REQUIRE(!shadow_has_cutout(solid, shadow_draw_groups(solid)));
  SLRR_REQUIRE(ranges[0].index_start==0 && ranges[0].index_count==6);
  SLRR_REQUIRE(ranges[1].index_start==9 && ranges[1].index_count==3);
  SLRR_REQUIRE(ranges[2].index_start==12 && ranges[2].index_count==6 && ranges[2].alpha_reference==128);
  SLRR_REQUIRE(ranges[3].alpha_reference==64 && ranges[4].base_map.channel==1);
  SLRR_REQUIRE(g.groups.size()==8 && g.groups[0].index_count==3);
}

static void depth_cell_positions() {
  // Vertex 3 is encountered before its copy 0. Signed zero and a single
  // step above 1 must stay distinct. The final position is unreferenced.
  const std::vector<float> xyz{0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0,
                               -0.f, 0, 0, 1.f + std::numeric_limits<float>::epsilon(), 0, 0, 9, 9, 9};
  const std::vector<uint32_t> raw{3, 1, 2, 2, 1, 0, 4, 5, 3};
  const auto mesh = weld_depth_positions(xyz, raw);
  SLRR_REQUIRE(mesh.source_vertices == 6);
  SLRR_REQUIRE(mesh.vertices == std::vector<uint32_t>({3, 1, 2, 4, 5}));
  SLRR_REQUIRE(mesh.indices == std::vector<uint32_t>({0, 1, 2, 2, 1, 0, 3, 4, 0}));
  for (size_t i = 0; i < raw.size(); ++i) {
    const auto source = mesh.vertices[mesh.indices[i]];
    SLRR_REQUIRE(std::memcmp(&xyz[source * 3], &xyz[raw[i] * 3], 3 * sizeof(float)) == 0);
  }
  for (uint32_t bad : {7u, UINT32_MAX}) {
    const auto invalid = weld_depth_positions(xyz, {3, 1, 2, 0, 1, bad});
    SLRR_REQUIRE(invalid.vertices.empty() && invalid.indices.empty());
  }
  SLRR_REQUIRE(weld_depth_positions(xyz, {}).indices.empty());

  // Keep the dense IDs in 32 bits until the whole cell is assembled.
  // UV splits can put the raw vertex count on either side of 65535.
  std::vector<float> wide;
  std::vector<uint32_t> seam;
  for (uint32_t i = 0; i <= UINT16_MAX; ++i) {
    wide.insert(wide.end(), {float(i), 0.f, 0.f});
    seam.push_back(i);
  }
  seam.insert(seam.end(), {1, 0});
  const auto full = weld_depth_positions(wide, seam);
  SLRR_REQUIRE(full.vertices.size() == 65536 && full.indices == seam);
  wide[UINT16_MAX * 3] = 1.f;
  const auto joined = weld_depth_positions(wide, seam);
  SLRR_REQUIRE(joined.vertices.size() == 65535 && joined.indices[UINT16_MAX] == 1);
}

struct GroundVertex { float x, y, z; };
using GroundSpans = std::vector<std::array<uint32_t, 2>>;

static GroundSpans ground_spans(const GroundClusters& clusters, const SceneFrustum& planes,
                                uint32_t start, uint32_t count, uint32_t gap = 0) {
  GroundSpans spans;
  clusters.visible(start, count, planes, gap,
                   [&](uint32_t first, uint32_t size) { spans.push_back({first, size}); });
  return spans;
}

static void prop_visibility_tests() {
  namespace pv = prop_visibility;
  const pv::Matrix clip = {1,0,0,0, 0,1,0,0, 0,0,0,1, 0,0,.05f,0};
  SLRR_REQUIRE(pv::Occluders::supported(clip.data(), 1920, 1080));
  SLRR_REQUIRE(!pv::Occluders::supported(clip.data(), 0, 0));
  auto other = clip;
  other[14] = .001f;
  SLRR_REQUIRE(!pv::Occluders::supported(other.data(), 1920, 1080));
  other[14] = -.1f;
  other[10] = 1.f;
  SLRR_REQUIRE(!pv::Occluders::supported(other.data(), 1920, 1080));
  const pv::Face face{{-8,-8,0}, {8,-8,0}, {0,8,0}, false};
  const pv::Box child{{.1f,0,0}, {.5f,.5f,.5f}, true};
  pv::Matrix wall{}, target{};
  bx::mtxIdentity(wall.data());
  bx::mtxIdentity(target.data());
  wall[14] = 10.f;
  target[14] = 40.f;
  pv::Occluders view(clip.data(), 1920, 1080);
  SLRR_REQUIRE(!view.hidden(child, target));
  view.consider(face, wall);
  SLRR_REQUIRE(view.hidden(child, target));
  auto shifted = target;
  shifted[12] = 15.7f;  // One corner is outside although the centre is inside.
  SLRR_REQUIRE(!view.hidden(child, shifted));
  shifted = target;
  shifted[0] = 40.f;
  SLRR_REQUIRE(!view.hidden(child, shifted));
  shifted[0] = -2.f;
  SLRR_REQUIRE(view.hidden(child, shifted));
  shifted[14] = 12.f;  // Inside the depth guard band.
  SLRR_REQUIRE(!view.hidden(child, shifted));
  shifted[14] = 6.f;
  SLRR_REQUIRE(!view.hidden(child, shifted));
  shifted[14] = std::numeric_limits<float>::quiet_NaN();
  SLRR_REQUIRE(!view.hidden(child, shifted));
  // A reflected one-sided wall faces away. An authored two-sided one
  // can still cover the same target.
  wall[0] = -1.f;
  pv::Occluders mirror(clip.data(), 1920, 1080);
  mirror.consider(face, wall);
  SLRR_REQUIRE(!mirror.hidden(child, target));
  auto two = face;
  two.two_sided = true;
  mirror.consider(two, wall);
  SLRR_REQUIRE(mirror.hidden(child, target));
  // These distances quantise to the same D24 depth. A strict reversed
  // depth test can leave the first object visible.
  wall[0] = wall[5] = 40.f;
  wall[14] = 400.f;
  target[14] = 400.12f;
  pv::Occluders far_wall(clip.data(), 1920, 1080);
  far_wall.consider(face, wall);
  SLRR_REQUIRE(!far_wall.hidden({{}, {}, true}, target));

  // A nearby placement can move across a more distant one but never
  // across a second surface at the same depth.
  struct Tree { pv::Matrix transform; };
  pv::Matrix camera;
  bx::mtxIdentity(camera.data());
  Tree distant{camera}, closer{camera};
  distant.transform[14] = 45.f;
  closer.transform[14] = 4.f;
  Tree tie = closer;
  std::vector<const Tree*> order{&distant, &closer, &tie};
  pv::nearer_first(child, camera.data(), order);
  SLRR_REQUIRE(order[0] == &closer && order[1] == &tie && order[2] == &distant);
  const auto stays = [&](const pv::Box& box) {
    order = {&distant, &closer};
    pv::nearer_first(box, camera.data(), order);
    SLRR_REQUIRE(order[0] == &distant && order[1] == &closer);
  };
  stays({});
  distant.transform[14] = 13.f;  // exactly eight metres between boxes
  stays(child);
  distant.transform[14] = 400.12f;
  closer.transform[14] = 400.f;
  stays(child);
  // Pivot ordering would swap these. The reflected, scaled bounds
  // reach from 12 to 20 m and overlap the other box at 15 m.
  distant.transform[14] = 40.f;
  distant.transform[10] = -8.f;
  closer.transform[14] = 12.f;
  stays({{0,0,3}, {.5f,.5f,.5f}, true});
  distant.transform[10] = 1.f;
  distant.transform[3] = .01f;
  stays(child);
  distant.transform[3] = 0.f;
  distant.transform[14] = std::numeric_limits<float>::infinity();
  stays(child);
  // Turn the camera to face +X. A difference in Z alone no longer matters.
  distant.transform[14] = 80.f;
  camera[0] = camera[10] = 0.f;
  camera[2] = 1.f;
  camera[8] = -1.f;
  stays(child);
  distant.transform[12] = 45.f;
  closer.transform[12] = 4.f;
  pv::nearer_first(child, camera.data(), order);
  SLRR_REQUIRE(order[0] == &closer && order[1] == &distant);

  // Running out of shifts midway through an insertion still leaves
  // exactly one copy of each placement in the list.
  std::array<Tree, 41> trees;
  order.clear();
  for (std::size_t i = 0; i < trees.size(); ++i) {
    trees[i].transform = camera;
    trees[i].transform[12] = i < 21 ? 80.f : 4.f;
    order.push_back(&trees[i]);
  }
  pv::nearer_first(child, camera.data(), order);
  SLRR_REQUIRE(order.front() == &trees[21]);
  SLRR_REQUIRE(order.back() == &trees.back());
  for (const auto& tree : trees)
    SLRR_REQUIRE(std::count(order.begin(), order.end(), &tree) == 1);
}

static void ground_visibility() {
  const std::vector<GroundVertex> vertices{{-4, 0, 0}, {-3, 0, 1}, {-4, 1, 0},
                                           {4, 0, 0}, {3, 0, 1}, {4, 1, 0}};
  constexpr uint32_t block = 64 * 3;
  std::vector<uint32_t> indices{0, 1, 2};
  for (const uint32_t base : {0u, 3u, 3u, 0u, 3u})
    for (uint32_t i = 0; i < block; ++i) indices.push_back(base + i % 3);
  indices.insert(indices.end(), {0, 1, 2});
  std::vector<ScxGroup> groups(2);
  groups[0].index_count = groups[1].index_start = 3;
  const uint32_t count = groups[1].index_count = 5 * block + 3;
  GroundClusters clusters;
  clusters.build(vertices, indices, groups);
  SLRR_REQUIRE(!clusters.empty());
  SceneFrustum right{};
  right[0] = {1, 0, 0, 0};
  SLRR_REQUIRE(ground_spans(clusters, right, 0, 3).empty());
  const GroundSpans split{{3 + block, 2 * block}, {3 + 4 * block, block}};
  const GroundSpans joined{{3 + block, 4 * block}};
  SLRR_REQUIRE(ground_spans(clusters, right, 3, count) == split);
  SLRR_REQUIRE(ground_spans(clusters, right, 3, count, 64) == split);
  SLRR_REQUIRE(ground_spans(clusters, right, 3, count, 65) == joined);
  SLRR_REQUIRE(ground_spans(clusters, right, 3, count, UINT32_MAX) == joined);
  SceneFrustum left{};
  left[0] = {-1, 0, 0, 0};
  const GroundSpans tail{{3, block}, {3 + 3 * block, block}, {3 + 5 * block, 3}};
  SLRR_REQUIRE(ground_spans(clusters, left, 3, count) == tail);
  // No single corner is in this slab. The triangle still crosses it.
  SceneFrustum slab{};
  slab[0] = {1, 0, 0, 1};
  slab[1] = {-1, 0, 0, 1};
  clusters.build(vertices, {0, 3, 2}, {});
  const GroundSpans whole{{0, 3}};
  SLRR_REQUIRE(ground_spans(clusters, slab, 0, 3) == whole);
  // An unfamiliar range and a failed rebuild preserve the caller's draw.
  const GroundSpans unknown{{UINT32_MAX - 2, 9}};
  SLRR_REQUIRE(ground_spans(clusters, right, UINT32_MAX - 2, 9) == unknown);
  SLRR_REQUIRE(ground_spans(clusters, right, 0, 0).empty());
  clusters.build(vertices, {0, 1, 99}, {});
  SLRR_REQUIRE(clusters.empty() && ground_spans(clusters, right, 0, 3) == whole);
  groups[1].index_count = UINT32_MAX;
  clusters.build(vertices, indices, groups);
  SLRR_REQUIRE(clusters.empty());
  groups[1].index_count = 2;
  clusters.build(vertices, indices, groups);
  SLRR_REQUIRE(clusters.empty());
}

static void ground_transforms() {
  // Mirrored, non-uniformly scaled and rotated. The final renderer-space
  // vertex (-2, .5, 3) maps to (-1, -12, 6). A point-sized bound is valid.
  float matrix[16] = {0, 3, 0, 0, 0, 0, 4, 0, -2, 0, 0, 0, 5, -6, 4, 1};
  std::vector<GroundVertex> points{{-2, .5f, 3}};
  GroundClusters clusters;
  clusters.build(points, {0, 0, 0}, {});
  SceneFrustum world{};
  world[3] = {2, -3, 6, -70};  // normal length 7
  const auto kept = [&](float padding) {
    const auto local = ground_local_frustum(world, matrix, padding);
    return ground_spans(clusters, local, 0, 3).size() == 1;
  };
  SLRR_REQUIRE(kept(0));
  world[3][3] = -70.35f;
  SLRR_REQUIRE(!kept(0) && !kept(.04f) && kept(.05f));
  SLRR_REQUIRE(!ground_spans(clusters, ground_local_frustum(world, nullptr, 0), 0, 3).empty());
  matrix[1] = matrix[6] = matrix[8] = 0;
  SLRR_REQUIRE(kept(0));
  matrix[12] = std::numeric_limits<float>::infinity();
  SLRR_REQUIRE(kept(0));
  points[0].x = std::numeric_limits<float>::quiet_NaN();
  clusters.build(points, {0, 0, 0}, {});
  SLRR_REQUIRE(clusters.empty());
}

static void ground_depth_order() {
  const std::vector<GroundVertex> vertices{{4, 0, 0}, {5, 0, 0}, {4, 1, 0},
                                          {-4, 0, 0}, {-3, 0, 0}, {-4, 1, 0}};
  // The two negative-X triangles share a key but have opposite winding.
  std::vector<uint32_t> original, expected;
  for (int i = 0; i < 24; ++i) {
    original.insert(original.end(), {0, 1, 2, 4, 3, 5, 3, 4, 5});
    expected.insert(expected.end(), {4, 3, 5, 3, 4, 5});
  }
  for (int i = 0; i < 24; ++i) expected.insert(expected.end(), {0, 1, 2});
  const uint32_t count = uint32_t(original.size());
  const auto opaque = original;
  for (int i = 0; i < 2; ++i) {
    original.insert(original.end(), opaque.begin(), opaque.end());
    expected.insert(expected.end(), opaque.begin(), opaque.end());
  }
  std::vector<ScxGroup> groups(3);
  for (uint32_t i = 0; i < 3; ++i) {
    groups[i].index_start = i * count;
    groups[i].index_count = count;
  }
  for (int version : {3, 4}) {
    groups[1].material_flags = version == 3 ? 1u : 0x20000000u;
    groups[2].material_flags = version == 3 ? 0x101u : 0x40000000u;
    auto sorted = original;
    GroundClusters::sort_depth(vertices, sorted, groups, version);
    SLRR_REQUIRE(sorted == expected);
  }
  auto invalid = original;
  invalid.back() = UINT32_MAX;
  const auto before = invalid;
  GroundClusters::sort_depth(vertices, invalid, groups, 4);
  SLRR_REQUIRE(invalid == before);
}

static size_t payload_bytes(const ScxGeometry &g) {
  return (g.positions.size() + g.normals.size() + g.uvs.size() + g.uv2.size() +
          g.uv3.size() + g.skin_weights.size()) *
             sizeof(float) +
         (g.indices.size() + g.vertex_colors.size()) * sizeof(uint32_t) +
         g.skin_bones.size() * sizeof(uint16_t);
}
static void real_asset_metadata() {
  Fixture f;
  f.packs.set_root(fs::absolute("game").string());
  f.packs.open_all();
  scene_instances_set_resources(&f.packs);
  size_t saved = 0;
  const auto city = f.packs.open_lib("maps/city.rpk");
  const auto map =
      scene_instances_ground_map(f.packs, RpkIndex::make_full_id(city, 1));
  auto source = map.poly;
  SLRR_REQUIRE(source && source->info.ok && !source->indices.empty());
  auto prepared = prepare_scene_mesh(*source, true);
  SLRR_REQUIRE(prepared.metadata.vertex_count == source->positions.size() / 3);
  saved += payload_bytes(*source);
  for (const char *path :
       {"game/cars/racers/Baiern_data/meshes/chassis.scx",
        "game/objects/meshes/area_205_egyedi/area_205_egyedi.scx"}) {
    auto mesh = load_scx_geometry(path);
    SLRR_REQUIRE(mesh.info.ok);
    const auto *positions = mesh.positions.data();
    const auto indices = mesh.indices;
    auto upload = prepare_scene_mesh(mesh, true);
    SLRR_REQUIRE(mesh.positions.data() == positions && mesh.indices == indices);
    SLRR_REQUIRE(upload.metadata.index_count == upload.indices(mesh).size());
    saved += payload_bytes(mesh);
  }
  std::printf(
      "real assets: %zu bytes of duplicate vertex/index/skin arrays avoided\n",
      saved);
  SLRR_REQUIRE(saved > 1024 * 1024);
  scene_instances_set_resources(nullptr);
}
namespace slrr {
struct SceneMeshCacheRegression {
  static void check_plate_views(LibBgfxBackend& b) {
    auto& frame = b.osd_frame_;
    frame.flags = {0};
    auto& plate = frame.widgets.emplace_back();
    plate.x = plate.y = 0.f;
    plate.half_w = plate.half_h = 0.5f;
    auto& slot = b.previews_.emplace_back().viewport;
    slot.vp_x = slot.vp_y = 0.4f;
    slot.vp_w = slot.vp_h = 0.2f;
    slot.vp_pri = 12;
    auto under = [&] { SLRR_REQUIRE(b.osd_plate_view(plate) == b.kOsdUnder); };
    auto over = [&] { SLRR_REQUIRE(b.osd_plate_view(plate) == b.kOsdView); };

    frame.page_background_layer = plate.layer = 18;
    over();  // the GPS bezel covers the inset, even on the lowest plate
    frame.page_background_layer = 5;
    plate.layer = 10;
    under();  // catalog
    frame.flags[0] = LibBgfxBackend::FrameOsd::kModal;
    over();  // BUY PART
    frame.flags[0] = 0;
    slot.vp_pri = plate.layer = 15;
    under();  // garage parts strip shares its viewport with the slots
    slot.vp_x = 0.745f;
    over();  // less than one percent of the screen overlaps
    slot.vp_x = 0.8f;
    over();
    slot.vp_x = 0.4f;
    plate.half_w = plate.half_h = 1.f;
    over();  // fullscreen dialog
    plate.layer = frame.page_background_layer;
    under(); // fullscreen page, regardless of lower text layers

    plate.half_w = plate.half_h = 0.5f;
    plate.layer = 18;
    b.previews_.push_back(b.previews_.front());
    b.previews_.back().viewport.vp_pri = 19;
    under();  // one higher camera wins, in either order
    std::swap(b.previews_.front(), b.previews_.back());
    under();
    b.previews_.clear();
    over();
    frame = {};
  }
  static void gpu(LibBgfxBackend &b) {
    b.run_submission([&b] {
      check_scene_uvs(b);
      check_cache(b);
    });
  }
  static void check_scene_uvs(LibBgfxBackend &b) {
    // The garage shell goes through draw_scene instead of draw_instance.
    auto scene = fixture();
    scene.groups.resize(1);
    scene.groups[0].base_map.scale_v = 2.f;
    scene.groups[0].base_map.offset_u = .25f;
    scene.groups[0].mix_map.scale_u = .5f;
    scene.groups[0].mix_map.offset_v = -.5f;
    b.set_scx_geometry(std::move(scene));
    constexpr auto view = LibBgfxBackend::kWorldView;
    b.set_view_sequential(view);
    const auto draws = b.view_draws_[view];
    {
      LibBgfxBackend::BindingScope scope(b, view);
      b.draw_scene(view);
      const auto &state = b.main_bind_;
      const auto check = [&](bgfx::UniformHandle handle, std::array<float, 4> expected) {
        SLRR_REQUIRE(handle.idx < state.uniform_values.size());
        const auto &slot = state.uniform_values[handle.idx];
        SLRR_REQUIRE(slot.generation == state.uniform_generation);
        SLRR_REQUIRE(std::equal(expected.begin(), expected.end(), slot.value.begin()));
      };
      SLRR_REQUIRE(b.view_draws_[view] == draws + 1);
      check(b.u_mesh_base_uv_, {1.f, 2.f, .25f, 0.f});
      check(b.u_mesh_mix_uv_, {.5f, 1.f, 0.f, -.5f});
    }
    b.clear_scene();
  }
  static void check_implicit_group(LibBgfxBackend &b, LibBgfxBackend::ScenePart &part) {
    constexpr auto view = LibBgfxBackend::kWorldView;
    SceneInstance instance;
    instance.geometry = part.source;
    bx::mtxIdentity(instance.transform.data());
    SLRR_REQUIRE(bgfx::isValid(b.u_mesh_base_uv_) && bgfx::isValid(b.u_mesh_mix_uv_));
    // An implicit group needs the same two UV writes as an explicit identity
    // group. Disable skipping so duplicate writes are visible in Release too.
    const bool cache = b.uniform_cache_;
    b.uniform_cache_ = false;
    const auto draws = b.view_draws_[view];
    const auto before = b.main_bind_.uniform_sets;
    b.draw_instance(view, instance, instance.transform.data(), false, 0);
    const auto after_implicit = b.main_bind_.uniform_sets;
    const auto implicit_draws = b.view_draws_[view] - draws;
    auto &group = part.geo.groups.emplace_back();
    group.index_count = static_cast<uint32_t>(part.geo.index_count);
    group.texture_index = 0;
    b.draw_instance(view, instance, instance.transform.data(), false, 0);
    part.geo.groups.pop_back();
    b.uniform_cache_ = cache;
    const auto implicit_sets = after_implicit - before;
    const auto explicit_sets = b.main_bind_.uniform_sets - after_implicit;
    SLRR_REQUIRE(implicit_draws == 1 && b.view_draws_[view] == draws + 2);
    SLRR_REQUIRE(implicit_sets > 0 && implicit_sets == explicit_sets);
  }
  static void check_cache(LibBgfxBackend &b) {
    {
      // A preview may acquire replacements after all of its meshes
      // are resident. Keep successful uploads and retry a late file.
      FixtureDirectory dir;
      const auto a = (dir.root / "tile a.tga").string();
      const auto b_path = (dir.root / "tile b.tga").string();
      const auto late = (dir.root / "tile c.tga").string();
      const auto write_tile = [](const std::string& path) {
        const uint8_t tga[] = {0,0,2,0,0,0,0,0,0,0,0,0,1,0,1,0,24,0,0,255,0};
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(tga), sizeof(tga));
        SLRR_REQUIRE(file.good());
      };
      const auto initial = b.osd_tex_.size();
      write_tile(a);
      write_tile(b_path);
      b.warm_preview_files_ = {a, b_path, late, "paint:ffff0010"};
      b.warm_residency();
      SLRR_REQUIRE(b.osd_tex_.size() == initial + 2 && !b.osd_tex_.contains(late));
      const auto first = b.osd_tex_.at(a);
      SLRR_REQUIRE(first.idx != b.white_tex_.idx && b.tex_for_osd_icon(a).idx == first.idx);
      SLRR_REQUIRE(b.osd_tex_.at(b_path).idx != first.idx);
      write_tile(late);
      b.warm_residency();
      SLRR_REQUIRE(b.osd_tex_.size() == initial + 3 && b.osd_tex_.at(a).idx == first.idx);
      SLRR_REQUIRE(b.osd_tex_.at(late).idx != b.white_tex_.idx);
      b.warm_preview_files_.clear();
    }
    auto source = std::make_shared<ScxGeometry>(fixture());
    const auto *vertices = source->positions.data();
    auto settle = []() {
      for (int i = 0; i < 8; ++i)
        bgfx::frame();
    };
    settle();
    const auto base_vb = bgfx::getStats()->numVertexBuffers;
    const auto base_ib = bgfx::getStats()->numIndexBuffers;
    // Actors in an incoming world keep their material groups. Reuse
    // the uploaded buffers on the first draw, then evict on cancellation.
    auto actor = std::make_shared<ScxGeometry>(fixture());
    actor->ground_polygons = false;
    b.warm_actors_ = {actor};
    b.warm_residency();
    const auto warm = b.instance_meshes_.at(actor.get()).vbh.idx;
    SLRR_REQUIRE(!b.instance_meshes_.at(actor.get()).merge_groups);
    b.update_residency();
    SLRR_REQUIRE(b.instance_meshes_.at(actor.get()).vbh.idx == warm);
    b.warm_actors_.clear();
    b.instances_.emplace_back().geometry = actor;
    b.update_residency();
    SLRR_REQUIRE(b.instance_meshes_.at(actor.get()).vbh.idx == warm);
    b.instances_.clear();
    b.update_residency();
    SLRR_REQUIRE(!b.instance_meshes_.contains(actor.get()));
    settle();
    // The same source can be visible while a second map still keeps it warm.
    b.resident_props_ = {source};
    b.warm_props_ = {source};
    b.update_residency();
    auto &part = b.instance_meshes_.at(source.get());
    SLRR_REQUIRE(part.source.get() == source.get() &&
                 source->positions.data() == vertices);
    SLRR_REQUIRE(part.geo.groups.size() == 2 && part.geo.index_count == 9);
    b.upload_skin(part);
    settle();
    SLRR_REQUIRE(bgfx::isValid(part.vbh) && bgfx::isValid(part.skin_vbh) &&
                 bgfx::isValid(part.ibh));
    SLRR_REQUIRE(bgfx::getStats()->numVertexBuffers == base_vb + 2 &&
                 bgfx::getStats()->numIndexBuffers == base_ib + 1);
    const auto revisions = b.residency_patches_;
    for (int i = 0; i < 16; ++i) {
      source->positions[0] = float(i);
      source->normals[0] = .25f;
      source->uv2[0] = .5f;
      source->skin_weights[0] = .75f;
      source->indices = {0, 2, 1, 1, 2, 0};
      source->groups.clear();
      ++source->revision;
      b.update_residency();
      b.upload_skin(part);
      settle();
      SLRR_REQUIRE(part.revision == source->revision &&
                   part.geo.index_count == 6 && part.geo.groups.empty() &&
                   part.source.get() == source.get());
      SLRR_REQUIRE(bgfx::getStats()->numVertexBuffers == base_vb + 2 &&
                   bgfx::getStats()->numIndexBuffers == base_ib + 1);
    }
    SLRR_REQUIRE(b.residency_patches_ == revisions + 16);
    check_implicit_group(b, part);
    // A CPU pose changes the vertex stream alone. Preserve the colour
    // and depth index handles while invalidating any old skin stream.
    const auto index = part.ibh, depth = part.depth_ibh;
    const auto stream = part.vbh;
    source->pose_only = true;
    source->positions[0] += 1.f;
    ++source->revision;
    b.update_residency();
    SLRR_REQUIRE(part.revision == source->revision && bgfx::isValid(part.vbh) &&
                 part.vbh.idx != stream.idx && !bgfx::isValid(part.skin_vbh) &&
                 part.ibh.idx == index.idx && part.depth_ibh.idx == depth.idx);
    source->pose_only = false;
    // A shadow can outlive both placements. The sweep must then drop
    // the final reference as soon as the caster is gone.
    b.shadow_meshes_.insert(source.get());
    b.resident_props_.clear();
    b.warm_props_.clear();
    b.update_residency();
    SLRR_REQUIRE(b.instance_meshes_.contains(source.get()));
    ++source->revision;
    b.update_residency();  // shadow retention alone cannot upload a revision
    SLRR_REQUIRE(part.revision != source->revision);
    b.shadow_meshes_.clear();
    b.resident_props_ = {source};
    b.update_residency();
    SLRR_REQUIRE(part.revision == source->revision);
    SLRR_REQUIRE(b.residency_patches_ == revisions + 17);
    b.resident_props_.clear();
    b.update_residency();
    SLRR_REQUIRE(!b.instance_meshes_.contains(source.get()));
    settle();
    // Replaced deformed sources retain their already-loaded texture bindings.
    Object owner;
    auto *node = gameref_upsert(&owner, GameRefKind::RenderRef);
    auto old_source = std::make_shared<ScxGeometry>(fixture());
    node->deformed_geometry = old_source;
    b.cache_scene_mesh(old_source, &owner, false, true);
    b.instance_meshes_.at(old_source.get()).tex = {b.white_tex_};
    b.deformed_meshes_[&owner] = old_source.get();
    auto replacement = std::make_shared<ScxGeometry>(*old_source);
    replacement->positions[0] = 2;
    node->deformed_geometry = replacement;
    b.cache_scene_mesh(replacement, &owner, false, true);
    SLRR_REQUIRE(b.instance_meshes_.at(old_source.get()).tex.empty());
    SLRR_REQUIRE(b.instance_meshes_.at(replacement.get()).tex.size() == 1);
    SLRR_REQUIRE(b.instance_meshes_.at(replacement.get()).source.get() ==
                 replacement.get());
    b.clear_scene();
    gameref_remove(&owner);
    settle();
    SLRR_REQUIRE(source.use_count() == 1);
    SLRR_REQUIRE(bgfx::getStats()->numVertexBuffers == base_vb &&
                 bgfx::getStats()->numIndexBuffers == base_ib);
  }
};
} // namespace slrr

static void pedestrian_preload() {
  Fixture f;
  Object ground, type;
  register_part_natives(f.vm, f.packs);
  write_pack(f.root / "people.rpk", {}, {{0, 1, "render 0x3\nanim 0x5\neof\n"},
                                       {0, 2, "render 0x4\neof\n"},
                                       {0, 3, "", 14}, {0, 4, "", 14},
                                       {0, 5, "sourcefile walk.anim\n"}});
  const int pack = f.packs.open_lib("people.rpk");
  const auto id = [pack](uint32_t local) { return RpkIndex::make_full_id(pack, local); };
  gameref_upsert(&ground);
  auto* ref = gameref_upsert(&type);
  gameref_set_type(*ref, int32_t(id(1)));
  part_add_pedestrian_type(&ground, &type);
  std::vector<uint32_t> renders{17};
  const size_t initial = gameref_render_nodes().size();
  part_preload_pedestrians(renders);
  SLRR_REQUIRE(renders.size() == 1);
  part_set_pedestrian_density(&ground, 0.003f);
  part_preload_pedestrians(renders);
  SLRR_REQUIRE(renders.size() == 2 && renders.back() == id(3));
  // A later loading frame sees a new type, even if the old one had a
  // missing animation. No RenderRef has been created by the preload.
  gameref_set_type(*ref, int32_t(id(2)));
  part_preload_pedestrians(renders);
  SLRR_REQUIRE(renders.size() == 3 && renders.back() == id(4));
  SLRR_REQUIRE(gameref_render_nodes().size() == initial);
  part_remove_pedestrian_type(&ground, &type);
  part_preload_pedestrians(renders);
  SLRR_REQUIRE(renders.size() == 3);
  part_drop_actors();
  gameref_remove(&type);
  gameref_remove(&ground);
}

int main(int argc, char** argv) {
  LibBgfxBackend backend;
  try {
    metadata_and_materials();
    shadow_material_ranges();
    depth_cell_positions();
    prop_visibility_tests();
    ground_visibility();
    ground_transforms();
    ground_depth_order();
    SceneMeshCacheRegression::check_plate_views(backend);
    if (argc < 2 || std::string_view(argv[1]) != "--synthetic")
      real_asset_metadata();
    SLRR_REQUIRE(backend.open(640, 480, "Shared mesh cache regression"));
#ifdef _WIN32
    ShowWindow(static_cast<HWND>(backend.native_hwnd()), SW_HIDE);
#endif
    SceneMeshCacheRegression::gpu(backend);
    backend.close();
    pedestrian_preload();
    std::puts("PASS source/index ownership, material ordering/blends, skin + "
              "16 revisions, implicit group UV writes, GPU cleanup");
    return 0;
  } catch (const std::exception &e) {
    std::fprintf(stderr, "scene_mesh_cache: %s\n", e.what());
    if (backend.ready())
      backend.close();
    return 1;
  }
}
