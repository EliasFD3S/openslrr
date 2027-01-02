#include "slrr/game_path.hpp"
#include "slrr/scx_mesh.hpp"
#include "slrr/job_system.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

namespace slrr {
namespace {

uint32_t rd_u32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

float rd_f32(const uint8_t* p) {
  float f;
  std::memcpy(&f, p, 4);
  return f;
}

void expand_bbox(ScxMeshInfo& info, float x, float y, float z, bool& init) {
  if (!init) {
    info.bbox_min[0] = info.bbox_max[0] = x;
    info.bbox_min[1] = info.bbox_max[1] = y;
    info.bbox_min[2] = info.bbox_max[2] = z;
    init = true;
    return;
  }
  info.bbox_min[0] = std::min(info.bbox_min[0], x);
  info.bbox_min[1] = std::min(info.bbox_min[1], y);
  info.bbox_min[2] = std::min(info.bbox_min[2], z);
  info.bbox_max[0] = std::max(info.bbox_max[0], x);
  info.bbox_max[1] = std::max(info.bbox_max[1], y);
  info.bbox_max[2] = std::max(info.bbox_max[2], z);
}

// normal_offsets, when given, receives each vertex's normal byte offset in buf
// (UINT32_MAX for a vertex stored without one).
bool parse_v3(const std::vector<uint8_t>& buf, ScxGeometry& geo, bool want_geo,
              std::vector<uint32_t>* normal_offsets = nullptr) {
  ScxMeshInfo& info = geo.info;
  size_t off = 8;
  bool bbox_init = false;
  while (off + 4 <= buf.size()) {
    const size_t mat_start = off;
    const uint32_t size = rd_u32(buf.data() + off);
    if (size == 0) break;
    if (size != 56 && size != 104 && size != 136) {
      info.error = "v3 unsupported material size";
      return false;
    }
    if (off + size > buf.size()) {
      info.error = "v3 material overrun";
      return false;
    }
    ScxGroup group;
    // io_invo_scx SCX3Material: diffuse RGB+opacity @+4, tex indices @+44
    group.diffuse[0] = rd_f32(buf.data() + mat_start + 4);
    group.diffuse[1] = rd_f32(buf.data() + mat_start + 8);
    group.diffuse[2] = rd_f32(buf.data() + mat_start + 12);
    group.diffuse[3] = rd_f32(buf.data() + mat_start + 16);
    group.specular[0] = rd_f32(buf.data() + mat_start + 20);
    group.specular[1] = rd_f32(buf.data() + mat_start + 24);
    group.specular[2] = rd_f32(buf.data() + mat_start + 28);
    group.shininess = rd_f32(buf.data() + mat_start + 36);
    group.material_flags = rd_u32(buf.data() + mat_start + 40);
    group.reflection_strength = rd_f32(buf.data() + mat_start + 32);
    group.reflection_index = static_cast<uint16_t>(buf[mat_start+50] | (buf[mat_start+51]<<8));
    group.mix_index = static_cast<uint16_t>(buf[mat_start+52] | (buf[mat_start+53]<<8));
    if (size > 56) {
      group.base_map.channel = static_cast<uint16_t>(buf[mat_start+70] | (buf[mat_start+71]<<8));
      group.mix_map.channel = static_cast<uint16_t>(buf[mat_start+72] | (buf[mat_start+73]<<8));
      // Extended v3 self-illumination. Stock baked atlases also use this slot.
      const int16_t lm = static_cast<int16_t>(
          buf[mat_start + 0x38] | (buf[mat_start + 0x39] << 8));
      if (lm >= 0) {
        group.illumination_index = static_cast<uint16_t>(lm);
        group.illumination_map.channel = 1;
      }
    }
    group.texture_index = static_cast<uint16_t>(
        buf[mat_start + 44] | (buf[mat_start + 45] << 8));
    if (size == 136) {
      group.name.assign(reinterpret_cast<const char*>(buf.data() + mat_start + 104),
                       32);
      const auto nul = group.name.find('\0');
      if (nul != std::string::npos) group.name.resize(nul);
    }
    off += size;
    if (off + 4 > buf.size()) {
      info.error = "v3 missing vertex count";
      return false;
    }
    const uint32_t vcount = rd_u32(buf.data() + off);
    off += 4;
    const size_t stride = size > 56 ? 64u : 44u;
    if (off + static_cast<size_t>(vcount) * stride > buf.size()) {
      info.error = "v3 vertex overrun";
      return false;
    }
    const uint32_t base = static_cast<uint32_t>(geo.positions.size() / 3);
    for (uint32_t i = 0; i < vcount; ++i) {
      const uint8_t* v = buf.data() + off + static_cast<size_t>(i) * stride;
      const float x = rd_f32(v);
      const float y = rd_f32(v + 4);
      const float z = rd_f32(v + 8);
      expand_bbox(info, x, y, z, bbox_init);
      if (want_geo) {
        geo.positions.push_back(x);
        geo.positions.push_back(y);
        geo.positions.push_back(z);
        if (normal_offsets) normal_offsets->push_back(uint32_t(v + 12 - buf.data()));
        geo.normals.push_back(rd_f32(v + 12));
        geo.normals.push_back(rd_f32(v + 16));
        geo.normals.push_back(rd_f32(v + 20));
        geo.uvs.push_back(rd_f32(v + 24));
        geo.uvs.push_back(rd_f32(v + 28));
        geo.uv2.push_back(rd_f32(v + 32));
        geo.uv2.push_back(rd_f32(v + 36));
        geo.uv3.push_back(size > 56 ? rd_f32(v + 52) : 0);
        geo.uv3.push_back(size > 56 ? rd_f32(v + 56) : 0);
      }
    }
    off += static_cast<size_t>(vcount) * stride;
    if (off + 4 > buf.size()) {
      info.error = "v3 missing face count";
      return false;
    }
    const uint32_t face_count = rd_u32(buf.data() + off);
    off += 4;
    const size_t idx_bytes = static_cast<size_t>(face_count) * 12;
    if (off + idx_bytes > buf.size()) {
      info.error = "v3 index overrun";
      return false;
    }
    // Validate local indices even for metadata-only reads. An index into a
    // later group's vertices is still invalid for this material group.
    for (uint32_t t = 0; t < face_count; ++t) {
      const uint8_t* ix = buf.data() + off + static_cast<size_t>(t) * 12;
      if (rd_u32(ix) >= vcount || rd_u32(ix + 4) >= vcount ||
          rd_u32(ix + 8) >= vcount) {
        info.error = "v3 face vertex index out of range";
        return false;
      }
    }
    if (want_geo) {
      group.index_start = static_cast<uint32_t>(geo.indices.size());
      group.index_count = face_count * 3;
      for (uint32_t t = 0; t < face_count; ++t) {
        const uint8_t* ix = buf.data() + off + static_cast<size_t>(t) * 12;
        geo.indices.push_back(base + rd_u32(ix));
        geo.indices.push_back(base + rd_u32(ix + 4));
        geo.indices.push_back(base + rd_u32(ix + 8));
      }
      geo.groups.push_back(std::move(group));
    }
    off += idx_bytes;
    info.groups += 1;
    info.vertices += static_cast<int32_t>(vcount);
    info.triangles += static_cast<int32_t>(face_count);
  }
  info.ok = info.groups > 0;
  if (!info.ok && info.error.empty()) info.error = "v3 no groups";
  return info.ok;
}

size_t v4_weight_bytes(uint32_t flags) {
  // Influence group bits are mutually exclusive (SLRR_rev scx.md).
  if (flags & 0x4) return 4;
  if (flags & 0x8) return 8;
  if (flags & 0x10) return 12;
  return 0;  // 0x2 = one influence, no stored weights
}

size_t v4_vertex_stride(uint32_t flags) {
  size_t stride = 0;
  if (flags & 0x1) stride += 12;
  stride += v4_weight_bytes(flags);
  if (flags & 0x20) stride += 4;
  if (flags & 0x40) stride += 12;
  if (flags & 0x80) stride += 4;
  if (flags & 0x100) stride += 4;
  if (flags & 0x200) stride += 8;
  if (flags & 0x400) stride += 8;
  if (flags & 0x800) stride += 8;
  if (flags & 0x40000) stride += 12;
  return stride;
}

bool parse_v4(const std::vector<uint8_t>& buf, ScxGeometry& geo, bool want_geo,
              std::vector<uint32_t>* normal_offsets = nullptr) {
  ScxMeshInfo& info = geo.info;
  if (buf.size() < 12) {
    info.error = "v4 too small";
    return false;
  }
  const uint32_t dir_n = rd_u32(buf.data() + 8);
  size_t off = 12;
  if (off + static_cast<size_t>(dir_n) * 8 > buf.size()) {
    info.error = "v4 directory overrun";
    return false;
  }
  struct Dir {
    uint32_t type;
    uint32_t offset;
  };
  std::vector<Dir> dir;
  dir.reserve(dir_n);
  for (uint32_t i = 0; i < dir_n; ++i) {
    dir.push_back({rd_u32(buf.data() + off), rd_u32(buf.data() + off + 4)});
    off += 8;
  }

  const bool physics_only = !dir.empty() && dir[0].type == 1;

  bool bbox_init = false;
  ScxGroup mat{};
  std::vector<uint32_t> palette;
  bool have_mat = false;
  bool have_verts = false;
  uint32_t base = 0;
  uint32_t last_vcount = 0;
  uint32_t group_index_start = 0;

  auto finish_group = [&]() {
    if (!have_verts) return;
    if (want_geo) {
      ScxGroup g = mat;
      g.index_start = group_index_start;
      g.index_count =
          static_cast<uint32_t>(geo.indices.size()) - group_index_start;
      if (g.index_count > 0) geo.groups.push_back(std::move(g));
    }
    info.groups += 1;
    have_verts = false;
    last_vcount = 0;
    group_index_start = static_cast<uint32_t>(geo.indices.size());
  };

  for (const Dir& d : dir) {
    if (static_cast<size_t>(d.offset) + 8 > buf.size()) continue;
    const uint32_t type = rd_u32(buf.data() + d.offset);
    const uint32_t size = rd_u32(buf.data() + d.offset + 4);
    if (type != d.type || size < 8) continue;
    if (static_cast<size_t>(d.offset) + size > buf.size()) continue;
    const size_t chunk_end = static_cast<size_t>(d.offset) + size;
    size_t p = static_cast<size_t>(d.offset) + 8;

    if (type == 0 || (type == 1 && physics_only)) {
      finish_group();
      mat = ScxGroup{};
      have_mat = true;
      if (type == 0 && p + 12 <= chunk_end) {
        // flags u32, function u32, property count u32
        mat.material_type = rd_u32(buf.data() + p);
        mat.material_flags = rd_u32(buf.data() + p + 4);
        p += 8;  // flags + function word
        const uint32_t nprop = rd_u32(buf.data() + p);
        p += 4;
        for (uint32_t j = 0; j < nprop && p + 4 <= chunk_end; ++j) {
          const uint32_t prop = rd_u32(buf.data() + p);
          p += 4;
          if (prop <= 2) {
            if (p + 4 > chunk_end) break;
            if (want_geo && prop == 0) {
              mat.diffuse[0] = buf[p + 0] / 255.f;
              mat.diffuse[1] = buf[p + 1] / 255.f;
              mat.diffuse[2] = buf[p + 2] / 255.f;
              mat.diffuse[3] = buf[p + 3] / 255.f;
            } else if (want_geo && prop == 1) {
              mat.specular[0] = buf[p + 0] / 255.f;
              mat.specular[1] = buf[p + 1] / 255.f;
              mat.specular[2] = buf[p + 2] / 255.f;
            } else if (want_geo && prop == 2) {
              for (int c = 0; c < 3; ++c) mat.emission_color[c] = buf[p + c] / 255.f;
            }
            p += 4;
          } else if (prop >= 0x01000000u && prop <= 0x01000002u) {
            if (p + 4 > chunk_end) break;
            if (prop == 0x01000000u) mat.shininess = rd_f32(buf.data() + p);
            if (prop == 0x01000001u) mat.reflection_strength = rd_f32(buf.data()+p);
            p += 4;
          } else if (prop == 0x05000000u || prop == 0x07000000u) {
            if (p + 4 > chunk_end) break;
            if (prop == 0x05000000u)
              mat.alpha_reference = static_cast<uint8_t>(rd_u32(buf.data() + p));
            p += 4;
          } else if (prop >= 0x06000000u && prop <= 0x06000007u) {
            // tex index, channel, tiling, scaleUV, offsetUV
            if (p + 28 > chunk_end) break;
            const uint32_t tex_i = rd_u32(buf.data() + p);
            ScxTextureMap map;
            map.channel = rd_u32(buf.data()+p+4);
            map.tiling = rd_u32(buf.data()+p+8);
            map.scale_u = rd_f32(buf.data()+p+12);
            map.scale_v = rd_f32(buf.data()+p+16);
            map.offset_u = rd_f32(buf.data()+p+20);
            map.offset_v = rd_f32(buf.data()+p+24);
            // Prefer DiffuseMap (0x06000000); fall back to DiffuseMixSecond.
            if (prop == 0x06000000u ||
                (prop == 0x06000001u && mat.texture_index == 0xffff)) {
              mat.texture_index = static_cast<uint16_t>(tex_i);
              mat.base_map = map;
            }
            if (prop == 0x06000001u) { mat.mix_index=static_cast<uint16_t>(tex_i); mat.mix_map=map; }
            if (prop == 0x06000003u) { mat.reflection_index=static_cast<uint16_t>(tex_i); mat.reflection_map=map; }
            if (prop == 0x06000004u && tex_i < 0xffffu) {
              mat.illumination_index = static_cast<uint16_t>(tex_i);
              mat.illumination_map = map;
            }
            if (prop == 0x06000005u && tex_i < 0xffffu) {
              mat.emission_index = static_cast<uint16_t>(tex_i);
              mat.emission_map = map;
            }
            if (prop == 0x06000007u && tex_i < 0xffffu) {
              mat.lightmap_index = static_cast<uint16_t>(tex_i);
              mat.lightmap_map = map;
            }
            p += 28;
          } else if (prop == 0x08000000u) {
            if (p + 32 > chunk_end) break;
            if (want_geo) {
              mat.name.assign(reinterpret_cast<const char*>(buf.data() + p),
                              32);
              const auto nul = mat.name.find('\0');
              if (nul != std::string::npos) mat.name.resize(nul);
            }
            p += 32;
          } else {
            break;  // unknown — stop material props
          }
        }
      }
    } else if (type == 2 || type == 3) {
      // Chunk 3: reserved word, count, then bone ids. Chunk 2 is the same
      // two-bone palette without the count. Ids index the render skeleton.
      if (p + 4 > chunk_end) continue;
      p += 4;
      uint32_t count = 2;
      if (type == 3) {
        if (p + 4 > chunk_end) continue;
        count = rd_u32(buf.data() + p);
        p += 4;
      }
      if (count == 0 || count > 4096 ||
          p + static_cast<size_t>(count) * 4 > chunk_end)
        continue;
      palette.clear();
      palette.resize(count);
      for (uint32_t i = 0; i < count; ++i) {
        palette[i] = rd_u32(buf.data() + p);
        p += 4;
      }
    } else if (type == 4) {
      if (!have_mat) continue;
      if (have_verts) finish_group();
      if (p + 8 > chunk_end) continue;
      const uint32_t count = rd_u32(buf.data() + p);
      const uint32_t flags = rd_u32(buf.data() + p + 4);
      p += 8;
      if (!(flags & 0x1)) continue;
      const size_t stride = v4_vertex_stride(flags);
      if (stride == 0 ||
          p + static_cast<size_t>(count) * stride > chunk_end)
        continue;
      base = static_cast<uint32_t>(geo.positions.size() / 3);
      last_vcount = count;
      info.vertices += static_cast<int32_t>(count);
      have_verts = true;
      group_index_start = static_cast<uint32_t>(geo.indices.size());
      for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* v = buf.data() + p + static_cast<size_t>(i) * stride;
        size_t o = 0;
        const float x = rd_f32(v + o);
        const float y = rd_f32(v + o + 4);
        const float z = rd_f32(v + o + 8);
        o += 12;
        expand_bbox(info, x, y, z, bbox_init);
        // One influence flag: 0x2 stores none, 0x4/0x8/0x10 store one less
        // weight than the influence count. The last weight is 1 - sum.
        const int explicit_weights =
            (flags & 0x4) ? 1 : (flags & 0x8) ? 2 : (flags & 0x10) ? 3 : 0;
        const uint32_t influence = flags & 0x1e;
        const bool one_influence =
            influence && (influence & (influence - 1u)) == 0;
        float skin_w[4] = {};
        uint16_t skin_b[4] = {0xffff, 0xffff, 0xffff, 0xffff};
        bool skinned = false;
        if (one_influence && !palette.empty()) {
          float sum = 0.f;
          for (int k = 0; k < explicit_weights; ++k) {
            float weight = rd_f32(v + o);
            o += 4;
            if (!std::isfinite(weight) || weight < 0.f) weight = 0.f;
            skin_w[k] = weight;
            sum += weight;
          }
          if (explicit_weights < 4) {
            const float rest = 1.f - sum;
            skin_w[explicit_weights] = rest > 0.f ? rest : 0.f;
          }
          if (flags & 0x20) {
            for (int k = 0; k < 4; ++k) {
              const unsigned local = v[o + static_cast<size_t>(k)];
              if (local < palette.size() && palette[local] <= 0xfffeu)
                skin_b[k] = static_cast<uint16_t>(palette[local]);
              else if (k <= explicit_weights)
                skin_w[k] = 0.f;
            }
            o += 4;
          } else {
            for (int k = 0; k < 4; ++k)
              if (static_cast<size_t>(k) < palette.size() &&
                  palette[static_cast<size_t>(k)] <= 0xfffeu)
                skin_b[k] = static_cast<uint16_t>(palette[static_cast<size_t>(k)]);
          }
          skinned = true;
        } else {
          o += v4_weight_bytes(flags);
          if (flags & 0x20) o += 4;
        }
        float nx = 0.f, ny = 1.f, nz = 0.f;
        uint32_t normal_at = UINT32_MAX;
        if (flags & 0x40) {
          normal_at = uint32_t(v + o - buf.data());
          nx = rd_f32(v + o);
          ny = rd_f32(v + o + 4);
          nz = rd_f32(v + o + 8);
          o += 12;
        }
        if (flags & 0x80) o += 4;
        if (flags & 0x100) o += 4;
        float u = 0.f, vv = 0.f;
        if (flags & 0x200) {
          u = rd_f32(v + o);
          vv = rd_f32(v + o + 4);
          o += 8;
        }
        float u2=0,v2=0,u3=0,v3=0;
        if(flags&0x400) {u2=rd_f32(v+o);v2=rd_f32(v+o+4);o+=8;}
        if(flags&0x800) {u3=rd_f32(v+o);v3=rd_f32(v+o+4);o+=8;}
        if (want_geo) {
          if (skinned && geo.skin_weights.empty()) {
            const size_t prior = geo.positions.size() / 3;
            geo.skin_weights.assign(prior * 4, 0.f);
            geo.skin_bones.assign(prior * 4, 0);
          }
          geo.positions.push_back(x);
          geo.positions.push_back(y);
          geo.positions.push_back(z);
          if (normal_offsets) normal_offsets->push_back(normal_at);
          geo.normals.push_back(nx);
          geo.normals.push_back(ny);
          geo.normals.push_back(nz);
          geo.uvs.push_back(u);
          geo.uvs.push_back(vv);
          geo.uv2.push_back(u2); geo.uv2.push_back(v2);
          geo.uv3.push_back(u3); geo.uv3.push_back(v3);
          // The first skinned vertex has no preceding weights to backfill.
          if (skinned || !geo.skin_weights.empty()) {
            for (int k = 0; k < 4; ++k) {
              geo.skin_weights.push_back(skinned ? skin_w[k] : 0.f);
              geo.skin_bones.push_back(skinned ? skin_b[k] : 0);
            }
          }
        }
      }
    } else if (type == 5) {
      if (!have_mat || !have_verts) continue;
      if (p + 4 > chunk_end) continue;
      const uint32_t icount = rd_u32(buf.data() + p);
      p += 4;
      if (p + static_cast<size_t>(icount) * 2 > chunk_end) continue;
      info.triangles += static_cast<int32_t>(icount / 3);
      if (want_geo) {
        for (uint32_t i = 0; i + 2 < icount; i += 3) {
          const uint16_t a = static_cast<uint16_t>(
              buf[p + i * 2] | (buf[p + i * 2 + 1] << 8));
          const uint16_t b = static_cast<uint16_t>(
              buf[p + (i + 1) * 2] | (buf[p + (i + 1) * 2 + 1] << 8));
          const uint16_t c = static_cast<uint16_t>(
              buf[p + (i + 2) * 2] | (buf[p + (i + 2) * 2 + 1] << 8));
          if (a < last_vcount && b < last_vcount && c < last_vcount) {
            geo.indices.push_back(base + a);
            geo.indices.push_back(base + b);
            geo.indices.push_back(base + c);
          }
        }
      }
    }
  }
  finish_group();
  info.ok = info.vertices > 0 || info.triangles > 0;
  if (!info.ok) info.error = "v4 no geometry";
  return info.ok;
}

bool load_bytes(const std::string& path, std::vector<uint8_t>& buf,
                ScxMeshInfo& info) {
  info.path = path;
  std::ifstream in(game_path(path), std::ios::binary | std::ios::ate);
  if (!in) {
    info.error = "open failed";
    return false;
  }
  const auto sz = static_cast<size_t>(in.tellg());
  if (sz < 8) {
    info.error = "too small";
    return false;
  }
  in.seekg(0);
  buf.resize(sz);
  in.read(reinterpret_cast<char*>(buf.data()),
          static_cast<std::streamsize>(sz));
  if (!in || std::memcmp(buf.data(), "INVO", 4) != 0) {
    info.error = "not INVO";
    return false;
  }
  info.version = rd_u32(buf.data() + 4);
  return true;
}

}  // namespace

ScxMeshInfo parse_scx_file(const std::string& path) {
  ScxGeometry geo;
  std::vector<uint8_t> buf;
  if (!load_bytes(path, buf, geo.info)) return geo.info;
  if (geo.info.version == 3) {
    parse_v3(buf, geo, false);
  } else if (geo.info.version == 4) {
    parse_v4(buf, geo, false);
  } else {
    geo.info.error = "unsupported version";
  }
  return geo.info;
}

namespace {
std::string lower_ascii(std::string text) {
  for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

// Material overrides (#612): a text file next to the mesh, same name with
// the .materials extension. Each line names a texture and the material flags
// its sections take (SCX3: 0x1 alpha cutout, 0x101 blended; SCX4 render
// flags). It fixes addon maps whose authored flags do not suit this renderer
// without shipping the mesh again. Texture names come from the mesh (SCX4)
// or from the sibling .tex list (SCX3).
void apply_material_overrides(const std::string& path, ScxGeometry& geo) {
  const auto dot = path.find_last_of('.');
  const auto slash = path.find_last_of("\\/");
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return;
  std::ifstream overrides(game_path(path.substr(0, dot) + ".materials"));
  if (!overrides) return;
  std::vector<std::string> names = geo.textures;
  if (names.empty()) {
    std::ifstream list(game_path(path.substr(0, dot) + ".tex"));
    for (std::string line; std::getline(list, line);) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      names.push_back(line);
    }
  }
  std::unordered_map<std::string, uint32_t> flags;
  for (std::string line; std::getline(overrides, line);) {
    const auto hash = line.find('#');
    if (hash != std::string::npos) line.resize(hash);
    char name[260] = {};
    unsigned value = 0;
    if (std::sscanf(line.c_str(), "%259s %x", name, &value) == 2) flags[lower_ascii(name)] = value;
  }
  size_t changed = 0;
  for (auto& group : geo.groups) {
    if (group.texture_index >= names.size()) continue;
    const auto found = flags.find(lower_ascii(names[group.texture_index]));
    if (found == flags.end()) continue;
    group.material_flags = found->second;
    ++changed;
  }
  jobs_printf("[scx] %zu sections take material overrides from %s.materials\n", changed,
              path.substr(0, dot).c_str());
}
}  // namespace

ScxGeometry load_scx_geometry(const std::string& path) {
  ScxGeometry geo;
  std::vector<uint8_t> buf;
  if (!load_bytes(path, buf, geo.info)) return geo;
  if (geo.info.version == 3) {
    parse_v3(buf, geo, true);
  } else if (geo.info.version == 4) {
    parse_v4(buf, geo, true);
  } else {
    geo.info.error = "unsupported version";
  }
  if (geo.info.ok) apply_material_overrides(path, geo);
  if (geo.info.ok) {
    jobs_printf("[scx] geometry %s v=%u verts=%zu tris=%zu groups=%zu uvs=%zu\n",
                path.c_str(), geo.info.version, geo.positions.size() / 3,
                geo.indices.size() / 3, geo.groups.size(),
                geo.uvs.size() / 2);
    for (size_t i = 0; i < geo.groups.size() && i < 12; ++i) {
      const ScxGroup& g = geo.groups[i];
      jobs_printf("[scx]   group[%zu] tex=%u idx=%u..+%u '%s'\n", i,
                  g.texture_index, g.index_start, g.index_count,
                  g.name.c_str());
    }
  }
  return geo;
}

void scx_resolve_baked_lightmaps(ScxGeometry& geometry) {
  constexpr std::string_view legacy_atlases[] = {
      "/misc/garage/g1/g1shadow.dds", "/misc/garage/g1/g1objectshadow.dds",
      "/misc/garage/g2/g2shadow.dds", "/misc/garage/g2/g2objectshadow.dds",
      "/misc/garage/g3/g3shadow.dds", "/misc/garage/g3/g3objectshadow.dds",
      "/misc/garage/g4/t_garazs_shadow.dds", "/misc/garage/g4/t_01_shadow.dds",
      "/misc/garage/g4/t_object_shadow.dds",
      "/misc/dealer/textures/marketkulsoshadow.dds",
      "/misc/dealer/textures/marketbelsoshadow.dds",
      "/misc/dealer/textures/marketbutorshadow.dds",
      "/misc/dealer2/textures/market_shadow.dds",
      "/misc/dealer2/textures/market_talaj_shadow.dds",
      "/misc/dealer2/textures/market_raktar_shadow.dds"};
  for (auto& group : geometry.groups) {
    if (group.lightmap_index != 0xffff || group.illumination_index >= geometry.textures.size())
      continue;
    const auto channel = group.illumination_map.channel;
    if (channel != 1 && channel != 2) continue;
    const auto& uv = channel == 1 ? geometry.uv2 : geometry.uv3;
    if (uv.empty()) continue;
    std::string path = "/" + geometry.textures[group.illumination_index];
    std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) {
      return c == '\\' ? '/' : static_cast<char>(std::tolower(c));
    });
    if (!std::any_of(std::begin(legacy_atlases), std::end(legacy_atlases),
                     [&](std::string_view atlas) { return path.ends_with(atlas); }))
      continue;
    group.lightmap_index = group.illumination_index;
    group.lightmap_map = group.illumination_map;
  }
}

void scx_smooth_normals(ScxGeometry& geometry, float crease_degrees) {
  const size_t count = geometry.positions.size() / 3;
  const size_t triangles = geometry.indices.size() / 3;
  if (geometry.normals.size() < count * 3 || !triangles) return;
  using V = std::array<double, 3>;
  const auto at = [&](uint32_t i) {
    return V{geometry.positions[size_t(i) * 3], geometry.positions[size_t(i) * 3 + 1],
             geometry.positions[size_t(i) * 3 + 2]};
  };
  const auto sub = [](V a, V b) { return V{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
  const auto dot = [](V a, V b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  const auto cross = [](V a, V b) {
    return V{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
  };
  const auto unit = [&](V a) {
    const double length = std::sqrt(dot(a, a));
    return length > 0 ? V{a[0] / length, a[1] / length, a[2] / length} : V{};
  };

  // Copies of one point share an id.
  std::vector<uint32_t> point(count);
  uint32_t points = 0;
  {
    struct Key {
      uint32_t bits[3];
      bool operator==(const Key& o) const { return std::memcmp(bits, o.bits, sizeof(bits)) == 0; }
    };
    struct Hash {
      size_t operator()(const Key& k) const {
        return size_t((uint64_t(k.bits[0]) * 0x9E3779B97F4A7C15ull) ^
                      (uint64_t(k.bits[1]) * 0xC2B2AE3D27D4EB4Full) ^ k.bits[2]);
      }
    };
    std::unordered_map<Key, uint32_t, Hash> ids;
    ids.reserve(count);
    for (size_t i = 0; i < count; ++i) {
      Key key;
      std::memcpy(key.bits, &geometry.positions[i * 3], sizeof(key.bits));
      point[i] = ids.try_emplace(key, points).first->second;
      if (point[i] == points) ++points;
    }
  }

  // Unit face normals; degenerate or out-of-range triangles take no part.
  std::vector<V> face(triangles);
  std::vector<uint8_t> valid(triangles, 0);
  std::vector<uint32_t> start(size_t(points) + 1, 0);
  for (size_t t = 0; t < triangles; ++t) {
    const uint32_t* c = &geometry.indices[t * 3];
    if (c[0] >= count || c[1] >= count || c[2] >= count) continue;
    if (point[c[0]] == point[c[1]] || point[c[1]] == point[c[2]] || point[c[0]] == point[c[2]])
      continue;
    face[t] = unit(cross(sub(at(c[1]), at(c[0])), sub(at(c[2]), at(c[0]))));
    if (dot(face[t], face[t]) < .5) continue;
    valid[t] = 1;
    for (int k = 0; k < 3; ++k) ++start[size_t(point[c[k]]) + 1];
  }
  for (size_t p = 0; p < points; ++p) start[p + 1] += start[p];
  // The corners round each point: triangle * 3 + corner.
  std::vector<uint32_t> corners(start[points]);
  {
    std::vector<uint32_t> fill(start.begin(), start.end() - 1);
    for (size_t t = 0; t < triangles; ++t)
      if (valid[t])
        for (int k = 0; k < 3; ++k)
          corners[fill[point[geometry.indices[t * 3 + k]]]++] = uint32_t(t * 3 + k);
  }

  const double crease = std::cos(double(crease_degrees) * 3.14159265358979 / 180.0);
  std::vector<V> result(count);
  std::vector<uint8_t> done(count, 0);
  std::vector<uint32_t> group;
  std::vector<V> sums;
  for (uint32_t p = 0; p < points; ++p) {
    const uint32_t first = start[p], n = start[p + 1] - first;
    if (!n) continue;
    // Union the corners whose triangles share an edge through this point and
    // meet at less than the crease angle.
    group.resize(n);
    for (uint32_t a = 0; a < n; ++a) group[a] = a;
    const auto root = [&](uint32_t a) {
      while (group[a] != a) a = group[a] = group[group[a]];
      return a;
    };
    for (uint32_t a = 0; a < n; ++a) {
      const uint32_t ta = corners[first + a] / 3;
      for (uint32_t b = a + 1; b < n; ++b) {
        const uint32_t tb = corners[first + b] / 3;
        if (dot(face[ta], face[tb]) < crease) continue;
        int shared = 0;
        for (int i = 0; i < 3; ++i)
          for (int j = 0; j < 3; ++j)
            shared += point[geometry.indices[ta * 3 + i]] == point[geometry.indices[tb * 3 + j]];
        if (shared >= 2) group[root(a)] = root(b);
      }
    }
    // Each group's normal, weighted by the angle its triangles make at the point.
    sums.assign(n, V{});
    for (uint32_t a = 0; a < n; ++a) {
      const uint32_t corner = corners[first + a], t = corner / 3, k = corner % 3;
      const V here = at(geometry.indices[t * 3 + k]);
      const V e1 = unit(sub(at(geometry.indices[t * 3 + (k + 1) % 3]), here));
      const V e2 = unit(sub(at(geometry.indices[t * 3 + (k + 2) % 3]), here));
      const double angle = std::acos(std::clamp(dot(e1, e2), -1.0, 1.0));
      V& sum = sums[root(a)];
      for (int j = 0; j < 3; ++j) sum[j] += face[t][j] * angle;
    }
    // A vertex takes the groups of the triangles it is a corner of.
    for (uint32_t a = 0; a < n; ++a) {
      const uint32_t corner = corners[first + a];
      const uint32_t v = geometry.indices[corner];
      const uint32_t r = root(a);
      bool seen = false;
      for (uint32_t b = 0; b < a && !seen; ++b)
        seen = geometry.indices[corners[first + b]] == v && root(b) == r;
      if (seen) continue;
      for (int j = 0; j < 3; ++j) result[v][j] += sums[r][j];
      done[v] = 1;
    }
  }
  for (size_t i = 0; i < count; ++i) {
    if (!done[i]) continue;
    const V smooth = unit(result[i]);
    const V authored{geometry.normals[i * 3], geometry.normals[i * 3 + 1], geometry.normals[i * 3 + 2]};
    if (dot(smooth, smooth) < .5 || dot(smooth, authored) <= 0) continue;
    for (int j = 0; j < 3; ++j) geometry.normals[i * 3 + j] = float(smooth[j]);
  }
}

bool scx_rewrite_smooth_normals(const std::string& input, const std::string& output,
                                float crease_degrees, size_t* changed, std::string* error) {
  if (changed) *changed = 0;
  ScxGeometry geo;
  std::vector<uint8_t> buf;
  std::vector<uint32_t> offsets;
  if (!load_bytes(input, buf, geo.info)) {
    if (error) *error = geo.info.error;
    return false;
  }
  if (geo.info.version == 3) parse_v3(buf, geo, true, &offsets);
  else if (geo.info.version == 4) parse_v4(buf, geo, true, &offsets);
  else geo.info.error = "unsupported version";
  if (!geo.info.ok || offsets.size() * 3 != geo.normals.size()) {
    if (error) *error = geo.info.error.empty() ? "normal offsets do not match" : geo.info.error;
    return false;
  }
  const std::vector<float> before = geo.normals;
  scx_smooth_normals(geo, crease_degrees);
  size_t count = 0;
  for (size_t i = 0; i < offsets.size(); ++i) {
    if (offsets[i] == UINT32_MAX || offsets[i] + 12 > buf.size()) continue;
    if (std::memcmp(&before[i * 3], &geo.normals[i * 3], 12) == 0) continue;
    std::memcpy(buf.data() + offsets[i], &geo.normals[i * 3], 12);
    ++count;
  }
  if (changed) *changed = count;
  std::ofstream out(output, std::ios::binary);
  out.write(reinterpret_cast<const char*>(buf.data()), std::streamsize(buf.size()));
  if (!out) {
    if (error) *error = "cannot write " + output;
    return false;
  }
  return true;
}

}  // namespace slrr
