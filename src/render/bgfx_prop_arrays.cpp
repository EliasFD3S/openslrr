// Map props from texture arrays and multi-draw indirect (#619).
//
// The batched map props drew one instanced submit per mesh section: about
// 400 a day frame on Valo City (230 meshes, 723 sections, 252 textures).
// Here their textures become layers of a few arrays (one per format, size and
// mip chain; the DXT blocks are copied, not re-encoded), their meshes one
// shared vertex/index buffer whose vertices carry a row of a material table,
// and each (base array, mix array, state) key draws every visible mesh with
// one indirect submit. The host writes the frame's commands; a compute pass
// copies them into the indirect buffer, which bgfx only lets the GPU write.
#include <bgfx/bgfx.h>
#include "bgfx_embedded_shaders.hpp"
#include "vs_mesh_arr.sc.bin.h"
#include "vs_mesh_arr_base.sc.bin.h"
#if BGFX_PLATFORM_SUPPORTS_SPIRV
#include "vs_mesh_arr_grid16.sc.bin.h"
#include "vs_mesh_arr_base_grid16.sc.bin.h"
#endif
#include "fs_mesh_arr.sc.bin.h"
#include "fs_mesh_arr_base.sc.bin.h"
#include "cs_prop_indirect.sc.bin.h"

#include "bgfx_lib_backend.hpp"
#include "bgfx_program.hpp"
#include "scene_mesh_data.hpp"
#include "slrr/frame_profiler.hpp"
#include "slrr/job_system.hpp"
#include "slrr/ptx_image.hpp"

#include <bx/math.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace slrr {
namespace {
const bgfx::EmbeddedShader k_prop_arrays[] = {
    BGFX_EMBEDDED_SHADER(vs_mesh_arr), BGFX_EMBEDDED_SHADER(fs_mesh_arr),
    BGFX_EMBEDDED_SHADER(vs_mesh_arr_base), BGFX_EMBEDDED_SHADER(fs_mesh_arr_base),
#if BGFX_PLATFORM_SUPPORTS_SPIRV
    BGFX_EMBEDDED_SHADER(vs_mesh_arr_grid16),
    BGFX_EMBEDDED_SHADER(vs_mesh_arr_base_grid16),
#endif
    BGFX_EMBEDDED_SHADER(cs_prop_indirect), BGFX_EMBEDDED_SHADER_END()};

// Rows of a material in s_propMaterials, as fs_mesh_body.sh reads them:
// 0 cutout, shading or simple layer, coverage, mixing. 1 layers and
// UV sets. 2 base transform. 3 mix transform. 4 ColorMixTex tint.
constexpr uint16_t kPropMaterialRows = 5;

constexpr bool prop_table_fits(size_t materials, uint32_t limit) {
  return materials && materials <= UINT16_MAX && materials <= limit && kPropMaterialRows <= limit;
}
static_assert(prop_table_fits(4096, 4096) && !prop_table_fits(4097, 4096) &&
              !prop_table_fits(0, 4096) && !prop_table_fits(65536, 65536));

struct PropArrayVertex {
  MeshVertex vertex;
  float material = 0.f, unused = 0.f;
};
static_assert(sizeof(PropArrayVertex) == sizeof(MeshVertex) + 8);

struct PropInstance {
  float matrix[16];
  float color[4];
};
static_assert(sizeof(PropInstance) == 80);

struct TextureBucket {
  bgfx::TextureFormat::Enum format = bgfx::TextureFormat::Unknown;
  uint32_t width = 0, height = 0;
  bool mips = false;
  bool operator<(const TextureBucket& o) const {
    return std::tie(format, width, height, mips) < std::tie(o.format, o.width, o.height, o.mips);
  }
};

bool same_prop_light(const SceneSun& a, const SceneSun& b) {
  return a.set == b.set && a.has_direction == b.has_direction &&
         std::equal(std::begin(a.diffuse), std::end(a.diffuse), std::begin(b.diffuse)) &&
         std::equal(std::begin(a.ambient), std::end(a.ambient), std::begin(b.ambient)) &&
         std::equal(std::begin(a.specular), std::end(a.specular), std::begin(b.specular)) &&
         std::equal(std::begin(a.direction), std::end(a.direction), std::begin(b.direction));
}

std::string lower_path(std::string path) {
  for (char& c : path) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return path;
}

}  // namespace

// The single mesh loader and the array builder agree on paint placeholders
// (g1Auto.dds and lime DXT1 fills) and channel order.
bool LibBgfxBackend::paint_stub(const std::string& path, const DdsImage& image) {
  if (lower_path(path).find("auto.dds") != std::string::npos) return true;
  if (!image.ok || image.format != DdsFormat::DXT1 || image.data.size() < 8) return false;
  const uint8_t* b = image.data.data();
  const uint16_t c0 = static_cast<uint16_t>(b[0] | (static_cast<uint16_t>(b[1]) << 8));
  const int r = ((c0 >> 11) & 31) * 255 / 31, g = ((c0 >> 5) & 63) * 255 / 63, bl = (c0 & 31) * 255 / 31;
  return g > 140 && r > 100 && bl < 40 && g >= r;
}

// The bgfx format load_part_textures gives the image, or Unknown.
bgfx::TextureFormat::Enum LibBgfxBackend::texture_format(const std::string& path, const DdsImage& image) {
  switch (image.format) {
    case DdsFormat::DXT1: return bgfx::TextureFormat::BC1;
    case DdsFormat::DXT3: return bgfx::TextureFormat::BC2;
    case DdsFormat::DXT5: return bgfx::TextureFormat::BC3;
    case DdsFormat::RGBA8: {
      const auto low = lower_path(path);
      return low.size() >= 4 && low.compare(low.size() - 4, 4, ".dds") == 0 ? bgfx::TextureFormat::BGRA8
                                                                              : bgfx::TextureFormat::RGBA8;
    }
    default: return bgfx::TextureFormat::Unknown;
  }
}
void LibBgfxBackend::create_prop_array_programs(bgfx::RendererType::Enum renderer) {
  constexpr uint64_t kNeeded = BGFX_CAPS_DRAW_INDIRECT | BGFX_CAPS_COMPUTE | BGFX_CAPS_INDEX32;
  const auto* caps = bgfx::getCaps();
  if (!caps || (caps->supported & kNeeded) != kNeeded) {
    std::printf("[render] prop texture arrays unavailable on this renderer\n");
    return;
  }
  const char* vertex = use_grid16_depth(*caps) ? "vs_mesh_arr_grid16" : "vs_mesh_arr";
  prop_array_program_ = create_owned_program(bgfx::createEmbeddedShader(k_prop_arrays, renderer, vertex),
                                             bgfx::createEmbeddedShader(k_prop_arrays, renderer, "fs_mesh_arr"));
  const auto compute = bgfx::createEmbeddedShader(k_prop_arrays, renderer, "cs_prop_indirect");
  if (bgfx::isValid(compute)) prop_indirect_program_ = bgfx::createProgram(compute, true);
  if (!bgfx::isValid(prop_array_program_) || !bgfx::isValid(prop_indirect_program_)) {
    std::fprintf(stderr, "[bgfx] program prop_arrays failed to link\n");
    if (bgfx::isValid(prop_array_program_)) bgfx::destroy(prop_array_program_);
    if (bgfx::isValid(prop_indirect_program_)) bgfx::destroy(prop_indirect_program_);
    prop_array_program_ = prop_indirect_program_ = BGFX_INVALID_HANDLE;
    return;
  }
  const char* base = use_grid16_depth(*caps) ? "vs_mesh_arr_base_grid16" : "vs_mesh_arr_base";
  prop_base_program_ = create_owned_program(bgfx::createEmbeddedShader(k_prop_arrays, renderer, base),
                                            bgfx::createEmbeddedShader(k_prop_arrays, renderer, "fs_mesh_arr_base"));
  if (!bgfx::isValid(prop_base_program_))
    std::fprintf(stderr, "[bgfx] base texture program unavailable, using full prop arrays\n");
  s_prop_materials_ = bgfx::createUniform("s_propMaterials", bgfx::UniformType::Sampler);
  u_prop_command_count_ = bgfx::createUniform("u_propCommandCount", bgfx::UniformType::Vec4);
  // layout_ plus the material row in TexCoord3.
  prop_array_layout_.begin()
      .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
      .add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float)
      .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
      .add(bgfx::Attrib::TexCoord1, 2, bgfx::AttribType::Float)
      .add(bgfx::Attrib::TexCoord2, 2, bgfx::AttribType::Float)
      .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
      .add(bgfx::Attrib::TexCoord3, 2, bgfx::AttribType::Float)
      .end();
  // Only the stride matters: 80 bytes, the instance matrix and colour.
  prop_instance_layout_.begin()
      .add(bgfx::Attrib::TexCoord7, 4, bgfx::AttribType::Float)
      .add(bgfx::Attrib::TexCoord6, 4, bgfx::AttribType::Float)
      .add(bgfx::Attrib::TexCoord5, 4, bgfx::AttribType::Float)
      .add(bgfx::Attrib::TexCoord4, 4, bgfx::AttribType::Float)
      .add(bgfx::Attrib::TexCoord3, 4, bgfx::AttribType::Float)
      .end();
  // Arrays need two layers to be arrays at all (bgfx makes one layer a 2D
  // texture). White replaces a missing base or absent mix map.
  const uint32_t white[2] = {0xffffffffu, 0xffffffffu};
  prop_white_array_ = bgfx::createTexture2D(1, 1, false, 2, bgfx::TextureFormat::RGBA8, 0,
                                            bgfx::copy(white, sizeof(white)));
}

bool LibBgfxBackend::PropStream::ensure(const bgfx::VertexLayout& layout, uint32_t capacity) {
  if (bgfx::isValid(indirect)) return true;
  instances = bgfx::createDynamicVertexBuffer(1024, layout, BGFX_BUFFER_ALLOW_RESIZE);
  commands = bgfx::createDynamicIndexBuffer(std::max<uint32_t>(8, capacity * 8),
      BGFX_BUFFER_INDEX32 | BGFX_BUFFER_COMPUTE_READ | BGFX_BUFFER_ALLOW_RESIZE);
  indirect = bgfx::createIndirectBuffer(std::max<uint32_t>(1, capacity));
  if (bgfx::isValid(instances) && bgfx::isValid(commands) && bgfx::isValid(indirect)) return true;
  release();
  return false;
}

void LibBgfxBackend::PropStream::release() {
  if (bgfx::isValid(instances)) bgfx::destroy(instances);
  if (bgfx::isValid(commands)) bgfx::destroy(commands);
  if (bgfx::isValid(indirect)) bgfx::destroy(indirect);
  *this = {};
}

void LibBgfxBackend::PropArraySet::release() {
  for (auto texture : textures)
    if (bgfx::isValid(texture)) bgfx::destroy(texture);
  if (bgfx::isValid(material_tex)) bgfx::destroy(material_tex);
  if (bgfx::isValid(probe_material_tex)) bgfx::destroy(probe_material_tex);
  if (bgfx::isValid(vbh)) bgfx::destroy(vbh);
  if (bgfx::isValid(ibh)) bgfx::destroy(ibh);
  main.release();
  for (auto& face : faces) face.release();
  *this = {};
}

void LibBgfxBackend::destroy_prop_arrays() {
  props_.release();
  incoming_props_.release();
}

void LibBgfxBackend::ensure_prop_arrays(const std::vector<uint32_t>& maps) {
  if (maps == props_.maps) return;
  if (maps == incoming_props_.maps) {
    std::swap(props_, incoming_props_);
    incoming_props_.release();
  } else {
    build_prop_arrays(props_, maps);
  }
}

void LibBgfxBackend::sync_prop_arrays(const std::vector<uint32_t>* visible,
                                       const std::vector<uint32_t>& warm) {
  // Under a plate there is no visible selection. Keep the previous set
  // until the first actual world frame, even for a cancelled transition.
  if (visible) ensure_prop_arrays(*visible);
  if (warm.empty() || warm == props_.maps) {
    if (!incoming_props_.maps.empty()) incoming_props_.release();
  } else {
    build_prop_arrays(incoming_props_, warm);
  }
}

void LibBgfxBackend::upload_prop_materials(const PropArraySet& set, bool probe) {
  const auto texture = probe ? set.probe_material_tex : set.material_tex;
  if (!bgfx::isValid(texture) || set.materials.empty()) return;
  std::vector<float> rows(set.materials.size() * kPropMaterialRows * 4, 0.f);
  for (size_t m = 0; m < set.materials.size(); ++m) {
    const auto& source = set.materials[m];
    float* row = rows.data() + m * kPropMaterialRows * 4;
    // The world views draw cutout foliage with alpha to coverage under MSAA
    // (foliage_coverage_view, as draw_prop_batches), and discard it otherwise.
    const float coverage = source.foliage && set.msaa && !probe ? 2.f : 0.f;
    // A single untransformed map on UV0 can address its layer from row 0.
    // vertex_mix is 0 or 1. Values from 2 up encode the simple case.
    const auto& uv = source.base_uv;
    const bool identity = uv[0] == uv[1] && (uv[0] == 1.f || uv[0] == 0.f) &&
                          uv[2] == 0.f && uv[3] == 0.f;
    const bool simple = identity && source.base_channel == 0.f && source.mix_channel == 0.f &&
                        source.vertex_mix == 0.f;
    const float mode = simple ? 2.f + source.base_layer : source.vertex_mix;
    const float values[kPropMaterialRows][4] = {
        {source.alpha_test, mode, source.two_sided + coverage, source.material_mix},
        {source.base_layer, source.base_channel, source.mix_layer, source.mix_channel},
        {source.base_uv[0], source.base_uv[1], source.base_uv[2], source.base_uv[3]},
        {source.mix_uv[0], source.mix_uv[1], source.mix_uv[2], source.mix_uv[3]},
        {source.tint[0], source.tint[1], source.tint[2], 1.f}};
    std::memcpy(row, values, sizeof(values));
  }
  bgfx::updateTexture2D(texture, 0, 0, 0, 0, kPropMaterialRows, uint16_t(set.materials.size()),
                        bgfx::copy(rows.data(), uint32_t(rows.size() * sizeof(float))));
}

void LibBgfxBackend::build_prop_arrays(PropArraySet& set, const std::vector<uint32_t>& maps) {
  // Keyed by the maps, not the world (#744): a city built under the loading
  // screen gets its arrays there, before its world is selected.
  if (maps == set.maps) return;
  set.release();
  if (maps.empty() || !bgfx::isValid(prop_array_program_) || !bgfx::isValid(prop_white_array_)) return;
  std::vector<std::shared_ptr<const ScxGeometry>> meshes;
  scene_instances_map_batch_meshes(maps, meshes);
  if (meshes.empty()) return;  // the maps' props may not be loaded yet
  set.maps = maps;
  const auto fallback = [&](const char* reason) {
    // Release even partially built texture arrays. Keep the map IDs so
    // ordinary draws do not repeatedly pay for the same failed upload.
    std::printf("[render] prop texture arrays: %s\n", reason);
    auto keep = std::move(set.maps);
    set.release();
    set.maps = std::move(keep);
  };
  const auto started = std::chrono::steady_clock::now();
  // Every texture a mesh section uses, read once on the job pool.
  std::vector<std::vector<std::string>> mesh_paths(meshes.size());
  std::vector<std::string> files;
  std::unordered_map<std::string, size_t> file_of;
  for (size_t i = 0; i < meshes.size(); ++i) {
    mesh_paths[i] = part_texture_paths(*meshes[i]);
    for (const auto& path : mesh_paths[i])
      if (!path.empty() && file_of.try_emplace(lower_path(path), files.size()).second) files.push_back(path);
  }
  std::vector<DdsImage> images(files.size());
  jobs_parallel_for(files.size(), [&](size_t i) { images[i] = load_texture_file(files[i]); });

  // Layer of each usable file in its bucket's array.
  struct Layer {
    int32_t bucket = -1;  // -1 is a real texture that requires an ordinary draw
    uint32_t layer = 0;
  };
  constexpr Layer white{0xffff, 0};
  std::vector<Layer> layer_of(files.size());
  std::map<TextureBucket, std::vector<size_t>> buckets;
  for (size_t f = 0; f < files.size(); ++f) {
    const auto& image = images[f];
    if (!image.ok || paint_stub(files[f], image)) {
      layer_of[f] = white;
      continue;
    }
    const auto format = texture_format(files[f], image);
    if (format == bgfx::TextureFormat::Unknown ||
        image.width == 0 || image.height == 0 || image.width > 4096 || image.height > 4096)
      continue;
    const bool mips = image.complete_mip_size != 0;
    if (image.data.size() < (mips ? image.complete_mip_size : image.mip0_size)) continue;
    buckets[{format, image.width, image.height, mips}].push_back(f);
  }
  const auto* caps = bgfx::getCaps();
  const uint32_t max_layers = std::max<uint32_t>(2, caps->limits.maxTextureLayers);
  for (const auto& [bucket, list] : buckets) {
    // Split a bucket past the layer limit; pad a single texture to two layers.
    for (size_t begin = 0; begin < list.size(); begin += max_layers) {
      const size_t end = std::min(list.size(), begin + max_layers);
      // Sized once and handed to bgfx without a copy (#705).
      size_t total = 0;
      for (size_t k = begin; k < end; ++k)
        total += bucket.mips ? images[list[k]].complete_mip_size : images[list[k]].mip0_size;
      std::vector<uint8_t> data;
      data.reserve(end - begin == 1 ? total * 2 : total);
      for (size_t k = begin; k < end; ++k) {
        const auto& image = images[list[k]];
        const uint32_t size = bucket.mips ? image.complete_mip_size : image.mip0_size;
        data.insert(data.end(), image.data.begin(), image.data.begin() + size);
        layer_of[list[k]] = {int32_t(set.textures.size()), uint32_t(k - begin)};
      }
      uint16_t layers = uint16_t(end - begin);
      if (layers == 1) {
        data.resize(total * 2);
        std::copy_n(data.begin(), total, data.begin() + std::ptrdiff_t(total));
        layers = 2;
      }
      const size_t bytes = data.size();
      const auto handle = bgfx::createTexture2D(uint16_t(bucket.width), uint16_t(bucket.height), bucket.mips,
                                                layers, bucket.format, 0,
                                                owned_bgfx_memory(std::move(data)));
      if (!bgfx::isValid(handle)) {
        for (size_t k = begin; k < end; ++k) layer_of[list[k]] = {};
        continue;
      }
      set.bytes += bytes;
      set.textures.push_back(handle);
    }
  }

  // The shared buffer: each section's vertices (copied per section, since
  // each carries its material row) and indices, sorted into one run per key.
  std::vector<PropArrayVertex> vertices;
  std::vector<uint32_t> indices;
  std::map<std::vector<float>, uint32_t> material_ids;
  const auto material_id = [&](const PropMaterialSource& source) {
    const std::vector<float> key = {source.alpha_test, source.vertex_mix, source.two_sided, source.material_mix,
                                    source.foliage ? 1.f : 0.f, source.base_channel, source.mix_channel,
                                    source.base_uv[0], source.base_uv[1], source.base_uv[2], source.base_uv[3],
                                    source.mix_uv[0], source.mix_uv[1], source.mix_uv[2], source.mix_uv[3],
                                    source.tint[0], source.tint[1], source.tint[2],
                                    source.base_layer, source.mix_layer};
    const auto [found, added] = material_ids.try_emplace(key, uint32_t(set.materials.size()));
    if (added) set.materials.push_back(source);
    return found->second;
  };
  const auto key_id = [&](const PropArrayKey& key) {
    const auto found = std::find(set.keys.begin(), set.keys.end(), key);
    if (found != set.keys.end()) return uint16_t(found - set.keys.begin());
    set.keys.push_back(key);
    return uint16_t(set.keys.size() - 1);
  };
  // Each mesh's sections, materials and vertex remaps are built on the job
  // pool; the material and key ids are then given in mesh and section order
  // and the buffers appended, as a serial pass did (25-28 ms of the first
  // Valo City submission, #705).
  struct SectionWork {
    size_t group = 0;
    PropArrayKey key;
    PropMaterialSource material;
    std::vector<uint32_t> vertices;  // base vertices, in first-use order
    std::vector<uint32_t> indices;   // into `vertices`
  };
  struct MeshWork {
    PropArrayMesh mesh;
    std::vector<SectionWork> sections;
    std::vector<MeshVertex> base_vertices;
    size_t legacy_sections = 0;
  };
  std::vector<MeshWork> work(meshes.size());
  jobs_parallel_for(meshes.size(), [&](size_t i) {
    const auto& source = *meshes[i];
    auto& out = work[i];
    PropArrayMesh& mesh = out.mesh;
    // The same groups and index order as cache_scene_mesh gives a map prop.
    auto upload = prepare_scene_mesh(source, true);
    const auto& geo = upload.metadata;
    const auto& mesh_indices = upload.indices(source);
    mesh.legacy.assign(geo.groups.size(), 1);
    if (geo.groups.empty() || source.positions.size() < 3) {
      mesh.any_legacy = true;
      return;
    }
    const auto& paths = mesh_paths[i];
    const auto layer_for = [&](uint16_t slot) -> Layer {
      if (slot >= paths.size() || paths[slot].empty()) return white;
      const auto found = file_of.find(lower_path(paths[slot]));
      return found == file_of.end() ? white : layer_of[found->second];
    };
    const bool v4 = geo.info.version == 4;
    for (size_t g = 0; g < geo.groups.size(); ++g) {
      const auto& group = geo.groups[g];
      const auto surface = scx_surface(geo.info.version, group);
      const Layer base = layer_for(group.texture_index);
      if (surface.blend || base.bucket < 0 || !group.index_count ||
          uint64_t(group.index_start) + group.index_count > mesh_indices.size()) {
        ++out.legacy_sections;
        continue;
      }
      // draw_prop_batches' per-section values.
      Layer mix;
      if (geo.position_scale == 1.f && group.mix_index != 0xffff) {
        mix = layer_for(group.mix_index);
        // The ordinary loader can still bind a map that exceeded an
        // array bucket's limits. Preserve the whole section in that path.
        if (mix.bucket < 0) {
          ++out.legacy_sections;
          continue;
        }
        // A missing mix map disables the secondary UV operation, exactly
        // as draw_prop_batches does when the loader returns white_tex_.
        if (mix.bucket == white.bucket) mix = {};
      }
      const uint32_t flags = group.material_flags;
      const bool cut = surface.cutout || (geo.info.version != 3 && !v4);
      PropMaterialSource material;
      material.alpha_test = !cut ? 0.f : v4 ? -(1.f + group.alpha_reference) / 255.f : 1.f;
      material.vertex_mix = group.mix_vertex_color ? 1.f : 0.f;
      material.two_sided = v4 && (flags & 0x02000000u) ? 4.f : 0.f;
      material.foliage = cut && v4 && (flags & 0x02000000u) != 0;
      material.material_mix = surface.color_mix ? mesh_mix_mode(group) : group.mix_vertex_color ? -1.f : 0.f;
      material.base_channel = float(group.base_map.channel);
      material.mix_channel = mix.bucket >= 0 ? 1.f + float(group.mix_map.channel) : 0.f;
      const float base_uv[4] = {group.base_map.scale_u, group.base_map.scale_v, group.base_map.offset_u,
                                group.base_map.offset_v};
      const float mix_uv[4] = {group.mix_map.scale_u, group.mix_map.scale_v, group.mix_map.offset_u,
                               group.mix_map.offset_v};
      std::copy(std::begin(base_uv), std::end(base_uv), material.base_uv);
      std::copy(std::begin(mix_uv), std::end(mix_uv), material.mix_uv);
      if (surface.color_mix)
        for (int c = 0; c < 3; ++c) material.tint[c] = group.diffuse[c];
      material.base_layer = float(base.layer);
      material.mix_layer = mix.bucket >= 0 ? float(mix.layer) : 0.f;
      SectionWork section;
      section.group = g;
      section.key.base = uint16_t(base.bucket);
      section.key.mix = mix.bucket >= 0 ? uint16_t(mix.bucket) : uint16_t(0xffff);
      section.key.state =
          uint8_t(((flags & 0x02000000u) ? kPropTwoSided : 0) | (material.foliage ? kPropFoliage : 0));
      section.material = material;
      const size_t vertex_count = source.positions.size() / 3;
      std::unordered_map<uint32_t, uint32_t> remap;
      for (uint32_t k = 0; k < group.index_count; ++k) {
        const uint32_t index = mesh_indices[group.index_start + k];
        if (index >= vertex_count) continue;
        const auto [found, added] = remap.try_emplace(index, uint32_t(section.vertices.size()));
        if (added) section.vertices.push_back(index);
        section.indices.push_back(found->second);
      }
      out.sections.push_back(std::move(section));
      mesh.legacy[g] = 0;
    }
    for (const auto flag : mesh.legacy) mesh.any_legacy = mesh.any_legacy || flag;
    if (out.sections.empty()) return;
    out.base_vertices = build_mesh_vertices(source);
    // Bound exactly the positions sent to the GPU, including SCX scale
    // and the renderer's Z reflection. Bad data disables occlusion.
    const auto point = [](const MeshVertex& v) -> prop_visibility::Point { return {v.x, v.y, v.z}; };
    auto lo = point(out.base_vertices.front()), hi = lo;
    for (const auto& vertex : out.base_vertices) {
      const auto p = point(vertex);
      for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(p[k])) return;
        lo[k] = std::min(lo[k], p[k]);
        hi[k] = std::max(hi[k], p[k]);
      }
    }
    for (int k = 0; k < 3; ++k) {
      mesh.bounds.center[k] = (hi[k] + lo[k]) * .5f;
      mesh.bounds.half[k] = (hi[k] - lo[k]) * .5f;
    }
    mesh.bounds.valid = true;
    // A dropped index can shift triangle boundaries in subsequent
    // sections of the same run. Do not take blockers from such a mesh.
    for (const auto& section : out.sections) {
      if (section.indices.size() != geo.groups[section.group].index_count || section.indices.size() % 3) return;
      mesh.triangles += section.indices.size() / 3;
    }
    for (const auto& section : out.sections) {
      if (section.material.alpha_test != 0.f) continue;
      const auto at = [&](size_t i) { return point(out.base_vertices[section.vertices[section.indices[i]]]); };
      for (size_t i = 0; i < section.indices.size(); i += 3) {
        const prop_visibility::Face face{at(i), at(i+1), at(i+2), bool(section.key.state & kPropTwoSided)};
        if (face.area_squared() >= 32.f * 32.f) mesh.faces.push_back(face);
      }
    }
    if (mesh.faces.size() > 16) {
      std::nth_element(mesh.faces.begin(), mesh.faces.begin() + 16, mesh.faces.end(),
                       [](const auto& a, const auto& b) { return a.area_squared() > b.area_squared(); });
      mesh.faces.resize(16);
    }
  });
  size_t vertex_total = 0, index_total = 0;
  for (const auto& out : work)
    for (const auto& section : out.sections) {
      vertex_total += section.vertices.size();
      index_total += section.indices.size();
    }
  vertices.reserve(vertex_total);
  indices.reserve(index_total);
  size_t array_sections = 0, legacy_sections = 0;
  for (size_t i = 0; i < meshes.size(); ++i) {
    auto& out = work[i];
    PropArrayMesh& mesh = out.mesh;
    legacy_sections += out.legacy_sections;
    array_sections += out.sections.size();
    struct Section {
      size_t work;
      uint16_t key;
      uint32_t material;
    };
    std::vector<Section> sections;
    for (size_t k = 0; k < out.sections.size(); ++k) {
      const uint16_t key = key_id(out.sections[k].key);
      sections.push_back({k, key, material_id(out.sections[k].material)});
    }
    std::stable_sort(sections.begin(), sections.end(),
                     [](const Section& a, const Section& b) { return a.key < b.key; });
    for (const auto& section : sections) {
      if (mesh.runs.empty() || mesh.runs.back().key != section.key)
        mesh.runs.push_back({section.key, uint32_t(indices.size()), 0});
      const auto& part = out.sections[section.work];
      // Every section in a run shares a vertex program. UV0 can still
      // have a scale and offset, and the base texture can be a cutout.
      const auto& m = part.material;
      mesh.runs.back().base_only &= m.base_channel == 0.f && m.mix_channel == 0.f &&
                                    m.vertex_mix == 0.f && m.material_mix == 0.f && part.key.mix == 0xffff;
      const uint32_t base = uint32_t(vertices.size());
      for (const uint32_t v : part.vertices)
        vertices.push_back({out.base_vertices[v], float(section.material), 0.f});
      for (const uint32_t index : part.indices) indices.push_back(base + index);
      mesh.runs.back().index_count = uint32_t(indices.size()) - mesh.runs.back().first_index;
    }
    set.capacity += uint32_t(mesh.runs.size());
    set.meshes.emplace(meshes[i].get(), std::move(mesh));
  }
  if (vertices.empty() || indices.empty() || set.materials.empty()) return fallback("nothing to draw");
  if (!prop_table_fits(set.materials.size(), caps->limits.maxTextureSize))
    return fallback("material table exceeds texture limits");
  const size_t buffer_bytes = vertices.size() * sizeof(PropArrayVertex) + indices.size() * sizeof(uint32_t);
  set.vbh = bgfx::createVertexBuffer(owned_bgfx_memory(std::move(vertices)), prop_array_layout_);
  set.ibh = bgfx::createIndexBuffer(owned_bgfx_memory(std::move(indices)), BGFX_BUFFER_INDEX32);
  set.material_tex = bgfx::createTexture2D(kPropMaterialRows, uint16_t(set.materials.size()), false, 1,
                                             bgfx::TextureFormat::RGBA32F,
                                             BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
  if (!bgfx::isValid(set.vbh) || !bgfx::isValid(set.ibh) || !bgfx::isValid(set.material_tex) ||
      !set.main.ensure(prop_instance_layout_, set.capacity)) {
    return fallback("buffer creation failed");
  }
  set.msaa = (reset_flags_ & BGFX_RESET_MSAA_MASK) != 0;
  upload_prop_materials(set);
  set.bytes += buffer_bytes + set.materials.size() * kPropMaterialRows * 16;
  const double ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  std::printf("[render] prop texture arrays: %zu meshes, %zu sections (%zu per mesh), %zu arrays, %zu keys, "
              "%zu materials, %.1f MB, %.0f ms\n",
              meshes.size(), array_sections, legacy_sections, set.textures.size(), set.keys.size(),
              set.materials.size(), set.bytes / 1048576., ms);
}

void LibBgfxBackend::prepare_prop_arrays(const float* view, const float* proj,
                                          unsigned width, unsigned height) {
  perf::Scope perf_scope(perf::Zone::World);
  prepare_prop_stream(props_.main, prop_batches_, view, proj, width, height);
}

void LibBgfxBackend::prepare_prop_stream(PropStream& stream, const std::vector<SceneBatch>& batches,
                                        const float* view, const float* proj,
                                        unsigned width, unsigned height) {
  stream.frame = -1;
  stream.draws.clear();
  stream.instance_count = stream.command_count = 0;
  if (!frame_debug().prop_arrays || !bgfx::isValid(props_.vbh) || !bgfx::isValid(prop_indirect_program_) ||
      batches.empty())
    return;
  const bool msaa = (reset_flags_ & BGFX_RESET_MSAA_MASK) != 0;
  if (msaa != props_.msaa) {
    props_.msaa = msaa;
    upload_prop_materials(props_);
  }
  // Each mesh's placements under one light: the first array batch's. Batches
  // under another light stay whole on draw_prop_batches' path.
  thread_local std::unordered_map<const ScxGeometry*, size_t> slot_of;
  thread_local std::vector<std::pair<const PropArrayMesh*, std::vector<const SceneBatchInstance*>>> visible;
  slot_of.clear();
  for (auto& entry : visible) entry.second.clear();
  size_t used = 0, placements = 0;
  bool light_set = false;
  for (const auto& batch : batches) {
    if (batch.instances.empty() || !batch.geometry) continue;
    const auto mesh = props_.meshes.find(batch.geometry.get());
    if (mesh == props_.meshes.end() || mesh->second.runs.empty()) continue;
    if (!light_set) {
      stream.light = batch.lighting;
      light_set = true;
    } else if (!same_prop_light(stream.light, batch.lighting)) {
      continue;
    }
    auto [slot, added] = slot_of.try_emplace(batch.geometry.get(), used);
    if (added) {
      if (visible.size() <= used) visible.emplace_back();
      visible[used].first = &mesh->second;
      visible[used].second.clear();
      ++used;
    }
    auto& list = visible[slot->second].second;
    placements += batch.instances.size();
    for (const auto& instance : batch.instances) list.push_back(&instance);
  }
  if (!used) return;
  // Only the main indirect colour pass consumes this temporary list.
  // Keep all placements for shadows, AO, reflections and ordinary draws.
  // In dense views a few walls can cover thousands of repeated props_.
  const bool perspective = view && prop_visibility::Occluders::supported(proj, width, height);
  if (perspective && placements >= 4096) {
    float clip[16];
    bx::mtxMul(clip, view, proj);
    prop_visibility::Occluders walls(clip, width, height);
    const auto repeated = [](const auto& entry) {
      return entry.second.size() >= 32 && entry.first->triangles >= 120;
    };
    for (size_t v = 0; v < used; ++v) {
      const auto& [mesh, list] = visible[v];
      if (list.size() >= 32 || mesh->faces.empty()) continue;
      for (const auto* placement : list) {
        // Either side of an LOD transition can discard pixels. The
        // other level need not have the same silhouette.
        if (placement->lod_cut != 0.f) continue;
        for (const auto& face : mesh->faces) walls.consider(face, placement->transform);
      }
    }
    for (size_t v = 0; v < used; ++v) {
      if (!repeated(visible[v])) continue;
      auto& [mesh, list] = visible[v];
      std::erase_if(list, [&](const auto* placement) {
        return walls.hidden(mesh->bounds, placement->transform);
      });
    }
  }
  if (perspective) {
    for (size_t v = 0; v < used; ++v) {
      auto& [mesh, list] = visible[v];
      if (list.size() < 2 || mesh->triangles < 120) continue;
      if (std::any_of(mesh->runs.begin(), mesh->runs.end(), [&](const auto& run) {
            return (props_.keys[run.key].state & kPropFoliage) != 0;
          }))
        prop_visibility::nearer_first(mesh->bounds, view, list);
    }
  }
  // Instances per mesh, then the commands key by key.
  // Size both uploads before filling them. Each key gets a contiguous
  // range even when several meshes with different materials share it.
  struct Range {
    uint32_t count = 0, next = 0;
    bool base_only = true;
  };
  thread_local std::vector<Range> per_key;
  per_key.assign(props_.keys.size(), Range{});
  size_t instance_count = 0, command_count = 0;
  for (size_t v = 0; v < used; ++v) {
    const auto& [mesh, list] = visible[v];
    if (list.empty()) continue;
    instance_count += list.size();
    command_count += mesh->runs.size();
    for (const auto& run : mesh->runs) {
      auto& key = per_key[run.key];
      ++key.count;
      key.base_only &= run.base_only;
    }
  }
  using Command = uint32_t[8];
  if (!command_count || command_count > props_.capacity ||
      command_count > UINT32_MAX / sizeof(Command) || instance_count > UINT32_MAX / sizeof(PropInstance))
    return;
  if (!stream.ensure(prop_instance_layout_, props_.capacity)) return;
  // Cube faces are single-sampled even when the world uses coverage.
  // Keep their cutout rows separate so a worker cannot read a different
  // view's coverage settings.
  if (&stream != &props_.main && msaa && !bgfx::isValid(props_.probe_material_tex)) {
    props_.probe_material_tex = bgfx::createTexture2D(kPropMaterialRows,
        uint16_t(props_.materials.size()), false, 1, bgfx::TextureFormat::RGBA32F,
        BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(props_.probe_material_tex)) return;
    upload_prop_materials(props_, true);
    props_.bytes += props_.materials.size() * kPropMaterialRows * 16;
  }
  // Only a fitted shadow field reads v_staticShadow. Point and cascaded
  // shadows project the world position in the fragment shader.
  const bool fitted = static_shadow_active_ && !point_shadow_active_ && !shadow_cascades_active_;
  const bool allow_base = !fitted && bgfx::isValid(prop_base_program_);
  uint32_t count = 0;
  for (size_t k = 0; k < per_key.size(); ++k) {
    auto& key = per_key[k];
    if (!key.count) continue;
    key.next = count;
    stream.draws.push_back({uint16_t(k), count, key.count, allow_base && key.base_only});
    count += key.count;
  }
  const auto* instances = bgfx::alloc(uint32_t(instance_count * sizeof(PropInstance)));
  const auto* commands = bgfx::alloc(uint32_t(command_count * sizeof(Command)));
  uint32_t cursor = 0;
  for (size_t v = 0; v < used; ++v) {
    const auto& [mesh, list] = visible[v];
    if (list.empty()) continue;
    const uint32_t first_instance = cursor;
    for (const auto* instance : list) {
      PropInstance out;
      std::memcpy(out.matrix, instance->transform.data(), sizeof(out.matrix));
      out.color[0] = ((instance->color >> 16) & 255) / 255.f;
      out.color[1] = ((instance->color >> 8) & 255) / 255.f;
      out.color[2] = (instance->color & 255) / 255.f;
      out.color[3] = 1.f + .25f * instance->lod_cut;
      std::memcpy(instances->data + cursor++ * sizeof(out), &out, sizeof(out));
    }
    for (const auto& run : mesh->runs) {
      // Padded drawIndexedIndirect with base vertex zero.
      const Command command = {run.index_count, uint32_t(list.size()), run.first_index, 0u,
                               first_instance, 0u, 0u, 0u};
      std::memcpy(commands->data + per_key[run.key].next++ * sizeof(Command), command, sizeof(command));
    }
  }
  bgfx::update(stream.instances, 0, instances);
  bgfx::update(stream.commands, 0, commands);
  const float count_value[4] = {float(count), 0.f, 0.f, 0.f};
  bgfx::setUniform(u_prop_command_count_, count_value);
  bgfx::setBuffer(0, stream.commands, bgfx::Access::Read);
  bgfx::setBuffer(1, stream.indirect, bgfx::Access::Write);
  bgfx::dispatch(kPropComputeView, prop_indirect_program_, (count + 63) / 64, 1, 1);
  stream.instance_count = cursor;
  stream.command_count = count;
  stream.frame = frames_;
}

void LibBgfxBackend::draw_prop_arrays(uint16_t view_id, const PropStream& stream) {
  if (stream.frame != int64_t(frames_) || stream.draws.empty()) return;
  set_draw_kind(DrawKind::Batched);
  BindingScope binding(*this, view_id);
  float identity[16];
  bx::mtxIdentity(identity);
  const auto& graphics = frame_graphics();
  const bool msaa = (reset_flags_ & BGFX_RESET_MSAA_MASK) != 0;
  for (const auto& draw : stream.draws) {
    const auto& key = props_.keys[draw.key];
    enc()->setTransform(identity);
    enc()->setVertexBuffer(0, props_.vbh);
    enc()->setIndexBuffer(props_.ibh);
    enc()->setInstanceDataBuffer(stream.instances, 0, stream.instance_count);
    // The array shader always samples an array, including the fallback.
    // Give the lighting pass the final handle so it binds s_meshMix once.
    const auto mix = key.mix != 0xffff ? props_.textures[key.mix] : prop_white_array_;
    bind_baked_light(nullptr, mix, true,
                     outdoor_lighting_ && graphics.dynamic_lighting ? &stream.light : nullptr, nullptr);
    const auto base = key.base != 0xffff ? props_.textures[key.base] : prop_white_array_;
    set_texture(0, s_tex_, base, world_sampler());
    const bool probe = &stream != &props_.main;
    set_texture(15, s_prop_materials_, probe && msaa ? props_.probe_material_tex : props_.material_tex,
                BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    bind_ambient_occlusion(ao_receiver_view(view_id));
    uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_MSAA | BGFX_STATE_WRITE_Z |
                     BGFX_STATE_DEPTH_TEST_GREATER;
    // The material rows skip the discard for foliage under MSAA, so every view
    // these props are drawn on must turn alpha to coverage on (the worker
    // opaque views of #359 did not, and leaf cards drew opaque).
    if ((key.state & kPropFoliage) && msaa && foliage_coverage_view(view_id))
      state |= BGFX_STATE_BLEND_ALPHA_TO_COVERAGE;
    if (!(key.state & kPropTwoSided)) state |= BGFX_STATE_CULL_CW;
    enc()->setState(state);
    const auto program = draw.base_only ? prop_base_program_ : prop_array_program_;
    submit_bound_indirect(view_id, program, stream.indirect, draw.first, draw.count);
  }
}

const LibBgfxBackend::PropArrayMesh* LibBgfxBackend::prop_array_mesh(
    const ScxGeometry* geometry, const SceneSun& light, const PropStream& stream) const {
  if (stream.frame != int64_t(frames_)) return nullptr;
  const auto found = props_.meshes.find(geometry);
  if (found == props_.meshes.end() || found->second.runs.empty()) return nullptr;
  return same_prop_light(stream.light, light) ? &found->second : nullptr;
}

void LibBgfxBackend::submit_bound_indirect(uint16_t view, bgfx::ProgramHandle program,
                                           bgfx::IndirectBufferHandle indirect, uint32_t first, uint32_t count) {
  auto& st = bind();
  uint8_t flags = BGFX_DISCARD_ALL;
  if (st.texture_run) {
    uint32_t kept = 0;
    for (size_t i = 0; i < kTextureStages; ++i)
      if (st.texture_bindings[i].valid) kept |= 1u << i;
    if (kept & ~st.texture_set_mask) forget_textures();
    else flags = BGFX_DISCARD_ALL & ~BGFX_DISCARD_BINDINGS;
  }
  count_draw(view);
  enc()->submit(view, program, indirect, first, count, 0, flags);
  st.texture_set_mask = 0;
  st.uniform_pending = false;
}

}  // namespace slrr
