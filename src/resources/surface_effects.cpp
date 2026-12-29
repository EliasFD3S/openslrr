#include "slrr/game_path.hpp"
#include "slrr/surface_effects.hpp"

#include "slrr/ground_surface.hpp"
#include "slrr/job_system.hpp"
#include "slrr/particle_cloud.hpp"
#include "slrr/rpk_index.hpp"
#include "slrr/skid_marks.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace slrr {
namespace {

// A missing id falls back to the stock default in particles.rpk.
uint32_t effect_id(const RpkIndex &rpk, uint32_t full_id, uint32_t local) {
  if (full_id) return full_id;
  const RpkPack *pack = rpk.pack_by_name("particles.rpk");
  return pack ? RpkIndex::make_full_id(pack->pack_id, local) : 0;
}

std::string read_game_file(const RpkIndex &rpk, std::string path) {
  std::replace(path.begin(), path.end(), '\\', '/');
  while (!path.empty() && (path.back() == ' ' || path.back() == '\t')) path.pop_back();
  std::ifstream in(game_path(std::filesystem::path(rpk.game_root()) / path), std::ios::binary);
  if (!in) return {};
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// The entry's `texture` id, in its own pack's slots, as a disk path.
std::string entry_texture(const RpkIndex &rpk, uint32_t id) {
  const std::string text = rpk.payload_prop(id, "texture");
  if (text.empty()) return {};
  const uint32_t local = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 16));
  const uint32_t resolved = rpk.resolve_embedded_id(RpkIndex::pack_from_full(id), local);
  return resolved ? rpk.texture_path_for_id(resolved) : std::string{};
}

// The particles.rpk entry of that alias and kind (#568), as a full id.
uint32_t particles_alias(const RpkIndex &rpk, const std::string &alias, uint8_t typeof_) {
  const RpkPack *pack = rpk.pack_by_name("particles.rpk");
  if (!pack || alias.empty()) return 0;
  for (const auto &entry : pack->entries)
    if (entry.typeof_ == typeof_ && entry.alias == alias)
      return RpkIndex::make_full_id(pack->pack_id, entry.type_id & 0xffff);
  return 0;
}

}  // namespace

uint16_t surface_particle_cloud(const RpkIndex &rpk, uint32_t full_id) {
  const uint32_t id = effect_id(rpk, full_id, kCloudAsphalt);
  if (!id) return 0xffff;
  if (const uint16_t known = particle_cloud_find(id); known != 0xffff)
    return particle_clouds()[known].ok ? known : 0xffff;
  const std::string cfg = rpk.payload_prop(id, "particle");
  ParticleCloudConfig config;
  if (!cfg.empty()) config = parse_particle_cloud(read_game_file(rpk, cfg));
  if (config.ok) config.texture = entry_texture(rpk, id);
  // OpenSLRR keys (#568): the sprite atlas and the companion cloud, both by
  // their alias in particles.rpk (everything from the RPKs, no direct reads).
  if (config.ok && !config.atlas.empty()) {
    const uint32_t texture = particles_alias(rpk, config.atlas, 7);
    if (texture) config.texture = rpk.texture_path_for_id(texture);
    else config.atlas_cols = config.atlas_rows = 0;
  }
  if (config.ok && !config.companion.empty()) {
    const uint32_t companion = particles_alias(rpk, config.companion, 14);
    if (companion && companion != id) config.companion_cloud = surface_particle_cloud(rpk, companion);
  }
  {
    std::string name = cfg;
    for (char &c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    config.emissive = name.find("spark") != std::string::npos;
    // The patch's backfire cloud (#528): flame embers, and its texture is
    // the jets' flame atlas.
    config.flame = name.find("backfire") != std::string::npos;
  }
  jobs_printf("[effects] cloud %08x %s: %s rate %.0f type %d texture %s\n", id, cfg.c_str(),
              config.ok ? "ok" : "missing", config.rate, config.type,
              config.texture.empty() ? "-" : std::filesystem::path(config.texture).filename().string().c_str());
  const bool ok = config.ok;
  const uint16_t index = particle_cloud_register(id, std::move(config));
  return ok ? index : 0xffff;
}

uint16_t surface_spark_cloud(const RpkIndex &rpk) {
  const RpkPack *pack = rpk.pack_by_name("particles.rpk");
  return pack ? surface_particle_cloud(rpk, RpkIndex::make_full_id(pack->pack_id, kCloudSparks))
              : uint16_t(0xffff);
}

uint16_t surface_backfire_cloud(const RpkIndex &rpk) {
  // particles.rpk 0x33, added by the patch (scripts/build_patch_rpks.py).
  constexpr uint32_t kCloudBackfire = 0x33;
  const RpkPack *pack = rpk.pack_by_name("particles.rpk");
  return pack ? surface_particle_cloud(rpk, RpkIndex::make_full_id(pack->pack_id, kCloudBackfire))
              : uint16_t(0xffff);
}

uint16_t surface_glass_cloud(const RpkIndex &rpk) {
  // particles.rpk 0x3C, added by the patch (scripts/build_patch_rpks.py).
  constexpr uint32_t kCloudGlass = 0x3C;
  const RpkPack *pack = rpk.pack_by_name("particles.rpk");
  return pack ? surface_particle_cloud(rpk, RpkIndex::make_full_id(pack->pack_id, kCloudGlass))
              : uint16_t(0xffff);
}

uint16_t surface_water_cloud(const RpkIndex &rpk) {
  const RpkPack *pack = rpk.pack_by_name("particles.rpk");
  return pack ? surface_particle_cloud(rpk, RpkIndex::make_full_id(pack->pack_id, kCloudWater))
              : uint16_t(0xffff);
}

uint16_t surface_skid_style(const RpkIndex &rpk, uint32_t full_id) {
  const uint32_t id = effect_id(rpk, full_id, kSkidAsphalt);
  if (!id) return 0;
  if (const uint16_t known = skid_mark_style_find(id); known != 0xffff) return known;
  const std::string cfg = rpk.payload_prop(id, "skidmark");
  const std::string text = cfg.empty() ? std::string{} : read_game_file(rpk, cfg);
  SkidMarkStyle style;
  const bool ok = !text.empty();
  if (ok) {
    style = parse_skid_mark_config(text);
    style.texture = entry_texture(rpk, id);
  }
  jobs_printf("[effects] skid %08x %s: %s width %.2f-%.2f tile %.2f texture %s\n", id,
              cfg.c_str(), ok ? "ok" : "missing", style.width_min, style.width_max,
              style.height,
              style.texture.empty() ? "-" : std::filesystem::path(style.texture).filename().string().c_str());
  // An unreadable mark keeps the untextured road strip.
  return ok ? skid_mark_style_register(id, std::move(style)) : skid_mark_style_register(id, {});
}

}  // namespace slrr
