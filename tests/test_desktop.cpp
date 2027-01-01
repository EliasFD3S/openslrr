// Real platform window and renderer. No game files or GPU-specific golden image.
#include "standalone_test.hpp"
#include "test_process.hpp"
#include "slrr/host_input.hpp"
#include "slrr/host_cursor.hpp"
#include "slrr/osd_registry.hpp"
#include "slrr/object.hpp"
#include "slrr/render_backend.hpp"
#include "slrr/slrr_font.hpp"

#ifndef _WIN32
#include "../src/platform/desktop_keys.hpp"
#include "slrr/host_game_options.hpp"
#include "slrr/jvm.hpp"
#include "slrr/native_registry.hpp"
#include <SDL3/SDL.h>
#include <cstdlib>
#endif
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace slrr;
namespace fs = std::filesystem;
namespace {
void frames(IRenderBackend& render, int count) {
  for (int i = 0; i < count; ++i) {
    render.pump(0);
    SLRR_REQUIRE(!render.quit_requested());
    render.flush();
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
  }
}

#ifndef _WIN32
// Exercise the script options path on disposable displays. A bare X
// server lacks a window manager to honor fullscreen requests.
void display_modes(IRenderBackend& render, SDL_Window* window) {
  NativeRegistry natives;
  Jvm vm(&natives);
  auto set_mode = [&](int width, int height) {
    host_set_video_mode(vm, {width, height, 32, true});
    frames(render, 3);
    SDL_SyncWindow(window);
    frames(render, 3);
    int w, h;
    SLRR_REQUIRE(SDL_GetWindowSize(window, &w, &h) && w == width && h == height);
    SLRR_REQUIRE(SDL_GetWindowSizeInPixels(window, &w, &h));
    SLRR_REQUIRE(render.width() == w && render.height() == h);
  };
  const auto* screen = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(window));
  SLRR_REQUIRE(screen);
  set_mode(screen->w, screen->h);
  set_mode(640, 400);
  SLRR_REQUIRE(!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
}

void window_events(IRenderBackend& render, Object& value) {
  static_assert(game_scancode(SDL_SCANCODE_W) == 0x11);
  static_assert(game_scancode(SDL_SCANCODE_UP) == 0xc8);
  static_assert(game_scancode(SDL_SCANCODE_UNKNOWN) == 0);
  int count = 0;
  auto** windows = SDL_GetWindows(&count);
  SLRR_REQUIRE(windows && count == 1);
  SDL_Window* window = windows[0];
  SDL_free(windows);
  SLRR_REQUIRE(!(SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN));
  // Scripts can set the initial cursor before the video device is ready.
  SLRR_REQUIRE(!SDL_CursorVisible());
  host_cursor_set_visible(true);
  SLRR_REQUIRE(SDL_CursorVisible());
  if (std::getenv("SLRR_TEST_DISPLAY_MODES")) display_modes(render, window);
  SLRR_REQUIRE(SDL_SetWindowSize(window, 704, 432));
  SDL_SyncWindow(window);
  frames(render, 4);
  int w, h;
  SLRR_REQUIRE(SDL_GetWindowSizeInPixels(window, &w, &h));
  SLRR_REQUIRE(w == render.width() && h == render.height() && w > 0 && h > 0);

  host_input_clear_history();
  host_input_clear_keys();
  SDL_Event key{};
  key.type = SDL_EVENT_KEY_DOWN;
  SLRR_REQUIRE(!SDL_TextInputActive(window));
  key.key.scancode = SDL_SCANCODE_W;
  key.key.key = SDLK_W;
  key.key.down = true;
  SLRR_REQUIRE(SDL_PushEvent(&key));
  render.pump(0);
  SLRR_REQUIRE(host_input_history() == "w");
  osd_mark_string_input(nullptr, &value, nullptr, "");
  render.pump(0);
  SLRR_REQUIRE(SDL_TextInputActive(window));
  host_input_clear_history();
  SDL_Event text{};
  text.type = SDL_EVENT_TEXT_INPUT;
  text.text.text = "Pilot";
  SLRR_REQUIRE(SDL_PushEvent(&text));
  render.pump(0);
  SLRR_REQUIRE(host_input_history() == "pilot" && value.str == "Pilot");
  osd_on_char(13);
  render.pump(0);
  SLRR_REQUIRE(!SDL_TextInputActive(window));
  // Compositors may deliberately leave an automated window unfocused.
  if (SDL_GetKeyboardFocus() == window) SLRR_REQUIRE(host_input_last_key() == 0x11);
  // Coordinates from SDL use window units, even on a scaled display.
  int logical_w, logical_h;
  SLRR_REQUIRE(SDL_GetWindowSize(window, &logical_w, &logical_h));
  OsdWidget button;
  button.cmd = 743;
  button.x = button.y = .5f;
  button.layer = 10;
  const auto handle = osd_add_widget(button);
  int clicks = 0;
  osd_set_click_handler([&](const OsdWidget& hit) {
    if (hit.cmd == button.cmd) ++clicks;
  });
  const auto click = [&](bool down) {
    SDL_Event e{};
    e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.windowID = SDL_GetWindowID(window);
    e.button.down = down;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.x = logical_w * .75f;
    e.button.y = logical_h * .75f;
    SLRR_REQUIRE(SDL_PushEvent(&e));
    render.pump(0);
  };
  click(true);
  host_input_cancel_pointer_gestures();
  click(false);
  SLRR_REQUIRE(clicks == 0 && !host_input().part_click);
  click(true);
  click(false);
  SLRR_REQUIRE(clicks == 1 && !host_input().part_click);
  osd_set_click_handler({});
  osd_hide_widget(handle);

  SDL_Event wheel{};
  wheel.type = SDL_EVENT_MOUSE_WHEEL;
  wheel.wheel.windowID = SDL_GetWindowID(window);
  wheel.wheel.y = 2.f;
  wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
  host_input().look_zoom = 0.f;
  SLRR_REQUIRE(SDL_PushEvent(&wheel));
  render.pump(0);
  SLRR_REQUIRE(host_input().look_zoom == -2.f);
  const auto epoch = host_input().pointer_epoch;
  host_cursor_lock(true);
  SDL_Event lost{};
  lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
  SLRR_REQUIRE(SDL_PushEvent(&lost));
  render.pump(0);
  SLRR_REQUIRE(host_input().pointer_epoch != epoch && !host_input().pointer_valid);
  SLRR_REQUIRE(!SDL_GetWindowRelativeMouseMode(window));
}
#endif

// A double-sided, untextured SCX triangle at the focus of the orbit camera.
// It exercises real vertex/index buffers, projection, depth and mesh shaders.
ScxGeometry triangle() {
  ScxGeometry geometry;
  auto& info = geometry.info;
  info.ok = true;
  info.version = 3;
  info.groups = 1;
  info.vertices = 3;
  info.triangles = 1;
  info.bbox_min[0] = info.bbox_min[1] = -100.f;
  info.bbox_max[0] = info.bbox_max[1] = 100.f;
  geometry.positions = {-100, -100, 0, 100, -100, 0, 0, 100, 0};
  geometry.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1};
  geometry.uvs = {0, 0, 1, 0, .5f, 1};
  geometry.indices = {0, 1, 2};
  geometry.groups.emplace_back().index_count = 3;
  return geometry;
}

enum class Capture { Mesh, Red, Blue };

void verify_pixels(const fs::path& path, int width, int height, Capture expected) {
  std::ifstream in(path, std::ios::binary);
  unsigned char header[18]{};
  SLRR_REQUIRE(in.read(reinterpret_cast<char*>(header), sizeof(header)));
  SLRR_REQUIRE(header[2] == 2 && header[16] == 32);
  SLRR_REQUIRE(header[12] + 256 * header[13] == width);
  SLRR_REQUIRE(header[14] + 256 * header[15] == height);
  auto pixel = [&](int x, int y) {
    unsigned char bgra[4];
    in.seekg(18 + header[0] + 4 * (y * width + x));
    SLRR_REQUIRE(in.read(reinterpret_cast<char*>(bgra), sizeof(bgra)));
    return (bgra[2] << 16) | (bgra[1] << 8) | bgra[0];
  };
  const auto center = pixel(width / 2, height / 2);
  const auto corner = pixel(width / 8, height / 8);
  const auto second = pixel(width * 825 / 1000, height / 2);
  std::printf("[desktop] captured %dx%d center=%06x corner=%06x\n", width, height, center, corner);
  if (expected == Capture::Mesh) {
    SLRR_REQUIRE(center != corner && center == pixel(width / 2 + 1, height / 2));
    return;
  }
  if (expected == Capture::Red)
    SLRR_REQUIRE((center & 0xff0000) > 0xc00000 && (center & 0xffff) == 0);
  else
    SLRR_REQUIRE((center & 0xff) > 0xc0 && (center & 0xffff00) == 0);
  SLRR_REQUIRE((second & 0xff00) > 0xc000 && (second & 0xff00ff) == 0);
  SLRR_REQUIRE(corner != center);
}

void smoke() {
  const auto path = fs::absolute("desktop-" + std::to_string(standalone::process_id()) + ".tga");
  const auto copy_path = fs::absolute("copy-" + std::to_string(standalone::process_id()) + ".tga");
  const auto mesh_path = fs::absolute("mesh-" + std::to_string(standalone::process_id()) + ".tga");
  const auto last_path = fs::absolute("last-" + std::to_string(standalone::process_id()) + ".tga");
  SLRR_REQUIRE(!fs::exists(path) && !fs::exists(mesh_path) && !fs::exists(last_path) && !fs::exists(copy_path));
  Object owner, label, font;
#ifndef _WIN32
  Object value;
  host_cursor_set_visible(false);
#endif
  osd_cursor_attach(&owner);
  auto render = create_render_backend(RenderBackendKind::Bgfx);
  SLRR_REQUIRE(render && render->open(640, 480, "OpenSLRR renderer test"));
  struct Guard {
    IRenderBackend& renderer;
    ~Guard() {
      osd_set_click_handler({});
      if (renderer.ready()) renderer.close();
      slrr_text_clear_all();
      osd_clear_widgets();
    }
  } guard{*render};
  SLRR_REQUIRE(render->ready());
  bgfx_set_garage_viewport(*render, true, 0);
  bgfx_set_scx_geometry(*render, triangle());
  frames(*render, 5);
  const auto mesh_width = render->width(), mesh_height = render->height();
  SLRR_REQUIRE(render->request_screenshot(mesh_path.string()));
  frames(*render, 7);
  bgfx_clear_scene(*render);
  bgfx_set_osd_overlay(*render, true);
  OsdWidget plate;
  plate.owner = &owner;
  plate.icon_id = 0xaf;  // Empty.ptx draws a solid color without a texture file.
  plate.tint = 0xffff0000;
  plate.half_w = plate.half_h = 0.4f;
  const auto widget = osd_add_widget(plate);
  SLRR_REQUIRE(osd_widget_mut(widget)->plain && !osd_widget_mut(widget)->hidden);
  plate.layer = 1;
  plate.tint = 0xff00ff00;
  plate.x = .65f;
  plate.half_w = .1f;
  osd_add_widget(plate);
  // A text layer may be populated before the font finishes loading.
  // Advancing from it to the next plate exercises the splash draw order.
  slrr_text_create(&label, &font, 0, 0);
  slrr_text_set_string(&label, "Loading");
  slrr_text_update(&label);
  SLRR_REQUIRE(!slrr_osd_texts().empty());
  frames(*render, 5);
#ifndef _WIN32
  window_events(*render, value);
#endif
  const auto width = render->width(), height = render->height();
  // The submission for red may still be running when we request blue.
  // Each request belongs to its own flush, even when we close immediately.
  const auto red = render->request_screenshot(path.string());
  // A regular file cannot be the parent directory. The failed write must
  // not prevent the other request for this frame from being saved.
  const auto bad = render->request_screenshot((mesh_path / "impossible").string());
  const auto copy = render->request_screenshot(copy_path.string());
  SLRR_REQUIRE(red && bad && copy);
  render->flush();
  osd_widget_mut(widget)->tint = 0xff0000ff;
  const auto blue = render->request_screenshot(last_path.string());
  SLRR_REQUIRE(blue);
  render->flush();
#ifndef _WIN32
  SDL_Event quit{};
  quit.type = SDL_EVENT_QUIT;
  SLRR_REQUIRE(SDL_PushEvent(&quit));
  render->pump(0);
#else
  render->request_quit();
#endif
  SLRR_REQUIRE(render->quit_requested());
  render->close();
  SLRR_REQUIRE(!render->ready());
  SLRR_REQUIRE(red->saved && copy->saved && blue->saved && !bad->saved);
  verify_pixels(mesh_path, mesh_width, mesh_height, Capture::Mesh);
  fs::remove(mesh_path);
  verify_pixels(path, width, height, Capture::Red);
  fs::remove(path);
  verify_pixels(copy_path, width, height, Capture::Red);
  fs::remove(copy_path);
  verify_pixels(last_path, width, height, Capture::Blue);
  fs::remove(last_path);
}
}  // namespace

int main() {
  const standalone::Test tests[] = {smoke};
  return standalone::run("desktop", tests);
}
