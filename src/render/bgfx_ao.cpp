#include "bgfx_lib_backend.hpp"
#include "slrr/particle_cloud.hpp"
#include <algorithm>
#include <bx/math.h>
#include <cmath>
namespace slrr {
void LibBgfxBackend::destroy_ao_targets() {
  for (auto *fb : {&ao_depth_fb_, &ao_raw_fb_, &ao_filter_fb_, &ao_geometry_fb_, &ao_history_fb_}) {
    if (bgfx::isValid(*fb))
      bgfx::destroy(*fb);
    *fb = BGFX_INVALID_HANDLE;
  }
  // Own the textures explicitly, including a partially allocated pair
  // when the second texture or a framebuffer cannot be created.
  for (auto *tex : {&ao_depth_tex_, &ao_raw_tex_, &ao_filter_tex_, &ao_linear_tex_,
                    &ao_normal_tex_, &ao_history_tex_}) {
    if (bgfx::isValid(*tex))
      bgfx::destroy(*tex);
    *tex = BGFX_INVALID_HANDLE;
  }
  ao_history_ = {};
  ao_width_ = ao_height_ = ao_screen_width_ = ao_screen_height_ = 0;
  ao_active_ = false;
  scene_depth_active_ = false;
  ao_world_view_ = UINT16_MAX;
}
void LibBgfxBackend::bind_ambient_occlusion(bool enabled) {
  const auto &options = frame_graphics();
  const bool active = enabled && ao_active_ && options.ao_method > 0;
  const float sampling[4] = {
      active ? std::clamp(options.ao_strength, 0, 200) * .01f : 0.f,
      ao_screen_width_ ? 1.f / ao_screen_width_ : 0.f,
      ao_screen_height_ ? 1.f / ao_screen_height_ : 0.f, 0};
  const float field[4] = {ao_width_ ? 1.f / ao_width_ : 0.f,
                          ao_height_ ? 1.f / ao_height_ : 0.f,
                          std::clamp(options.ao_radius, 25, 300) * .01f, 0};
  set_uniform(u_ao_sampling_, sampling);
  set_uniform(u_ao_field_size_, field);
  set_uniform(u_ao_projection_, ao_projection_.data());
  constexpr uint32_t point = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP |
                             BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT;
  set_texture(9, s_ao_field_, active ? ao_raw_tex_ : white_tex_, point);
  set_texture(10, s_ao_depth_, active ? ao_depth_tex_ : depth_white_,
                   point);
}
void LibBgfxBackend::update_ambient_occlusion(const float *view,
                                              const float *projection,
                                              uint16_t width, uint16_t height,
                                              uint16_t world_view) {
  const auto &options = frame_graphics();
  const bool ao = options.ao_method > 0 && options.ao_strength > 0 &&
                  bgfx::isValid(ao_program_) && bgfx::isValid(ao_geometry_program_) &&
                  frame_debug().ambient_occlusion;
  // Without AO the depth prepass still runs while tyre smoke or dust lives,
  // so the particles stay soft against the scene (#454).
  const bool depth = ao || (!draws_.particles.empty() && frame_debug().soft_particles);
  if (!depth || !width || !height) {
    destroy_ao_targets();
    return;
  }
  const int quality = std::clamp(options.ao_quality, 0, 2);
  const auto *caps = bgfx::getCaps();
  const bool temporal = ao && quality == 2 && frame_debug().ao_temporal &&
      !frame_debug().ao_reference && std::abs(projection[11] - 1.f) < .001f &&
      (caps->formats[bgfx::TextureFormat::RG16F] & BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER);
  // Every quality runs at half resolution (#248); High spends the saving on
  // more slices/steps (fs_ao.sc) and the depth-aware 2x2 upsample in
  // ambient_occlusion.sh rebuilds full-resolution edges. The debug scale
  // (#243) multiplies the half size: 2 is full resolution, for comparison.
  const float scale = std::clamp(frame_debug().ao_resolution_scale, .25f, 2.f);
  const auto extent = [scale](uint16_t n) {
    return uint16_t(std::min(float(n), std::max(16.f, ((n + 1) / 2) * scale)));
  };
  const uint16_t aw = extent(width), ah = extent(height);
  if (ao_screen_width_ != width || ao_screen_height_ != height ||
      ao_width_ != aw || ao_height_ != ah ||
      (bgfx::isValid(ao_raw_fb_) && (!ao || temporal != bgfx::isValid(ao_history_fb_))))
    destroy_ao_targets();
  auto target = [&](bgfx::TextureFormat::Enum format, uint16_t w, uint16_t h,
                    bgfx::TextureHandle &texture, bgfx::FrameBufferHandle &fb) {
    texture = bgfx::createTexture2D(w, h, false, 1, format,
                                    BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP |
                                        BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(texture))
      return false;
    fb = bgfx::createFrameBuffer(1, &texture, false);
    return bgfx::isValid(fb);
  };
  // Linear depth + normal at AO resolution (#256), one framebuffer.
  auto geometry_target = [&] {
    const uint64_t flags = BGFX_TEXTURE_RT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP |
                           BGFX_SAMPLER_POINT;
    ao_linear_tex_ = bgfx::createTexture2D(aw, ah, false, 1, bgfx::TextureFormat::R32F, flags);
    // Two normalized 16-bit components preserve grazing normals. Leave
    // the linear depth at full precision for the plane-distance test.
    const auto normals = (bgfx::getCaps()->formats[bgfx::TextureFormat::RG16] &
                          BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER)
        ? bgfx::TextureFormat::RG16 : bgfx::TextureFormat::RGBA32F;
    ao_normal_tex_ = bgfx::createTexture2D(aw, ah, false, 1, normals, flags);
    if (!bgfx::isValid(ao_linear_tex_) || !bgfx::isValid(ao_normal_tex_)) return false;
    const bgfx::TextureHandle attachments[] = {ao_linear_tex_, ao_normal_tex_};
    ao_geometry_fb_ = bgfx::createFrameBuffer(2, attachments, false);
    return bgfx::isValid(ao_geometry_fb_);
  };
  if (!bgfx::isValid(ao_depth_fb_)) {
    if (!target(bgfx::TextureFormat::D32F, width, height, ao_depth_tex_,
                ao_depth_fb_)) {
      destroy_ao_targets();
      return;
    }
    ao_screen_width_ = width;
    ao_screen_height_ = height;
    ao_width_ = aw;
    ao_height_ = ah;
  }
  if (ao && !bgfx::isValid(ao_raw_fb_)) {
    const auto field = temporal ? bgfx::TextureFormat::RG16F : bgfx::TextureFormat::R8;
    if (!target(field, aw, ah, ao_raw_tex_, ao_raw_fb_) ||
        (temporal && !target(field, aw, ah, ao_history_tex_, ao_history_fb_)) ||
        !target(bgfx::TextureFormat::R8, aw, ah, ao_filter_tex_, ao_filter_fb_) ||
        !geometry_target()) {
      destroy_ao_targets();
      return;
    }
  }
  auto &history = ao_history_;
  const bool consecutive = temporal && history.valid && history.frame == frames_ - 1 &&
      ao_world_view_ == world_view && history.method == options.ao_method &&
      history.radius == options.ao_radius;
  history.valid = false;  // only a completed vertical pass can become history
  float reproject[16];
  bx::mtxIdentity(reproject);
  int phase = 0;
  if (consecutive) {
    // Transform a current view-space receiver directly into the previous
    // clip space. Its old clip w is the depth to compare with the history.
    float camera[16], relative[16];
    bx::mtxInverse(camera, view);
    bx::mtxMul(relative, camera, history.view.data());
    const float distance2 = relative[12] * relative[12] + relative[13] * relative[13] +
                            relative[14] * relative[14];
    // Reject cuts, teleports and abrupt changes of lens or aspect ratio.
    if (distance2 < 16.f && relative[0] > .9f && relative[10] > .9f &&
        std::abs(projection[0] - history.projection[0]) < .12f * std::abs(projection[0]) &&
        std::abs(projection[5] - history.projection[5]) < .12f * std::abs(projection[5])) {
      bx::mtxMul(reproject, relative, history.projection.data());
      std::swap(ao_history_fb_, ao_raw_fb_);
      std::swap(ao_history_tex_, ao_raw_tex_);
      phase = history.phase % 4 + 1;
    }
  }
  float depth_projection[16];
  std::copy(projection, projection + 16, depth_projection);
  for (int i : {2, 6, 10, 14})
    depth_projection[i] = caps->homogeneousDepth
                              ? -projection[i]
                              : projection[i + 1] - projection[i];
  ao_projection_ = {depth_projection[10], depth_projection[14],
                    caps->homogeneousDepth ? 1.f : 0.f,
                    caps->originBottomLeft ? 1.f : 0.f};
  ao_world_view_ = world_view;
  ao_active_ = ao;
  scene_depth_active_ = true;
  // A camera-matched, single-sample reversed-Z depth prepass. No swapchain
  // read, MSAA depth resolve, post-darkening of direct light or UI processing.
  bgfx::setViewFrameBuffer(140, ao_depth_fb_);
  bgfx::setViewRect(140, 0, 0, width, height);
  bgfx::setViewClear(140, BGFX_CLEAR_DEPTH, 0, 0.f);
  bgfx::setViewTransform(140, view, depth_projection);
  // The camera frustum in world space, for the static depth cells (#613).
  const auto ao_frustum = view_frustum(view, projection);
  // The prepass draws are one job (#270): it may run on a worker encoder.
  queue_or_run([this, ao_frustum] {
  enc()->touch(140);
  auto draw = [&](const ScenePart &part, const float *matrix,
                  const SceneInstance *object, const SkinDraw* skin_draw = nullptr) {
    if (!bgfx::isValid(part.vbh) || !bgfx::isValid(part.ibh))
      return;
    const bool skin = object && object->gpu_skin && object->skin.size() >= 48u * 16u &&
                      bgfx::isValid(part.skin_vbh);
    if (object && object->gpu_skin && !skin)
      return;
    const bool ground = !skin && part.ground && ground_culling_;
    const auto local = ground ? ground_local_frustum(ao_frustum, matrix, .15f) : SceneFrustum{};
    for (const auto &group : part.shadow_groups) {
      const auto surface = scx_surface(part.geo.info.version, group);
      const float threshold = !surface.cutout ? -1.f
                              : part.geo.info.version == 4
                                  ? group.alpha_reference / 255.f
                                  : .5f;
      const float params[4] = {0, threshold, float(group.base_map.channel), 0};
      const auto submit_range = [&](uint32_t first, uint32_t count) {
        set_shadow_caster_params(params);
        if (skin) bind_skin(*object, matrix, skin_draw);
        else enc()->setTransform(matrix);
        enc()->setVertexBuffer(0, skin ? part.skin_vbh : part.vbh);
        enc()->setIndexBuffer(part.shadow_ibh(), first, count);
        const auto slot = group.texture_index;
        enc()->setTexture(0, s_tex_,
                         slot < part.tex.size() && bgfx::isValid(part.tex[slot])
                             ? part.tex[slot]
                             : white_tex_);
        enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_GREATER);
        set_draw_kind(object);
        submit_counted(140, skin_draw ? skin_inst_depth_program_ :
                            skin ? ao_skin_depth_program_ : static_shadow_program_);
      };
      if (ground) part.ground->depth.visible(group.index_start, group.index_count, local, 2048, submit_range);
      else submit_range(group.index_start, group.index_count);
    }
  };
  // Identical car parts (car draw reduction): one instanced submit per
  // section at the batch's leader, the same groups and alpha rules.
  const auto draw_batch = [&](const ScenePart &part, const CarBatch &batch) {
    if (!bgfx::isValid(part.vbh) || !bgfx::isValid(part.ibh) ||
        !bgfx::isValid(inst_shadow_program_))
      return;
    thread_local std::vector<const SceneInstance *> members;
    members.clear();
    for (const uint32_t member : batch.visible)
      members.push_back(&instances_[member]);
    bgfx::InstanceDataBuffer idb{};
    if (!car_instance_data(idb, members.data(), members.size(), nullptr, false))
      return;
    for (const auto &group : part.shadow_groups) {
      const auto surface = scx_surface(part.geo.info.version, group);
      const float threshold = !surface.cutout ? -1.f
                              : part.geo.info.version == 4
                                  ? group.alpha_reference / 255.f
                                  : .5f;
      const float params[4] = {0, threshold, float(group.base_map.channel), 0};
      set_shadow_caster_params(params);
      enc()->setInstanceDataBuffer(&idb, 0, idb.num);
      enc()->setVertexBuffer(0, part.vbh);
      enc()->setIndexBuffer(part.shadow_ibh(), group.index_start, group.index_count);
      const auto slot = group.texture_index;
      enc()->setTexture(0, s_tex_,
                       slot < part.tex.size() && bgfx::isValid(part.tex[slot])
                           ? part.tex[slot]
                           : white_tex_);
      enc()->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_GREATER);
      set_draw_kind(DrawKind::Car);
      submit_counted(140, inst_shadow_program_);
    }
  };
  std::vector<SkinBatch> skins;
  for (size_t index = 0; index < instances_.size(); ++index) {
    const auto &object = instances_[index];
    if (!object.geometry || object.sky || object.emissive_overlay || object.secondary_only ||
        object.opacity < .99f || !scene_prop_dominant(object.lod_cut))
      continue;
    const auto found = instance_meshes_.find(object.geometry.get());
    if (found == instance_meshes_.end())
      continue;
    if (const auto *batch = car_batch_at(index)) {
      if (batch->leader == index && !batch->visible.empty())
        draw_batch(found->second, *batch);
      continue;
    }
    // Car parts outside the camera cover no pixel of this prepass (#625).
    if (car_culled(index))
      continue;
    if (object.gpu_skin) {
      if (!object.skin.empty()) collect_skin(skins, object);
    } else {
      draw(found->second, object.transform.data(), &object);
    }
  }
  draw_skin_batches(skins, nullptr, [&](const SceneInstance& skin, const SkinDraw* group) {
    draw(instance_meshes_.at(skin.geometry.get()), skin.transform.data(), &skin, group);
  });
  float identity[16];
  bx::mtxIdentity(identity);
  if (garage_)
    for (const auto &part : parts_)
      draw(part, identity, nullptr);
  // Local (camera-relative) instance matrices, without toggling
  // static_shadow_local_, which the world's receivers read meanwhile.
  const bool cells = depth_cells_ready();
  if (cells)
    draw_depth_cells(140, ao_frustum, nullptr, BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_GREATER);
  draw_prop_batches(140, prop_batches_, true, false, true, 1, cells);
  });
  // Depth only, for the particles: no AO passes.
  if (!ao) return;
  const float screen[4] = {1.f / width, 1.f / height, projection[0],
                           projection[5]};
  const float config[4] = {float(std::clamp(options.ao_method, 1, 2)),
                           float(quality),
                           std::clamp(options.ao_radius, 25, 300) * .01f,
                           frame_debug().ao_reference ? 1.f : 0.f};
  constexpr uint32_t sampler = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP |
                               BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT;
  // View 141: geometry (shader pass 3); views 142-144: AO and the two filters.
  for (uint16_t step = 0; step < 4; ++step) {
    const uint16_t id = 141 + step;
    const bool geometry = step == 0;
    const uint16_t pass = geometry ? 3 : uint16_t(step - 1);
    const auto fb = geometry ? ao_geometry_fb_ : pass == 1 ? ao_filter_fb_ : ao_raw_fb_;
    bgfx::setViewFrameBuffer(id, fb);
    bgfx::setViewRect(id, 0, 0, aw, ah);
    bgfx::setViewClear(id, BGFX_CLEAR_COLOR, geometry ? 0x00000000 : 0xffffffff);
    enc()->touch(id);
    if (bgfx::getAvailTransientVertexBuffer(3, layout_) < 3) {
      ao_active_ = false;
      return;
    }
    bgfx::TransientVertexBuffer vb;
    bgfx::allocTransientVertexBuffer(&vb, 3, layout_);
    auto *vertices = reinterpret_cast<MeshVertex *>(vb.data);
    const float v0 = caps->originBottomLeft ? 0.f : 1.f,
                v1 = caps->originBottomLeft ? 2.f : -1.f;
    vertices[0] = {-1, -1, 0, 0, 0, 1, 0, v0};
    vertices[1] = {3, -1, 0, 0, 0, 1, 2, v0};
    vertices[2] = {-1, 3, 0, 0, 0, 1, 0, v1};
    const float params[4] = {float(pass), 1.f / aw, 1.f / ah, float(phase)};
    enc()->setUniform(u_ao_screen_, screen);
    set_uniform(u_ao_projection_, ao_projection_.data());
    enc()->setUniform(u_ao_config_, config);
    enc()->setUniform(u_ao_params_, params);
    enc()->setTexture(0, s_ao_depth_, ao_depth_tex_, sampler);
    enc()->setTexture(1, s_ao_input_,
                     pass == 1   ? ao_raw_tex_
                     : pass == 2 ? ao_filter_tex_
                                 : white_tex_,
                     sampler);
    // The geometry pass writes these; it must not read them.
    enc()->setTexture(2, s_ao_linear_, geometry ? white_tex_ : ao_linear_tex_, sampler);
    enc()->setTexture(3, s_ao_normal_, geometry ? white_tex_ : ao_normal_tex_, sampler);
    if (!geometry) {
      enc()->setUniform(u_ao_reproject_, reproject);
      enc()->setTexture(4, s_ao_history_, phase && pass == 2 ? ao_history_tex_ : white_tex_,
                        BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    }
    enc()->setVertexBuffer(0, &vb);
    enc()->setState(geometry ? BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A : BGFX_STATE_WRITE_RGB);
    submit_counted(id, geometry ? ao_geometry_program_ : ao_program_);
  }
  if (temporal) {
    std::copy(view, view + 16, history.view.begin());
    std::copy(projection, projection + 16, history.projection.begin());
    history.frame = frames_;
    history.method = options.ao_method;
    history.radius = options.ao_radius;
    history.phase = phase;
    history.valid = true;
  }
}
} // namespace slrr
