#pragma once

// Internal to the libbgfx renderer. The public surface stays
// slrr/render_backend.hpp. Method bodies live in the sibling cpp files.

#include "debug_overlay.hpp"
#include <atomic>
#include "osd_text_batch.hpp"
#include "scene_mesh_data.hpp"
#include "ground_clusters.hpp"
#include "prop_visibility.hpp"
#include "slrr/dds_image.hpp"
#include "slrr/debug_stats.hpp"
#include "slrr/gameref.hpp"
#include "slrr/host_game_options.hpp"
#include "slrr/osd_registry.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/particle_cloud.hpp"
#include "slrr/skid_marks.hpp"
#include "slrr/render_backend.hpp"
#include "slrr/scene_instances.hpp"
#include "slrr/scene_light.hpp"
#include "slrr/slrr_font.hpp"
#include "render_debug.hpp"
#include "slrr/scene_sun.hpp"
#include "slrr/weather.hpp"
#include <optional>

#include <bgfx/bgfx.h>

#include <array>
#include <bitset>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include "../platform/desktop_window.hpp"
#endif

namespace slrr {
struct VehicleHudState;

struct MeshVertex {
  float x, y, z;
  float nx, ny, nz;
  float u, v;
  float u2 = 0, v2 = 0, u3 = 0, v3 = 0;
  uint32_t rgba = 0xffffffffu;
};

// Hands a vector to bgfx without copying it: bgfx frees it once the render
// thread has used it (#703, #705).
template <class T>
const bgfx::Memory* owned_bgfx_memory(std::vector<T>&& data) {
  auto* owner = new std::vector<T>(std::move(data));
  return bgfx::makeRef(owner->data(), uint32_t(owner->size() * sizeof(T)),
                       [](void*, void* user) { delete static_cast<std::vector<T>*>(user); }, owner);
}

class LibBgfxBackend final : public IRenderBackend {

  // Map cascades use views 0/2/3/4; vehicle depth uses view 1.
  // The world is view 5 or 6, depending on the FMV backdrop. Previews start at 8. The
  // interface stays on kOsdView, above those rects. Point shadows alternatively
  // use 0/1/2/3/4/64; reserved view 64 is reordered before the world.
  static constexpr uint16_t kShadowResolution = 2048;
  static constexpr uint16_t kStaticShadowView = 0;
  static constexpr uint16_t kVehicleShadowFirst = 1;
  static constexpr uint16_t kWorldView = 5;
  static constexpr uint16_t kFmvLayer = 6;
  static constexpr uint16_t kOsdUnder = 7;
  static constexpr uint16_t kPreview0 = 8;
  // Copies the HDR scene target to the window (#598), after the world and
  // before kOsdUnder, the previews (views up to 63) and kOsdView (#697).
  static constexpr uint16_t kPresentView = 69;
  // Bloom passes (#599): downsamples then upsamples, ordered after every
  // view that draws into the scene target and before kPresentView.
  static constexpr uint16_t kBloomFirst = 160;
  static constexpr uint16_t kBloomLevels = 7;
  static constexpr uint16_t kBloomViews = 2 * kBloomLevels - 1;
  // Auto exposure (#605): 64x64 log luminance, halved down to 1x1, then the
  // adaptation pass; ordered after the bloom views, before kPresentView.
  static constexpr uint16_t kExposureFirst = kBloomFirst + kBloomViews;
  static constexpr uint16_t kExposureLevels = 7;  // 64 .. 1
  static constexpr uint16_t kExposureViews = kExposureLevels + 1;
  static constexpr uint16_t kOsdView = 70;
  // Opaque part of the world on worker encoders (#359): consecutive views
  // drawn just before kWorldView into the same target, in submission order.
  static constexpr uint16_t kWorldOpaqueView = 151;
  static constexpr uint16_t kWorldOpaqueViews = 4;
  // Colour views that draw cutout foliage with alpha to coverage under MSAA:
  // the world and previews (below 72) and the worker opaque world views.
  // Shadow, AO and reflection views discard instead.
  static constexpr bool foliage_coverage_view(uint16_t view) {
    return view < 72 || (view >= kWorldOpaqueView && view < kWorldOpaqueView + kWorldOpaqueViews);
  }
  // Reflection faces collect within this many metres of their origin.
  static constexpr float kReflectionFar = 300.f;
  // Past this range a walker covers about one texel of the far sun cascade.
  static constexpr float kSkinnedShadowRange = 100.f;

 public:
  const char* name() const override { return "bgfx"; }
  ~LibBgfxBackend() override;

  bool open(int32_t width, int32_t height, const char* title) override;


  void close() override;


  bool ready() const override { return ready_; }

  void pump(int32_t /*ms*/) override;


  bool quit_requested() const override { return quit_; }
  void request_quit() override { quit_ = true; }
  std::shared_ptr<const Screenshot> request_screenshot(const std::string& path) override;

  void flush() override;


  int32_t width() const override { return width_; }
  int32_t height() const override { return height_; }

  void set_scx_smoke(const std::string& path);


  void set_garage_viewport(bool enabled, int32_t osd_buttons);


  // The game thread's requests; the collection applies them (#676), so the
  // submission reads garage_ and osd_overlay_ while the game runs on.
  void set_osd_overlay(bool enabled) { osd_overlay_request_ = enabled; }
  bool osd_draw_enabled() const { return garage_request_ || osd_overlay_request_; }

  void* native_hwnd() const {
#ifdef _WIN32
    return hwnd_;
#else
    return desktop_.native();
#endif
  }

  void set_scx_mesh(int32_t version, int32_t groups, int32_t vertices,
                    int32_t triangles, const float bbox_min[3],
                    const float bbox_max[3]);


  void set_scx_geometry(ScxGeometry geo);


  void clear_scene();
  void set_debug_context(Jvm& jvm, const SectionMachine& sections) {
    debug_overlay_.set_context(jvm, sections);
  }
  void set_debug_startup(bool vsync, bool overlay) {
    debug_overlay_.render_options().vsync = vsync;
    debug_overlay_.set_visible(overlay);
  }


  void add_scx_geometry(ScxGeometry geo);


 private:
  friend struct SceneMeshCacheRegression;
  friend struct ShaderRegression;
  friend struct SceneShadowRegression;
  DebugOverlay debug_overlay_;
  bool debug_was_visible_ = false;
  struct GroundDraws {
    GroundClusters colour, depth;
  };
  struct ScenePart {
    std::unique_ptr<GroundDraws> ground;
    SceneMeshData geo;
    std::vector<ScxGroup> shadow_groups;
    bool shadow_cutout = false;
    bool merge_groups = false;
    bool retained = false;  // Marked and cleared within one residency sweep.
    std::shared_ptr<const ScxGeometry> source;
    bgfx::VertexBufferHandle vbh = BGFX_INVALID_HANDLE;
    bgfx::VertexBufferHandle skin_vbh = BGFX_INVALID_HANDLE;
    float skin_extent = -1.f; // half-width of the rest cube, or -1 for a full depth restore
    bgfx::IndexBufferHandle ibh = BGFX_INVALID_HANDLE;
    // Depth-pass order (#613): shadow_groups index this buffer when it is
    // valid (opaque sections in one run, cutouts by texture), else ibh.
    bgfx::IndexBufferHandle depth_ibh = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle shadow_ibh() const { return bgfx::isValid(depth_ibh) ? depth_ibh : ibh; }
    std::vector<bgfx::TextureHandle> tex;
    std::vector<std::string> shared_texture_paths;
    uint32_t revision = 0;
  };
  struct SharedMapTexture {
    bgfx::TextureHandle handle;
    size_t users;
  };
  std::unordered_map<std::string, SharedMapTexture> map_textures_;
  // `placed`: the camera has a drawn transform (#676: found at collection,
  // draw_previews skips the slot otherwise).
  struct Preview { GameRefState camera; GameRefState viewport; std::vector<SceneInstance> instances; bool placed = false; };
  // The full-screen camera's viewport as the previews were collected (#676):
  // an inset main view sorts with the slot views by priority.
  bool preview_main_inset_ = false;
  int32_t preview_main_pri_ = 0;
  std::vector<SceneInstance> instances_;
  std::vector<SceneBatch> prop_batches_;
  std::vector<SceneBatch> night_batches_;  // night overlays per mesh (#264)
  std::vector<Preview> previews_;
  std::unordered_map<const ScxGeometry*,ScenePart> instance_meshes_;
  std::unordered_map<void*, const ScxGeometry*> deformed_meshes_;
  // What sync_instances marked used last time (#262). When the list, the
  // revisions and the number of resident meshes are unchanged, nothing would
  // be uploaded or released, so marking and the sweep are skipped.
  struct ResidencyUse {
    const ScxGeometry* key = nullptr;
    const void* deformed_owner = nullptr;
    uint32_t revision = 0;
    bool shadow_only = false;
    bool operator==(const ResidencyUse&) const = default;
  };
  std::vector<ResidencyUse> residency_uses_, residency_scratch_;
  std::vector<size_t> residency_changed_;  // visible entries at a new revision
  size_t residency_count_ = SIZE_MAX;  // instance_meshes_.size() after the sweep
  uint64_t residency_skips_ = 0;       // for tests
  uint64_t residency_patches_ = 0;
  bool residency_cache_ = true;        // tests: false rebuilds every frame

  // `deformed`: the source is the owner's crash-deformed mesh
  // (SceneInstance::deformed).
  ScenePart& cache_scene_mesh(const std::shared_ptr<const ScxGeometry>& source,
                              void* owner, bool map_prop, bool deformed = false);
  void sync_instances(const float* view, const float* projection);
  // The GPU half of sync_instances (#676): meshes made resident, skins
  // uploaded and unused meshes freed, from what the collection kept.
  void update_residency();
  // Under a loading screen (#744): the models of the maps spawned and not
  // shown yet (warm_props_, listed by the game thread), made resident
  // without a sweep. update_residency keeps them too.
  void warm_residency();
  std::vector<std::shared_ptr<const ScxGeometry>> resident_props_;
  std::vector<std::shared_ptr<const ScxGeometry>> warm_props_;
  std::vector<std::shared_ptr<const ScxGeometry>> warm_actors_;
  std::vector<std::string> warm_preview_files_;
  std::vector<uint32_t> warm_maps_;  // their maps, sorted: the prop arrays' key
  std::vector<uint32_t> world_maps_scratch_;
  uint32_t warm_frames_ = 0;  // frames shown since warm_props_ filled
  // New meshes' textures decoded and CPU halves built on the job pool, for
  // cache_scene_mesh (prefetched_textures_, prepared_parts_).
  void prepare_new_meshes(const std::vector<std::pair<const ScxGeometry*, bool>>& fresh,
                          const std::vector<std::pair<const ScxGeometry*, bool>>& to_prepare);
  struct ResidencyStats {
    dbg::Stat& textures;
    dbg::Stat& prepare;
    dbg::Stat& create;
    dbg::Stat& release;
    dbg::Stat& new_meshes;
    dbg::Stat& warmed;
  };
  static const ResidencyStats& residency_stats();
  static SceneFrustum view_frustum(const float* view, const float* projection);
  void apply_video_mode(const VideoMode& mode);
  void update_static_shadow(const float* eye, const VideoOptions& video);
  void update_static_shadow_inner(const float* eye, const VideoOptions& video);

  // Diffuse * baked lightmap, the way the exe draws a map. No lightmap
  // (OSD, FMV, a mesh without the slot) keeps the existing shading.
  uint32_t world_sampler() const {
    return frame_graphics().anisotropic_filtering && frame_debug().anisotropic
        ? BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC : BGFX_SAMPLER_NONE;
  }
  void publish_debug_stats();
  // Per-view light uniforms (#246). bgfx applies the uniforms set before a
  // submit to that draw only, into a cache that persists across draws, in
  // render order. In a Sequential view render order is submit order, so the
  // view-invariant light arrays (fixtures, lamps, lamp/car shadow tiles, sun
  // cascades, point faces) are set on the first lit draw of each view and
  // frame and skipped after. Unknown or sorted views keep uploading per draw.
  std::bitset<256> sequential_views_;
  uint64_t light_uniform_revision_ = 1;
  bool light_array_cache_ = true;     // tests: false uploads on every draw
  void set_view_sequential(uint16_t view) {
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
    sequential_views_.set(view);
  }
  // Per-view uniform values (#262), the same rule for the single-value sun,
  // fog, sky, shadow, interior sun, point/local light, car depth, AO and
  // count uniforms. Inside a BindingScope of a Sequential view a value equal
  // to the one already set in that view this frame is skipped. A set outside
  // such a scope forgets that handle; a scope that ends with values set after
  // its last submit, or a submit bgfx drops (no indices), forgets them all,
  // because those values reach whichever submit comes next, or none.
  struct UniformSlot {
    uint32_t generation = 0;
    std::array<float, 16> value{};
  };
  // Texture stages kept across submits (#262). In the same scope, submits use
  // BGFX_DISCARD_ALL without BGFX_DISCARD_BINDINGS, so a stage keeps its
  // texture and only stages that change are set again. A draw that leaves a
  // kept stage unset is submitted with a full discard, as before, so no draw
  // samples a texture it did not ask for. The scope ends with
  // discard(BGFX_DISCARD_BINDINGS): later code starts with no bindings.
  struct TextureSlot {
    bool valid = false;
    uint16_t sampler = 0, texture = 0;
    uint32_t flags = 0;
  };
  static constexpr size_t kTextureStages = 16;
  // Ground POLY vertex colours are baked light (#275): grey, mostly 0 or 1,
  // darker on slopes away from the original's sun. Outdoors without dynamic
  // lighting they are the scene's light (fs_mesh multiplies them in). Under
  // the dynamic sun they would light the terrain twice and leave the baked
  // dark areas black whatever the sun does, so the sun and its shadows
  // replace them.
  bool baked_vertex_light(bool ground_polygons) const {
    return ground_polygons && outdoor_lighting_ && !frame_graphics().dynamic_lighting;
  }
  // Below this night factor street lamps do not light (#271), and below the
  // second they cast no shadow tile.
  static constexpr float kLampNightMin = .01f;
  static constexpr float kLampShadowNightMin = .3f;
  static constexpr size_t kPropInstanceChunk = 1024;  // was 128 before #262
  // Everything the binding caches (#246, #262) know about the encoder they
  // feed (#270). The host thread uses main_bind_ with encoder 0; a worker
  // that submits a view on its own encoder binds its own state, so the
  // caches always describe the encoder that receives the values.
  struct BindState {
    uint16_t binding_view = UINT16_MAX;  // view of the draw being bound
    uint16_t light_arrays_view = UINT16_MAX;
    int32_t light_arrays_frame = -1;
    uint64_t light_arrays_revision = 0;
    uint64_t light_array_uploads = 0;  // for tests and the debug menu
    std::vector<UniformSlot> uniform_values;
    uint32_t uniform_generation = 1;
    uint16_t uniform_view = UINT16_MAX;
    int32_t uniform_frame = -1;
    bool uniform_pending = false;   // cached values set since the last submit
    bool uniform_scope = false;     // inside a Sequential BindingScope
    uint64_t uniform_sets = 0, uniform_skips = 0;  // for tests
    std::array<TextureSlot, kTextureStages> texture_bindings{};
    uint32_t texture_set_mask = 0;  // stages the current draw set
    bool texture_run = false;
    uint64_t texture_sets = 0, texture_skips = 0;  // for tests
  };
  BindState main_bind_;
  static thread_local BindState* t_bind_;
  static thread_local bgfx::Encoder* t_encoder_;
  BindState& bind() { return t_bind_ ? *t_bind_ : main_bind_; }
  const BindState& bind() const { return t_bind_ ? *t_bind_ : main_bind_; }
  // The encoder of the current thread: a worker's own (bgfx::begin(true)),
  // else encoder 0, which bgfx::begin() returns on the API thread (#270).
  // Encoder 0 is a fixed member of the bgfx context: cached once instead of
  // calling bgfx::begin() for every draw call.
  static bgfx::Encoder* host_encoder_;
  static bgfx::Encoder* enc() {
    if (t_encoder_) return t_encoder_;
    if (!host_encoder_) host_encoder_ = bgfx::begin();
    return host_encoder_;
  }
  bool light_arrays_current() const {
    const auto& state = bind();
    return light_array_cache_ && state.binding_view < sequential_views_.size() &&
           sequential_views_.test(state.binding_view) &&
           state.light_arrays_view == state.binding_view &&
           state.light_arrays_frame == frames_ &&
           state.light_arrays_revision == light_uniform_revision_;
  }
  bool uniform_cache_ = true;      // tests: false sets every value
  void set_uniform(bgfx::UniformHandle handle, const float* value, uint16_t floats = 4);
  // A pass with no casters submits nothing. Bind aperture state with
  // each actual depth draw, on its own encoder, never at pass boundaries.
  void set_shadow_caster_params(const float* params, const float* apertures = nullptr) {
    constexpr float none[4]{};
    set_uniform(u_static_shadow_params_, params);
    set_uniform(u_aperture_params_, apertures ? apertures : none);
  }
  void forget_uniforms() {
    ++bind().uniform_generation;
    bind().light_arrays_view = UINT16_MAX;
  }
  bool texture_cache_ = true;      // tests: false sets every stage
  void set_texture(uint8_t stage, bgfx::UniformHandle sampler, bgfx::TextureHandle texture,
                   uint32_t flags = UINT32_MAX);
  void forget_textures() {
    for (auto& slot : bind().texture_bindings) slot.valid = false;
  }
  // Draws submitted per view this frame (#264), for the debug snapshot.
  // Every bgfx::submit of the renderer goes through submit_counted.
  std::array<uint32_t, 256> view_draws_{};
  // Draws per kind of object and per pass (#613), to see where the ~2,600
  // draws of a day frame come from. The kind is per thread: the drawing
  // loops set it from the instance (or Batched) before they submit.
 public:
  enum class DrawKind : uint8_t { Batched, Prop, Ped, Car, Other, Count };
  enum class DrawPass : uint8_t { World, SunCascades, Ao, Reflections, LampTiles, Other, Count };
  static constexpr size_t kDrawKinds = size_t(DrawKind::Count);
  static constexpr size_t kDrawPasses = size_t(DrawPass::Count);
  static const char* draw_kind_name(size_t kind);
  static const char* draw_pass_name(size_t pass);
  // Last frame's counts, kind-major.
  std::array<uint32_t, kDrawKinds * kDrawPasses> draw_kind_counts() const { return kind_draws_last_; }
 private:
  static inline thread_local DrawKind t_draw_kind = DrawKind::Other;
  static void set_draw_kind(DrawKind kind) { t_draw_kind = kind; }
  // A map placement drawn on its own (no SceneInstance) counts as a prop.
  static void set_draw_kind(const SceneInstance* instance) {
    t_draw_kind = !instance ? DrawKind::Prop
        : instance->gpu_skin ? DrawKind::Ped
        : instance->vehicle_material || instance->occupant ? DrawKind::Car
        : instance->ground_prop ? DrawKind::Prop : DrawKind::Other;
  }
  static DrawPass draw_pass_of(uint16_t view) {
    if (view == kWorldView || (view >= kWorldOpaqueView && view < kWorldOpaqueView + kWorldOpaqueViews))
      return DrawPass::World;
    if (sun_depth_view(view)) return DrawPass::SunCascades;
    if (view >= 140 && view <= 144) return DrawPass::Ao;
    if (view >= 72 && view < 128) return DrawPass::Reflections;
    if ((view >= 128 && view <= 136) || (view >= 145 && view <= 150)) return DrawPass::LampTiles;
    return DrawPass::Other;
  }
  std::array<std::atomic<uint32_t>, kDrawKinds * kDrawPasses> kind_draws_{};
  std::array<uint32_t, kDrawKinds * kDrawPasses> kind_draws_last_{};
  void count_draw(uint16_t view) {
    if (view < view_draws_.size()) ++view_draws_[view];
    // Views outside the scene passes (OSD, previews, FMV) count as Other
    // whatever kind the thread last drew.
    const DrawPass pass = draw_pass_of(view);
    const DrawKind kind = pass == DrawPass::Other ? DrawKind::Other : t_draw_kind;
    kind_draws_[size_t(kind) * kDrawPasses + size_t(pass)].fetch_add(1, std::memory_order_relaxed);
  }
  void submit_counted(uint16_t view, bgfx::ProgramHandle program,
                      uint8_t flags = BGFX_DISCARD_ALL) {
    count_draw(view);
    enc()->submit(view, program, 0, flags);
  }
  // Worker encoders (#270). During a frame whose passes may run on workers,
  // the AO depth prepass, the car lamp tiles and each reflection face queue
  // one job per view instead of submitting; run_worker_submits runs them on
  // the job pool, each on its own encoder (bgfx::begin(true)) with its own
  // BindState, while the host thread submits the world on encoder 0. Outside
  // such a frame (tests, menus) queue_or_run submits at once, as before.
  bool parallel_submission_ = true;    // tests: false keeps one thread
  bool defer_submits_ = false;         // queue the worker passes
  bool parallel_window_ = false;       // workers running: no shared cache writes
  std::vector<std::function<void()>> worker_jobs_;
  std::vector<std::unique_ptr<BindState>> worker_binds_;
  uint64_t worker_submit_runs_ = 0;    // frames whose passes ran on workers, for tests
  void queue_or_run(std::function<void()> job) {
    if (defer_submits_) worker_jobs_.push_back(std::move(job));
    else job();
  }
  bool parallel_submission_ready() const;
  void run_worker_submits(const std::function<void()>& host_work);
  // Texture lookups by path (replacements, paint) create textures on a miss.
  // During the parallel window they read a snapshot taken on the host thread.
  std::unordered_map<std::string, bgfx::TextureHandle> resolved_textures_;
  bgfx::TextureHandle resolve_texture(const std::string& path);
  void snapshot_textures(const std::vector<SceneInstance>& list);
  // Every submit inside a BindingScope goes through here.
  void submit_bound(uint16_t view, bgfx::ProgramHandle program, uint32_t index_count);
  // The view of the draw being bound (#246, #262): draw_instance and
  // draw_prop_batches open one around their submits.
  struct BindingScope {
    LibBgfxBackend& backend;
    BindingScope(LibBgfxBackend& b, uint16_t view);
    ~BindingScope();
    BindingScope(const BindingScope&) = delete;
    BindingScope& operator=(const BindingScope&) = delete;
  };
  void bind_scene_shadow(bool receive, uint8_t stage, bool interior_flare = false);
  void bind_fixture_lights(bool enabled, bool upload_arrays);
  // Per-frame light data texture (#254), see shaders/scene_shadow.sh.
  static constexpr uint16_t kLightDataWidth = 256, kLightDataRows = 7;
  static constexpr size_t kVehicleFootprints = 64;
  bgfx::TextureHandle light_data_tex_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_light_data_ = BGFX_INVALID_HANDLE;
  std::vector<float> light_data_;      // last uploaded contents
  std::array<float, 3> lamp_grid_{};   // XZ lower corner, cells per metre
  uint64_t light_data_updates_ = 0;    // texture updates, for tests
  void upload_light_data();
  bool bind_pane(uint16_t view, const ScenePart& part, const ScxGroup* group, float lod_cut = 0);
  void bind_baked_light(const ScxGroup* group, bgfx::TextureHandle mix = BGFX_INVALID_HANDLE,
                        bool receive_static_shadow = false, const SceneSun* sun = nullptr,
                        const float* sky = nullptr, bgfx::TextureHandle emission_mask = BGFX_INVALID_HANDLE,
                        const float* flare_eye = nullptr, bool ground = false, float pavement = 0.f);


  // Car draw reduction: the same car part (mesh, paint texture, texture
  // replacements and light) on several cars of this frame's instances_ is
  // drawn by one instanced submit per section in the colour, car depth, AO
  // prepass and car tile passes. Built on the host after the collection
  // (build_car_batches); passes only read it. A batch's leader is its first
  // member in instances_ order: the loops draw the batch there and skip the
  // other members.
  struct CarBatch {
    uint32_t leader = 0;
    std::vector<uint32_t> members;  // indices into instances_
    std::vector<uint32_t> visible;  // the members inside the camera frustum
  };
  std::vector<CarBatch> car_batches_;  // capacity kept across frames
  size_t car_batch_count_ = 0;
  std::vector<uint32_t> car_batch_of_;  // per instance: batch index + 1, 0 drawn alone
  uint32_t car_batched_parts_ = 0, car_culled_parts_ = 0;
  // Per instance: 0 for a car part outside the main camera's frustum (colour
  // pass, AO prepass). Empty: nothing culled.
  std::vector<uint8_t> car_visible_;
  bool car_culled(size_t index) const {
    return car_visible_.size() == instances_.size() && index < car_visible_.size() &&
           !car_visible_[index];
  }
  void build_car_batches(const SceneFrustum* camera);
  // The batch drawing instances_[index], or null when it is drawn alone.
  const CarBatch* car_batch_at(size_t index) const {
    return car_batch_of_.size() == instances_.size() && index < car_batch_of_.size() &&
           car_batch_of_[index]
        ? &car_batches_[car_batch_of_[index] - 1] : nullptr;
  }
  const CarBatch* car_batch_of(const SceneInstance& instance) const {
    return instances_.empty() || &instance < instances_.data() ||
                   &instance >= instances_.data() + instances_.size()
               ? nullptr : car_batch_at(size_t(&instance - instances_.data()));
  }
  // Transient instance data for `count` car parts: model matrix (times
  // `post` when set) and vec4 extra. `paint` fills extra with the paint tint
  // (rgb, -1 for none) and the hidden share of a fading car (w), for
  // vs_vehicle_inst; otherwise extra is (1, 1, 1, 1) for vs_mesh_inst.
  bool car_instance_data(bgfx::InstanceDataBuffer& idb, const SceneInstance* const* parts,
                         size_t count, const float* post, bool paint);
  // Four complete poses fit in 12 KiB, leaving room for view uniforms
  // in a 16 KiB block. Keep in sync with vs_skin_body.sh.
  static constexpr uint16_t kSkinBatchSize = 4;
  struct SkinBatch {
    std::array<const SceneInstance*, kSkinBatchSize> members{};
    uint16_t count = 0;
  };
  struct SkinDraw {
    bgfx::InstanceDataBuffer data;
    std::array<float, kSkinBatchSize * 48 * 16> palettes;
  };
  void collect_skin(std::vector<SkinBatch>& batches, const SceneInstance& skin);
  bool prepare_skin_draw(SkinDraw& draw, const SkinBatch& batch, const float* origin);
  void bind_skin(const SceneInstance& skin, const float* matrix, const SkinDraw* draw);
  template<class Submit>
  void draw_skin_batches(const std::vector<SkinBatch>& batches, const float* origin, Submit submit) {
    SkinDraw draw;
    for (const auto& batch : batches) {
      if (batch.count > 1 && prepare_skin_draw(draw, batch, origin))
        submit(*batch.members[0], &draw);
      else
        for (uint16_t i = 0; i < batch.count; ++i) submit(*batch.members[i], nullptr);
    }
  }
  void draw_instance(uint16_t view_id,const SceneInstance& instance,const float* matrix,bool preview,int pass,
                     const CarBatch* batch = nullptr, const SceneFrustum* reflection = nullptr,
                     const SkinDraw* skin_draw = nullptr);
  std::optional<SceneFrustum> ground_camera_;  // only during submit_world
  bool ground_culling_ = true;  // full-range reference in GPU regression
  // `shadow_local` < 0 reads static_shadow_local_; 0 / 1 override it, so a
  // worker pass never toggles a member the host thread reads (#270).
  // skip_cell_opaque (#613): in a depth pass that drew the static depth
  // cells, draw only the alpha-cutout sections of the meshes they hold.
  void draw_prop_batches(uint16_t view_id, const std::vector<SceneBatch>& batches,
                         bool shadow, bool conservative = false, bool reversed_depth = false,
                         int shadow_local = -1, bool skip_cell_opaque = false);
  // Static depth cells (#613, #746): merge opaque sections of fixed map
  // meshes into world-space position buffers. The cascades and AO prepass
  // share them until a shell transform or the map layout changes.
  struct DepthCell {
    bgfx::VertexBufferHandle vbh = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle ibh = BGFX_INVALID_HANDLE;
    uint32_t index_count = 0;
    float lower[3] = {}, upper[3] = {};
  };
  std::vector<DepthCell> depth_cells_;
  std::unordered_set<const ScxGeometry*> depth_cell_meshes_;
  std::vector<ScenePropShell> depth_cell_shells_;
  void* depth_cells_world_ = nullptr;
  struct DepthCellStorage {
    size_t bytes = 0, cells16 = 0, indices16 = 0, indices32 = 0;
  } depth_cell_storage_;
  bgfx::ProgramHandle depth_program_ = BGFX_INVALID_HANDLE;
  bgfx::VertexLayout depth_layout_;
  // Each submission transforms and uploads a whole-cell slice. The build
  // owns its immutable geometry and transforms until the last slice.
  struct PendingDepthCell {
    std::vector<float> positions;
    // Each worker fills exactly one index vector for the whole merged cell.
    std::vector<uint16_t> indices16;
    std::vector<uint32_t> indices32;
    float lower[3] = {1e30f, 1e30f, 1e30f}, upper[3] = {-1e30f, -1e30f, -1e30f};
  };
  struct DepthBuild;
  std::shared_ptr<DepthBuild> depth_build_;
  void ensure_depth_cells();
  void create_depth_cells();
  void destroy_depth_cells();
  bool depth_cells_ready() const {
    return !depth_cells_.empty() && !depth_build_ && bgfx::isValid(depth_program_) &&
           frame_debug().depth_cells;
  }
  // `offset` is subtracted from the world positions (the shadow origin), or
  // null; `frustum` is in world space.
  void draw_depth_cells(uint16_t view_id, const SceneFrustum& frustum, const float* offset,
                        uint64_t state);
  // Map props from texture arrays (#619, bgfx_prop_arrays.cpp). The batched
  // props' textures are layers of arrays grouped by format and size, their
  // meshes one shared vertex/index buffer whose vertices carry a row of the
  // material table. Each (array pair, state) key draws every visible mesh
  // with one indirect submit; a compute pass (kPropComputeView) writes the
  // frame's arguments. Sections exceeding array limits stay on the
  // per-mesh path. Missing maps use the same white as ordinary draws.
  struct PropArrayKey {
    uint16_t base = 0, mix = 0xffff;  // indices into textures, 0xffff selects white
    uint8_t state = 0;                // kPropTwoSided | kPropFoliage
    bool operator==(const PropArrayKey&) const = default;
  };
  static constexpr uint8_t kPropTwoSided = 1, kPropFoliage = 2;
  struct PropArrayRun {
    uint16_t key = 0;
    uint32_t first_index = 0, index_count = 0;
    bool base_only = true;  // all sections use UV0 and no secondary colour
  };
  struct PropArrayMesh {
    std::vector<PropArrayRun> runs;  // one per key, contiguous in prop_array_ibh_
    std::vector<uint8_t> legacy;     // per part.geo group: still drawn per mesh
    bool any_legacy = false;
    prop_visibility::Box bounds;
    std::vector<prop_visibility::Face> faces;
    size_t triangles = 0;
  };
  struct PropMaterialSource {
    float alpha_test = 0.f, vertex_mix = 0.f, two_sided = 0.f, material_mix = 0.f;
    bool foliage = false;
    float base_channel = 0.f, mix_channel = 0.f;
    float base_uv[4] = {1.f, 1.f, 0.f, 0.f}, mix_uv[4] = {1.f, 1.f, 0.f, 0.f};
    float tint[3] = {1.f, 1.f, 1.f};
    float base_layer = 0.f, mix_layer = 0.f;
  };
  static constexpr uint16_t kPropComputeView = 190;
  struct PropArrayDraw {
    uint16_t key = 0;
    uint32_t first = 0, count = 0;
    bool base_only = false;
  };
  // One stream per simultaneously submitted view. A probe face must
  // not overwrite the commands of the world or of another face.
  struct PropStream {
    bgfx::DynamicVertexBufferHandle instances = BGFX_INVALID_HANDLE;
    bgfx::DynamicIndexBufferHandle commands = BGFX_INVALID_HANDLE;
    bgfx::IndirectBufferHandle indirect = BGFX_INVALID_HANDLE;
    std::vector<PropArrayDraw> draws;
    SceneSun light{};
    uint32_t instance_count = 0, command_count = 0;
    int64_t frame = -1;
    bool ensure(const bgfx::VertexLayout& layout, uint32_t capacity);
    void release();
  };
  // Only the selected world and one incoming world can own arrays.
  // The submission thread releases the handles before discarding a set.
  struct PropArraySet {
    std::vector<bgfx::TextureHandle> textures;
    std::vector<PropArrayKey> keys;
    std::vector<PropMaterialSource> materials;
    std::unordered_map<const ScxGeometry*, PropArrayMesh> meshes;
    bgfx::TextureHandle material_tex = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle probe_material_tex = BGFX_INVALID_HANDLE;
    bgfx::VertexBufferHandle vbh = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle ibh = BGFX_INVALID_HANDLE;
    PropStream main;
    std::array<PropStream, 6> faces;
    uint32_t capacity = 0;
    std::vector<uint32_t> maps;  // the maps they were built for, sorted
    bool msaa = false;
    size_t bytes = 0;
    void release();
  };
  PropArraySet props_, incoming_props_;
  bgfx::TextureHandle prop_white_array_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle prop_array_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle prop_base_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle prop_indirect_program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_prop_materials_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_prop_command_count_ = BGFX_INVALID_HANDLE;
  bgfx::VertexLayout prop_array_layout_, prop_instance_layout_;
  static std::vector<MeshVertex> build_mesh_vertices(const ScxGeometry& source);
  void create_prop_array_programs(bgfx::RendererType::Enum renderer);
  // For these maps (render ids, sorted); empty releases them.
  void ensure_prop_arrays(const std::vector<uint32_t>& maps);
  void destroy_prop_arrays();
  void sync_prop_arrays(const std::vector<uint32_t>* visible, const std::vector<uint32_t>& warm);
  void build_prop_arrays(PropArraySet& set, const std::vector<uint32_t>& maps);
  void upload_prop_materials(const PropArraySet& set, bool probe = false);
  void prepare_prop_arrays(const float* view = nullptr, const float* proj = nullptr,
                           unsigned width = 0, unsigned height = 0);
  void prepare_prop_stream(PropStream& stream, const std::vector<SceneBatch>& batches,
                           const float* view = nullptr, const float* proj = nullptr,
                           unsigned width = 0, unsigned height = 0);
  bool prop_arrays_this_frame() const { return props_.main.frame == int64_t(frames_); }
  void draw_prop_arrays(uint16_t view_id, const PropStream& stream);
  // submit_bound for an indirect draw: the same texture-stage bookkeeping.
  void submit_bound_indirect(uint16_t view, bgfx::ProgramHandle program, bgfx::IndirectBufferHandle indirect,
                             uint32_t first, uint32_t count);
  // Whether a batch of this mesh under `light` is drawn by draw_prop_arrays
  // this frame, and which of its sections (part.geo groups) are not.
  const PropArrayMesh* prop_array_mesh(const ScxGeometry* geometry, const SceneSun& light,
                                      const PropStream& stream) const;
  // Map props that draw_prop_batches cannot take, instanced per mesh in the
  // world view (#264): night overlays (`emissive`, from night_batches_) and
  // props with a blended section (grouped from instances_). Same material
  // rules as draw_instance for a map placement; `pass` as in draw_instance.
  struct PropPlacement {
    const float* matrix;
    uint32_t color;
    float lod_cut = 0;
  };
  void draw_props_instanced(uint16_t view_id, const ScenePart& part, const SceneSun& lighting,
                            bool emissive, int pass, const PropPlacement* placements,
                            size_t count);
  // A placement draw_dynamic_world draws through draw_props_instanced.
  static bool blended_prop_instance(const SceneInstance& instance);
  struct BlendedPropGroup {
    const ScxGeometry* geometry = nullptr;
    const SceneSun* lighting = nullptr;
    std::vector<PropPlacement> placements;
  };
  std::vector<BlendedPropGroup> blended_groups_;  // rebuilt per world draw, capacity kept
  size_t blended_group_count_ = 0;
  std::vector<PropPlacement> placement_scratch_;
  void refresh_distance_fog(const float render_eye[3]);

  void draw_sky(uint16_t view_id, const float* eye);
  // The world in one Sequential view: build_blended_groups, then the opaque
  // part (prop batches, pass 0), then the blended part (pass 1, night
  // overlays). With worker encoders, flush gives the opaque part its own
  // view (kWorldOpaqueView, ordered just before the world view, which it
  // clears) on a worker while the host submits the blended part (#359).
  void draw_dynamic_world(uint16_t view_id, const float* sky_eye = nullptr);
  // Runs the queued worker passes and submits the world (sky when `sky`),
  // split as above when worker encoders are on; host_after runs on the host
  // after the world, inside the same window (#359).
  void submit_world(uint16_t world_view, bgfx::FrameBufferHandle target,
                    const std::array<uint16_t, 4>& rect, uint16_t clear_flags,
                    uint32_t clear_color, const float* view, const float* proj, bool sky,
                    const std::function<void()>& host_after = {});
  void build_blended_groups();
  size_t sky_boundary() const;
  void draw_opaque_run(uint16_t view_id, size_t begin, size_t end, bool last,
                       size_t sky_before, const float* eye);
  void draw_world_blended(uint16_t view_id);
  // One pass over instances_[begin, end) (pass 1 adds the night overlays);
  // `groups` also draws the blended prop groups' sections of that pass.
  void draw_world_pass(uint16_t view_id, int pass, size_t begin = 0,
                       size_t end = SIZE_MAX, bool groups = true);
  // Draw order of every view; draw_previews may reorder it for an inset
  // world viewport. Called every frame so kWorldOpaqueView always runs
  // just before the world view.
  void apply_base_view_order();
  void draw_sun_flare(const float* view, const float* projection, uint16_t view_id);
  // Sun visibility for the flare (#612): two occlusion queries on a small
  // quad over the sun, one through the depth test and the clouds, one
  // without; their ratio, smoothed, fades the whole flare.
  float probe_sun_visibility(const float* inverse, float aspect, float x, float y,
                             const float* camera_position, uint16_t view_id);
  bgfx::OcclusionQueryHandle sun_query_ = BGFX_INVALID_HANDLE;
  bgfx::OcclusionQueryHandle sun_ref_query_ = BGFX_INVALID_HANDLE;
  float sun_visibility_ = 1.f;
  void draw_nitro_flares(const float* view, const float* projection, uint16_t view_id);
  void draw_traffic_flares(const float* view, const float* projection, uint16_t view_id);
  void draw_skid_marks(uint16_t view_id);
  // Tyre smoke and ground dust (#454): volumetric impostors, after the marks.
  void draw_particles(const float* view, const float* projection, uint16_t view_id);
  // Exhaust flames (#528), from draw_particles.
  void draw_flame_particles(const float* view, uint16_t view_id,
                            const std::vector<uint32_t>& flames);
  // Exhaust backfire jets (#528, part_flame_jets), from draw_particles.
  void draw_flame_jets(const float* view, uint16_t view_id);

  void draw_previews();


  void expand_scene_bbox(const float mn[3], const float mx[3]);


  void destroy_part(ScenePart& p);

  void build_camera(float* view, float* proj);


  void upload_part(ScenePart& part);
  // upload_part's CPU half (#705). update_residency builds it on the job pool
  // for a frame's new meshes; upload_part then only creates the buffers.
  struct PreparedPart {
    std::unique_ptr<GroundDraws> ground;
    bool merge_groups = false;
    SceneMeshData geo;
    std::vector<ScxGroup> shadow_groups, depth_groups;
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices, depth_indices;
  };
  static PreparedPart prepare_part(const ScxGeometry& source, bool merge_groups);
  std::unordered_map<const ScxGeometry*, PreparedPart> prepared_parts_;
  void upload_skin(ScenePart& part);
  static bool is_logo_texture_slot(const ScxGeometry& geo, uint16_t tex_i);


  static bool is_logo_group(const ScxGroup& g, const ScxGeometry& geo);


  // Horizontal mirror (u → 1-u) for banner/logo groups only.
  static void flip_logo_uv_horizontal(ScxGeometry& geo);


  void draw_scene(uint16_t view_id);


  void load_part_textures(ScenePart& part, bool share_map_textures = false);
  // A mesh's texture files, one per slot ("" for a slot without a file).
  static std::vector<std::string> part_texture_paths(const ScxGeometry& geo);
  static bool paint_stub(const std::string& path, const DdsImage& image);
  static bgfx::TextureFormat::Enum texture_format(const std::string& path, const DdsImage& image);
  // Decodes, on the job pool, the files that load_part_textures will read for
  // these new meshes (geometry, shares map textures). It then takes each
  // image from here instead of reading the file on the host thread.
  void prefetch_part_textures(const std::vector<std::pair<const ScxGeometry*, bool>>& meshes);
  struct PrefetchedTexture {
    DdsImage image;
    size_t uses = 0;  // meshes still to load it; the image is freed at zero
  };
  std::unordered_map<std::string, PrefetchedTexture> prefetched_textures_;


#ifdef _WIN32
  static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  HWND hwnd_ = nullptr;
  bool raw_mouse_ = false;
#else
  DesktopWindow desktop_;
  void pump_desktop();
#endif
  enum class PointerEvent { LeftDown, RightDown, LeftUp, RightUp, Move, Cancel, Sync };
  void pointer_event(PointerEvent event, int x, int y, uint32_t timestamp);
  void capture_pointer(bool capture);
  void lock_camera_pointer(bool lock);
  void destroy_window();

  bgfx::TextureHandle tex_for_osd_icon(const std::string& path);
  bgfx::TextureHandle cache_osd_image(const std::string& path, const DdsImage& image);
  void warm_preview_textures();
  // Painter textures (paint_texture.hpp), uploaded again when their pixels
  // change. tex_for_osd_icon routes their "paint:" paths here.
  bgfx::TextureHandle paint_texture_handle(uint32_t id);


  void draw_osd_quad(const OsdWidget& w, float cr = 1.f, float cg = 1.f,
                     float cb = 1.f, float ca = 1.f);


  bgfx::TextureHandle tex_for_font(void* font_key);


  void draw_osd_texts(int32_t only_layer, bool filter_layer, bool behind_ui);


  // One OSD line. y is the glyph top (y+ down). align 1 centers on x.
  void draw_osd_line(void* font_key, const std::string& text, float x, float y,
                     int align, uint32_t argb, const SlrrFontEffects* effects = nullptr);


  // Osd.animate builds this after idleFor(1). The host never runs that
  // loop except for the credits scroller, so the plate is drawn here.
  // Row titles live in tip too; they are already painted beside the slider.
  void draw_tooltip();


  void draw_fmv(uint16_t view_id);


  void draw_osd();
  void draw_vehicle_hud(const VehicleHudState& hud);
  std::string gps_hud_path_;  // the collection's cache of the GPS picture
  std::unordered_map<std::string, ScxGeometry> hud_preview_meshes_;


  bool shown_ = false;
  // A submitted frame asked to show the hidden window; the next collection
  // shows it on the game thread, which owns the window (#676).
  bool reveal_ready_ = false;
  int mouse_x_ = 0;
  int mouse_y_ = 0;
  int32_t tip_hover_ = -2;
  float tip_since_ = 0.f;
  bool tip_font_tried_ = false;
  // The tooltip asks, the collection loads slii11 (#676).
  std::atomic<bool> tip_font_wanted_{false};
  int lmb_x_ = 0;
  int lmb_y_ = 0;
  bool have_mouse_ = false;
  bool camera_cursor_clipped_ = false;
  bool lmb_down_ = false;
  // HostInput::pointer_epoch when the left/right button went down.
  uint32_t lmb_epoch_ = 0;
  uint32_t rmb_epoch_ = 0;
  int32_t slider_drag_index_ = -1;
  Object* inventory_drag_source_ = nullptr;
  bool inventory_dragging_ = false;
  char inventory_drag_cursor_ = 'J';

  bool ready_ = false;
  bool quit_ = false;
  bool garage_ = false;
  bool osd_overlay_ = false;
  bool garage_request_ = false, osd_overlay_request_ = false;
  // A flush moves these to its frame before posting the submission (#676).
  std::mutex screenshot_mutex_;
  std::vector<std::shared_ptr<Screenshot>> screenshot_requests_;
  // Openingpic stays up after the boot movie. Once the menu or its movie
  // has covered it, a later empty frame must not bring that still back.
  bool opening_retired_ = false;
  bool scx_ok_ = false;
  bool mesh_ok_ = false;
  int32_t osd_buttons_ = 0;
  uint16_t osd_view_ = kOsdUnder;
  int32_t width_ = 0;
  int32_t height_ = 0;
  int32_t frames_ = 0;
  float mesh_min_[3] = {0, 0, 0};
  float mesh_max_[3] = {0, 0, 0};
  std::vector<ScenePart> parts_;
  bgfx::VertexLayout layout_;
  bgfx::VertexLayout text_layout_;
  bgfx::ProgramHandle text_program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_font_params_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_font_outline_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_font_shadow_ = BGFX_INVALID_HANDLE;
  std::vector<OsdTextVertex> text_vertices_;
  std::vector<uint16_t> text_indices_;
  bgfx::ProgramHandle program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle sky_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle inst_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle pane_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle pane_inst_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle inst_shadow_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle prop_shadow_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle skin_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle skin_inst_program_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle skin_inst_depth_program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_skin_bones_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_skin_palettes_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle white_tex_ = BGFX_INVALID_HANDLE;
  // 1x1 far depth. The mesh shader's shadow sampler is a comparison
  // sampler, including the draws that do not receive a shadow.
  bgfx::TextureHandle depth_white_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle fmv_tex_ = BGFX_INVALID_HANDLE;
  int32_t fmv_tex_w_ = 0;
  uint64_t fmv_tex_serial_ = 0;
  int32_t fmv_tex_h_ = 0;
  bgfx::UniformHandle s_tex_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_lightmap_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_mesh_mix_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_lightmap_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_lightmap_uv_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_mesh_base_uv_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_mesh_mix_uv_ = BGFX_INVALID_HANDLE;
  std::unordered_map<std::string, bgfx::TextureHandle> osd_tex_;
  struct PaintTextureGpu {
    bgfx::TextureHandle handle = BGFX_INVALID_HANDLE;
    uint32_t revision = 0, width = 0, height = 0;
    bool mips = false;
  };
  std::unordered_map<uint32_t, PaintTextureGpu> paint_tex_;
  void release_paint_textures(bool all);
  std::unordered_map<std::string, bgfx::TextureHandle> font_tex_;
  bgfx::UniformHandle u_alpha_test_ = BGFX_INVALID_HANDLE;
  // x: emitter gain (#599): lit glass and map emitters exceed 1 in the HDR
  // target so bloom finds them; 1 elsewhere, on the direct path and in the
  // views drawn on the window (#697).
  bgfx::UniformHandle u_emissive_ = BGFX_INVALID_HANDLE;
  float emissive_gain(uint16_t view) const;
  bgfx::UniformHandle u_color_ = BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle vehicle_program_ = BGFX_INVALID_HANDLE;
  // vs_vehicle_inst: identical parts of several cars in one submit.
  bgfx::ProgramHandle vehicle_inst_program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_vehicle_fade_ = BGFX_INVALID_HANDLE;  // fs_vehicle fade-in (#620)
  // Particles and textured skid marks (#454, vs/fs_particle.sc).
  bgfx::ProgramHandle particle_program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_particle_sun_ = BGFX_INVALID_HANDLE, u_particle_sun_color_ = BGFX_INVALID_HANDLE,
      u_particle_ambient_ = BGFX_INVALID_HANDLE, u_particle_cam_ = BGFX_INVALID_HANDLE,
      u_particle_params_ = BGFX_INVALID_HANDLE, u_particle_depth_ = BGFX_INVALID_HANDLE,
      s_particle_depth_ = BGFX_INVALID_HANDLE;
  // Binds the particle program's light, camera and soft-depth uniforms.
  void bind_particle_uniforms(const float* view, uint16_t view_id);
  bgfx::UniformHandle s_mix_=BGFX_INVALID_HANDLE,s_env_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_layers_=BGFX_INVALID_HANDLE,u_channels_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_base_uv_=BGFX_INVALID_HANDLE,u_mix_uv_=BGFX_INVALID_HANDLE,u_env_uv_=BGFX_INVALID_HANDLE,u_diffuse_=BGFX_INVALID_HANDLE,u_spec_=BGFX_INVALID_HANDLE,u_sun_diff_=BGFX_INVALID_HANDLE,u_sun_amb_=BGFX_INVALID_HANDLE,u_sun_spec_=BGFX_INVALID_HANDLE,u_sun_dir_=BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle static_shadow_program_ = BGFX_INVALID_HANDLE;
  bgfx::FrameBufferHandle static_shadow_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle static_shadow_tex_ = BGFX_INVALID_HANDLE;
  // The sun atlas of the previous held direction while the shadows
  // crossfade after a sun step (#371). The two atlases swap on each step.
  bgfx::FrameBufferHandle static_shadow_prev_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle static_shadow_prev_tex_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_static_shadow_prev_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_shadow_cascades_prev_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_shadow_blend_ = BGFX_INVALID_HANDLE;
  std::array<std::array<float,16>,4> shadow_cascade_prev_matrices_{};
  std::array<float,3> shadow_prev_eye_{}; // last eye used to sample the frozen atlas
  float shadow_blend_ = 0.f;          // weight of the previous atlas this frame
  bool shadow_blending_ = false;
  // A three-second crossfade can occupy the previous atlas continuously.
  // Allocate clean scenery depth only for reusable tiles with animated casters.
  bgfx::FrameBufferHandle sun_backdrop_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle sun_backdrop_tex_ = BGFX_INVALID_HANDLE;
  bool sun_backdrop_valid_ = false;
  bool sun_scenery_stable_ = false;
  struct SunSkinRect {
    int x0 = UINT16_MAX, y0 = UINT16_MAX, x1 = 0, y1 = 0;
  };
  std::array<SunSkinRect, 4> sun_skin_rect_{}; // preceding silhouettes, in tile texels
  std::atomic<bool> sun_submission_incomplete_{false};
  double shadow_blend_start_ = 0.;    // seconds on the frame's host clock
  std::array<float,3> atlas_sun_direction_{};
  bool atlas_sun_valid_ = false;
  void destroy_extra_sun_atlases() {
    if (bgfx::isValid(static_shadow_prev_fb_)) bgfx::destroy(static_shadow_prev_fb_);
    static_shadow_prev_fb_ = BGFX_INVALID_HANDLE;
    static_shadow_prev_tex_ = BGFX_INVALID_HANDLE;
    if (bgfx::isValid(sun_backdrop_fb_)) bgfx::destroy(sun_backdrop_fb_);
    sun_backdrop_fb_ = BGFX_INVALID_HANDLE;
    sun_backdrop_tex_ = BGFX_INVALID_HANDLE;
    sun_backdrop_valid_ = false;
    shadow_blending_ = false;
    shadow_blend_ = 0.f;
  }
  bgfx::UniformHandle s_static_shadow_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_static_shadow_mtx_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_static_shadow_params_ = BGFX_INVALID_HANDLE;
  std::array<float, 16> static_shadow_matrix_{};
  bgfx::UniformHandle u_cloud_wind_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_cloud_sky_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_fog_color_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_fog_range_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_fog_eye_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_fog_sun_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_cloud_shadow_ = BGFX_INVALID_HANDLE;  // clouds.sh (#612)
  static constexpr uint16_t kCloudGridView = 191;
  bgfx::ProgramHandle cloud_grid_program_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_cloud_grid_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_cloud_grid_ = BGFX_INVALID_HANDLE;
  bgfx::FrameBufferHandle cloud_grid_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle cloud_grid_tex_ = BGFX_INVALID_HANDLE;  // owned by the framebuffer
  std::array<float, 4> cloud_grid_{};
  bool cloud_grid_ready_ = false;
  static constexpr uint16_t kCloudFieldView = 192;
  bgfx::UniformHandle u_cloud_field_ = BGFX_INVALID_HANDLE;
  bgfx::FrameBufferHandle cloud_field_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle cloud_field_tex_ = BGFX_INVALID_HANDLE;  // owned by the framebuffer
  std::array<float, 4> cloud_field_{};
  bool cloud_field_enabled_ = true;  // tests compare against per-fragment evaluation
  bool cloud_field_ready_ = false;
  std::array<float, 4> cloud_shadow_params(bool enabled) const;
  void update_cloud_grid();
  bgfx::UniformHandle u_cloud_params_ = BGFX_INVALID_HANDLE;  // x cirrus (#612)
  bgfx::UniformHandle u_fog_sun_dir_ = BGFX_INVALID_HANDLE;
  // Weather height fog (#612, fog.sh): base density, falloff (1/m), base
  // height; sun light it scatters (rgb, phase g) and the sun direction.
  float fog_density_ = 0.f, fog_falloff_ = 1.f / 250.f, fog_base_ = 0.f;
  // Fog belongs to the main world view (and its opaque split views); the
  // GPS map, previews and reflection faces look from elsewhere.
  static bool fog_view(uint16_t view) {
    return view == kWorldView || (view >= kWorldOpaqueView && view < kWorldOpaqueView + kWorldOpaqueViews);
  }
  void bind_fog(uint16_t view);
  float fog_sun_[4] = {0.f, 0.f, 0.f, .6f};
  float fog_sun_dir_[4] = {0.f, 1.f, 0.f, 0.f};
  bool fog_enabled_ = false;
  float fog_near_ = 1500.f;
  float fog_far_ = 3000.f;
  float fog_color_[3] = {0.57f, 0.73f, 0.86f};
  float fog_eye_[3] = {};
  bool outdoor_lighting_ = false;
  // The frame's environment (#676), read once on the host at the start of
  // flush(). The passes, worker encoders included, read it instead of the
  // live sun, weather and clock, so a later submission thread sees one frame.
  struct FrameEnv {
    SceneSun light;            // scene_instances_light(): the world's sun
    SceneSun sun;              // scene_sun(): the scripted sun
    SceneSun day_light;        // light with the day cycle applied
    SceneSunState sun_state;   // scene_instances_sun_state()
    WeatherState weather;      // weather_current()
    float cloud_offset[2] = {};
    float sky_fill = 0.f;    // diffuse daylight hemisphere strength
    float air_depth = 0.f;   // bounded additional ground-level extinction
    float sun_time = 0.f;      // scene_sun_time(), for day cycles
    double seconds = 0.;       // host clock, fixed steps during replay
  };
  FrameEnv env_;
  void capture_frame_env();
  // The options the frame renders with (#676). The collection copies the
  // live graphics options and debug overrides on the game thread, and again
  // after the debug menu edits them; the backend, its worker encoders
  // included, reads only these copies, which a script, the options screen
  // or a hotkey cannot change while the submission runs.
  EnhancedGraphics frame_graphics_;
  RenderDebugOverrides frame_debug_;
  const EnhancedGraphics& frame_graphics() const { return frame_graphics_; }
  const RenderDebugOverrides& frame_debug() const { return frame_debug_; }
  void capture_frame_options() {
    frame_graphics_ = host_enhanced_graphics();
    frame_debug_ = render_debug();
  }
  // The frame's simulation output the draws read (#676), copied on the host
  // at the start of flush(): particles, skid marks, exhaust jets, car
  // lights and the movie frame. The append-only configs (clouds, skid
  // styles) are copied when they grow, the marks when their revision moves.
  struct FrameDraws {
    std::vector<Particle> particles;
    std::vector<ParticleCloudConfig> clouds;
    std::vector<SkidMarkVertex> skid_marks;
    uint64_t skid_revision = UINT64_MAX;
    std::vector<SkidMarkStyle> skid_styles;
    std::vector<FlameJetView> flame_jets;
    std::string flame_texture;
    std::vector<CarLight> car_lights;  // empty while car lights are off
    // Paths of the texture ids the flares draw (#676): the world sun's and
    // the nitrous lights', resolved on the game thread, since
    // scene_instances_texture reads live script objects; and the skydome's
    // daylight flare that interiors use.
    std::unordered_map<uint32_t, std::string> textures;
    std::string daylight_flare;
    struct Movie {
      bool playing = false, ready = false, block_osd = false;
      int32_t width = 0, height = 0;
      uint64_t serial = 0;
      std::vector<uint8_t> bgra;
      float letterbox[4] = {};  // left, top, width, height in pixels
    } movie;
  };
  FrameDraws draws_;
  // The scene graph reads of the light and shadow passes (#676), made on the
  // host after sync_instances and before any pass: the street lamps placed
  // by their parents' drawn matrices and the followed and controlled cars.
  // The passes read this and the posed instances, never the graph.
  struct FrameScene {
    SceneryLightsPlaced scenery;  // empty unless street lamps can light
    std::vector<VehicleFootprint> footprints;  // nearest visible cars, interpolated
    std::vector<TrafficFlare> traffic_flares;  // visible main-world lenses by texture
    bool follow = false;               // a script camera follows a live car
    bool follow_placed = false;
    float follow_matrix[16] = {};
    void* player_key = nullptr;        // followed, else controlled car
    bool player_placed = false;
    float player_matrix[16] = {};
    size_t scenery_registered = 0;  // scenery_lights_count()
  };
  FrameScene scene_;
  std::vector<VehicleFootprint> footprint_candidates_;  // host scratch
  void collect_vehicle_footprints();
  void collect_traffic_flares();
  // The interface the frame draws (#676), copied from the OSD registry on
  // the host before submission: widgets and text lines, what draw_osd asked
  // the registry and the scripts per widget, the hover, the loading picture
  // and the vehicle HUD. draw_osd and its helpers read only this.
  struct FrameOsd {
    bool draw = false;  // submit_game_osd draws the interface this frame
    std::vector<OsdWidget> widgets;
    std::vector<SlrrOsdText> texts;
    enum : uint8_t { kModal = 1, kFocusPlate = 2, kHighlightDisabled = 4 };
    std::vector<uint8_t> flags;  // per widget
    std::string loading;         // osd_loading_overlay()
    bool loading_dialog = false;
    VehicleHudState hud;
    bool have_hud = false;
    int32_t hover_index = -1;    // osd_hover_index()
    bool hover = false;          // osd_hover_widget() is widgets[hover_index]
    bool hover_slider = false;
    int32_t page_background_layer = 0;
    std::string highlight_path, disabled_highlight_path;
    bool rmb_down = false, script_camera = false;
    float now = 0.f;             // gameref_now(), for the tooltip delay
    int mouse_x = 0, mouse_y = 0;  // the pointer, for the tooltip
    // The loaded fonts of the texts and the tooltip, kept alive for the
    // submission (slrr_font_share).
    std::unordered_map<void*, std::shared_ptr<const SlrrFont>> fonts;
    void* tip_font = nullptr;    // slrr_font_ui_small()
    uint32_t gps_id = 0;         // the HUD's GPS picture, when have_hud
    std::string gps_path;
  };
  FrameOsd osd_frame_;
  // flush() = collect_frame() + submit_frame() (#676). The collection reads
  // the game (camera, window, instances, lights, the snapshots above) and
  // makes no bgfx call but getCaps; the submission reads only this, the
  // snapshots and the renderer's own state. The submission of frame N runs
  // on the submission thread beside the game update of frame N+1; the
  // collection of N+1 waits for it (step 2c).
  struct FrameCollect {
    VideoOptions video;
    std::vector<std::shared_ptr<Screenshot>> screenshots;
    bool loading = false, covered = false;
    bool reset = false;  // the swap chain needs bgfx::reset
    uint32_t reset_flags = 0;
    float world_eye[3] = {}, world_at[3] = {}, world_up[3] = {};
    float world_fov = 60.f, world_zn = .05f, world_zf = 500.f;
    bool world_cam = false, world_inset = false;
    bool follow_vehicle = false;  // the full-screen script camera follows a car
    std::array<float, 4> world_vp{};  // its viewport x, y, w, h
    float view[16] = {}, proj[16] = {};
    bool fmv_bg = false, show_debug = false;
    bool debug_active = false;  // the debug overlay was built this frame
    bool reveal = false;  // show the hidden window after this frame
    std::shared_ptr<const SceneWorldSnapshot> world;  // null: covered frame
    std::vector<std::string> released_fonts;  // font_tex_ keys whose font is gone
  };
  bool reset_pending_ = false;
  bool collect_frame(FrameCollect& f);
  void submit_frame(FrameCollect& f);
  // The submission thread (#676, step 2c). It calls bgfx::init, so it is
  // bgfx's API thread: every frame, reset, view, encoder 0 and shutdown call
  // runs there. The host thread posts one task at a time and waits for it
  // while handling the messages sent to its window: the bgfx render thread
  // can wait for one of them (swap chain changes) while the submission
  // waits in bgfx::frame.
  bool open_device();
  void close_device();
  bool start_submission();
  void stop_submission();
  void submission_loop();
  void post_submission(std::function<void()> task);
  // Returns once no task runs; a no-op on the submission thread itself.
  // Rethrows an exception a task threw.
  void wait_submission();
  void run_submission(std::function<void()> task) {
    post_submission(std::move(task));
    wait_submission();
  }
  static void join_open_submission();
  static LibBgfxBackend* s_open_backend_;
  std::thread submit_thread_;
  std::mutex submit_mutex_;
  std::condition_variable submit_wake_, submit_idle_;
  std::function<void()> submit_task_;
  bool submit_busy_ = false, submit_stop_ = false;
  std::exception_ptr submit_error_;
  void* submit_idle_event_ = nullptr;  // Windows: set while no task runs
  FrameCollect submit_pending_;        // the frame the submission draws
  void capture_frame_osd(bool draw);
  const OsdWidget* frame_osd_widget(int32_t index) const {
    return index >= 0 && size_t(index) < osd_frame_.widgets.size()
        ? &osd_frame_.widgets[size_t(index)] : nullptr;
  }
  const OsdWidget* frame_osd_hover() const {
    return osd_frame_.hover ? frame_osd_widget(osd_frame_.hover_index) : nullptr;
  }
  uint8_t frame_osd_flags(const OsdWidget& w) const {
    const auto i = size_t(&w - osd_frame_.widgets.data());
    return i < osd_frame_.flags.size() ? osd_frame_.flags[i] : 0;
  }
  uint16_t osd_plate_view(const OsdWidget& w) const;
  void collect_frame_scene(const GameRefState* script_camera, const VideoOptions& video);
  void place_scenery_lights();
  void capture_frame_draws();
  void capture_frame_movie();  // after video_fmv_pump()
  const std::vector<CarLight>& frame_car_lights() const {
    return car_lights_override_ ? *car_lights_override_ : draws_.car_lights;
  }
  void capture_frame_textures();
  const std::string& frame_texture_path(uint32_t id) const {
    static const std::string none;
    const auto found = draws_.textures.find(id);
    return found != draws_.textures.end() ? found->second : none;
  }
  const SlrrFont* frame_font(void* key) const {
    const auto found = osd_frame_.fonts.find(key);
    return found != osd_frame_.fonts.end() ? found->second.get() : nullptr;
  }
  bgfx::UniformHandle u_local_light_ = BGFX_INVALID_HANDLE;
  // Cracked glass (#577): impact (world, amount) and the part's axis (seed),
  // and the impact decal (parts/textures/glass_crack.png, with mips), made
  // on the host thread the first time cracked glass is drawn.
  bgfx::UniformHandle u_glass_crack_ = BGFX_INVALID_HANDLE, u_glass_axis_ = BGFX_INVALID_HANDLE,
                      s_glass_crack_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle glass_crack_tex_ = BGFX_INVALID_HANDLE;
  bool glass_crack_tried_ = false;
  void ensure_glass_crack_texture();
  std::array<float, 4> local_light_{};
  void update_local_light();
  void collect_room_fixtures(ScxGeometry::Fitting fitting, float strength);
  // An opaque SCX4 wall atlas uses its alpha relief. A specular
  // ColorMixTex keeps the texture's RGB including achromatic detail.
  static float mesh_mix_mode(const ScxGroup& group) {
    return group.material_type == 7 ? -5.f : -2.f;
  }
  void update_scenery_lights();
  void update_ambient_occlusion(const float* view,const float* projection,uint16_t width,uint16_t height,uint16_t world_view);
  void bind_ambient_occlusion(bool enabled);
  void destroy_ao_targets();
  // HDR scene target (#598): RGBA16F colour + D24S8, multisampled like the
  // window. Only the fullscreen world uses it. Visible movie frames and
  // inset previews are already display-referred UI (#697, #746).
  bool direct_to_window(bool covered) const {
    const auto& movie = draws_.movie;
    return (preview_main_inset_ && !movie.playing) ||
           (!covered && movie.playing && movie.ready);
  }
  bool ensure_scene_target(uint16_t width, uint16_t height, uint64_t msaa);
  void destroy_scene_target();
  void present_scene();
  bgfx::FrameBufferHandle scene_fb_=BGFX_INVALID_HANDLE;
  bgfx::TextureHandle scene_color_=BGFX_INVALID_HANDLE;
  uint16_t scene_w_=0,scene_h_=0;
  uint64_t scene_msaa_=0;
  bgfx::TextureFormat::Enum scene_format_=bgfx::TextureFormat::RGBA16F;
  // RG11B10F when the override asks for it and the GPU can render (and, with
  // msaa, multisample) it; RGBA16F otherwise (#605).
  bgfx::TextureFormat::Enum hdr_format(uint64_t msaa) const;
  bool scene_rt_frame_=false;  // the world views draw into scene_fb_ this frame
  bgfx::ProgramHandle present_program_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_scene_color_=BGFX_INVALID_HANDLE,u_present_params_=BGFX_INVALID_HANDLE,
                      u_present_edge_=BGFX_INVALID_HANDLE,
                      u_grade_params_=BGFX_INVALID_HANDLE,u_gt7_params_=BGFX_INVALID_HANDLE;
  // Bloom chain (#599): level i is the scene size >> (i + 1), RGBA16F.
  bool update_bloom();  // submits the chain; false when bloom is off this frame
  bool update_auto_exposure();  // false when off this frame
  void destroy_auto_exposure();
  std::array<bgfx::FrameBufferHandle, kExposureLevels> exposure_fb_{};
  std::array<bgfx::TextureHandle, kExposureLevels> exposure_tex_{};
  std::array<bgfx::FrameBufferHandle, 2> exposure_adapt_fb_{};
  std::array<bgfx::TextureHandle, 2> exposure_adapt_tex_{};
  bool exposure_ready_=false;   // the chain exists
  bool exposure_primed_=false;  // an adapted value exists (else jump to it)
  uint8_t exposure_write_=0;
  double exposure_last_seconds_ = -1.;
  bgfx::ProgramHandle exposure_program_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_exposure_input_=BGFX_INVALID_HANDLE,s_exposure_prev_=BGFX_INVALID_HANDLE,
                      s_exposure_=BGFX_INVALID_HANDLE,u_exposure_pass_=BGFX_INVALID_HANDLE,
                      u_exposure_params_=BGFX_INVALID_HANDLE;
  void destroy_bloom();
  std::array<bgfx::FrameBufferHandle, kBloomLevels> bloom_fb_{};
  std::array<bgfx::TextureHandle, kBloomLevels> bloom_tex_{};
  std::array<std::array<uint16_t, 2>, kBloomLevels> bloom_size_{};
  uint16_t bloom_levels_=0, bloom_w_=0, bloom_h_=0;
  bgfx::TextureFormat::Enum bloom_format_=bgfx::TextureFormat::RGBA16F;
  bgfx::ProgramHandle bloom_program_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_bloom_input_=BGFX_INVALID_HANDLE,s_bloom_=BGFX_INVALID_HANDLE,
                      u_bloom_params_=BGFX_INVALID_HANDLE,u_bloom_texel_=BGFX_INVALID_HANDLE;
  bgfx::ProgramHandle ao_program_=BGFX_INVALID_HANDLE,ao_geometry_program_=BGFX_INVALID_HANDLE,ao_skin_depth_program_=BGFX_INVALID_HANDLE;
  bgfx::FrameBufferHandle ao_depth_fb_=BGFX_INVALID_HANDLE,ao_raw_fb_=BGFX_INVALID_HANDLE,ao_filter_fb_=BGFX_INVALID_HANDLE;
  bgfx::TextureHandle ao_depth_tex_=BGFX_INVALID_HANDLE,ao_raw_tex_=BGFX_INVALID_HANDLE,ao_filter_tex_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_ao_depth_=BGFX_INVALID_HANDLE,s_ao_input_=BGFX_INVALID_HANDLE,s_ao_field_=BGFX_INVALID_HANDLE;
  // AO geometry pass (#256): AO-resolution linear depth (R32F) and normal
  // (octahedral RG16), written by view 141 and read by AO pass 1 and the filters.
  bgfx::UniformHandle s_ao_linear_=BGFX_INVALID_HANDLE,s_ao_normal_=BGFX_INVALID_HANDLE;
  bgfx::FrameBufferHandle ao_geometry_fb_=BGFX_INVALID_HANDLE;
  bgfx::TextureHandle ao_linear_tex_=BGFX_INVALID_HANDLE,ao_normal_tex_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_ao_screen_=BGFX_INVALID_HANDLE,u_ao_projection_=BGFX_INVALID_HANDLE,u_ao_config_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_ao_params_=BGFX_INVALID_HANDLE,u_ao_sampling_=BGFX_INVALID_HANDLE,u_ao_field_size_=BGFX_INVALID_HANDLE;
  std::array<float,4> ao_projection_{};
  // In High, the final vertical pass stores visibility and linear depth
  // together. The pair alternates with the previous frame's field.
  bgfx::FrameBufferHandle ao_history_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle ao_history_tex_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_ao_history_ = BGFX_INVALID_HANDLE, u_ao_reproject_ = BGFX_INVALID_HANDLE;
  struct AoHistory {
    std::array<float, 16> view{}, projection{};
    int32_t frame = -1;
    int method = 0, radius = 0, phase = 0;
    bool valid = false;
  } ao_history_;
  uint16_t ao_width_=0,ao_height_=0,ao_screen_width_=0,ao_screen_height_=0,ao_world_view_=UINT16_MAX;
  // Views whose world draws receive AO: the AO world view, plus
  // kWorldOpaqueView when the opaque world is split off it (#359).
  bool ao_receiver_view(uint16_t view) const {
    return view == ao_world_view_ ||
           (view >= kWorldOpaqueView && view < kWorldOpaqueView + kWorldOpaqueViews &&
            ao_world_view_ == kWorldView);
  }
  bool ao_active_=false;
  // The AO depth prepass ran this frame, with or without AO (#454).
  bool scene_depth_active_=false;

  // Source count and 4x3 atlas capacity are independent (#746).
  static constexpr size_t kFixtureLights = 16, kFixtureTiles = 12;
  std::vector<FixtureLight> fixture_lights_;
  // Atlas tile per light, or the first of six consecutive point faces.
  std::array<int, kFixtureLights> fixture_shadow_slots_{};
  void update_fixture_shadows(const VideoOptions& video);
  void update_lamp_shadows(const VideoOptions& video);
  bgfx::FrameBufferHandle fixture_shadow_fb_=BGFX_INVALID_HANDLE;
  bgfx::TextureHandle fixture_shadow_tex_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_fixture_shadow_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_fixture_params_=BGFX_INVALID_HANDLE;
  // Scenery lamps (#237), outside garages. kSceneryLamps matches the arrays
  // in shaders/scene_shadow.sh (3 x 64 vec4 of the fragment constants).
  static constexpr size_t kSceneryLamps=64;
  // Street lamp fade (#608): each lit lamp's displayed intensity moves to its
  // target over frame_debug().lamp_fade; lamps that left the selection keep
  // fading out in the quarter of the budget kept for them.
  struct LampFade {
    LampLight lamp;
    float shown = 0.f, target = 0.f, peak = 0.f;
  };
  std::unordered_map<const void*, LampFade> lamp_fades_;
  double lamp_fade_clock_ = -1.0;
  uint64_t lamp_fade_generation_ = 0;  // scenery_lights_generation() of lamp_fades_
  std::vector<LampLight> scenery_lamps_;
  // Car lights (#279) lead the unshadowed part of scenery_lamps_: at most
  // kCarLights, the followed car's first, then by distance to the eye.
  static constexpr size_t kCarLights=16;
  // Tuned in scene_shadow_gpu case car_lights; see docs/rendering/lighting.md #279.
  static constexpr float kCarLightMaxDistance=150.f;
  // Headlights fall off as 1/(1 + (d/kHeadlightFalloff)^2). The stock
  // optics modulate the envelope when both profiles can be read.
  // Above the beam axis kHeadlightAboveAxis of the light remains, the stock
  // attV profile (racers light_beams/attV.ptx, rows above the centre 15-40 %
  // of the band below it).
  static constexpr float kHeadlightIntensity=3.5f, kHeadlightRange=60.f, kHeadlightFalloff=12.f;
  static constexpr float kHeadlightAboveAxis=.25f;
  static constexpr float kHeadlightInnerDegrees=14.f, kHeadlightOuterDegrees=30.f;
  static constexpr float kBrakeLightIntensity=1.5f, kBrakeLightRange=6.f, kBrakeLightQuadratic=.3f;
  // An exhaust flame (#528): a bright, short orange flash lighting the car's
  // rear and the road around it.
  static constexpr float kFlameLightIntensity=6.f, kFlameLightRange=7.f, kFlameLightQuadratic=.45f;
  static constexpr float kBrakeLightInnerDegrees=55.f, kBrakeLightOuterDegrees=85.f;
  size_t car_lamp_count_=0;
  void update_car_lights();
  size_t local_lamp_budget() const;
  void update_traffic_lights();
  // Harness hook: when set, used instead of part_car_lights().
  std::optional<std::vector<CarLight>> car_lights_override_;
  bgfx::UniformHandle u_lamp_params_=BGFX_INVALID_HANDLE;
  std::array<std::array<float,16>,kFixtureTiles> fixture_shadow_matrices_{},fixture_cached_matrices_{};
  bool fixture_shadow_active_=false;
  uint16_t fixture_shadow_tile_=512;
  uint64_t fixture_shadow_revision_=0;

  bool bind_point_light(bool enabled);
  std::optional<PointLight> point_light_, cached_point_light_;
  bgfx::UniformHandle u_point_light_color_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_point_shadow_faces_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_point_shadow_params_ = BGFX_INVALID_HANDLE;
  std::array<std::array<float, 16>, 6> point_shadow_matrices_{};
  bool point_shadow_active_ = false;
  void update_interior_sun(const VideoOptions& video);
  void bind_interior_sun(bool enabled, uint8_t stage);
  bgfx::FrameBufferHandle interior_sun_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle interior_sun_tex_ = BGFX_INVALID_HANDLE;
  bgfx::FrameBufferHandle interior_aperture_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle interior_aperture_tex_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_sun_aperture_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_interior_sun_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_interior_sun_mtx_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_interior_sun_dir_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_interior_sun_color_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_aperture_params_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_aperture_matrices_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_aperture_uv_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_aperture_edge_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_aperture_ = BGFX_INVALID_HANDLE;
  std::array<float,16> interior_sun_matrix_{};
  SceneSun interior_sun_;
  bool interior_sun_active_ = false;
  uint16_t interior_sun_size_=1024;
  uint16_t interior_sun_mask_ = UINT16_MAX;
  std::array<float,16> interior_sun_cached_matrix_{};

  void update_reflections(const float* eye);
  void destroy_reflections();
  static constexpr uint16_t kProbeSize = 256;
  void copy_probe_face(uint16_t view, uint16_t face, bgfx::TextureHandle source,
                       bgfx::TextureHandle cube);
  bgfx::ProgramHandle probe_filter_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_probe_face_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle probe_levels_ = BGFX_INVALID_HANDLE;
  std::array<bgfx::TextureHandle, 2> reflection_cubes_{{
      BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE}};
  size_t reflection_write_ = 0;
  bgfx::TextureHandle reflection_depth_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle reflection_color_ = BGFX_INVALID_HANDLE;
  bgfx::FrameBufferHandle reflection_capture_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_reflection_cube_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_dynamic_reflection_ = BGFX_INVALID_HANDLE;
  std::array<float, 3> reflection_origin_{}, reflection_sample_origin_{};
  std::array<float, 3> reflection_box_min_{}, reflection_box_max_{};
  bool reflection_box_valid_ = false;
  bgfx::UniformHandle u_reflection_probe_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_reflection_box_min_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_reflection_box_max_ = BGFX_INVALID_HANDLE;
  void* reflection_world_ = nullptr;
  size_t reflection_face_ = 0;
  bool reflection_ready_ = false;
  bool reflection_scene_ = false;
  bgfx::UniformHandle u_shadow_cascades_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_shadow_origin_ = BGFX_INVALID_HANDLE;
  std::array<float,3> shadow_origin_{};
  void* shadow_origin_world_ = nullptr;
  bgfx::UniformHandle u_shadow_filter_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_shadow_ranges_ = BGFX_INVALID_HANDLE;
  std::array<std::array<float,16>,4> shadow_cascade_matrices_{};
  struct ShadowCasterStamp {
    const ScxGeometry* source = nullptr;
    uint32_t revision = 0;
    uint16_t vertex = UINT16_MAX, index = UINT16_MAX;
    std::array<float,16> transform{};
    bool operator==(const ShadowCasterStamp&) const = default;
  };
  std::vector<ShadowCasterStamp> fixture_shadow_casters_;
  std::vector<ShadowCasterStamp> interior_sun_casters_;
  struct InteriorCasters {
    std::vector<ShadowCasterStamp> stamps;
    std::vector<const SceneInstance*> objects;
  };
  InteriorCasters collect_interior_casters();
  void draw_interior_casters(uint16_t view, const InteriorCasters& casters,
                             const SceneFrustum* frustum, const float* origin,
                             bool aperture_pass = false);
  // Street lamp shadows (#237): the nearest kLampShadows lamps each get one
  // downward 150-degree perspective tile in the fixture atlas (free outside
  // garages). Static scenery is collected once per assignment; the tile is
  // redrawn only when its lamp or a dynamic caster (vehicle, character)
  // changes. Weights fade in/out so reassignment does not pop.
  // kLampShadows lamps are wanted at once; the extra slots let a new lamp
  // fade in while the one it replaces fades out.
  static constexpr size_t kLampShadows=6, kLampShadowSlots=8;
  static constexpr float kLampShadowFov=150.f, kLampShadowNear=.3f, kLampShadowFade=.8f;
  // Selection around the focus (car, else camera): lamps within the light
  // range plus 10 m; a held lamp is replaced only by one at most 75 % as far
  // and at least 4 m nearer, after holding its slot for 1 s.
  static constexpr float kLampShadowReach=55.f, kLampShadowSwitchRatio=.75f,
                         kLampShadowSwitchMargin=4.f, kLampShadowHold=1.f;
  struct LampShadowSlot {
    const void* source=nullptr;
    std::array<float,3> position{};
    float range=0.f, weight=0.f, distance=0.f, hold=0.f;
    LampLight lamp{};  // lit even when outside the frustum-selected set
    bool wanted=false, valid=false;
    std::vector<SceneInstance> statics;
    std::vector<SceneBatch> static_batches;
    std::vector<ShadowCasterStamp> stamps;
    std::array<float,16> sample{};
  };
  std::array<LampShadowSlot,kLampShadowSlots> lamp_shadow_slots_{};
  // Car shadows (#237): every lamp whose light reaches the followed car gets
  // a car-only tile (up to kCarShadowTiles), a narrow perspective from the
  // lamp onto a kCarShadowCover sphere around the car, holding only the
  // vehicles inside it. The 16 tiles are the half-size quarters of atlas
  // tiles 8-11, drawn in one view with per-draw clip remapping and scissor.
  // Scenery tiles then skip vehicles inside that sphere.
  static constexpr size_t kCarShadowTiles=16, kLampSpecial=kLampShadowSlots+kCarShadowTiles;
  static constexpr float kCarShadowCover=6.f, kCarShadowFade=10.f;
  static constexpr uint16_t kCarShadowView=136;
  // Headlight shadows (#283): their own atlas of kHeadlightShadows tiles (3 x 2),
  // one view per tile from kHeadlightShadowView, drawn before the world. Tile
  // size is half the local shadow resolution. Matrices and tile rects live in
  // row 2 of the light data texture (96+4t, 120+t); a lamp entry names its
  // tile + 1 in its colour's w.
  static constexpr size_t kHeadlightShadows=6;
  static constexpr uint16_t kHeadlightShadowView=145;
  // Smoke shadow transmittance (#454), fitted to the smoke every frame.
  static constexpr uint16_t kSmokeShadowView=139;
  bgfx::FrameBufferHandle smoke_shadow_fb_=BGFX_INVALID_HANDLE;
  bgfx::TextureHandle smoke_shadow_tex_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_smoke_shadow_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_smoke_shadow_mtx_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_smoke_shadow_params_=BGFX_INVALID_HANDLE;
  std::array<float,16> smoke_shadow_matrix_{};
  float smoke_shadow_depth_scale_=1.f;  // light depth per metre
  bool smoke_shadow_active_=false;
  void update_smoke_shadow(const VideoOptions& video);
  static constexpr float kHeadlightShadowNear=.15f, kHeadlightShadowMargin=2.f;  // degrees
  void update_headlight_shadows(const VideoOptions& video);
  void set_headlight_focus(const void* car) { headlight_focus_car_=car; }
  const void* headlight_focus_car_=nullptr;
  bgfx::FrameBufferHandle headlight_shadow_fb_=BGFX_INVALID_HANDLE;
  bgfx::TextureHandle headlight_shadow_tex_=BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_headlight_shadow_=BGFX_INVALID_HANDLE,u_headlight_shadow_=BGFX_INVALID_HANDLE;
  uint16_t headlight_shadow_tile_=0;
  size_t headlight_shadow_count_=0;
  struct CarShadow {
    const void *source = nullptr, *car = nullptr;
    bool brake = false;
    float weight = 0;
  };
  std::array<CarShadow, kHeadlightShadows> car_shadows_{};
  double car_shadow_clock_ = -1;
  std::array<std::array<float,16>,kHeadlightShadows> headlight_shadow_matrices_{};
  std::array<std::array<float,4>,kHeadlightShadows> headlight_shadow_rects_{};
  uint64_t headlight_shadow_redraws_=0;  // tiles drawn, for tests
  struct CarShadowTile {
    const void* source=nullptr;
    std::array<float,16> view{}, proj{}, sample{};
    float strength=0.f;
    LampLight lamp{};
  };
  std::vector<CarShadowTile> car_shadow_tiles_;
  std::vector<ShadowCasterStamp> car_shadow_stamps_;
  bool car_shadow_valid_=false;
  uint64_t car_shadow_redraws_=0;
  std::array<std::array<float,16>,kLampSpecial> lamp_car_matrices_{};
  std::array<std::array<float,4>,kLampSpecial> lamp_car_tiles_{};
  size_t lamp_shadow_count_=0;  // shadowed lamps at the front of scenery_lamps_
  bool lamp_shadow_atlas_bound_=false;
  uint64_t lamp_shadow_redraws_=0;  // tiles drawn, for tests
  uint64_t lamp_shadow_assignments_=0;  // lamps given a slot, for tests
  // Script-space point the shadowed lamps are ranked around: the followed
  // car, else the camera. Set each frame before update_lamp_shadows.
  bool lamp_focus_valid_=false;
  std::array<float,3> lamp_focus_{};
  void set_lamp_shadow_focus(const float* script) {
    lamp_focus_valid_=script!=nullptr;
    if(script) lamp_focus_={script[0],script[1],script[2]};
  }
  float lamp_shadow_dt_override_=-1.f;  // tests: fixed fade step in seconds
  double lamp_shadow_clock_=-1.0;
  std::array<std::array<float,16>,kLampSpecial> lamp_shadow_matrices_{};
  std::array<std::array<float,4>,kLampSpecial> lamp_shadow_tiles_{};
  bgfx::UniformHandle u_lamp_shadow_params_=BGFX_INVALID_HANDLE;
  std::vector<ShadowCasterStamp> shadow_cached_casters_;
  // The immutable sun batches already hold each placement's transform.
  // Only the mesh revision and GPU buffers can change between collections.
  struct SunBatchMeshStamp {
    const ScxGeometry* source;
    uint32_t revision;
    uint16_t vertex, index, depth_index;
    bool operator==(const SunBatchMeshStamp&) const = default;
  };
  std::vector<SunBatchMeshStamp> shadow_cached_batch_meshes_;
  struct SunSkinCaster {
    const SceneInstance* instance;
    uint8_t first_cascade;
  };
  struct SunSkinStamp {
    ShadowCasterStamp mesh;
    uint8_t first_cascade = 0;
    std::array<float, 48 * 16> bones;
  };
  std::vector<SunSkinStamp> shadow_cached_skins_;
  // CPU-posed characters and animated markers use ordinary vertex
  // buffers, but their silhouettes belong with the live skin draws.
  std::vector<ShadowCasterStamp> shadow_cached_moving_;
  struct SunCasterSettings {
    float outer_radius;
    std::array<float, 4> travel; // conservative exclusion margins
    std::array<bool, 4> cascades;
    bool cells, skip, far_lod, ground_culling;
    bool operator==(const SunCasterSettings&) const = default;
  } shadow_cached_settings_{};
  // Each tile keeps the exact centre used by the draw that owns it.
  std::array<std::array<float, 3>, 4> shadow_centres_{};
  void draw_sun_skins(uint16_t view, const std::vector<SunSkinCaster>& skins, size_t cascade,
                      const std::array<float, 3>& origin, bool conservative);
  std::array<float,3> shadow_cached_origin_{};
  // Light direction of the sun shadow maps (#371), held until the sun has
  // moved frame_debug().shadow_sun_step degrees.
  std::array<float,3> shadow_sun_direction_{};
  bool shadow_sun_valid_ = false;
  std::array<float,3> shadow_sun_direction(const SceneSun& sun);
  void update_shadow_crossfade(const std::array<float,3>& sun_direction,
                               const std::array<float,3>& previous_eye, uint16_t size);
  // Sun outer-frustum map props reused across frames (#359).
  std::shared_ptr<const std::vector<SceneBatch>> sun_batch_cache_;
  // The same batches for the two coarse cascades, near meshes swapped for
  // their far LOD (#613); rebuilt with sun_batch_cache_.
  std::shared_ptr<const std::vector<SceneBatch>> sun_far_batch_cache_;
  std::array<float,3> sun_batch_focus_{}, sun_batch_direction_{}, sun_batch_origin_{};
  void* sun_batch_world_ = nullptr;
  int32_t sun_batch_frame_ = 0;
  std::shared_ptr<const std::vector<SceneBatch>> sun_prop_batches(const float* relative_focus,
                                                                 const float* direction, uint16_t resolution);
  // Cascade alternation (#361): which atlas tiles hold a map drawn with
  // shadow_cascade_matrices_ and the current origin, and the last frame
  // that reached the sun cascades.
  std::array<bool,4> cascade_tile_valid_{};
  int32_t sun_cascade_frame_ = -2;
  bool shadow_cache_valid_ = false;
  uint64_t shadow_atlas_revision_ = 0;
  bool shadow_cascades_active_ = false;
  std::unordered_set<const ScxGeometry*> shadow_meshes_;
  bool static_shadow_local_ = false; // Positional-light field, rather than sun visibility.
  bool static_shadow_active_ = false;
  bgfx::FrameBufferHandle car_depth_fb_ = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle car_depth_tex_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle s_car_depth_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_car_depth_mtx_ = BGFX_INVALID_HANDLE;
  bgfx::UniformHandle u_car_depth_params_ = BGFX_INVALID_HANDLE;
  std::array<float, 16> car_depth_matrix_{};
  bool car_depth_active_ = false;
  uint16_t car_depth_size_=2048;
  void update_car_depth(const float* position, const VideoOptions& video);
  float vehicle_sun_strength() const;
  uint16_t static_shadow_size_ = 0;
  float static_shadow_distance_ = 0.f;
  bgfx::UniformHandle u_static_shadow_eye_ = BGFX_INVALID_HANDLE;
  std::array<float, 3> static_shadow_eye_{};
  VideoMode applied_video_mode_{};
  uint32_t reset_flags_ = BGFX_RESET_VSYNC;
  float cull_eye_[3]{};
  float cull_view_[16]{};
  float cull_proj_[16]{};
  bool screen_size_visible(const float center[3], float radius) const;
  static bool screen_size_keep(const float center[3], float radius, void* user);

};

}  // namespace slrr
