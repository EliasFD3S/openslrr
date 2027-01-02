// Sun uniforms, baked lightmaps, and the vehicle material pass.
#include "slrr/game_path.hpp"
#include "bgfx_lib_backend.hpp"
#include "point_shadows.hpp"
#include "shadow_quality.hpp"
#include "shadow_cascades.hpp"

#include "slrr/part_runtime.hpp"
#include "slrr/particle_cloud.hpp"
#include "slrr/skid_marks.hpp"
#include "slrr/dds_image.hpp"
#include "slrr/host_cursor.hpp"
#include "slrr/host_input.hpp"
#include "slrr/host_sfx.hpp"
#include "slrr/ptx_image.hpp"
#include "slrr/slrr_font.hpp"
#include "slrr/video_fmv.hpp"
#include "slrr/weather.hpp"

#include <bx/math.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace slrr {

thread_local LibBgfxBackend::BindState* LibBgfxBackend::t_bind_ = nullptr;
thread_local bgfx::Encoder* LibBgfxBackend::t_encoder_ = nullptr;
bgfx::Encoder* LibBgfxBackend::host_encoder_ = nullptr;

const char* LibBgfxBackend::draw_kind_name(size_t kind) {
  static const char* const names[] = {"Batched props", "Props", "Pedestrians", "Cars", "Other"};
  return kind < std::size(names) ? names[kind] : "?";
}
const char* LibBgfxBackend::draw_pass_name(size_t pass) {
  static const char* const names[] = {"World", "Sun cascades", "AO", "Reflections", "Lamp tiles", "Other"};
  return pass < std::size(names) ? names[pass] : "?";
}

LibBgfxBackend::BindingScope::BindingScope(LibBgfxBackend& b, uint16_t view) : backend(b) {
  auto& st = b.bind();
  st.binding_view = view;
  const bool sequential = view < b.sequential_views_.size() && b.sequential_views_.test(view);
  st.uniform_scope = b.uniform_cache_ && sequential;
  if (st.uniform_scope && (st.uniform_view != view || st.uniform_frame != b.frames_)) {
    ++st.uniform_generation;
    st.uniform_view = view;
    st.uniform_frame = b.frames_;
  }
  st.uniform_pending = false;
  st.texture_run = b.texture_cache_ && sequential;
  b.forget_textures();
  st.texture_set_mask = 0;
}

LibBgfxBackend::BindingScope::~BindingScope() {
  auto& b = backend;
  auto& st = b.bind();
  // Values set after the last submit attach to the next submit anywhere.
  if (st.uniform_pending) b.forget_uniforms();
  st.uniform_pending = false;
  st.uniform_scope = false;
  if (st.texture_run) enc()->discard(BGFX_DISCARD_BINDINGS);
  st.texture_run = false;
  st.texture_set_mask = 0;
  st.binding_view = UINT16_MAX;
}

void LibBgfxBackend::set_uniform(bgfx::UniformHandle handle, const float* value, uint16_t floats) {
  auto& st = bind();
  if (!bgfx::isValid(handle)) return;
  if (handle.idx >= st.uniform_values.size()) st.uniform_values.resize(size_t(handle.idx) + 1);
  auto& slot = st.uniform_values[handle.idx];
  ++st.uniform_sets;
  if (!st.uniform_scope) {
    slot.generation = 0;
    enc()->setUniform(handle, value);
    return;
  }
  const size_t bytes = size_t(std::min<uint16_t>(floats, 16)) * sizeof(float);
  if (slot.generation == st.uniform_generation && std::memcmp(slot.value.data(), value, bytes) == 0) {
    --st.uniform_sets;
    ++st.uniform_skips;
    return;
  }
  std::memcpy(slot.value.data(), value, bytes);
  slot.generation = st.uniform_generation;
  st.uniform_pending = true;
  enc()->setUniform(handle, value);
}

void LibBgfxBackend::set_texture(uint8_t stage, bgfx::UniformHandle sampler,
                                 bgfx::TextureHandle texture, uint32_t flags) {
  auto& st = bind();
  if (!st.texture_run || stage >= kTextureStages) {
    enc()->setTexture(stage, sampler, texture, flags);
    return;
  }
  st.texture_set_mask |= 1u << stage;
  auto& slot = st.texture_bindings[stage];
  if (slot.valid && slot.sampler == sampler.idx && slot.texture == texture.idx && slot.flags == flags) {
    ++st.texture_skips;
    return;
  }
  slot = {true, sampler.idx, texture.idx, flags};
  ++st.texture_sets;
  enc()->setTexture(stage, sampler, texture, flags);
}

void LibBgfxBackend::submit_bound(uint16_t view, bgfx::ProgramHandle program, uint32_t index_count) {
  auto& st = bind();
  uint8_t flags = BGFX_DISCARD_ALL;
  if (st.texture_run) {
    uint32_t kept = 0;
    for (size_t i = 0; i < kTextureStages; ++i)
      if (st.texture_bindings[i].valid) kept |= 1u << i;
    // A stage this draw did not set must stay unbound, as with a full discard.
    if (kept & ~st.texture_set_mask) forget_textures();
    else flags = BGFX_DISCARD_ALL & ~BGFX_DISCARD_BINDINGS;
  }
  submit_counted(view, program, flags);
  st.texture_set_mask = 0;
  st.uniform_pending = false;
  // bgfx drops a draw without indices together with its uniforms.
  if (!index_count) forget_uniforms();
}

namespace {
std::array<float, 4> mesh_uv_transform(const ScxTextureMap& uv) {
  return {uv.scale_u, uv.scale_v, uv.offset_u, uv.offset_v};
}

// Shared sun/local flare billboard primitive. z is the source's NDC depth,
// rather than a screen overlay: local glows test against ordinary scene depth.
void flare_sprite(MeshVertex* vertices, uint16_t* indices, unsigned next,
                  const float* inverse, float aspect, float z,
                  float cx, float cy, float half_x, float half_y, float angle,
                  float u, float v, float w, float h) {
  const float cos_angle = std::cos(angle), sin_angle = std::sin(angle);
  const uint16_t base = static_cast<uint16_t>(next * 4);
  for (unsigned i = 0; i < 4; ++i) {
    const float sx = i & 1 ? half_x : -half_x;
    const float sy = i & 2 ? -half_y : half_y;
    const auto p = bx::mulH({cx + (sx * cos_angle - sy * sin_angle) * aspect,
                             cy + sx * sin_angle + sy * cos_angle, z}, inverse);
    vertices[base + i] = {p.x, p.y, p.z, 0.f, 0.f, 1.f,
                          u + (i & 1 ? w : 0.f), v + (i & 2 ? h : 0.f)};
  }
  constexpr uint16_t quad[] = {0, 1, 2, 1, 3, 2};
  for (unsigned i = 0; i < 6; ++i) indices[next * 6 + i] = base + quad[i];
}
// The OpenSLRR flare atlas (#612, scripts/build_flare_atlas.py) sits next to
// the stock Flares.ptx and keeps its layout; the stock file is the fallback.
std::string host_flare_atlas(const std::string& stock) {
  static std::string last_stock, last_atlas;
  if (stock == last_stock) return last_atlas;
  last_stock = stock;
  last_atlas = stock;
  const auto slash = stock.find_last_of("\\/");
  if (slash != std::string::npos) {
    const auto candidate = game_path(stock.substr(0, slash + 1) + "openslrr_flares.png").string();
    std::error_code error;
    if (std::filesystem::exists(candidate, error)) last_atlas = candidate;
  }
  return last_atlas;
}
} // namespace

float LibBgfxBackend::probe_sun_visibility(const float* inverse, float aspect, float x,
                                           float y, const float* camera_position,
                                           uint16_t view_id) {
  if (bgfx::getCaps()->limits.maxOcclusionQueries < 2) return 1.f;
  if (!bgfx::isValid(sun_query_)) {
    sun_query_ = bgfx::createOcclusionQuery();
    sun_ref_query_ = bgfx::createOcclusionQuery();
    if (!bgfx::isValid(sun_query_) || !bgfx::isValid(sun_ref_query_)) return 1.f;
  }
  // Last frames' counts: visible samples over the same quad's full count.
  int32_t passed = 0, total = 0;
  if (bgfx::getResult(sun_query_, &passed) != bgfx::OcclusionQueryResult::NoResult &&
      bgfx::getResult(sun_ref_query_, &total) != bgfx::OcclusionQueryResult::NoResult &&
      total > 0) {
    const float measured = std::clamp(float(passed) / float(total), 0.f, 1.f);
    sun_visibility_ += (measured - sun_visibility_) * .35f;
  }
  if (bgfx::getAvailTransientVertexBuffer(8, layout_) < 8 ||
      bgfx::getAvailTransientIndexBuffer(12) < 12)
    return sun_visibility_;
  const bool clouds = frame_graphics().volumetric_clouds && frame_debug().clouds;
  float identity[16];
  bx::mtxIdentity(identity);
  // About 1.5 % of the screen height: a few hundred samples.
  const float half = .015f;
  for (int pass = 0; pass < 2; ++pass) {
    bgfx::TransientVertexBuffer vb;
    bgfx::TransientIndexBuffer ib;
    bgfx::allocTransientVertexBuffer(&vb, 4, layout_);
    bgfx::allocTransientIndexBuffer(&ib, 6);
    flare_sprite(reinterpret_cast<MeshVertex*>(vb.data), reinterpret_cast<uint16_t*>(ib.data), 0,
                 inverse, aspect, .001f, x, y, half, half, 0, 0, 0, 0, 0);
    const float sky[4] = {camera_position[0], camera_position[1], camera_position[2], 0.f};
    bind_baked_light(nullptr, BGFX_INVALID_HANDLE, false, nullptr, sky);
    // Pass 0 tests depth (sky only) and the clouds; pass 1 is the reference.
    const float settings[4] = {pass == 0 && clouds ? 1.f : 0.f, 6.f, 0.f, 0.f};
    enc()->setUniform(u_alpha_test_, settings);
    enc()->setTransform(identity);
    enc()->setVertexBuffer(0, &vb);
    enc()->setIndexBuffer(&ib);
    set_texture(0, s_tex_, white_tex_);
    // No colour write. The blend keeps the probe in the blended group, after
    // the opaque world it is tested against.
    enc()->setState((pass == 0 ? BGFX_STATE_DEPTH_TEST_GREATER : BGFX_STATE_DEPTH_TEST_ALWAYS) |
                    BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ZERO, BGFX_STATE_BLEND_ONE) |
                    BGFX_STATE_MSAA);
    count_draw(view_id);
    enc()->submit(view_id, program_, pass == 0 ? sun_query_ : sun_ref_query_);
  }
  return sun_visibility_;
}

void LibBgfxBackend::draw_sun_flare(const float* view, const float* projection, uint16_t view_id) {
  if (!interior_sun_active_ && std::none_of(instances_.begin(), instances_.end(),
                   [](const SceneInstance& instance) { return instance.sky; }))
    return;
  if (instances_.empty()) return;
  const auto sun = interior_sun_active_ ? interior_sun_ : instances_.front().lighting;
  auto flare = sun.flare;
  if (interior_sun_active_) {
    flare.min_size=.5f; flare.max_size=3.f;
    flare.color=0xe4e4e4ff; flare.flares=8; flare.rays=6;
  }
  if (!sun.has_direction || (!interior_sun_active_ && !flare.texture) || flare.max_size <= 0.f) return;

  // Directional lights point away from the sun. Reflect script Z into bgfx.
  const bx::Vec3 direction{-sun.direction[0], -sun.direction[1], sun.direction[2]};
  const float depth = direction.x * view[2] + direction.y * view[6] + direction.z * view[10];
  if (depth <= 0.f) return;
  const float x = projection[0] * (direction.x * view[0] + direction.y * view[4] +
                                   direction.z * view[8]) / depth;
  const float y = projection[5] * (direction.x * view[1] + direction.y * view[5] +
                                   direction.z * view[9]) / depth;
  const float edge = std::max(std::abs(x), std::abs(y));
  if (edge >= 1.1f) return;
  const float on_screen = std::clamp((1.1f - edge) * 5.f, 0.f, 1.f);
  const auto texture = tex_for_osd_icon(host_flare_atlas(interior_sun_active_
      ? draws_.daylight_flare : frame_texture_path(flare.texture)));
  if (texture.idx == white_tex_.idx) return;
  float combined[16], inverse[16], identity[16];
  bx::mtxMul(combined, view, projection);
  bx::mtxInverse(inverse, combined);
  bx::mtxIdentity(identity);
  const float aspect = float(height_) / width_;
  float camera[16]; bx::mtxInverse(camera, view);
  const float camera_position[4] = {camera[12],camera[13],camera[14],0.f};
  // Outdoors, buildings and clouds in front of the sun fade the whole flare
  // instead of cutting each sprite where it overlaps them.
  float visibility = on_screen * (interior_sun_active_ ? 1.f
      : probe_sun_visibility(inverse, aspect, x, y, camera_position, view_id));
  // The weather's height fog toward the sun (fog.sh, closed form for an
  // infinite ray): mist dims the flare, fog hides it.
  if (!interior_sun_active_ && fog_enabled_ && fog_density_ > 0.f) {
    const float rise = std::max(direction.y / std::max(bx::length(direction), 1e-5f), .01f);
    const float base = std::exp(-std::clamp((camera_position[1] - fog_base_) * fog_falloff_, -20.f, 20.f));
    visibility *= std::exp(-std::min(fog_density_ * base / (fog_falloff_ * rise), 30.f));
  }
  if (visibility < .005f) return;

  const uint32_t count = 1 + flare.rays + flare.flares;
  if (bgfx::getAvailTransientVertexBuffer(count * 4, layout_) < count * 4 ||
      bgfx::getAvailTransientIndexBuffer(count * 6) < count * 6) return;
  bgfx::TransientVertexBuffer vb;
  bgfx::TransientIndexBuffer ib;
  bgfx::allocTransientVertexBuffer(&vb, count * 4, layout_);
  bgfx::allocTransientIndexBuffer(&ib, count * 6);
  auto* vertices = reinterpret_cast<MeshVertex*>(vb.data);
  auto* indices = reinterpret_cast<uint16_t*>(ib.data);
  unsigned next = 0;
  auto sprite = [&](float cx, float cy, float half_x, float half_y, float angle,
                    float u, float v, float w, float h) {
    // Reversed-Z puts the far plane at 0. The sun sits just in front of it.
    flare_sprite(vertices, indices, next++, inverse, aspect, .001f,
                 cx, cy, half_x, half_y, angle, u, v, w, h);
  };
  const float size = .02f * std::lerp(std::min(flare.min_size, flare.max_size),
                                     flare.max_size, visibility);
  sprite(x, y, size, size, 0, 0, 0, .5f, .5f);
  // The atlas holds four streaks, one per 128 px row; the stock lights have
  // lf_ray_rotating, so the star turns as the sun crosses the screen.
  const float turn = std::atan2(y, x / aspect) * .5f;
  for (int i = 0; i < flare.rays; ++i) {
    // Broad beams (the OpenSLRR atlas widens them away from the sun), spread
    // unevenly so they do not read as a regular star.
    const float angle = turn + 3.14159265f * i / flare.rays + .22f * std::sin(i * 2.3f);
    sprite(x, y, size * (2.2f + 1.2f * (i % 3)), size * .8f,
           angle, .5f, .125f * (i % 4), .5f, .125f);
  }
  for (int i = 0; i < flare.flares; ++i) {
    const float t = 1.f - 1.8f * (i + 1) / (flare.flares + 1);
    const float radius = size * (.26f + .11f * (i % 4));
    sprite(x * t, y * t, radius, radius, 0, .25f * (i % 4),
           .5f + .25f * ((i / 4) % 2), .25f, .25f);
  }
  const float alpha = .32f * visibility * float(flare.color & 255) / 255.f;
  const float tint[] = {alpha * float(flare.color >> 24) / 255.f,
                        alpha * float((flare.color >> 16) & 255) / 255.f,
                        alpha * float((flare.color >> 8) & 255) / 255.f, 1.f};
  const float settings[] = {0.f, 1.f, 0.f, interior_sun_active_ ? -4.f : 0.f};
  // Gate every ghost/ray with the same camera-to-sun visibility, not its own
  // screen position. Select the aperture before binding the shadow uniforms
  // so the flare never rebinds the interior sun in the same draw (#728).
  bind_baked_light(nullptr, BGFX_INVALID_HANDLE, false, nullptr, nullptr,
                   BGFX_INVALID_HANDLE, interior_sun_active_ ? camera_position : nullptr);
  enc()->setUniform(u_color_, tint);
  enc()->setUniform(u_alpha_test_, settings);
  enc()->setTransform(identity);
  enc()->setVertexBuffer(0, &vb);
  enc()->setIndexBuffer(&ib);
  set_texture(0, s_tex_, texture);
  enc()->setState(BGFX_STATE_WRITE_RGB |
                 BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE));
  submit_counted(view_id, program_);
}

// The stock traffic front and rear lenses share one flare atlas. Batch
// them with per-vertex colour, depth testing and fog transmission, using
// the same additive mesh path as a self-lit window.
void LibBgfxBackend::draw_traffic_flares(const float* view, const float* projection,
                                         uint16_t view_id) {
  const auto& lenses = scene_.traffic_flares;
  if (lenses.empty() || !(projection[5] > 0.f)) return;
  float camera[16], combined[16], inverse[16], identity[16];
  bx::mtxInverse(camera, view);
  bx::mtxMul(combined, view, projection);
  bx::mtxInverse(inverse, combined);
  bx::mtxIdentity(identity);
  const float aspect = projection[0] / projection[5];
  BindingScope binding(*this, view_id);
  for (size_t first = 0, last; first < lenses.size(); first = last) {
    const auto id = lenses[first].texture;
    last = first + 1;
    while (last < lenses.size() && lenses[last].texture == id && last - first < 16384) ++last;
    const auto texture = tex_for_osd_icon(frame_texture_path(id));
    if (texture.idx == white_tex_.idx) continue;
    const auto count = static_cast<uint32_t>(last - first);
    if (bgfx::getAvailTransientVertexBuffer(4 * count, layout_) < 4 * count ||
        bgfx::getAvailTransientIndexBuffer(6 * count) < 6 * count) break;
    bgfx::TransientVertexBuffer vb;
    bgfx::TransientIndexBuffer ib;
    bgfx::allocTransientVertexBuffer(&vb, 4 * count, layout_);
    bgfx::allocTransientIndexBuffer(&ib, 6 * count);
    auto* vertices = reinterpret_cast<MeshVertex*>(vb.data);
    auto* indices = reinterpret_cast<uint16_t*>(ib.data);
    unsigned drawn = 0;
    for (size_t i = first; i < last; ++i) {
      const auto& lens = lenses[i];
      const auto& p = lens.position;
      const bx::Vec3 delta{camera[12] - p[0], camera[13] - p[1], camera[14] - p[2]};
      const float distance = bx::length(delta);
      if (!(distance > .05f && distance < lens.range)) continue;
      const auto& d = lens.direction;
      const float facing = bx::dot(delta, {d[0], d[1], d[2]}) / distance;
      if (!(facing > lens.outer)) continue;
      const float fade = std::min(1.f, (1.f - distance / lens.range) * 4.f);
      const float visibility = std::min(1.f, (facing - lens.outer) / std::max(.01f, 1.f - lens.outer));
      const float alpha = fade * visibility * lens.power * float(lens.color & 255) / 255.f;
      if (!(alpha > 0.f)) continue;
      // Pull just the lens off its housing. Nearer vehicles and scenery
      // still occlude the sprite through the main reversed-Z buffer.
      const float offset = std::min(lens.offset / distance, .5f);
      const bx::Vec3 position{p[0] + delta.x * offset, p[1] + delta.y * offset,
                              p[2] + delta.z * offset};
      const float depth = position.x * view[2] + position.y * view[6] +
                          position.z * view[10] + view[14];
      if (!(depth > .05f)) continue;
      const auto screen = bx::mulH(position, combined);
      const float size = lens.radius * projection[5] / depth;
      if (!(std::abs(screen.x) < 1.f + aspect * size && std::abs(screen.y) < 1.f + size)) continue;
      flare_sprite(vertices, indices, drawn, inverse, aspect, screen.z, screen.x, screen.y,
                   size, size * .55f, 0.f, 0.f, 0.f, lens.tile, lens.tile);
      const auto channel = [&](int shift) {
        return uint32_t(alpha * float((lens.color >> shift) & 255) + .5f);
      };
      const uint32_t rgba = channel(24) | channel(16) << 8 | channel(8) << 16 | 0xff000000u;
      for (unsigned j = 0; j < 4; ++j) vertices[4 * drawn + j].rgba = rgba;
      ++drawn;
    }
    if (!drawn) continue;
    const float tint[] = {1.f, 1.f, 1.f, 1.f};
    const float settings[] = {0.f, 2.f, 0.f, -3.f};
    // The lens texture already contains a halo. Keep its core narrow
    // enough for the original lamp housing to show through HDR bloom.
    const float gain[] = {std::sqrt(emissive_gain(view_id)), 0.f, 0.f, 0.f};
    bind_baked_light(nullptr);
    enc()->setUniform(u_color_, tint);
    enc()->setUniform(u_alpha_test_, settings);
    enc()->setUniform(u_emissive_, gain);
    enc()->setTransform(identity);
    enc()->setVertexBuffer(0, &vb, 0, drawn * 4);
    enc()->setIndexBuffer(&ib, 0, drawn * 6);
    set_texture(0, s_tex_, texture, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    enc()->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_GREATER |
                    BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE));
    submit_bound(view_id, program_, drawn * 6);
  }
}

// Stock flag-256 FakeSpot: central authored halo only, never a road light.
// Like the sun, this uses the existing atlas primitive, .02 size and .32 tint
// convention. Local size additionally follows camera perspective. Native
// screen-size units and ray/ghost distribution are not recovered; do not add
// guessed streaks, colours or brightness gains. SLRR_rev 2663d686,
// src/render/vehicle-flare.ts documents mode-2's glow tile and cm camera offset.
void LibBgfxBackend::draw_nitro_flares(const float* view, const float* projection,
                                      uint16_t view_id) {
  if (!frame_debug().car_lights || !frame_graphics().car_lights || !(projection[5] > 0.f)) return;
  const auto& lights = frame_car_lights();
  if (lights.empty()) return;
  float camera[16], combined[16], inverse[16], identity[16];
  bx::mtxInverse(camera, view);
  bx::mtxMul(combined, view, projection);
  bx::mtxInverse(inverse, combined);
  bx::mtxIdentity(identity);
  BindingScope binding(*this, view_id);
  unsigned drawn = 0;
  for (const auto& source : lights) {
    if (source.kind != CarLightKind::Nitro || drawn >= kCarLights) continue;
    const auto& light = source.light;
    const auto& flare = light.flare;
    if (!light.has_flare || !flare.texture || !(flare.max_size > 0.f) ||
        !(light.range > 0.f) || !(source.power > 0.f) ||
        (light.type != LightResourceType::FakeSpot && light.type != LightResourceType::FakePoint))
      continue;
    float to_camera[3];
    float distance2 = 0.f, direction2 = 0.f, facing = 0.f;
    for (int i = 0; i < 3; ++i) {
      to_camera[i] = camera[12 + i] - source.position[i];
      distance2 += to_camera[i] * to_camera[i];
      direction2 += source.direction[i] * source.direction[i];
      facing += source.direction[i] * to_camera[i];
    }
    const float distance = std::sqrt(distance2);
    if (!(distance > .001f) || distance >= light.range) continue;
    float visibility = std::clamp(source.power, 0.f, 1.f);
    if (light.type == LightResourceType::FakeSpot) {
      if (!(direction2 > 1e-6f) || !(light.phi > 0.f)) continue;
      const float outer = std::cos(std::min(light.phi, 6.2831853f) * .5f);
      const float inner = std::cos(std::clamp(light.theta, 0.f, light.phi) * .5f);
      facing /= distance * std::sqrt(direction2);
      visibility *= inner > outer
          ? std::clamp((facing - outer) / (inner - outer), 0.f, 1.f)
          : facing >= outer ? 1.f : 0.f;
    }
    const auto& a = light.attenuation;
    const float attenuation = a[0] + a[1] * distance + a[2] * distance2;
    if (!(attenuation > 0.f)) continue;
    // The stock range is a bound, not permission for a constant-screen glow.
    visibility *= std::clamp(1.f / attenuation, 0.f, 1.f) * (1.f - distance / light.range);
    if (!(visibility > 0.f)) continue;
    const float offset = std::min(light.glow_offset * .01f, distance * .5f);
    const bx::Vec3 position{source.position[0] + to_camera[0] * offset / distance,
                            source.position[1] + to_camera[1] * offset / distance,
                            source.position[2] + to_camera[2] * offset / distance};
    const float depth = position.x * view[2] + position.y * view[6] +
                        position.z * view[10] + view[14];
    if (!(depth > .001f)) continue;
    const auto screen = bx::mulH(position, combined);
    const float size = .02f * std::lerp(std::min(flare.min_size, flare.max_size),
                                       flare.max_size, visibility) * projection[5] / depth;
    if (!std::isfinite(size) || !(size > 0.f) ||
        std::abs(screen.x) > 1.f + size || std::abs(screen.y) > 1.f + size) continue;
    auto texture_path = frame_texture_path(flare.texture);
    // Stock particles:1F's lf_texture id is an empty type-14 entry, but the
    // same line explicitly names the actual flare artwork. Do not invent a
    // replacement when both authored sources are absent.
    if (texture_path.empty()) texture_path = light.flare_texture_path;
    const auto texture = tex_for_osd_icon(texture_path);
    if (texture.idx == white_tex_.idx) continue;
    if (bgfx::getAvailTransientVertexBuffer(4, layout_) < 4 ||
        bgfx::getAvailTransientIndexBuffer(6) < 6) break;
    bgfx::TransientVertexBuffer vb;
    bgfx::TransientIndexBuffer ib;
    bgfx::allocTransientVertexBuffer(&vb, 4, layout_);
    bgfx::allocTransientIndexBuffer(&ib, 6);
    const float tile = light.flare_texture_mode == 2 ? .5f : 1.f;
    flare_sprite(reinterpret_cast<MeshVertex*>(vb.data), reinterpret_cast<uint16_t*>(ib.data),
                 0, inverse, projection[0] / projection[5], screen.z,
                 screen.x, screen.y, size, size, 0.f, 0.f, 0.f, tile, tile);
    const float alpha = .32f * visibility * float(flare.color & 255) / 255.f;
    const float tint[4] = {alpha * float(flare.color >> 24) / 255.f,
                           alpha * float((flare.color >> 16) & 255) / 255.f,
                           alpha * float((flare.color >> 8) & 255) / 255.f, 1.f};
    const float settings[4] = {0.f, 1.f, 0.f, 0.f};
    bind_baked_light(nullptr);
    enc()->setUniform(u_color_, tint);
    enc()->setUniform(u_alpha_test_, settings);
    enc()->setTransform(identity);
    enc()->setVertexBuffer(0, &vb);
    enc()->setIndexBuffer(&ib);
    set_texture(0, s_tex_, texture, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    enc()->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_GREATER |
                   BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE));
    submit_bound(view_id, program_, 6);
    ++drawn;
  }
}

// Tyre skid marks (skid_marks.hpp): transient world quads, one draw per mark
// style. A mark multiplies the ground under it by its colour over its
// alpha (blend DST_COLOR, INV_SRC_ALPHA on a premultiplied source), so it
// needs no lighting and never lightens a shadowed surface. A textured style
// (#454: the ground's skid_SM texture and cfg) draws its texture tinted by
// the material's skid_SMcolor, at half opacity when unset (the original's
// default 0x80000000); the untextured strip keeps SLRR_rev's road
// mark (0x17191a at 0.62), a skid_SMcolor (#452) replacing the colour.
void LibBgfxBackend::draw_skid_marks(uint16_t view_id) {
  const auto& marks = draws_.skid_marks;
  const uint32_t quads = static_cast<uint32_t>(marks.size() / 4);
  if (!quads || !bgfx::isValid(particle_program_)) return;
  const auto& styles = draws_.skid_styles;
  std::vector<uint32_t> count(styles.size() + 1, 0);
  for (uint32_t q = 0; q < quads; ++q) ++count[std::min<size_t>(marks[q * 4].style, styles.size())];
  float identity[16];
  bx::mtxIdentity(identity);
  for (size_t style = 0; style < styles.size(); ++style) {
    const uint32_t n = count[style];
    if (!n) continue;
    const uint32_t vertex_count = n * 4, index_count = n * 6;
    if (bgfx::getAvailTransientVertexBuffer(vertex_count, layout_) < vertex_count ||
        bgfx::getAvailTransientIndexBuffer(index_count) < index_count) return;
    bgfx::TransientVertexBuffer vb;
    bgfx::TransientIndexBuffer ib;
    bgfx::allocTransientVertexBuffer(&vb, vertex_count, layout_);
    bgfx::allocTransientIndexBuffer(&ib, index_count);
    auto* out = reinterpret_cast<MeshVertex*>(vb.data);
    auto* index = reinterpret_cast<uint16_t*>(ib.data);
    const bool textured = !styles[style].texture.empty();
    const auto texture = textured ? tex_for_osd_icon(styles[style].texture) : white_tex_;
    uint32_t written = 0;
    for (uint32_t q = 0; q < quads; ++q) {
      if (marks[q * 4].style != style) continue;
      for (uint32_t k = 0; k < 4; ++k) {
        const auto& m = marks[q * 4 + k];
        // An unset skid_SMcolor is the original's default 0x80000000: half
        // opacity. Its black would hide the texture's own colour (the
        // churned earth of the grass marks), so the texture keeps its rgb.
        uint32_t colour = m.color ? m.color : textured ? 0x80ffffffu : 0xff17191au;
        const float opacity = textured ? 1.f : .62f;
        const float alpha = std::clamp(m.alpha, 0.f, 1.f) * opacity * float(colour >> 24) / 255.f;
        MeshVertex v{};
        v.x = m.x;
        v.y = m.y;
        v.z = -m.z;  // script space to render space, as part_car_lights
        v.ny = 1.f;
        v.u = m.u;
        v.v = m.v;
        v.v3 = 2.f;  // fs_particle: the mark mode
        const uint32_t a = static_cast<uint32_t>(std::lround(alpha * 255.f));
        v.rgba = ((colour >> 16) & 0xffu) | (colour & 0xff00u) | ((colour & 0xffu) << 16) | a << 24;
        out[written * 4 + k] = v;
      }
      const uint16_t base = static_cast<uint16_t>(written * 4);
      const uint16_t tri[6] = {base, uint16_t(base + 1), uint16_t(base + 2),
                               uint16_t(base + 1), uint16_t(base + 3), uint16_t(base + 2)};
      std::copy(std::begin(tri), std::end(tri), index + written * 6);
      ++written;
    }
    BindingScope binding(*this, view_id);
    enc()->setTransform(identity);
    enc()->setVertexBuffer(0, &vb);
    enc()->setIndexBuffer(&ib);
    set_texture(0, s_tex_, texture, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    set_texture(1, s_particle_depth_, white_tex_);
    enc()->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_GREATER |
                    BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_DST_COLOR,
                                          BGFX_STATE_BLEND_INV_SRC_ALPHA));
    submit_bound(view_id, particle_program_, index_count);
  }
}

// The light, camera and soft-depth inputs of fs_particle.sc (#454).
void LibBgfxBackend::bind_particle_uniforms(const float* view, uint16_t view_id) {
  SceneSun sun = env_.sun;
  const auto lit = std::find_if(instances_.begin(), instances_.end(), [](const SceneInstance& i) {
    return i.lighting.set && !i.sky;
  });
  if (lit != instances_.end()) sun = lit->lighting;
  float toward[4] = {0.f, 1.f, 0.f, 0.f};
  if (sun.has_direction) {
    // Game direction is where the light travels; toward it, Z into render space.
    toward[0] = -sun.direction[0];
    toward[1] = -sun.direction[1];
    toward[2] = sun.direction[2];
    toward[3] = 1.f;
  }
  const float diffuse[4] = {sun.diffuse[0], sun.diffuse[1], sun.diffuse[2], 0.f};
  const float ambient[4] = {sun.ambient[0], sun.ambient[1], sun.ambient[2], 0.f};
  // The sun cascades for vs_particle.sc's per-vertex shadow tap (stage 3).
  bind_scene_shadow(true, 3);
  set_uniform(u_particle_sun_, toward);
  set_uniform(u_particle_sun_color_, diffuse);
  set_uniform(u_particle_ambient_, ambient);
  // The view matrix's rows are the camera axes; its eye is -R^T t.
  float cam[16] = {view[0], view[4], view[8], 0.f, view[1], view[5], view[9], 0.f,
                   view[2], view[6], view[10], 0.f};
  cam[12] = -(view[0] * view[12] + view[1] * view[13] + view[2] * view[14]);
  cam[13] = -(view[4] * view[12] + view[5] * view[13] + view[6] * view[14]);
  cam[14] = -(view[8] * view[12] + view[9] * view[13] + view[10] * view[14]);
  cam[15] = 1.f;
  enc()->setUniform(u_particle_cam_, cam, 4);
  static const auto start = std::chrono::steady_clock::now();
  const float time = static_cast<float>(std::fmod(
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), 600.0));
  // The AO depth prepass (run for the particles too when AO is off) is the
  // readable scene depth; without it the smoke still fades into its ground
  // plane (fs_particle.sc).
  const bool soft = scene_depth_active_ && ao_world_view_ == view_id && bgfx::isValid(ao_depth_tex_) &&
                    ao_screen_width_ && ao_screen_height_;
  const float params[4] = {time, soft ? 1.f : 0.f,
                           soft ? 1.f / ao_screen_width_ : 0.f,
                           soft ? 1.f / ao_screen_height_ : 0.f};
  set_uniform(u_particle_params_, params);
  const float depth[4] = {ao_projection_[0], ao_projection_[1], ao_projection_[2], 0.f};
  set_uniform(u_particle_depth_, depth);
  set_texture(1, s_particle_depth_, soft ? ao_depth_tex_ : white_tex_,
              BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_POINT);
  bind_fog(view_id);
}

// A vehicle can be the first draw of a view, including a worker's opaque
// split. Bind the same camera and weather as scenery on this encoder.
void LibBgfxBackend::bind_fog(uint16_t view_id) {
  const bool enabled = fog_enabled_ && fog_view(view_id) && frame_debug().fog && frame_graphics().fog;
  const float air = outdoor_lighting_ && frame_graphics().dynamic_lighting ? env_.air_depth : 0.f;
  const float fog_color[4] = {fog_color_[0], fog_color_[1], fog_color_[2], enabled ? 1.f + air : 0.f};
  const float fog_range[4] = {fog_near_, fog_far_, fog_density_, fog_falloff_};
  const float fog_eye[4] = {fog_eye_[0], fog_eye_[1], fog_eye_[2], fog_base_};
  set_uniform(u_fog_color_, fog_color);
  set_uniform(u_fog_range_, fog_range);
  set_uniform(u_fog_eye_, fog_eye);
  set_uniform(u_fog_sun_, fog_sun_);
  set_uniform(u_fog_sun_dir_, fog_sun_dir_);
}

// Tyre smoke and ground dust (particle_cloud.hpp, #454): every live particle
// as a camera-facing impostor, sorted back to front, premultiplied alpha,
// one draw per run of the same cloud texture.
// Exhaust flames (#528): each a tongue along its motion, its root behind
// (toward the pipe) and its tip ahead, swelling with its age; fs_particle.sc
// mode 5 tears its edge with noise and heats its core. Added to the scene.
void LibBgfxBackend::draw_flame_particles(const float* view, uint16_t view_id,
                                          const std::vector<uint32_t>& flames) {
  if (flames.empty()) return;
  const auto& list = draws_.particles;
  const float right[3] = {view[0], view[4], view[8]};
  const float up[3] = {view[1], view[5], view[9]};
  constexpr size_t kBatch = 16000;
  const uint32_t n = static_cast<uint32_t>(std::min<size_t>(flames.size(), kBatch));
  if (bgfx::getAvailTransientVertexBuffer(n * 4, layout_) < n * 4 ||
      bgfx::getAvailTransientIndexBuffer(n * 6) < n * 6) return;
  bgfx::TransientVertexBuffer vb;
  bgfx::TransientIndexBuffer ib;
  bgfx::allocTransientVertexBuffer(&vb, n * 4, layout_);
  bgfx::allocTransientIndexBuffer(&ib, n * 6);
  auto* out = reinterpret_cast<MeshVertex*>(vb.data);
  auto* index = reinterpret_cast<uint16_t*>(ib.data);
  for (uint32_t j = 0; j < n; ++j) {
    const auto& p = list[flames[j]];
    const float t = std::clamp(p.age / p.life, 0.f, 1.f);
    const float width = std::max(particle_width(p) * .5f, .01f);
    const float vx = p.velocity[0], vy = p.velocity[1], vz = -p.velocity[2];
    float dx = right[0] * vx + right[1] * vy + right[2] * vz;
    float dy = up[0] * vx + up[1] * vy + up[2] * vz;
    const float screen = std::sqrt(dx * dx + dy * dy);
    if (screen > 1e-4f) {
      dx /= screen;
      dy /= screen;
    } else {
      dx = 1.f;
      dy = 0.f;
    }
    // An ember: a short streak, 4 ms of its motion beyond 1.5 widths.
    const float length = width * 1.5f + screen * .004f;
    float ax[3], ay[3];
    for (int k = 0; k < 3; ++k) {
      ax[k] = (right[k] * dx + up[k] * dy) * length;
      ay[k] = (up[k] * dx - right[k] * dy) * width;
    }
    const auto channel = [&](size_t k) {
      const float c = p.color0[k] + (p.color1[k] - p.color0[k]) * t;
      return static_cast<uint32_t>(std::lround(std::clamp(c, 0.f, 1.f) * 255.f));
    };
    const float alpha = std::clamp(p.alpha0 + (p.alpha1 - p.alpha0) * t, 0.f, 1.f);
    const uint32_t rgba = channel(0) | channel(1) << 8 | channel(2) << 16 |
                          static_cast<uint32_t>(std::lround(alpha * 255.f)) << 24;
    static constexpr float kCorner[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};
    for (int k = 0; k < 4; ++k) {
      MeshVertex v{};
      const float u = kCorner[k][0], w = kCorner[k][1];
      v.x = p.position[0] + ax[0] * u + ay[0] * w;
      v.y = p.position[1] + ax[1] * u + ay[1] * w;
      v.z = -p.position[2] + ax[2] * u + ay[2] * w;
      v.u = u;
      v.v = w;
      v.u2 = width;
      v.v2 = p.seed;
      v.u3 = t;
      v.v3 = 5.f;  // fs_particle: the flame mode
      v.rgba = rgba;
      out[j * 4 + k] = v;
    }
    const uint16_t base = static_cast<uint16_t>(j * 4);
    const uint16_t tri[6] = {base, uint16_t(base + 1), uint16_t(base + 2),
                             uint16_t(base + 1), uint16_t(base + 3), uint16_t(base + 2)};
    std::copy(std::begin(tri), std::end(tri), index + j * 6);
  }
  float identity[16];
  bx::mtxIdentity(identity);
  BindingScope binding(*this, view_id);
  bind_particle_uniforms(view, view_id);
  enc()->setTransform(identity);
  enc()->setVertexBuffer(0, &vb);
  enc()->setIndexBuffer(&ib);
  set_texture(0, s_tex_, white_tex_);
  enc()->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_GREATER |
                  BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE));
  submit_bound(view_id, particle_program_, n * 6);
}

// Exhaust backfire jets (#528): each a ribbon along its flame from the
// outlet to the tip, turned about its axis to face the camera, drawn by
// fs_particle.sc mode 6 from the flame atlas (particles.rpk). Seen down the
// pipe the ribbon thins to a line, so a round core (mode 7) takes over.
void LibBgfxBackend::draw_flame_jets(const float* view, uint16_t view_id) {
  const auto& jets = draws_.flame_jets;
  if (jets.empty() || !bgfx::isValid(particle_program_)) return;
  // Without the patch's particles.rpk there is no atlas, and no jet.
  const std::string& atlas = draws_.flame_texture;
  if (atlas.empty()) return;
  const float right[3] = {view[0], view[4], view[8]};
  const float up[3] = {view[1], view[5], view[9]};
  const float fwd[3] = {view[2], view[6], view[10]};
  float eye[3];
  for (int k = 0; k < 3; ++k)
    eye[k] = -(view[12] * right[k] + view[13] * up[k] + view[14] * fwd[k]);
  const uint32_t quads = static_cast<uint32_t>(jets.size() * 2);
  if (bgfx::getAvailTransientVertexBuffer(quads * 4, layout_) < quads * 4 ||
      bgfx::getAvailTransientIndexBuffer(quads * 6) < quads * 6) return;
  bgfx::TransientVertexBuffer vb;
  bgfx::TransientIndexBuffer ib;
  bgfx::allocTransientVertexBuffer(&vb, quads * 4, layout_);
  bgfx::allocTransientIndexBuffer(&ib, quads * 6);
  auto* out = reinterpret_cast<MeshVertex*>(vb.data);
  auto* index = reinterpret_cast<uint16_t*>(ib.data);
  uint32_t q = 0;
  const auto quad = [&](const float* centre, const float* ax, const float* ay, float width,
                        float seed, float age, float mode, uint32_t rgba) {
    static constexpr float kCorner[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};
    for (int k = 0; k < 4; ++k) {
      MeshVertex v{};
      const float u = kCorner[k][0], w = kCorner[k][1];
      v.x = centre[0] + ax[0] * u + ay[0] * w;
      v.y = centre[1] + ax[1] * u + ay[1] * w;
      v.z = centre[2] + ax[2] * u + ay[2] * w;
      v.u = u;
      v.v = w;
      v.u2 = width;
      v.v2 = seed;
      v.u3 = age;
      v.v3 = mode;
      v.rgba = rgba;
      out[q * 4 + k] = v;
    }
    const uint16_t base = static_cast<uint16_t>(q * 4);
    const uint16_t tri[6] = {base, uint16_t(base + 1), uint16_t(base + 2),
                             uint16_t(base + 1), uint16_t(base + 3), uint16_t(base + 2)};
    std::copy(std::begin(tri), std::end(tri), index + q * 6);
    ++q;
  };
  for (const auto& jet : jets) {
    // Render space: script Z flipped.
    const float root[3] = {jet.root[0], jet.root[1], -jet.root[2]};
    const float d[3] = {jet.direction[0], jet.direction[1], -jet.direction[2]};
    const float half = std::max(jet.length, .05f) * .5f;
    const float centre[3] = {root[0] + d[0] * half, root[1] + d[1] * half, root[2] + d[2] * half};
    float to_eye[3] = {eye[0] - centre[0], eye[1] - centre[1], eye[2] - centre[2]};
    const float distance = std::sqrt(to_eye[0] * to_eye[0] + to_eye[1] * to_eye[1] +
                                     to_eye[2] * to_eye[2]);
    if (!(distance > .3f)) continue;
    for (auto& c : to_eye) c /= distance;
    float side[3] = {d[1] * to_eye[2] - d[2] * to_eye[1], d[2] * to_eye[0] - d[0] * to_eye[2],
                     d[0] * to_eye[1] - d[1] * to_eye[0]};
    const float side_length = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
    const float end_on = std::clamp(1.f - side_length, 0.f, 1.f);
    if (side_length > 1e-3f) {
      for (auto& c : side) c /= side_length;
    } else {
      std::copy(right, right + 3, side);
    }
    const uint32_t alpha =
        static_cast<uint32_t>(std::lround(std::clamp(.75f + .25f * jet.strength, 0.f, 1.f) * 255.f));
    const float ax[3] = {d[0] * half, d[1] * half, d[2] * half};
    const float ay[3] = {side[0] * jet.width, side[1] * jet.width, side[2] * jet.width};
    quad(centre, ax, ay, jet.width, jet.seed, jet.age, 6.f, 0x00ffffffu | alpha << 24);
    // The core seen down the pipe: a ball as wide as the flame, fading in
    // as the ribbon turns end on.
    const float core = jet.width * (1.4f + 1.2f * std::min(jet.length, 1.f));
    const float cx[3] = {right[0] * core, right[1] * core, right[2] * core};
    const float cy[3] = {up[0] * core, up[1] * core, up[2] * core};
    const float core_centre[3] = {root[0] + d[0] * core * .6f, root[1] + d[1] * core * .6f,
                                  root[2] + d[2] * core * .6f};
    const uint32_t core_alpha = static_cast<uint32_t>(
        std::lround(std::clamp(end_on * end_on * 1.6f, 0.f, 1.f) * float(alpha)));
    quad(core_centre, cx, cy, core, jet.seed, jet.age, 7.f, 0x00ffffffu | core_alpha << 24);
  }
  if (q == 0) return;
  float identity[16];
  bx::mtxIdentity(identity);
  BindingScope binding(*this, view_id);
  bind_particle_uniforms(view, view_id);
  enc()->setTransform(identity);
  enc()->setVertexBuffer(0, &vb, 0, q * 4);
  enc()->setIndexBuffer(&ib, 0, q * 6);
  set_texture(0, s_tex_, tex_for_osd_icon(atlas), BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
  enc()->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_GREATER |
                  BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE));
  submit_bound(view_id, particle_program_, q * 6);
}

void LibBgfxBackend::draw_particles(const float* view, const float* projection,
                                    uint16_t view_id) {
  (void)projection;
  draw_flame_jets(view, view_id);
  const auto& list = draws_.particles;
  const auto& clouds = draws_.clouds;
  if (list.empty() || !bgfx::isValid(particle_program_)) return;
  const float right[3] = {view[0], view[4], view[8]};
  const float up[3] = {view[1], view[5], view[9]};
  struct Item {
    float depth;
    uint32_t index;
  };
  std::vector<Item> order;
  std::vector<uint32_t> sparks;  // emissive, added after the smoke
  std::vector<uint32_t> flames;  // exhaust flames (#528), added too
  order.reserve(list.size());
  for (uint32_t i = 0; i < list.size(); ++i) {
    const auto& p = list[i];
    if (p.cloud >= clouds.size()) continue;
    const float t = std::clamp(p.age / p.life, 0.f, 1.f);
    const float radius = particle_width(p) * .5f;
    const float x = p.position[0], y = p.position[1], z = -p.position[2];
    const float depth = view[2] * x + view[6] * y + view[10] * z + view[14];
    // The billboard lies at its centre's depth, and fs_particle.sc fades a
    // puff to nothing before 0.35 m: one that close covers the screen at
    // zero alpha, so it is not drawn at all.
    if (depth < .35f || !(radius > 0.f)) continue;
    if (clouds[p.cloud].flame) {
      flames.push_back(i);
      continue;
    }
    if (clouds[p.cloud].emissive) {
      sparks.push_back(i);
      continue;
    }
    order.push_back({depth, i});
  }
  if (order.empty() && sparks.empty() && flames.empty()) return;
  std::sort(order.begin(), order.end(), [](const Item& a, const Item& b) { return a.depth > b.depth; });
  constexpr size_t kBatch = 16000;  // 16-bit indices: 4 vertices per particle
  float identity[16];
  bx::mtxIdentity(identity);
  size_t begin = 0;
  while (begin < order.size()) {
    const uint16_t cloud = list[order[begin].index].cloud;
    const std::string& texture_path = clouds[cloud].texture;
    size_t end = begin + 1;
    while (end < order.size() && end - begin < kBatch &&
           clouds[list[order[end].index].cloud].texture == texture_path)
      ++end;
    const uint32_t n = static_cast<uint32_t>(end - begin);
    const uint32_t vertex_count = n * 4, index_count = n * 6;
    if (bgfx::getAvailTransientVertexBuffer(vertex_count, layout_) < vertex_count ||
        bgfx::getAvailTransientIndexBuffer(index_count) < index_count) return;
    bgfx::TransientVertexBuffer vb;
    bgfx::TransientIndexBuffer ib;
    bgfx::allocTransientVertexBuffer(&vb, vertex_count, layout_);
    bgfx::allocTransientIndexBuffer(&ib, index_count);
    auto* out = reinterpret_cast<MeshVertex*>(vb.data);
    auto* index = reinterpret_cast<uint16_t*>(ib.data);
    for (uint32_t j = 0; j < n; ++j) {
      const auto& p = list[order[begin + j].index];
      const auto& config = clouds[p.cloud];
      const float t = std::clamp(p.age / p.life, 0.f, 1.f);
      const float radius = particle_width(p) * .5f;
      // The cfg's alpha ramp, eased (t^1.5) so a cloud holds its body before
      // it thins out, faded in over its first 0.15 s so a puff swells
      // instead of popping.
      const float alpha = std::clamp((p.alpha0 + (p.alpha1 - p.alpha0) * std::pow(t, 1.5f)) *
                                         std::clamp(p.age / .15f, 0.f, 1.f), 0.f, 1.f);
      const auto channel = [&](size_t k) {
        const float c = p.color0[k] + (p.color1[k] - p.color0[k]) * t;
        return static_cast<uint32_t>(std::lround(std::clamp(c, 0.f, 1.f) * 255.f));
      };
      const uint32_t rgba = channel(0) | channel(1) << 8 | channel(2) << 16 |
                            static_cast<uint32_t>(std::lround(alpha * 255.f)) << 24;
      const bool debris = config.type == 1;
      // A sprite atlas (#568): one tile per particle, picked by its seed.
      const int tiles = debris ? config.atlas_cols * config.atlas_rows : 0;
      const float cx = p.position[0], cy = p.position[1], cz = -p.position[2];
      const auto& n_ground = p.ground_normal;
      // A scripted effect has no ground plane (zero normal): nothing to fade into.
      const bool grounded = n_ground[0] != 0.f || n_ground[1] != 0.f || n_ground[2] != 0.f;
      const float height = !grounded ? 1000.f
                                     : (p.position[0] - p.ground[0]) * n_ground[0] +
                                           (p.position[1] - p.ground[1]) * n_ground[1] +
                                           (p.position[2] - p.ground[2]) * n_ground[2];
      // Debris spins with the cfg's angle; a smoke impostor stays upright
      // (its noise is three-dimensional, so it needs no rotation).
      float ax[3] = {right[0], right[1], right[2]}, ay[3] = {up[0], up[1], up[2]};
      if (debris) {
        const float angle = p.angle0 + (p.angle1 - p.angle0) * t + p.seed * 6.2831853f +
                            p.age * 6.f * (p.seed - .5f);
        const float c = std::cos(angle), s = std::sin(angle);
        for (int k = 0; k < 3; ++k) {
          ax[k] = right[k] * c + up[k] * s;
          ay[k] = up[k] * c - right[k] * s;
        }
      }
      static constexpr float kCorner[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};
      for (int k = 0; k < 4; ++k) {
        MeshVertex v{};
        const float u = kCorner[k][0], w = kCorner[k][1];
        v.x = cx + (ax[0] * u + ay[0] * w) * radius;
        v.y = cy + (ax[1] * u + ay[1] * w) * radius;
        v.z = cz + (ax[2] * u + ay[2] * w) * radius;
        // vs_particle.sc writes the lamp light into the normal slot.
        v.u = u;
        v.v = w;
        v.u2 = radius;
        v.v2 = p.seed;
        v.u3 = height;
        v.v3 = debris ? 1.f : 0.f;
        if (tiles > 0) {
          // fs_particle.sc mode 8: v2 the tile, u3 the grid (cols + rows / 16).
          const int tile = std::min(tiles - 1, static_cast<int>(p.seed * static_cast<float>(tiles)));
          v.v2 = static_cast<float>(tile) + .5f;
          v.u3 = static_cast<float>(config.atlas_cols) + static_cast<float>(config.atlas_rows) / 16.f;
          v.v3 = 8.f;
        }
        v.rgba = rgba;
        out[j * 4 + k] = v;
      }
      const uint16_t base = static_cast<uint16_t>(j * 4);
      const uint16_t tri[6] = {base, uint16_t(base + 1), uint16_t(base + 2),
                               uint16_t(base + 1), uint16_t(base + 3), uint16_t(base + 2)};
      std::copy(std::begin(tri), std::end(tri), index + j * 6);
    }
    const auto texture = texture_path.empty() ? white_tex_ : tex_for_osd_icon(texture_path);
    BindingScope binding(*this, view_id);
    bind_particle_uniforms(view, view_id);
    enc()->setTransform(identity);
    enc()->setVertexBuffer(0, &vb);
    enc()->setIndexBuffer(&ib);
    set_texture(0, s_tex_, texture, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    enc()->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_GREATER |
                    BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA));
    submit_bound(view_id, particle_program_, index_count);
    begin = end;
  }
  draw_flame_particles(view, view_id, flames);
  // Sparks: glowing streaks along their motion, added to the scene (no
  // light, no shadow, no sorting), fs_particle.sc mode 4.
  if (sparks.empty()) return;
  const uint32_t n = static_cast<uint32_t>(std::min<size_t>(sparks.size(), kBatch));
  if (bgfx::getAvailTransientVertexBuffer(n * 4, layout_) < n * 4 ||
      bgfx::getAvailTransientIndexBuffer(n * 6) < n * 6) return;
  bgfx::TransientVertexBuffer vb;
  bgfx::TransientIndexBuffer ib;
  bgfx::allocTransientVertexBuffer(&vb, n * 4, layout_);
  bgfx::allocTransientIndexBuffer(&ib, n * 6);
  auto* out = reinterpret_cast<MeshVertex*>(vb.data);
  auto* index = reinterpret_cast<uint16_t*>(ib.data);
  for (uint32_t j = 0; j < n; ++j) {
    const auto& p = list[sparks[j]];
    const float t = std::clamp(p.age / p.life, 0.f, 1.f);
    // At least 2 cm wide so a spark reads; a streak of 25 ms of its motion.
    const float width = std::max(particle_width(p) * .5f, .02f);
    const float vx = p.velocity[0], vy = p.velocity[1], vz = -p.velocity[2];
    float dx = right[0] * vx + right[1] * vy + right[2] * vz;
    float dy = up[0] * vx + up[1] * vy + up[2] * vz;
    const float screen = std::sqrt(dx * dx + dy * dy);
    if (screen > 1e-4f) {
      dx /= screen;
      dy /= screen;
    } else {
      dx = 1.f;
      dy = 0.f;
    }
    const float speed = std::sqrt(vx * vx + vy * vy + vz * vz);
    const float length = width + speed * .025f;
    float ax[3], ay[3];
    for (int k = 0; k < 3; ++k) {
      ax[k] = (right[k] * dx + up[k] * dy) * length;
      ay[k] = (up[k] * dx - right[k] * dy) * width;
    }
    const auto channel = [&](size_t k) {
      const float c = p.color0[k] + (p.color1[k] - p.color0[k]) * t;
      return static_cast<uint32_t>(std::lround(std::clamp(c, 0.f, 1.f) * 255.f));
    };
    const float alpha = std::clamp(p.alpha0 + (p.alpha1 - p.alpha0) * t, 0.f, 1.f);
    const uint32_t rgba = channel(0) | channel(1) << 8 | channel(2) << 16 |
                          static_cast<uint32_t>(std::lround(alpha * 255.f)) << 24;
    static constexpr float kCorner[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};
    for (int k = 0; k < 4; ++k) {
      MeshVertex v{};
      const float u = kCorner[k][0], w = kCorner[k][1];
      v.x = p.position[0] + ax[0] * u + ay[0] * w;
      v.y = p.position[1] + ax[1] * u + ay[1] * w;
      v.z = -p.position[2] + ax[2] * u + ay[2] * w;
      v.u = u;
      v.v = w;
      v.u2 = width;
      v.v3 = 4.f;  // fs_particle: the spark mode
      v.rgba = rgba;
      out[j * 4 + k] = v;
    }
    const uint16_t base = static_cast<uint16_t>(j * 4);
    const uint16_t tri[6] = {base, uint16_t(base + 1), uint16_t(base + 2),
                             uint16_t(base + 1), uint16_t(base + 3), uint16_t(base + 2)};
    std::copy(std::begin(tri), std::end(tri), index + j * 6);
  }
  BindingScope binding(*this, view_id);
  bind_particle_uniforms(view, view_id);
  enc()->setTransform(identity);
  enc()->setVertexBuffer(0, &vb);
  enc()->setIndexBuffer(&ib);
  set_texture(0, s_tex_, white_tex_);
  enc()->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_GREATER |
                  BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE));
  submit_bound(view_id, particle_program_, n * 6);
}

// The fourth light-data row covers 128 intervals on each horizontal axis.
// Each texel holds the same 64 lamp indices in four exact 16-bit pieces.
// Intersecting X and Z candidates only removes lamps outside their range.
// The shader still tests the exact 3D distance, direction and visibility.
static std::array<float, 3> pack_lamp_grid(const LampLight* lamps, size_t count, float* row) {
  constexpr int cells = 128;
  if (count < 8) return {};  // small lists are cheaper without grid reads
  float low[2]{lamps[0].position[0], lamps[0].position[2]};
  float high[2]{low[0], low[1]};
  for (size_t i = 0; i < count; ++i) {
    const auto& lamp = lamps[i];
    for (int axis = 0; axis < 2; ++axis) {
      const float c = lamp.position[2 * axis];
      // Invalid or unreasonably large coordinates use the full list.
      if (!(std::abs(c) < 1e6f && lamp.range > 0.f && lamp.range < 1e6f)) return {};
      low[axis] = std::min(low[axis], c - lamp.range);
      high[axis] = std::max(high[axis], c + lamp.range);
    }
  }
  // Fit the actual lights, including distant or fading ones. Leave room
  // for rounding at both edges, and for float differences at cell seams.
  const float width = std::max(high[0] - low[0], high[1] - low[1]);
  const float step = std::max(1.f, std::ceil(width / (cells - 4)));
  const float scale = 1.f / step;
  for (float& x : low) x = std::floor(x) - step;
  for (size_t i = 0; i < count; ++i) {
    const auto& lamp = lamps[i];
    const float bit = float(1u << (i % 16));
    for (int axis = 0; axis < 2; ++axis) {
      const float c = lamp.position[2 * axis] - low[axis];
      const float range = lamp.range + .25f;
      const int first = std::max(0, int(std::floor((c - range) * scale)));
      const int last = std::min(cells - 1, int(std::floor((c + range) * scale)));
      for (int cell = first; cell <= last; ++cell)
        row[4 * (axis * cells + cell) + i / 16] += bit;
    }
  }
  return {low[0], low[1], scale};
}

// Use the same held sun as update_car_depth. Below the horizon, or
// without the near map, the existing contact remains the only footprint.
float LibBgfxBackend::vehicle_sun_strength() const {
  const auto& sun = env_.light;
  if (!car_depth_active_ || !shadow_sun_valid_ || !sun.has_direction ||
      !(sun.diffuse[0] > 0.f || sun.diffuse[1] > 0.f || sun.diffuse[2] > 0.f)) return 0.f;
  const float t = std::clamp((-shadow_sun_direction_[1] - .08f) / .20f, 0.f, 1.f);
  return .9f * t * t * (3.f - 2.f * t);
}

// Rows 4 and 5 use four texels per car. Axes are local to the chassis,
// with only the final world Z reflected. The contact plane is at the tyre
// bottoms, including the current suspension travel. No floor ray is needed.
static void pack_vehicle_contact(const VehicleFootprint& car, size_t index, const float* travel,
                                 float* body, float* tyres, float* masks) {
  const auto& m = car.frame;
  const auto& lo = car.box_min;
  const auto& hi = car.box_max;
  const float cx = (hi[0] + lo[0]) * .5f, cz = (hi[2] + lo[2]) * .5f;
  float cy = 0.f;
  int wheels = 0;
  for (const auto& w : car.wheels)
    if (w[3] > 0.f) {
      cy += w[1];
      ++wheels;
    }
  cy = wheels ? cy / wheels : lo[1];
  for (int j = 0; j < 3; ++j) {
    const float sign = j == 2 ? -1.f : 1.f;
    body[j] = sign * (m[12+j] + cx*m[j] + cy*m[4+j] + cz*m[8+j]);
    body[4+j] = sign * m[j];
    body[8+j] = sign * m[8+j];
    if (!(std::abs(body[j]) < 1e6f)) return;
  }
  body[3] = std::clamp(car.fade, 0.f, 1.f);
  body[7] = (hi[0] - lo[0]) * .5f;
  body[11] = (hi[2] - lo[2]) * .5f;
  float x_bound = body[7] + .6f, z_bound = body[11] + .6f;
  for (size_t i = 0; i < car.wheels.size(); ++i) {
    const auto& w = car.wheels[i];
    if (!(w[3] > 0.f)) continue;
    float* t = tyres + 4*i;
    t[0] = w[0] - cx;
    t[1] = w[1] - cy;
    t[2] = w[2] - cz;
    t[3] = std::clamp(w[3], .05f, .45f);
    x_bound = std::max(x_bound, std::abs(t[0]) + t[3] + .35f);
    z_bound = std::max(z_bound, std::abs(t[2]) + .6f);
  }
  // Intersect the ray with the banked tyre plane. Both the held sun
  // and the chassis axes here are still in script space. The silhouette
  // rises to 90% of the measured roof height and travels at most 4 m.
  if (travel) {
    const auto along = [&](int axis) {
      return m[axis]*travel[0] + m[axis+1]*travel[1] + m[axis+2]*travel[2];
    };
    const float down = -along(4), roof = hi[1] - cy;
    if (down > .16f && roof > 0.f && std::isfinite(roof)) {
      body[12] = along(0) / down;
      body[13] = along(8) / down;
      body[14] = std::min(.45f * roof, 2.f * down);
    }
  }
  // Include outboard wheels when rejecting contacts in the shader.
  body[15] = std::max(x_bound - body[7], z_bound - body[11]);
  // A repeating 256 m grid bounds the candidate list. An alias can only
  // add a candidate, never a shadow. Its exact coordinates are checked
  // by the shader. Include vertical falloff projected by chassis tilt.
  for (int axis : {0, 2}) {
    const float r = std::abs(body[4+axis]) * x_bound + std::abs(body[8+axis]) * z_bound
                  + std::abs(m[4+axis]) * 1.5f + .1f;
    // Extend only the down-sun end plus the shader's 35 cm allowance
    // for receiver height relative to the tyre plane.
    const float slope = body[4+axis] * body[12] + body[8+axis] * body[13];
    const float shift = 2.f * body[14] * slope, pad = .35f * std::abs(slope);
    if (!(r < 128.f && pad < 128.f && std::abs(shift) < 128.f)) return;
    const int first = int(std::floor((body[axis] - r - pad + std::min(0.f, shift)) * .5f));
    const int last = int(std::floor((body[axis] + r + pad + std::max(0.f, shift)) * .5f));
    for (int j = first; j <= std::min(last, first + 127); ++j)
      masks[4 * (axis * 64 + (j & 127)) + index / 16] += float(1u << (index % 16));
  }
}

// Fills the per-frame light data texture (#254, layout in scene_shadow.sh).
// Called where the per-view arrays used to be uploaded (#246): on the first
// lit draw of a Sequential view and frame, or every draw elsewhere. The
// texture is only updated when its contents changed; a bgfx texture update
// applies to the whole frame, which is right because light data changes only
// in the update_* functions, before any draw.
void LibBgfxBackend::upload_light_data() {
  if (!bgfx::isValid(light_data_tex_)) return;
  // Resolve the selected patterns by identity after lamp budgeting.
  // Even if every mod uses different optics, each admitted car lamp
  // has room for a row. Combined stock pairs take a single row.
  // Only upload rows in use. A stale extra row is never referenced.
  static_assert(HeadlightProfile::cells * HeadlightProfile::cells == kLightDataWidth);
  const auto lamps = std::min(scenery_lamps_.size(), kSceneryLamps);
  const auto fixtures = std::min(fixture_lights_.size(), kFixtureLights);
  const uint16_t profiles = kLightDataRows + (fixtures ? 1 : 0);
  std::array<const HeadlightProfile*, kCarLights> patterns{};
  std::array<uint16_t, kSceneryLamps> beam_row{};
  uint16_t count = 0;
  for (size_t i = 0; i < lamps; ++i) {
    const auto* pattern = scenery_lamps_[i].profile.get();
    if (!pattern) continue;
    uint16_t row = 0;
    while (row < count && patterns[row] != pattern) ++row;
    if (row == kCarLights) continue;
    if (row == count) patterns[count++] = pattern;
    beam_row[i] = profiles + row;
  }
  const uint16_t rows = profiles + count;
  std::vector<float> data(size_t(kLightDataWidth) * rows * 4, 0.f);
  const auto texel = [&](int x, int y) { return data.data() + (size_t(y) * kLightDataWidth + x) * 4; };
  const auto put = [&](int x, int y, float a, float b, float c, float d) {
    float* t = texel(x, y);
    t[0] = a; t[1] = b; t[2] = c; t[3] = d;
  };
  const auto put_matrix = [&](int x, int y, const float* m) {
    for (int column = 0; column < 4; ++column)
      std::copy(m + column * 4, m + column * 4 + 4, texel(x + column, y));
  };
  static_assert(kVehicleFootprints * 4 == kLightDataWidth);
  const float* travel = vehicle_sun_strength() > 0.f ? shadow_sun_direction_.data() : nullptr;
  for (size_t i = 0; i < std::min(scene_.footprints.size(), kVehicleFootprints); ++i)
    pack_vehicle_contact(scene_.footprints[i], i, travel, texel(int(i)*4, 4), texel(int(i)*4, 5), texel(0, 6));
  for (int i = 0; i < count; ++i) {
    const auto& values = patterns[i]->corners;
    std::copy(values.begin(), values.end(), texel(0, profiles + i));
  }
  static_assert(kSceneryLamps == 64 && kLightDataWidth == 256);
  lamp_grid_ = pack_lamp_grid(scenery_lamps_.data(), lamps, texel(0, 3));
  for (size_t i = 0; i < lamps; ++i) {
    const auto& lamp = scenery_lamps_[i];
    const int x = int(i);
    put(x, 0, lamp.position[0], lamp.position[1], lamp.position[2], lamp.range);
    put(64 + x, 0, lamp.color[0] * lamp.intensity, lamp.color[1] * lamp.intensity,
        lamp.color[2] * lamp.intensity,
        lamp.shadow_tile >= 0 && size_t(lamp.shadow_tile) < headlight_shadow_count_
            ? float(lamp.shadow_tile + 1) : 0.f);
    put(128 + x, 0, lamp.attenuation[0], lamp.attenuation[1], lamp.attenuation[2], lamp.cos_inner);
    put(192 + x, 0, lamp.direction[0], lamp.direction[1], lamp.direction[2], lamp.cos_outer);
    // Row 2 from 128 (after the headlight shadow rects): beam shaping.
    put(128 + x, 2, lamp.above_axis_cut, float(beam_row[i]), lamp.traffic_spot ? 1.f : 0.f,
        lamp.shadow_weight);
    if (beam_row[i] || lamp.car || lamp.headlight || lamp.brake || lamp.traffic_spot)
      put(192 + x, 2, lamp.right[0], lamp.right[1], lamp.right[2], 1.f);
  }
  const size_t shadowed = lamp_shadow_atlas_bound_
      ? std::min({lamp_shadow_count_, scenery_lamps_.size(), kLampSpecial}) : size_t(0);
  for (size_t s = 0; s < shadowed; ++s) {
    const int x = int(s);
    put_matrix(4 * x, 1, lamp_shadow_matrices_[s].data());
    const auto& tile = lamp_shadow_tiles_[s];
    put(96 + x, 1, tile[0], tile[1], tile[2], tile[3]);
    put_matrix(120 + 4 * x, 1, lamp_car_matrices_[s].data());
    const auto& car = lamp_car_tiles_[s];
    put(216 + x, 1, car[0], car[1], car[2], car[3]);
  }
  // Headlight shadow tiles (#283), row 2.
  for (size_t t = 0; t < std::min(headlight_shadow_count_, kHeadlightShadows); ++t) {
    put_matrix(96 + 4 * int(t), 2, headlight_shadow_matrices_[t].data());
    const auto& rect = headlight_shadow_rects_[t];
    put(120 + int(t), 2, rect[0], rect[1], rect[2], rect[3]);
  }
  // Only a frame with fixtures needs their row. Extra lights share
  // the same shading even when all twelve shadow tiles are in use.
  constexpr int row = kLightDataRows;
  static_assert(row == 7 && kFixtureLights == 16 && 80 + 4 * kFixtureTiles <= kLightDataWidth);
  for (size_t i = 0; i < fixtures; ++i) {
    const auto& light = fixture_lights_[i];
    const int x = int(i);
    put(x, row, light.position[0], light.position[1], light.position[2], light.range);
    put(16 + x, row, light.color[0], light.color[1], light.color[2], light.intensity);
    put(32 + x, row, light.direction[0], light.direction[1], light.direction[2], light.outer_cos);
    const float shape = light.kind == FixtureLight::Kind::Point ? -1.f :
                        light.kind == FixtureLight::Kind::Rect ? -2.f : light.inner_cos;
    put(48 + x, row, shape, light.width * .5f, light.height * .5f,
        fixture_shadow_active_ && light.casts_shadows ? float(fixture_shadow_slots_[i] + 1) : 0.f);
    if (light.kind == FixtureLight::Kind::Rect)
      put(64 + x, row, light.tangent[0], light.tangent[1], light.tangent[2], 0.f);
  }
  if (fixtures && fixture_shadow_active_)
    for (size_t i = 0; i < kFixtureTiles; ++i)
      put_matrix(80 + 4 * int(i), row, fixture_shadow_matrices_[i].data());
  if (data == light_data_) return;
  light_data_ = std::move(data);
  bgfx::updateTexture2D(light_data_tex_, 0, 0, 0, 0, kLightDataWidth, rows,
                        bgfx::copy(light_data_.data(), uint32_t(light_data_.size() * sizeof(float))));
  ++light_data_updates_;
}

void LibBgfxBackend::bind_fixture_lights(bool enabled, bool upload_arrays) {
  // The light data texture holds every light; the per-draw counts below
  // decide what a draw reads, so lit and unlit draws share it (#246, #254).
  const auto all_fixtures=std::min(fixture_lights_.size(),kFixtureLights);
  const size_t all_lamp_shadows=lamp_shadow_atlas_bound_
      ? std::min({lamp_shadow_count_,scenery_lamps_.size(),kLampSpecial}) : size_t(0);
  const auto all_lamps=std::min(scenery_lamps_.size(),kSceneryLamps);
  // The light data texture is uploaded in frame setup before workers start
  // (#270); during the parallel window nobody touches light_data_.
  if(upload_arrays && !parallel_window_) upload_light_data();
  const auto count=enabled?all_fixtures:size_t(0);
  const bool shadows=count && fixture_shadow_active_;
  // Street lamp shadows (#237) use the same atlas outside garages.
  const size_t lamp_shadows=enabled?all_lamp_shadows:size_t(0);
  const float params[4]={float(count),1.f/(fixture_shadow_tile_*4),1.f/(fixture_shadow_tile_*3),shadows?1.f:0.f};
  set_uniform(u_fixture_params_,params);
  set_texture(7,s_fixture_shadow_,shadows||lamp_shadows?fixture_shadow_tex_:depth_white_,
      BGFX_SAMPLER_U_CLAMP|BGFX_SAMPLER_V_CLAMP|BGFX_SAMPLER_COMPARE_LEQUAL);
  set_texture(11,s_light_data_,light_data_tex_,
      BGFX_SAMPLER_POINT|BGFX_SAMPLER_U_CLAMP|BGFX_SAMPLER_V_CLAMP);
  // Headlight shadow atlas (#283); entries without a tile never sample it.
  const bool headlights=enabled && headlight_shadow_count_ && bgfx::isValid(headlight_shadow_tex_);
  set_texture(12,s_headlight_shadow_,headlights?headlight_shadow_tex_:depth_white_,
      BGFX_SAMPLER_U_CLAMP|BGFX_SAMPLER_V_CLAMP|BGFX_SAMPLER_COMPARE_LEQUAL);
  const float headlight_texel[4]={headlight_shadow_tile_?1.f/(headlight_shadow_tile_*3.f):0.f,
                                  headlight_shadow_tile_?1.f/(headlight_shadow_tile_*2.f):0.f,0.f,0.f};
  set_uniform(u_headlight_shadow_,headlight_texel);
  const float lamp_shadow_params[4]={float(lamp_shadows),1.f/(fixture_shadow_tile_*4),
                                     1.f/(fixture_shadow_tile_*3),
                                     frame_debug().lamp_shadow_reference?1.f:0.f};
  set_uniform(u_lamp_shadow_params_,lamp_shadow_params);
  // Scenery lamps (#237) follow the same enable as the fixtures: previews and
  // emissive lamp glass receive none.
  const auto lamps=enabled?all_lamps:size_t(0);
  const float lamp_params[4] = {float(lamps), lamp_grid_[0], lamp_grid_[1], lamp_grid_[2]};
  set_uniform(u_lamp_params_,lamp_params);
}

void LibBgfxBackend::bind_interior_sun(bool enabled, uint8_t stage) {
  const bool active = enabled && interior_sun_active_;
  const float direction[4] = {-interior_sun_.direction[0], -interior_sun_.direction[1],
                               interior_sun_.direction[2], 1.f/interior_sun_size_};
  const float color[4] = {interior_sun_.diffuse[0], interior_sun_.diffuse[1],
                           interior_sun_.diffuse[2], active ? 1.f : 0.f};
  set_uniform(u_interior_sun_dir_, direction);
  set_uniform(u_interior_sun_color_, color);
  set_uniform(u_interior_sun_mtx_, interior_sun_matrix_.data(), 16);
  // Stage 8 belongs to the aperture indoors and to the near cloud
  // shadows outdoors. An impossible slope selects the analytic fallback.
  const bool field = enabled && !active && cloud_field_ready_;
  constexpr float off[4] = {0.f, 0.f, 100.f, 100.f};
  set_uniform(u_cloud_field_, field ? cloud_field_.data() : off);
  set_texture(8, s_sun_aperture_, active ? interior_aperture_tex_ : field ? cloud_field_tex_ : white_tex_,
              BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
  set_texture(stage, s_interior_sun_, active ? interior_sun_tex_ : depth_white_,
      BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_COMPARE_LEQUAL);
}

// Overcast already dims the direct sun through the weather model.
std::array<float, 4> LibBgfxBackend::cloud_shadow_params(bool enabled) const {
  const float cover = env_.weather.cloud_cover;
  const bool clouds = enabled && outdoor_lighting_ && frame_graphics().volumetric_clouds &&
                      frame_debug().clouds && cover >= .02f;
  const float closing = std::clamp((cover - .55f) / .45f, 0.f, 1.f);
  return {env_.cloud_offset[0], env_.cloud_offset[1], cover,
          clouds ? 1.f - closing * closing * (3.f - 2.f * closing) : 0.f};
}

void LibBgfxBackend::update_cloud_grid() {
  cloud_field_ready_ = false;
  if (!outdoor_lighting_ || !frame_graphics().volumetric_clouds || !frame_debug().clouds ||
      env_.weather.cloud_cover < .02f || !bgfx::isValid(cloud_grid_program_)) return;
  const auto* caps = bgfx::getCaps();
  if (!(caps->formats[bgfx::TextureFormat::RGBA32F] & BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER))
    return;
  const float x = (cull_eye_[0] - env_.cloud_offset[0]) * .0019f;
  const float z = (-cull_eye_[2] - env_.cloud_offset[1]) * .0019f;
  if (!std::isfinite(x) || !std::isfinite(z)) return;
  // The nine integer-noise slices recentre after about 4.7 km.
  const bool refresh = !cloud_grid_ready_ || std::abs(x * 2.7f - cloud_grid_[2] - 64.f) >= 24.f ||
                       std::abs(z * 2.7f - cloud_grid_[3] - 64.f) >= 24.f;
  const auto shadow = cloud_shadow_params(true);
  const auto& light = env_.light;
  const auto& d = light.direction;
  const float length = std::hypot(d[0], d[1], d[2]);
  const bool field = cloud_field_enabled_ && !garage_ && !interior_sun_active_ && shadow[3] > 0.f &&
      light.set && light.has_direction && std::isfinite(length) && length > 1e-5f &&
      -d[1] > .15f * length && std::isfinite(cull_eye_[1]) && cull_eye_[1] < 650.f &&
      (caps->formats[bgfx::TextureFormat::R16F] & BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER);
  if (!refresh && !field) return;

  // Both passes use the same triangle and orientation. A missing target
  // or short allocation leaves receivers on the ordinary three samples.
  if (bgfx::getAvailTransientVertexBuffer(3, layout_) < 3) return;
  bgfx::TransientVertexBuffer vb;
  bgfx::allocTransientVertexBuffer(&vb, 3, layout_);
  if (vb.size < 3u * layout_.getStride()) return;
  auto* vertices = reinterpret_cast<MeshVertex*>(vb.data);
  const float v0 = caps->originBottomLeft ? 0.f : 1.f, v1 = caps->originBottomLeft ? 2.f : -1.f;
  vertices[0] = {-1, -1, 0, 0, 0, 1, 0, v0};
  vertices[1] = {3, -1, 0, 0, 0, 1, 2, v0};
  vertices[2] = {-1, 3, 0, 0, 0, 1, 0, v1};
  const auto draw = [&](uint16_t view, bgfx::FrameBufferHandle fb, uint16_t width, uint16_t height) {
    bgfx::setViewFrameBuffer(view, fb);
    bgfx::setViewRect(view, 0, 0, width, height);
    enc()->setVertexBuffer(0, &vb);
    enc()->setUniform(u_cloud_grid_, cloud_grid_.data());
    enc()->setUniform(u_cloud_field_, cloud_field_.data());
    constexpr float none[4]{};
    const bool lattice = view == kCloudGridView;
    enc()->setUniform(u_cloud_shadow_, lattice ? none : shadow.data());
    enc()->setTexture(6, s_cloud_grid_, lattice ? white_tex_ : cloud_grid_tex_, BGFX_SAMPLER_POINT);
    enc()->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A);
    submit_counted(view, cloud_grid_program_);
  };
  constexpr uint64_t flags = BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
  if (refresh) {
    constexpr uint16_t side = 128, height = 9 * side;
    if (!bgfx::isValid(cloud_grid_fb_))
      cloud_grid_fb_ = bgfx::createFrameBuffer(side, height, bgfx::TextureFormat::RGBA32F,
                                               flags | BGFX_SAMPLER_POINT);
    if (!bgfx::isValid(cloud_grid_fb_)) return;
    cloud_grid_ = {std::floor(x) - 64.f, std::floor(z) - 64.f,
                   std::floor(x * 2.7f) - 64.f, std::floor(z * 2.7f) - 64.f};
    cloud_grid_tex_ = bgfx::getTexture(cloud_grid_fb_);
    draw(kCloudGridView, cloud_grid_fb_, side, height);
    cloud_grid_ready_ = true;
  }
  if (!field) return;
  // The ray's intersection with y=0 is invariant below the cloud base.
  // Snap only the footprint. Wind and the actual sun advance every frame.
  const float sx = d[0] / d[1], sz = -d[2] / d[1];
  const float cx = std::floor(cull_eye_[0] - cull_eye_[1] * sx);
  const float cz = std::floor(-cull_eye_[2] - cull_eye_[1] * sz);
  if (!(std::abs(cx) < 1.e6f && std::abs(cz) < 1.e6f)) return;
  constexpr uint16_t size = 256;
  if (!bgfx::isValid(cloud_field_fb_))
    cloud_field_fb_ = bgfx::createFrameBuffer(size, size, bgfx::TextureFormat::R16F, flags);
  if (!bgfx::isValid(cloud_field_fb_)) return;
  cloud_field_ = {cx, cz, sx, sz};
  cloud_field_tex_ = bgfx::getTexture(cloud_field_fb_);
  draw(kCloudFieldView, cloud_field_fb_, size, size);
  cloud_field_ready_ = true;
}

  void LibBgfxBackend::bind_scene_shadow(bool enabled, uint8_t stage, bool interior_flare)
{
    const float filter[4]={float(std::clamp(frame_graphics().shadow_smoothing,0,2)),0,0,0};
    set_uniform(u_shadow_filter_,filter);
    // View-invariant arrays once per Sequential view and frame (#246).
    const bool upload = !light_arrays_current();
    bind_fixture_lights(enabled, upload);
    if (upload) {
      if (point_shadow_active_)
        enc()->setUniform(u_point_shadow_faces_, point_shadow_matrices_.data(), 6);
      if (shadow_cascades_active_) {
        enc()->setUniform(u_shadow_cascades_, shadow_cascade_matrices_.data(), 4);
        enc()->setUniform(u_shadow_cascades_prev_, shadow_cascade_prev_matrices_.data(), 4);
      }
      ++bind().light_array_uploads;
      if (bind().uniform_scope) bind().uniform_pending = true;
      bind().light_arrays_view = bind().binding_view;
      bind().light_arrays_frame = frames_;
      bind().light_arrays_revision = light_uniform_revision_;
    }
    bind_interior_sun(enabled || interior_flare, stage == 5 ? 6 : 5);
    const bool receive = enabled && static_shadow_active_ &&
                         debug_overlay_.render_options().map_shadows;
    const float params[4] = {receive ? 1.f : 0.f,
                             receive ? 1.f / static_shadow_size_ : 0.f, 0.00012f, static_shadow_local_ ? 1.f : 0.f};
    set_uniform(u_static_shadow_params_, params);
    const bool point = receive && point_shadow_active_;
    const float point_params[4] = {point ? 1.f : 0.f, 1.f / (local_shadow_resolution(frame_debug(), frame_graphics())*3),
                                   1.f / (local_shadow_resolution(frame_debug(), frame_graphics())*2), .015f};
    set_uniform(u_point_shadow_params_, point_params);
    const bool cascaded = receive && shadow_cascades_active_;
    const float origin[4]={shadow_origin_[0],shadow_origin_[1],shadow_origin_[2],0.f};
    set_uniform(u_shadow_origin_,origin);
    const auto radii = cascade_radii(frame_debug());
    const float ranges[4] = {cascaded ? radii[0] : 0.f, radii[1], radii[2], radii[3]};
    set_uniform(u_shadow_ranges_,ranges);

    if (receive) {
      const float eye[4] = {static_shadow_eye_[0], static_shadow_eye_[1],
                            static_shadow_eye_[2], static_shadow_distance_};
      set_uniform(u_static_shadow_eye_, eye);
      set_uniform(u_static_shadow_mtx_, static_shadow_matrix_.data(), 16);
    }
    constexpr uint32_t shadow_sampler = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP |
                                        BGFX_SAMPLER_COMPARE_LEQUAL;
    const auto shadow_tex = receive ? static_shadow_tex_
                                    : (bgfx::isValid(depth_white_) ? depth_white_ : static_shadow_tex_);
    set_texture(stage, s_static_shadow_,
                     bgfx::isValid(shadow_tex) ? shadow_tex : white_tex_, shadow_sampler);
    // The previous sun step's atlas during a crossfade (#371), stage 13 in
    // fs_mesh and fs_vehicle.
    const bool fading = cascaded && shadow_blend_ > 0.f && bgfx::isValid(static_shadow_prev_tex_);
    const float blend[4] = {fading ? shadow_blend_ : 0.f, shadow_prev_eye_[0],
                            shadow_prev_eye_[1], shadow_prev_eye_[2]};
    set_uniform(u_shadow_blend_, blend);
    set_texture(13, s_static_shadow_prev_,
                fading ? static_shadow_prev_tex_ : bgfx::isValid(depth_white_) ? depth_white_ : white_tex_,
                shadow_sampler);
    // Tyre smoke's shadow (#454): every sun receiver, world and cars, reads
    // it at stage 14 (scene_shadow.sh smokeShadowTransmit). y: half a metre
    // of light depth, the tolerance around the smoke's front.
    const bool smoke = enabled && smoke_shadow_active_ && bgfx::isValid(smoke_shadow_tex_);
    const float smoke_params[4] = {smoke ? 1.f : 0.f, .5f * smoke_shadow_depth_scale_, 0.f, 0.f};
    set_uniform(u_smoke_shadow_params_, smoke_params);
    if (smoke) set_uniform(u_smoke_shadow_mtx_, smoke_shadow_matrix_.data(), 16);
    set_texture(14, s_smoke_shadow_, smoke ? smoke_shadow_tex_ : white_tex_,
                BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    set_uniform(u_cloud_shadow_, cloud_shadow_params(enabled).data());
    const float off_grid[4] = {-1.e20f, -1.e20f, -1.e20f, -1.e20f};
    set_uniform(u_cloud_grid_, cloud_grid_ready_ ? cloud_grid_.data() : off_grid);
    set_texture(stage == 5 ? 3 : 6, s_cloud_grid_,
                cloud_grid_ready_ ? cloud_grid_tex_ : white_tex_,
                BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
}

bool LibBgfxBackend::bind_point_light(bool enabled) {
  const bool point = enabled && point_light_ && point_light_->valid();
  const float legacy_color[4] = {1.f, .94f, .8f, 3.f};
  const float none[4]{};
  if (point) {
    const auto &light = *point_light_;
    const float position[4] = {light.position[0], light.position[1],
                               light.position[2], light.intensity>0.f?light.range:0.f};
    const float color[4] = {light.color[0], light.color[1], light.color[2],
                            light.intensity};
    set_uniform(u_local_light_, position);
    set_uniform(u_point_light_color_, color);
  } else {
    set_uniform(u_local_light_,
                     enabled && !point_light_ ? local_light_.data() : none);
    set_uniform(u_point_light_color_, legacy_color);
  }
  return point;
}

// Blended SCX4 map panes can request an environment layer without a
// static image. Use a complete outdoor capture, only in the world pass.
// Leave authored maps, luminous surfaces and all other blends alone.
bool LibBgfxBackend::bind_pane(uint16_t view, const ScenePart& part, const ScxGroup* group,
                               float lod_cut) {
  if (view != kWorldView || !group || part.geo.info.version != 4 ||
      !scx_surface(4, *group).blend || group->self_illuminated || group->mix_vertex_color ||
      group->texture_index != 0xffff || group->mix_index != 0xffff ||
      group->reflection_index == 0xffff || group->emission_index != 0xffff ||
      !(group->diffuse[3] > 0.f && group->diffuse[3] < 1.f) ||
      !std::isfinite(group->reflection_strength) || group->reflection_strength <= 0.f ||
      !outdoor_lighting_ || garage_ || point_light_ || !reflection_scene_ || !reflection_ready_ ||
      !frame_graphics().dynamic_lighting || !frame_graphics().dynamic_reflections ||
      !frame_debug().reflections || !bgfx::isValid(reflection_cubes_[reflection_write_ ^ 1]) ||
      !bgfx::isValid(pane_program_) || !bgfx::isValid(pane_inst_program_)) return false;
  const auto slot = group->reflection_index;
  if (slot < part.tex.size() && bgfx::isValid(part.tex[slot]) && part.tex[slot].idx != white_tex_.idx)
    return false;
  const float settings[4] = {std::min(group->reflection_strength, 1.f), 1.f, 1.f, .25f * lod_cut};
  enc()->setUniform(u_alpha_test_, settings);
  set_texture(4, s_reflection_cube_, reflection_cubes_[reflection_write_ ^ 1]);
  bind_fog(view);
  return true;
}

void LibBgfxBackend::bind_baked_light(const ScxGroup* group, bgfx::TextureHandle mix,
                                      bool receive_static_shadow, const SceneSun* sun,
                                      const float* sky, bgfx::TextureHandle emission_mask,
                                      const float* flare_eye, bool ground, float pavement)
{
    // Every mesh draw needs the authored UVs, including garage shells and
    // aperture masks. UI and ungrouped meshes use the identity transform.
    constexpr ScxTextureMap identity{};
    set_uniform(u_mesh_base_uv_, mesh_uv_transform(group ? group->base_map : identity).data());
    set_uniform(u_mesh_mix_uv_, mesh_uv_transform(group ? group->mix_map : identity).data());
    // u_localLight is set once, by bind_point_light below (#725).
    const float no_sky[4]{};
    set_uniform(u_cloud_sky_, flare_eye ? flare_eye : (sky ? sky : no_sky));
    if (sky) {
      // xy: cloud field offset (noon is the reference field of the early
      // procedural sky); zw: cloud cover and haze from the weather (#612).
      const float* offset = env_.cloud_offset;
      const auto& weather = env_.weather;
      const float wind[4] = {offset[0], offset[1], weather.cloud_cover, weather.haze};
      set_uniform(u_cloud_wind_, wind);
      const float params[4] = {weather.cirrus,
                               float(std::clamp(frame_graphics().sky_quality, 0, 1)), 0.f, 0.f};
      set_uniform(u_cloud_params_, params);
    }
    float direction[4]{};
    if (bind_point_light(receive_static_shadow && !sky)) {
      // The point-light pass replaces the sun direction and ambient term.
      // Choose them before submitting either uniform (#728).
      direction[3] = -1.f;
      const auto& ambient = point_light_->ambient;
      const float amb[4] = {ambient[0], ambient[1], ambient[2], 0.f};
      set_uniform(u_sun_amb_, amb);
    } else if (sun && sun->set && sun->has_direction) {
      direction[0] = -sun->direction[0];
      direction[1] = -sun->direction[1];
      direction[2] = sun->direction[2];
      direction[3] = 1.f;
      const bool exterior = receive_static_shadow && outdoor_lighting_ && !garage_ &&
                            frame_graphics().dynamic_lighting;
      const float ambient[4] = {sun->ambient[0], sun->ambient[1], sun->ambient[2],
                                exterior ? env_.sky_fill : 0.f};
      const float diffuse[4] = {sun->diffuse[0], sun->diffuse[1], sun->diffuse[2],
                                exterior ? pavement : 0.f};
      set_uniform(u_sun_amb_, ambient);
      set_uniform(u_sun_diff_, diffuse);
    } else if (sky) {
      // The sky uses a fallback direction without a directional resource.
      // Give its disc and clouds a colour independent of the last mesh.
      const SceneSun fallback;
      const auto& rgb = sun ? sun->diffuse : fallback.diffuse;
      const float diffuse[4] = {rgb[0], rgb[1], rgb[2], 0.f};
      set_uniform(u_sun_diff_, diffuse);
    }
    set_uniform(u_sun_dir_, direction);
    float u[4] = {0.f, 0.f, 1.f, 0.f};
    auto xf = mesh_uv_transform(identity);
    // The stock lightmap contains baked sunlight. Keep it off for scene
    // shadows. Night overlays reuse its sampler and UVs for their mask.
    bgfx::TextureHandle lm = white_tex_;
    if (group) u[1] = static_cast<float>(group->base_map.channel);
    if (group && bgfx::isValid(emission_mask)) {
      u[2] = static_cast<float>(group->emission_map.channel);
      xf = mesh_uv_transform(group->emission_map);
      lm = emission_mask;
    } else if (group && bgfx::isValid(mix)) {
      u[3] = 1.f + static_cast<float>(group->mix_map.channel);
    }
    set_uniform(u_lightmap_, u);
    set_uniform(u_lightmap_uv_, xf.data());
    set_texture(1, s_lightmap_, lm);
    set_texture(2, s_mesh_mix_, bgfx::isValid(mix) ? mix : white_tex_, receive_static_shadow ? world_sampler() : BGFX_SAMPLER_NONE);
    bind_scene_shadow(receive_static_shadow, 3, flare_eye != nullptr);
    const bool receive_car = receive_static_shadow && car_depth_active_;
    const bool contact = ground && receive_static_shadow && !scene_.footprints.empty();
    const float car_params[4] = {receive_car ? 1.f : 0.f, 1.f / car_depth_size_, .0006f,
                                 contact ? 1.f + vehicle_sun_strength() : 0.f};
    set_uniform(u_car_depth_params_, car_params);
    if (receive_car) set_uniform(u_car_depth_mtx_, car_depth_matrix_.data(), 16);
    set_texture(4, s_car_depth_, receive_car ? car_depth_tex_ : depth_white_,
        BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_COMPARE_LEQUAL);
    bind_fog(bind().binding_view);
  }
  void LibBgfxBackend::draw_instance(uint16_t view_id,const SceneInstance& instance,const float* matrix,bool preview,int pass,
                                     const CarBatch* batch, const SceneFrustum* reflection,
                                     const SkinDraw* skin_draw)
{
    set_draw_kind(&instance);
    // The view of this draw: per-view light arrays (#246), uniform values
    // and kept texture stages (#262).
    BindingScope binding(*this, view_id);
    const auto& part=instance_meshes_.at(instance.geometry.get());
    if(!bgfx::isValid(part.vbh)||!bgfx::isValid(part.ibh))return;
    const auto texture = [&](uint16_t slot) {
      for (const auto& [index, path] : instance.texture_replacements)
        if (slot == index && !path.empty()) {
          const auto replacement = resolve_texture(path);
          if (replacement.idx != white_tex_.idx) return replacement;
        }
      return slot < part.tex.size() && bgfx::isValid(part.tex[slot]) ? part.tex[slot] : white_tex_;
    };
    if (instance.vehicle_material && bgfx::isValid(vehicle_program_)) {
      // A batch (car draw reduction) draws every member of it here, one
      // instanced submit per section; `instance` is its leader and gives the
      // shared material state. Matrix, paint colour and fade come per member.
      const bool point = point_light_ && point_light_->valid() && !preview && !instance.light_flags;
      const bool exterior = !preview && !instance.light_flags && !point && outdoor_lighting_ &&
                            !garage_ && frame_graphics().dynamic_lighting;
      const bool dynamic_env = !preview && reflection_scene_ && frame_graphics().dynamic_reflections;
      // Script ceiling fittings leave an ambient-only point record. A
      // lit room therefore does not require a nonzero point intensity.
      const bool room = garage_ && !outdoor_lighting_ && point && frame_graphics().local_lights &&
                        !fixture_lights_.empty() && !instance.glass_opaque;
      bgfx::InstanceDataBuffer batch_data{};
      for (const auto& group : part.geo.groups) {
        // 0x40000000 only sends the section through the transparent group.
        // Glass is ColorSpecularSpheremap (0x33) in that group. A grille is
        // ColorMixTex (0x03): texture alpha, not the glass tint.
        // 5 = ColorMixTex with a spheremap (headlight lens).
        // 4 = ColorMixTex. 3 = glass. 2 = chrome (0x33, no color map, or a
        // 0x0c cap whose color slot never loaded). A bare pipe is flags 0.
        // SCX3 blend (flags 0x101) is not SCX4's transparent-group bit, but
        // it blends too: flag-256 exhaust flames and the cockpit_rpm /
        // cockpit_speed pins (pin_small, a needle on a clear DXT5 card).
        // Lamp glows keep their own lamp path.
        const bool scx3_blend = scx_surface(part.geo.info.version, group).blend;
        const bool flame_blend = (instance.light_flags & 256u) && scx3_blend;
        const bool transparent = (group.material_flags & 0x40000000u) != 0 || flame_blend ||
            (scx3_blend && part.geo.info.version == 3 && !instance.light_flags);
        if (transparent != (pass == 1)) continue;
        const uint32_t kind_id = group.material_type;
        const bool glass = transparent && kind_id == 0x33u;
        const bool color_mix_env = kind_id == 0x0bu || kind_id == 0x13u || kind_id == 0x23u ||
                                   kind_id == 0x0fu || kind_id == 0x17u || kind_id == 0x27u;
        const bool color_mix = scx_color_mix_function(kind_id);
        // A broken lens discards every fragment. Keep its housing and
        // darkened opaque shards on the normal material path.
        if ((glass || color_mix) && (transparent || instance.glass_opaque) &&
            instance.glass_crack[3] > 1.5f && bgfx::isValid(u_glass_crack_)) continue;
        // Only material sections in this pass need instances or textures.
        if (batch && !batch_data.data) {
          if (!bgfx::isValid(vehicle_inst_program_)) return;
          thread_local std::vector<const SceneInstance*> members;
          members.clear();
          for (const uint32_t member : batch->visible) members.push_back(&instances_[member]);
          if (!car_instance_data(batch_data, members.data(), members.size(), nullptr, true)) return;
        }
        auto base = texture(group.texture_index);
        const bool painted = instance.paint_slot >= 0 && group.texture_index == instance.paint_slot;
        if (painted && !instance.paint_texture.empty()) base = resolve_texture(instance.paint_texture);
        auto mix = texture(group.mix_index);
        bool mixed = group.mix_index != 0xffff && group.mix_index != group.texture_index && mix.idx != white_tex_.idx;
        auto env = texture(group.reflection_index);
        const bool generated = group.reflection_map.channel == 0xfffffffeu;
        const float strength = std::isfinite(group.reflection_strength) ? std::clamp(group.reflection_strength,0.f,1.f) : .5f;
        const bool tex_missing = group.texture_index != 0xffff &&
            (group.texture_index >= part.tex.size() || !bgfx::isValid(part.tex[group.texture_index]));
        const bool chrome = !glass && kind_id == 0x33u && group.texture_index == 0xffff;
        const bool bare_cap = !glass && !chrome && tex_missing && group.material_type == 0x0cu &&
                              group.reflection_index != 0xffff;
        // A clear lamp cover names an empty reflection slot. Some SCX4
        // cabins also lack the generated mapping flag. Recover their pane
        // only for a dark tint sharing its slot with a reflective body.
        const bool empty_glass = glass && env.idx == white_tex_.idx && !generated;
        const bool body_glass = empty_glass && dynamic_env && exterior && part.geo.info.version == 4 &&
            group.reflection_index != 0xffff && strength > 0.f &&
            std::max({group.diffuse[0], group.diffuse[1], group.diffuse[2]}) < .5f &&
            std::any_of(part.geo.groups.begin(), part.geo.groups.end(), [&](const ScxGroup& body) {
              return body.reflection_index == group.reflection_index && body.reflection_strength > 0.f &&
                     body.texture_index < part.geo.textures.size() && !(body.material_flags & 0x40000000u) &&
                     (body.material_type == 0x0cu || scx_color_mix_function(body.material_type));
            });
        const bool lens = empty_glass && !body_glass;
        // Paint, chrome and glass take the live cubemap, or the sun gradient
        // until that cubemap is ready. The fixed chassis spheremap stays off.
        const bool enhanced_env = dynamic_env && !lens &&
            (generated || painted || chrome || bare_cap || glass || color_mix_env ||
             group.reflection_index != 0xffff);
        const bool live_env = enhanced_env && reflection_ready_;
        const float kind = glass ? 3.f : color_mix_env ? 5.f : color_mix ? 4.f
                                : (chrome || bare_cap) ? 2.f : painted ? 1.f : 0.f;
        const bool has_reflection = enhanced_env || env.idx != white_tex_.idx;
        const float reflection_strength = live_env && painted ? std::max(strength, .35f) : strength;
        const float layers[4] = {mixed?1.f:0.f, has_reflection?reflection_strength:0.f, group.material_type==0x15&&mixed?1.f:0.f, kind};
        const float channels[4] = {static_cast<float>(group.base_map.channel),static_cast<float>(group.mix_map.channel),static_cast<float>(group.reflection_map.channel),lens?2.f:(generated || body_glass)?1.f:0.f};
        auto map = [&](bgfx::UniformHandle uniform, const ScxTextureMap& uv) {
          const float value[4]={uv.scale_u,uv.scale_v,uv.offset_u,uv.offset_v}; enc()->setUniform(uniform,value);
        };
        enc()->setUniform(u_layers_,layers); enc()->setUniform(u_channels_,channels);
        // Cracked or shattered glass (#577): the cover's glass and lens
        // groups only, so a broken light keeps its housing.
        float crack[4] = {0, 0, 0, 0}, crack_axis[4] = {1, 0, 0, instance.glass_seed};
        const bool cracked_group = transparent ? (glass || color_mix) : instance.glass_opaque;
        if (cracked_group && instance.glass_crack[3] > 0 && bgfx::isValid(u_glass_crack_)) {
          const auto& c = instance.glass_crack;
          for (int k = 0; k < 3; ++k)
            crack[k] = matrix[k] * c[0] + matrix[4 + k] * c[1] + matrix[8 + k] * c[2] + matrix[12 + k];
          crack[3] = c[3];
          const float length = std::sqrt(matrix[0] * matrix[0] + matrix[1] * matrix[1] + matrix[2] * matrix[2]);
          if (length > 1e-6f)
            for (int k = 0; k < 3; ++k) crack_axis[k] = matrix[k] / length;
        }
        if (bgfx::isValid(u_glass_crack_)) {
          enc()->setUniform(u_glass_crack_, crack);
          enc()->setUniform(u_glass_axis_, crack_axis);
          if (crack[3] > 0) {
            if (!parallel_window_) ensure_glass_crack_texture();
            set_texture(15, s_glass_crack_, bgfx::isValid(glass_crack_tex_) ? glass_crack_tex_ : white_tex_,
                        BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
          }
        }
        // Paint replaces the slot, so the body keeps the texture color.
        // Tex / TexSpecular (tyre is 0x04) replace colour 0 with white:
        // the tread is the texture. A second multiply by the file diffuse
        // turns that tread black. Colour classes and bare metal keep it.
        const bool tex_family = group.material_type == 0x00u || group.material_type == 0x04u ||
                                group.material_type == 0x08u || group.material_type == 0x0cu ||
                                group.material_type == 0x10u || group.material_type == 0x14u ||
                                group.material_type == 0x20u || group.material_type == 0x24u;
        const bool has_tex = group.texture_index < part.geo.textures.size();
        float diffuse[4]={1,1,1,group.diffuse[3]};
        if(!has_tex || (!tex_family && !painted))
          std::copy(group.diffuse,group.diffuse+3,diffuse);
        // A batch applies each member's paint in fs_vehicle: 1 multiplies
        // the diffuse, 2 replaces it (the two branches below).
        // The body's colour index must not replace the cabin tint.
        const bool room_coat = room && live_env && strength > 0.f &&
            ((kind == 1.f && !transparent) || (glass && generated));
        const bool keep_tint = body_glass || (glass && generated && (room_coat || (enhanced_env && exterior)));
        const float paint_mode = (painted || keep_tint) ? 0.f : has_tex ? 1.f : 2.f;
        // The create string's colour index. White is "no paint".
        if (!batch && !keep_tint && instance.color != 0xffffffu) {
          const float paint[3] = {((instance.color >> 16) & 255) / 255.f,
                                  ((instance.color >> 8) & 255) / 255.f,
                                  (instance.color & 255) / 255.f};
          if (has_tex && !painted)
            for (int i = 0; i < 3; ++i) diffuse[i] *= paint[i];
          else if (!painted)
            std::copy(paint, paint + 3, diffuse);
        }
        // A spheremap ColorMixTex outputs texture.a times the env factor.
        if (color_mix_env) diffuse[3] = strength;
        SceneSun sun = instance.lighting;
        if (point)
          std::copy(point_light_->ambient.begin(), point_light_->ambient.end(),
                    sun.ambient);
        const float sun_d[4] = {sun.diffuse[0], sun.diffuse[1], sun.diffuse[2],
                                sun.set ? 1.f : 0.f};
        const float sun_a[4] = {sun.ambient[0], sun.ambient[1], sun.ambient[2],
                                exterior && sun.has_direction ? env_.sky_fill : 0.f};
        const float sun_s[4] = {sun.specular[0], sun.specular[1], sun.specular[2],
                                sun.set ? 1.f : 0.f};
        // Game direction is where the light travels. Toward it, with Z
        // flipped into the same space as the rendered vertices.
        const float sun_r[4] = {-sun.direction[0], -sun.direction[1],
                                sun.direction[2],
                                point               ? -1.f
                                : sun.has_direction ? 1.f
                                                    : 0.f};
        set_uniform(u_sun_diff_, sun_d);
        set_uniform(u_sun_amb_, sun_a);
        set_uniform(u_sun_spec_, sun_s);
        set_uniform(u_sun_dir_, sun_r);
        bind_fog(view_id);
        bind_point_light(!preview && !instance.light_flags);
        bind_ambient_occlusion(!preview && !transparent && !instance.light_flags && ao_receiver_view(view_id));
        enc()->setUniform(u_diffuse_,diffuse);
        // Traffic fading in far ahead (#620): the share still hidden, dithered.
        // A batch carries each member's share in its instance data.
        const float fade[4] = {batch ? 0.f : 1.f - std::clamp(instance.fade, 0.f, 1.f), 0.f, 0.f, 0.f};
        enc()->setUniform(u_vehicle_fade_, fade);
        const float spec[4] = {group.specular[0], group.specular[1], group.specular[2],
                               group.shininess > 0.f ? group.shininess : 1.f};
        enc()->setUniform(u_spec_, spec);
        map(u_base_uv_,group.base_map);map(u_mix_uv_,group.mix_map);map(u_env_uv_,group.reflection_map);
        float lamp_material[4] = {0.f, static_cast<float>(group.base_map.channel), 1.f, 0.f};
        if (transparent && color_mix) lamp_material[3] = 1.f;
        // A switched-on lamp is the glow texture, not a surface in shade. In
        // the HDR scene target (#599) it is brighter than any lit surface,
        // so bloom picks out the lamps and not the bright scenery.
        if (instance.light_flags) lamp_material[0] = emissive_gain(view_id);
        set_uniform(u_lightmap_, lamp_material);
        set_texture(0,s_tex_,base,world_sampler());set_texture(1,s_mix_,mix,world_sampler());
        // Global environment textures share the image cache with OSD, but
        // material UV transforms need the scene's wrapping sampler here.
        set_texture(2, s_env_, env, BGFX_SAMPLER_NONE);
        // Map shadows affect direct vehicle light, not a car depth map that
        // contains this same car. Emissive lamps and previews stay unshadowed.
        bind_scene_shadow(!preview && !instance.light_flags, 5);
        const bool two_sided = part.geo.info.version != 4 ||
            (group.material_flags & 0x02000000u) != 0;
        // The room finish needs a complete probe. The exterior can
        // start with its daylight gradient while the probe is filling.
        // SCX4 traffic bodies bake the colour into Tex or ColorMixTex
        // sections with a reflection slot. Keep their texture and colour
        // mixing, including any per-car tint in the instance stream.
        const bool textured_coat = part.geo.info.version == 4 && !painted && has_tex &&
            !tex_missing && !transparent && group.diffuse[3] >= .99f && !instance.glass_opaque &&
            (kind_id == 0x0cu || color_mix_env) && group.reflection_index != 0xffff && strength > 0.f;
        const bool coated = room_coat || (enhanced_env && exterior &&
            (painted || chrome || bare_cap || glass || color_mix_env || textured_coat));
        const float reflection[4] = {live_env ? 1.f : enhanced_env ? 2.f : 0.f,
                                     two_sided ? 1.f : 0.f, batch ? paint_mode : 0.f,
                                     coated ? (textured_coat ? 2.f : 1.f) : 0.f};
        enc()->setUniform(u_dynamic_reflection_, reflection);
        if (live_env) {
          set_texture(4, s_reflection_cube_, reflection_cubes_[reflection_write_ ^ 1]);
          const float probe[4] = {reflection_sample_origin_[0], reflection_sample_origin_[1],
              reflection_sample_origin_[2], reflection_box_valid_ ? 1.f : 0.f};
          const float low[4] = {reflection_box_min_[0], reflection_box_min_[1], reflection_box_min_[2], 0.f};
          const float high[4] = {reflection_box_max_[0], reflection_box_max_[1], reflection_box_max_[2], 0.f};
          enc()->setUniform(u_reflection_probe_, probe);
          enc()->setUniform(u_reflection_box_min_, low);
          enc()->setUniform(u_reflection_box_max_, high);
        }
        if (batch) enc()->setInstanceDataBuffer(&batch_data, 0, batch_data.num);
        else enc()->setTransform(matrix);
        enc()->setVertexBuffer(0,part.vbh);enc()->setIndexBuffer(part.ibh,group.index_start,group.index_count);
        // Lamp glass sits 0.5 mm in front of its lens since #284
        // (snap_lamp_glass): a depth tie with the lens must keep the glass.
        uint64_t state=BGFX_STATE_WRITE_RGB|BGFX_STATE_WRITE_A|BGFX_STATE_MSAA|
            (instance.light_flags ? BGFX_STATE_DEPTH_TEST_GEQUAL : BGFX_STATE_DEPTH_TEST_GREATER);
        // Like map SCX4, vehicle materials cull unless explicitly two-sided.
        // Interior backs can protrude through thin outer panels when drawn.
        if (!two_sided) state |= BGFX_STATE_CULL_CW;
        std::string extension = flame_blend && has_tex
            ? std::filesystem::path(part.geo.textures[group.texture_index]).extension().string() : "";
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char c) { return std::tolower(c); });
        // Decoded PNG/PTX pixels are already premultiplied. Do not multiply
        // their soft flame edges by alpha a second time; DDS stays straight.
        const bool premultiplied_flame = flame_blend && has_tex && extension != ".dds";
        if (glass || premultiplied_flame)
          state |= BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA);
        else if (transparent || group.diffuse[3] < .99f)
          state |= BGFX_STATE_BLEND_ALPHA;
        else
          state |= BGFX_STATE_WRITE_Z;
        enc()->setState(state);
        submit_bound(view_id, batch ? vehicle_inst_program_ : vehicle_program_, group.index_count);
      }
      return;
    }
    auto draw=[&](uint32_t first,uint32_t count,uint16_t texture_index,uint32_t flags,const ScxGroup* group){
      // Night meshes duplicate ordinary facade sections. Only sections with
      // an authored emission mask or colour contribute emissive light.
      if (instance.emissive_overlay &&
          (!group || (group->emission_index == 0xffff &&
           group->emission_color[0] == 0.f && group->emission_color[1] == 0.f &&
           group->emission_color[2] == 0.f))) return;
      // Colour function and alpha coverage are independent. In particular,
      // type-0 rail panels still blend, and type-3 bridge trusses still cut out.
      const auto surface = group ? scx_surface(part.geo.info.version, *group) : ScxSurface{};
      const bool blend = !instance.sky && (instance.opacity < 1.f || instance.emissive_overlay ||
          (!preview && surface.blend) ||
          (part.geo.info.version == 3 && surface.blend));
      if (pass != int(blend)) return;
      // Skip a missing mask before writing any state to the encoder.
      bgfx::TextureHandle mask = BGFX_INVALID_HANDLE;
      if (instance.emissive_overlay && group && group->emission_index != 0xffff) {
        mask = texture(group->emission_index);
        if (mask.idx == white_tex_.idx) return;
      }
      const auto tex = texture(texture_index);
      std::string extension = blend && texture_index < part.geo.textures.size()
          ? std::filesystem::path(part.geo.textures[texture_index]).extension().string() : "";
      std::transform(extension.begin(), extension.end(), extension.begin(),
                     [](unsigned char c) { return std::tolower(c); });
      // Decoded images are premultiplied; DDS and an absent diffuse map are
      // straight alpha. A white fallback for untextured glass is not an image.
      const bool premultiplied = texture_index != 0xffff && extension != ".dds";
      // SCX4 storefronts use texture alpha to mix their paint colour with
      // the detail texture. Low-alpha texels are solid wall, not holes.
      const bool material_mix = group && !preview && !instance.sky && !instance.emissive_overlay &&
                                part.geo.info.version == 4 && surface.color_mix;
      const bool authored_alpha = instance.cull_backfaces && part.geo.info.version == 4;
      // Script RenderRefs (garage stuff) keep the legacy half-alpha cutout,
      // except on ColorMixTex sections (the ROC tent canvas, #330).
      const bool cut = !material_mix && !blend && !preview && !instance.sky &&
          (authored_alpha ? surface.cutout
                          : scx_legacy_cutout(part.geo.info.version, group, flags));
      // V4 map foliage specifies GREATER with an 8-bit reference (default 0x38).
      const float alpha_test = !cut ? 0.f : authored_alpha && group
          ? -(1.f + group->alpha_reference) / 255.f : 1.f;
      // Authored two-sided cutouts, independent of asset directory names.
      const bool foliage_coverage = cut && authored_alpha && foliage_coverage_view(view_id) &&
          (reset_flags_ & BGFX_RESET_MSAA_MASK) &&
          (flags & 0x02000000u) != 0;
      const bool vertex_mix = group && group->mix_vertex_color;
      const bool fixture_emitter=group && group->self_illuminated;
      // fs_mesh lets the sun light either face of an authored two-sided card.
      const float two_sided = authored_alpha && (flags & 0x02000000u) ? 4.f : 0.f;
      float settings[4] = {alpha_test, instance.emissive_overlay ? 2.f : fixture_emitter ? 1.25f : instance.sky || blend || vertex_mix ? 1.f : preview ? .5f : 0.f,
                                 two_sided + (foliage_coverage ? 2.f : blend ? 1.f : 0.f), material_mix ? mesh_mix_mode(*group) : vertex_mix ? -1.f :
                                 baked_vertex_light(part.geo.ground_polygons && !preview) ? -3.f :
                                 !blend && preview && tex.idx != white_tex_.idx ? 1.f : 0.f};
      const uint32_t color = preview || instance.cull_backfaces ? instance.color : 0xffffffu;
      float tint[4]={((color>>16)&255)/255.f,((color>>8)&255)/255.f,(color&255)/255.f,1};
      tint[3] *= instance.opacity;
      // A traffic car fading in (#620): fs_mesh dithers a negative alpha.
      if (instance.fade < .999f) tint[3] = -std::max(instance.fade, .001f);
      if (group && part.geo.info.version == 3 && texture_index == 0xffff)
        for (int i = 0; i < 4; ++i) tint[i] *= group->diffuse[i];
      if (material_mix)
        for (int i = 0; i < 3; ++i) tint[i] *= group->diffuse[i];
      if (blend && !instance.emissive_overlay && group)
        scx_modulate_blend(part.geo.info.version, *group, tint, premultiplied);
      if (instance.emissive_overlay && group && group->emission_index == 0xffff)
        for (int c = 0; c < 3; ++c) tint[c] *= group->emission_color[c];
      enc()->setUniform(u_color_,tint);
      {
        const float gain = instance.emissive_overlay || fixture_emitter ? emissive_gain(view_id) : 1.f;
        const float emissive[4] = {gain, 0.f, 0.f, 0.f};
        enc()->setUniform(u_emissive_, emissive);
      }
      const bool skinned = instance.gpu_skin && !instance.sky && bgfx::isValid(part.skin_vbh) &&
          bgfx::isValid(skin_program_) && instance.skin.size() >= 48u * 16u;
      if (skinned) bind_skin(instance, matrix, skin_draw);
      else enc()->setTransform(matrix);
      enc()->setVertexBuffer(0, skinned ? part.skin_vbh : part.vbh);
      enc()->setIndexBuffer(part.ibh,first,count);
      const bool pane = blend && !preview && instance.ground_prop && !instance.emissive_overlay &&
          !instance.vehicle_material && !instance.light_flags && instance.texture_replacements.empty() &&
          instance.fade >= .999f && instance.opacity == 1.f && !skinned && !instance.sky &&
          bind_pane(view_id, part, group, instance.lod_cut);
      if (!pane) {
        // The material selector uses integer values with half-integer
        // boundaries. Its fractional part carries the single mesh LOD cut.
        settings[3] += .25f * instance.lod_cut;
        enc()->setUniform(u_alpha_test_, settings);
        set_texture(0, s_tex_, tex, preview ? BGFX_SAMPLER_NONE : world_sampler());
      }
      bgfx::TextureHandle mix = BGFX_INVALID_HANDLE;
      if (group && part.geo.position_scale == 1.f && group->mix_index != 0xffff) {
        const auto candidate = texture(group->mix_index);
        if (candidate.idx != white_tex_.idx) mix = candidate;
      }
      const bool world_mesh = !preview && !instance.sky && !blend && !fixture_emitter;
      // Reflection faces are 256² copies of the city. They keep the sun
      // and receive the same scene shadow taps as the main view.
      const auto& graphics = frame_graphics();
      const bool procedural_sky = instance.sky && outdoor_lighting_;
      const float sky[4] = {matrix[12], matrix[13], matrix[14],
                            graphics.volumetric_clouds && frame_debug().clouds ? 2.f : 1.f};
      const bool scene_light = procedural_sky ||
          (world_mesh && graphics.dynamic_lighting &&
           (outdoor_lighting_ || (garage_ && instance.lighting.set &&
                                  instance.lighting.has_direction)));
      // A diffuse replacement may have a different finish. Paving is
      // visible in reflection captures as well as in the world pass.
      const float finish = world_mesh && group && !cut && !material_mix && !vertex_mix &&
                           tex.idx != white_tex_.idx && instance.texture_replacements.empty() &&
                           texture_index < part.geo.pavement.size()
                             ? part.geo.pavement[texture_index] : 0.f;
      const bool ground = part.geo.ground_polygons &&
          (view_id == kWorldView ||
           (view_id >= kWorldOpaqueView && view_id < kWorldOpaqueView + kWorldOpaqueViews));
      if (!pane) {
        bind_baked_light(group, mix, world_mesh, scene_light ? &instance.lighting : nullptr,
                         procedural_sky ? sky : nullptr, mask, nullptr, ground, finish);
        bind_ambient_occlusion(world_mesh && ao_receiver_view(view_id));
      }

      uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_MSAA;
      if (foliage_coverage) state |= BGFX_STATE_BLEND_ALPHA_TO_COVERAGE;
      if (instance.cull_backfaces && !(flags & 0x02000000u))
        state |= BGFX_STATE_CULL_CW;
      if (instance.emissive_overlay) {
        // Authored self-illumination is coplanar with the daytime facade.
        // Reverse-Z equality keeps it visible; never replace the opaque depth.
        state |= BGFX_STATE_DEPTH_TEST_GEQUAL |
                 BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE);
      } else if (blend) {
        state |= BGFX_STATE_DEPTH_TEST_GREATER | (premultiplied
            ? BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA)
            : BGFX_STATE_BLEND_ALPHA);
      } else if (!instance.sky) {
        state |= BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_GREATER;
      }
      enc()->setState(state);
      const auto program = pane ? pane_program_ : procedural_sky ? sky_program_ :
                           skin_draw ? skin_inst_program_ :
                           skinned ? skin_program_ : program_;
      submit_bound(view_id, program, count);
    };
    const auto* frustum = reflection ? reflection :
        (!preview && ground_camera_ ? &*ground_camera_ : nullptr);
    if (part.ground && frustum && !instance.gpu_skin && ground_culling_) {
      auto planes = *frustum;
      // On homogeneous depth targets a subpixel depth correction in
      // vs_mesh may move a point into the near/far interval.
      if (bgfx::getCaps()->homogeneousDepth) planes[4] = planes[5] = {};
      const auto local = ground_local_frustum(planes, matrix, .15f);
      const auto section = [&](uint32_t first, uint32_t count, const ScxGroup* g) {
        part.ground->colour.visible(first, count, local, 1024, [&](uint32_t start, uint32_t length) {
          draw(start, length, g ? g->texture_index : 0, g ? g->material_flags : 0, g);
        });
      };
      if (part.geo.groups.empty()) section(0, uint32_t(part.geo.index_count), nullptr);
      for (const auto& g : part.geo.groups) section(g.index_start, g.index_count, &g);
      return;
    }
    if(part.geo.groups.empty())draw(0,static_cast<uint32_t>(part.geo.index_count),0,0,nullptr);
    else for(const auto&g:part.geo.groups)draw(g.index_start,g.index_count,g.texture_index,g.material_flags,&g);
  }

bool LibBgfxBackend::blended_prop_instance(const SceneInstance& instance) {
  if (!instance.ground_prop || instance.emissive_overlay || instance.sky || instance.gpu_skin ||
      instance.vehicle_material || instance.light_flags || instance.opacity < 1.f ||
      !instance.cull_backfaces || !instance.texture_replacements.empty() || !instance.geometry)
    return false;
  const auto& mesh = *instance.geometry;
  const int version = static_cast<int>(mesh.info.version);
  if (mesh.ground_polygons || (version != 3 && version != 4)) return false;
  for (const auto& group : mesh.groups)
    if (scx_surface(version, group).blend) return true;
  return false;
}

void LibBgfxBackend::draw_props_instanced(uint16_t view_id, const ScenePart& part,
                                          const SceneSun& lighting, bool emissive, int pass,
                                          const PropPlacement* placements, size_t count) {
  if (!count || !bgfx::isValid(inst_program_) || !bgfx::isValid(part.vbh) ||
      !bgfx::isValid(part.ibh))
    return;
  BindingScope binding(*this, view_id);
  set_draw_kind(DrawKind::Batched);
  float identity[16];
  bx::mtxIdentity(identity);
  const auto texture = [&](uint16_t slot) {
    return slot < part.tex.size() && bgfx::isValid(part.tex[slot]) ? part.tex[slot] : white_tex_;
  };
  struct PropInstance {
    float matrix[16];
    float color[4];
  };
  static_assert(sizeof(PropInstance) == 80);
  const auto stride = static_cast<uint16_t>(sizeof(PropInstance));
  const int version = static_cast<int>(part.geo.info.version);
  // draw_instance's draw lambda for a map placement: cull_backfaces, no
  // preview, no sky, opacity 1, no skin and no texture replacement.
  const auto draw = [&](uint32_t first, uint32_t index_count, uint16_t texture_index,
                        uint32_t flags, const ScxGroup* group) {
    if (emissive &&
        (!group || (group->emission_index == 0xffff && group->emission_color[0] == 0.f &&
                    group->emission_color[1] == 0.f && group->emission_color[2] == 0.f)))
      return;
    const auto surface = group ? scx_surface(version, *group) : ScxSurface{};
    const bool blend = emissive || surface.blend;
    if (pass != int(blend)) return;
    const auto tex = texture(texture_index);
    std::string extension = blend && texture_index < part.geo.textures.size()
        ? std::filesystem::path(part.geo.textures[texture_index]).extension().string() : "";
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char ch) { return std::tolower(ch); });
    const bool premultiplied = texture_index != 0xffff && extension != ".dds";
    const bool material_mix = group && version == 4 && surface.color_mix;
    const bool authored_alpha = version == 4;
    const bool cut = !material_mix && !blend &&
        (authored_alpha ? surface.cutout : version != 3 || (flags & 1));
    const float alpha_test = !cut ? 0.f : authored_alpha && group
        ? -(1.f + group->alpha_reference) / 255.f : 1.f;
    const bool foliage_coverage = cut && authored_alpha && foliage_coverage_view(view_id) &&
        (reset_flags_ & BGFX_RESET_MSAA_MASK) && (flags & 0x02000000u) != 0;
    const bool vertex_mix = group && group->mix_vertex_color;
    const bool fixture_emitter = group && group->self_illuminated;
    const float two_sided = authored_alpha && (flags & 0x02000000u) ? 4.f : 0.f;
    const float settings[4] = {alpha_test,
                               emissive ? 2.f : fixture_emitter ? 1.25f : blend || vertex_mix ? 1.f : 0.f,
                               two_sided + (foliage_coverage ? 2.f : blend ? 1.f : 0.f),
                               material_mix ? mesh_mix_mode(*group) : vertex_mix ? -1.f :
                               baked_vertex_light(part.geo.ground_polygons) ? -3.f : 0.f};
    // The tint draw_instance builds from the placement colour, computed in
    // the same order. Its RGB rides per instance (v_tint, with u_color.rgb
    // 1), its alpha never depends on the placement and stays in u_color.
    const auto tint_of = [&](uint32_t color, float (&tint)[4]) {
      tint[0] = ((color >> 16) & 255) / 255.f;
      tint[1] = ((color >> 8) & 255) / 255.f;
      tint[2] = (color & 255) / 255.f;
      tint[3] = 1.f;
      tint[3] *= 1.f;  // opacity
      if (group && version == 3 && texture_index == 0xffff)
        for (int i = 0; i < 4; ++i) tint[i] *= group->diffuse[i];
      if (material_mix)
        for (int i = 0; i < 3; ++i) tint[i] *= group->diffuse[i];
      if (blend && !emissive && group) scx_modulate_blend(version, *group, tint, premultiplied);
      if (emissive && group && group->emission_index == 0xffff)
        for (int ch = 0; ch < 3; ++ch) tint[ch] *= group->emission_color[ch];
    };
    float first_tint[4];
    tint_of(placements[0].color, first_tint);
    const float color_uniform[4] = {1.f, 1.f, 1.f, first_tint[3]};
    bgfx::TextureHandle mix = BGFX_INVALID_HANDLE;
    if (group && part.geo.position_scale == 1.f && group->mix_index != 0xffff) {
      const auto candidate = texture(group->mix_index);
      if (candidate.idx != white_tex_.idx) mix = candidate;
    }
    const bool world_mesh = !blend && !fixture_emitter;
    const auto& graphics = frame_graphics();
    const bool scene_light = world_mesh && graphics.dynamic_lighting &&
        (outdoor_lighting_ || (garage_ && lighting.set && lighting.has_direction));
    bgfx::TextureHandle mask = BGFX_INVALID_HANDLE;
    if (emissive && group && group->emission_index != 0xffff) {
      // Missing masks are black, never a full-bright wall fallback.
      mask = texture(group->emission_index);
      if (mask.idx == white_tex_.idx) return;
    }
    uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_MSAA;
    if (foliage_coverage) state |= BGFX_STATE_BLEND_ALPHA_TO_COVERAGE;
    if (!(flags & 0x02000000u)) state |= BGFX_STATE_CULL_CW;
    if (emissive) {
      state |= BGFX_STATE_DEPTH_TEST_GEQUAL |
               BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE);
    } else if (blend) {
      state |= BGFX_STATE_DEPTH_TEST_GREATER | (premultiplied
          ? BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA)
          : BGFX_STATE_BLEND_ALPHA);
    } else {
      state |= BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_GREATER;
    }
    for (size_t base = 0; base < count;) {
      const auto want = static_cast<uint32_t>(std::min<size_t>(kPropInstanceChunk, count - base));
      if (!bgfx::getAvailInstanceDataBuffer(want, stride)) break;
      bgfx::InstanceDataBuffer idb;
      // Another encoder may allocate in between (#270): use what was granted.
      bgfx::allocInstanceDataBuffer(&idb, want, stride);
      const uint32_t chunk = idb.num;
      if (!chunk) break;
      auto* dst = reinterpret_cast<PropInstance*>(idb.data);
      for (uint32_t i = 0; i < chunk; ++i) {
        const auto& placement = placements[base + i];
        std::memcpy(dst[i].matrix, placement.matrix, sizeof(dst[i].matrix));
        float tint[4];
        tint_of(placement.color, tint);
        dst[i].color[0] = tint[0];
        dst[i].color[1] = tint[1];
        dst[i].color[2] = tint[2];
        // The same fractional cut also preserves the overlay flag (>1.5).
        dst[i].color[3] = (emissive ? 2.f : 1.f) + .25f * placement.lod_cut;
      }
      {
        const float gain = emissive || fixture_emitter ? emissive_gain(view_id) : 1.f;
        const float emissive_u[4] = {gain, 0.f, 0.f, 0.f};
        enc()->setUniform(u_emissive_, emissive_u);
      }
      enc()->setUniform(u_color_, color_uniform);
      enc()->setTransform(identity);
      enc()->setVertexBuffer(0, part.vbh);
      enc()->setIndexBuffer(part.ibh, first, index_count);
      const bool pane = blend && !emissive && bind_pane(view_id, part, group);
      if (!pane) {
        enc()->setUniform(u_alpha_test_, settings);
        set_texture(0, s_tex_, tex, world_sampler());
        bind_baked_light(group, mix, world_mesh, scene_light ? &lighting : nullptr, nullptr, mask);
        bind_ambient_occlusion(world_mesh && ao_receiver_view(view_id));
      }
      enc()->setState(state);
      enc()->setInstanceDataBuffer(&idb);
      submit_bound(view_id, pane ? pane_inst_program_ : inst_program_, index_count);
      base += chunk;
    }
  };
  if (part.geo.groups.empty())
    draw(0, static_cast<uint32_t>(part.geo.index_count), 0, 0, nullptr);
  else
    for (const auto& g : part.geo.groups)
      draw(g.index_start, g.index_count, g.texture_index, g.material_flags, &g);
}

namespace {
bool same_batch_light(const SceneSun& a, const SceneSun& b) {
  return a.set == b.set && a.has_direction == b.has_direction &&
         std::equal(std::begin(a.diffuse), std::end(a.diffuse), std::begin(b.diffuse)) &&
         std::equal(std::begin(a.ambient), std::end(a.ambient), std::begin(b.ambient)) &&
         std::equal(std::begin(a.specular), std::end(a.specular), std::begin(b.specular)) &&
         std::equal(std::begin(a.direction), std::end(a.direction), std::begin(b.direction));
}
}  // namespace

void LibBgfxBackend::draw_prop_batches(uint16_t view_id,
                                       const std::vector<SceneBatch>& zone_batches,
                                       bool shadow, bool conservative, bool reversed_depth,
                                       int shadow_local, bool skip_cell_opaque) {
  const bool local = shadow_local < 0 ? static_shadow_local_ : shadow_local != 0;
  const auto caster = bgfx::isValid(prop_shadow_program_) ? prop_shadow_program_ : inst_shadow_program_;
  const auto program = shadow ? caster : inst_program_;
  if (!bgfx::isValid(program) || zone_batches.empty()) return;
  // Submit the array runs even when they leave no ordinary draws (#619).
  const PropStream* arrays = nullptr;
  if (!shadow) {
    if (&zone_batches == &prop_batches_) arrays = &props_.main;
    else if (view_id >= 72 && view_id < 84 && !(view_id & 1))
      arrays = &props_.faces[(view_id - 72) / 2];
    if (arrays && arrays->frame != int64_t(frames_)) arrays = nullptr;
  }
  const bool camera_depth = shadow && &zone_batches == &prop_batches_;
  if (arrays) draw_prop_arrays(view_id, *arrays);

  // A placement belongs to one list zone (#264), but each mesh and light
  // needs one contiguous range in the instance buffer (#613). Count the
  // ranges first. Keep only references to the zones we will actually copy.
  struct Range {
    const SceneBatch* leader;
    const ScenePart* part;
    const PropArrayMesh* array;
    bool cell_opaque;
    size_t count = 0;
    size_t first = 0;
    size_t next = 0;
  };
  struct Zone {
    const SceneBatch* batch;
    size_t range;
  };
  thread_local std::vector<Range> ranges;
  thread_local std::vector<Zone> zones;
  thread_local std::unordered_map<const ScxGeometry*, size_t> slot_of;
  ranges.clear();
  zones.clear();
  slot_of.clear();
  size_t total = 0;
  for (const auto& batch : zone_batches) {
    if (batch.instances.empty() || !batch.geometry) continue;
    const auto* mesh = batch.geometry.get();
    const auto [slot, added] = slot_of.try_emplace(mesh, ranges.size());
    if (added || !same_batch_light(ranges[slot->second].leader->lighting, batch.lighting)) {
      // Keep a light change as a boundary even when the array or a depth
      // cell covers this entire range. Later zones may use a different light.
      slot->second = ranges.size();
      const auto* array = arrays ? prop_array_mesh(mesh, batch.lighting, *arrays) : nullptr;
      auto& range = ranges.emplace_back(Range{&batch, nullptr, array, false});
      if (array && !array->any_legacy) continue;
      const auto found = instance_meshes_.find(mesh);
      if (found == instance_meshes_.end()) continue;
      const auto& part = found->second;
      if (!bgfx::isValid(part.vbh) || !bgfx::isValid(part.ibh) || (shadow && part.shadow_groups.empty()))
        continue;
      range.cell_opaque = skip_cell_opaque && depth_cell_meshes_.contains(mesh);
      if (range.cell_opaque && !part.shadow_cutout) continue;
      range.part = &part;
    }
    auto& range = ranges[slot->second];
    if (!range.part) continue;
    const size_t count = camera_depth
        ? std::count_if(batch.instances.begin(), batch.instances.end(),
                        [](const auto& placement) { return scene_prop_dominant(placement.lod_cut); })
        : batch.instances.size();
    range.count += count;
    total += count;
    zones.push_back({&batch, slot->second});
  }
  if (!total) return;
  set_draw_kind(DrawKind::Batched);
  BindingScope binding(*this, view_id);
  float identity[16];
  bx::mtxIdentity(identity);
  const auto& graphics = frame_graphics();
  struct PropInstance {
    float matrix[16];
    float color[4];
  };
  static_assert(sizeof(PropInstance) == 80);
  // One transient allocation for the whole list (#270): bgfx takes its
  // resource lock per allocation, and the worker encoders allocate too.
  const auto stride = static_cast<uint16_t>(sizeof(PropInstance));
  bgfx::InstanceDataBuffer idb{};
  {
    const uint32_t want = bgfx::getAvailInstanceDataBuffer(uint32_t(std::min<size_t>(total, UINT32_MAX)), stride);
    // Another encoder may allocate in between. Use the granted data,
    // but a partial sun pass must be redrawn in the next frame.
    if (want) bgfx::allocInstanceDataBuffer(&idb, want, stride);
    if (idb.num < total && shadow && !local && sun_depth_view(view_id))
      sun_submission_incomplete_.store(true, std::memory_order_relaxed);
    if (!idb.num) return;
  }
  size_t cursor = 0;
  for (auto& range : ranges) {
    range.first = range.next = cursor;
    range.count = std::min(range.count, idb.num - cursor);
    cursor += range.count;
  }
  // Copy each zone straight to its final offset. A short allocation keeps
  // exactly the same prefix in mesh, zone and placement order.
  auto* dst = reinterpret_cast<PropInstance*>(idb.data);
  for (const auto& zone : zones) {
    auto& range = ranges[zone.range];
    const size_t end = range.first + range.count;
    for (const auto& src : zone.batch->instances) {
      if (range.next == end) break;
      if (camera_depth && !scene_prop_dominant(src.lod_cut)) continue;
      auto& out = dst[range.next++];
      std::memcpy(out.matrix, src.transform.data(), sizeof(out.matrix));
      if (shadow && !local)
        for (int axis = 0; axis < 3; ++axis) out.matrix[12 + axis] -= shadow_origin_[axis];
      out.color[0] = ((src.color >> 16) & 255) / 255.f;
      out.color[1] = ((src.color >> 8) & 255) / 255.f;
      out.color[2] = (src.color & 255) / 255.f;
      out.color[3] = 1.f + .25f * src.lod_cut;
    }
  }
  for (const auto& range : ranges) {
    if (!range.count) continue;
    const auto& batch = *range.leader;
    const auto& part = *range.part;
    const auto& groups = shadow ? part.shadow_groups : part.geo.groups;
    const uint32_t group_count = groups.empty() ? 1u : static_cast<uint32_t>(groups.size());
    const bool cell_opaque = range.cell_opaque;
    const PropArrayMesh* in_arrays = range.array;
    for (size_t base = 0; base < range.count;) {
      const auto first_instance = static_cast<uint32_t>(range.first + base);
      const auto count = static_cast<uint32_t>(std::min<size_t>(kPropInstanceChunk, range.count - base));
      for (uint32_t group_index = 0; group_index < group_count; ++group_index) {
        const ScxGroup* group = groups.empty() ? nullptr : &groups[group_index];
        if (cell_opaque && (!group || !scx_surface(part.geo.info.version, *group).cutout)) continue;
        if (in_arrays && group_index < in_arrays->legacy.size() && !in_arrays->legacy[group_index]) continue;
        const uint32_t first = group ? group->index_start : 0;
        const uint32_t index_count = group ? group->index_count
                                           : static_cast<uint32_t>(part.geo.index_count);
        const uint16_t slot = group ? group->texture_index : 0;
        const uint32_t flags = group ? group->material_flags : 0;
        const auto tex = slot < part.tex.size() && bgfx::isValid(part.tex[slot])
                             ? part.tex[slot] : white_tex_;
        // The same alpha rules as a single placement (draw_instance and the
        // static shadow pass). Batched meshes have no blended sections.
        const bool v4 = part.geo.info.version == 4;
        const auto surface = group ? scx_surface(part.geo.info.version, *group) : ScxSurface{};
        const bool material_mix = surface.color_mix;
        const bool cut = surface.cutout || (part.geo.info.version != 3 && !v4);
        if (shadow) {
          const float threshold = !cut || !group ? -1.f
              : v4 ? group->alpha_reference / 255.f : .5f;
          const float params[4] = {0.f, threshold,
                                   group ? static_cast<float>(group->base_map.channel) : 0.f, 0.f};
          set_shadow_caster_params(params);
          set_texture(0, s_tex_, tex);
          enc()->setTransform(identity);
          enc()->setVertexBuffer(0, part.vbh);
          enc()->setIndexBuffer(part.shadow_ibh(), first, index_count);
          // Like a single caster in update_static_shadow: both faces cast.
          uint64_t state = BGFX_STATE_WRITE_Z | (reversed_depth ? BGFX_STATE_DEPTH_TEST_GREATER : BGFX_STATE_DEPTH_TEST_LESS);
          if (conservative) state |= BGFX_STATE_CONSERVATIVE_RASTER;
          enc()->setState(state);
        } else {
          const float alpha_test = !cut ? 0.f : v4 && group
              ? -(1.f + group->alpha_reference) / 255.f : 1.f;
          const bool foliage_coverage = cut && v4 && foliage_coverage_view(view_id) &&
              (reset_flags_ & BGFX_RESET_MSAA_MASK) &&
              (flags & 0x02000000u) != 0;
          const bool vertex_mix = group && group->mix_vertex_color;
          const float two_sided = v4 && (flags & 0x02000000u) ? 4.f : 0.f;
          const float settings[4] = {alpha_test, vertex_mix ? 1.f : 0.f,
                                     two_sided + (foliage_coverage ? 2.f : 0.f),
                                     material_mix ? mesh_mix_mode(*group) : vertex_mix ? -1.f : 0.f};
          bgfx::TextureHandle mix = BGFX_INVALID_HANDLE;
          if (group && part.geo.position_scale == 1.f && group->mix_index != 0xffff &&
              group->mix_index < part.tex.size() && bgfx::isValid(part.tex[group->mix_index]) &&
              part.tex[group->mix_index].idx != white_tex_.idx)
            mix = part.tex[group->mix_index];
          const float white[4] = {1.f, 1.f, 1.f, 1.f};
          enc()->setUniform(u_alpha_test_, settings);
          // The placement colour comes per instance; ColorMixTex multiplies
          // it by the section diffuse in fs_mesh, like draw_instance's tint.
          const float mix_tint[4] = {group && material_mix ? group->diffuse[0] : 1.f,
                                     group && material_mix ? group->diffuse[1] : 1.f,
                                     group && material_mix ? group->diffuse[2] : 1.f, 1.f};
          enc()->setUniform(u_color_, material_mix ? mix_tint : white);
          enc()->setTransform(identity);
          enc()->setVertexBuffer(0, part.vbh);
          enc()->setIndexBuffer(part.ibh, first, index_count);
          set_texture(0, s_tex_, tex, world_sampler());
          bind_baked_light(group, mix, true,
                           outdoor_lighting_ && graphics.dynamic_lighting ? &batch.lighting : nullptr,
                           nullptr);
          // Batched props occlude in the AO prepass, so they must also
          // receive it. Otherwise fs_mesh reads whatever u_aoSampling the
          // previous draw left and stages 9/10 are unbound.
          bind_ambient_occlusion(ao_receiver_view(view_id));

          uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_MSAA |
                           BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_GREATER;
          if (foliage_coverage) state |= BGFX_STATE_BLEND_ALPHA_TO_COVERAGE;
          if (!(flags & 0x02000000u)) state |= BGFX_STATE_CULL_CW;
          enc()->setState(state);
        }
        enc()->setInstanceDataBuffer(&idb, first_instance, count);
        submit_bound(view_id, program, index_count);
      }
      base += count;
    }
  }
}

}  // namespace slrr
