#include "bgfx_lib_backend.hpp"
#include "slrr/host_clock.hpp"
#include "slrr/host_cursor.hpp"
#include "slrr/host_input.hpp"
#include "slrr/host_sfx.hpp"
#include "slrr/scene_presentation.hpp"
#include "slrr/video_fmv.hpp"

#ifndef _WIN32
#include "../platform/desktop_keys.hpp"
#include <SDL3/SDL.h>
#endif
#include <cmath>

namespace slrr {

void LibBgfxBackend::capture_pointer(bool capture) {
#ifdef _WIN32
  if (capture) SetCapture(hwnd_);
  else if (GetCapture() == hwnd_) ReleaseCapture();
#else
  // SDL also does implicit capture while a button is held. Some Wayland
  // compositors support only implicit capture.
  SDL_CaptureMouse(capture);
#endif
}

void LibBgfxBackend::lock_camera_pointer(bool lock) {
#ifdef _WIN32
  if (!lock) {
    ClipCursor(nullptr);
    camera_cursor_clipped_ = false;
  } else if (raw_mouse_) {
    POINT cursor;
    if (GetCursorPos(&cursor)) {
      const RECT clip{cursor.x, cursor.y, cursor.x + 1, cursor.y + 1};
      camera_cursor_clipped_ = ClipCursor(&clip) != FALSE;
    }
  }
#else
  host_cursor_lock(lock);
  camera_cursor_clipped_ = lock && SDL_GetWindowRelativeMouseMode(desktop_.window());
#endif
}

// Both window systems use the same hit testing, drag lifetimes and loading
// barriers. Coordinates are framebuffer pixels. Timestamps are milliseconds
// in the same clock domain as host_input_cancel_pointer_gestures().
void LibBgfxBackend::pointer_event(PointerEvent event, int px, int py, uint32_t timestamp) {
  auto& in = host_input();
  const auto end_camera_drag = [&] {
    if (!in.rmb_down) return;
    in.rmb_down = false;
    if (camera_cursor_clipped_) lock_camera_pointer(false);
    host_cursor_end_camera_drag();
  };
  const auto cancel_left = [&] {
    lmb_down_ = false;
    slider_drag_index_ = -1;
    osd_cursor_reset();
    inventory_drag_source_ = nullptr;
    if (inventory_dragging_) host_cursor_set_pointer(inventory_drag_cursor_);
    inventory_dragging_ = false;
  };
  // Gestures held across a loading or section boundary are cancelled; the
  // button has to go down again (host_input_cancel_pointer_gestures).
  if (lmb_down_ && lmb_epoch_ != in.pointer_epoch) cancel_left();
  if (in.rmb_down && rmb_epoch_ != in.pointer_epoch) {
    end_camera_drag();
    in.look_yaw = in.look_pitch = in.mouse_dx = in.mouse_dy = 0.f;
  }
  if (event == PointerEvent::Sync) return;
  // A loading plate covers the OSD and the scene under it is going away.
  // Button messages queued before the last loading/section boundary were
  // made over the plate, so they count as made under it.
  const bool loading_covers =
      osd_loading_dialog() || !osd_loading_overlay().empty() ||
      ((event == PointerEvent::LeftDown || event == PointerEvent::RightDown) &&
       static_cast<int32_t>(timestamp - in.pointer_cancel_ms) < 0);
  if (event == PointerEvent::LeftDown || event == PointerEvent::RightDown) {
    // One gesture owns the pointer through its release. Otherwise a camera
    // drag can swallow an OSD button-up or strand the inventory drag cursor.
    if (lmb_down_ || in.rmb_down) return;
    capture_pointer(true);
    // Only a draggable world camera takes the right button: not menus,
    // modals, movies, loading plates or a section change.
    if (event == PointerEvent::RightDown && gameref_world_camera_can_drag() &&
        !osd_has_modal() && !video_fmv_block_osd() && !loading_covers &&
        !scene_transition_blocks_input()) {
      in.rmb_down = true;
      rmb_epoch_ = in.pointer_epoch;
      lock_camera_pointer(true);
      // Garage EC_RDRAGBEGIN → move=1 → changePointer → "M".
      host_cursor_begin_camera_drag();
    }
    if (event == PointerEvent::LeftDown) {
      lmb_x_ = px;
      lmb_y_ = py;
      lmb_epoch_ = in.pointer_epoch;
      // A press on a loading plate is no gesture: its release must not
      // click whatever is shown once the plate closes.
      if (loading_covers) {
        cancel_left();
        return;
      }
      lmb_down_ = true;
      float x, y;
      osd_pixel_to_text(lmb_x_, lmb_y_, width_, height_, &x, &y);
      // OSD v2 (attached Osd): the Group receives EC_LDOWN itself.
      if (!video_fmv_block_osd() && osd_cursor_button(true, x, y)) {
        slider_drag_index_ = -1;
        inventory_drag_source_ = nullptr;
        return;
      }
      const int slider_hit=osd_hit_index(x,y);
      slider_drag_index_=!video_fmv_block_osd() && osd_update_slider_at(slider_hit,x,y) ? slider_hit : -1;
      inventory_drag_source_ = video_fmv_block_osd()
                                        ? nullptr : osd_inventory_drag_source_at(x, y);
      inventory_dragging_ = false;
      if (slider_hit < 0 && !inventory_drag_source_ && !video_fmv_block_osd() &&
          !osd_has_modal() && !in.rmb_down && !scene_transition_blocks_input()) {
        in.world_button = true;
        in.world_press = true;
      }
    }
    return;
  }
  if (event == PointerEvent::LeftUp || event == PointerEvent::RightUp) {
    if (event == PointerEvent::LeftUp && in.world_button) {
      in.world_button = false;
      in.world_release = true;
    }
    if (event == PointerEvent::LeftUp && lmb_down_ && !in.rmb_down) {
      lmb_down_ = false;
      {
        float ux, uy;
        osd_pixel_to_text(px, py,
                          width_, height_, &ux, &uy);
        if (!video_fmv_block_osd() && osd_cursor_button(false, ux, uy)) {
          capture_pointer(false);
          return;
        }
      }
      if (slider_drag_index_ >= 0) {
        float x,y;
        osd_pixel_to_text(px,py,
                          width_,height_,&x,&y);
        if(!video_fmv_block_osd())osd_update_slider_at(slider_drag_index_,x,y);
        slider_drag_index_=-1;
        inventory_drag_source_=nullptr;
        capture_pointer(false);
        return;
      }
      if (inventory_dragging_) {
        Object* source = inventory_drag_source_;
        inventory_drag_source_ = nullptr;
        inventory_dragging_ = false;
        host_cursor_set_pointer(inventory_drag_cursor_);
        capture_pointer(false);
        float x, y;
        osd_pixel_to_text(px, py,
                          width_, height_, &x, &y);
        if (!video_fmv_block_osd() && osd_fire_inventory_drop_at(source, x, y))
          host_sfx_play(HostSfx::MenuSelect);
        return;
      }
      inventory_drag_source_ = nullptr;
      float ox = 0.f, oy = 0.f;
      osd_pixel_to_text(lmb_x_, lmb_y_, width_,
                        height_, &ox, &oy);
      const int32_t hit = osd_hit_index(ox, oy);
      const OsdWidget* clicked = hit >= 0 ? osd_widget_at(hit) : nullptr;
      if (!video_fmv_block_osd() && !loading_covers && clicked && !clicked->disabled &&
          host_input_allow_ui(clicked->cmd, true)) {
        host_sfx_play(HostSfx::MenuSelect);
        osd_fire_click_at(ox, oy);
      } else if (!video_fmv_block_osd() && !loading_covers && !clicked &&
                 !osd_has_modal() && !scene_transition_blocks_input()) {
        in.part_click = true;
        in.part_click_x = lmb_x_;
        in.part_click_y = lmb_y_;
      }
    }
    if (event == PointerEvent::RightUp) {
      // EC_RDRAGEND → move=0 → Garage.changePointer (mode letter).
      end_camera_drag();
    }
    if (event == PointerEvent::LeftUp) lmb_down_ = false;
    if (!lmb_down_ && !in.rmb_down) capture_pointer(false);
    return;
  }
  if (event == PointerEvent::Cancel) {
    end_camera_drag();
    in.look_yaw = in.look_pitch = in.mouse_dx = in.mouse_dy = 0.f;
    if (in.world_button) {
      in.world_button = false;
      in.world_release = true;
    }
    cancel_left();
    return;
  }
  if (event == PointerEvent::Move) {
    const int x = px;
    const int y = py;
    if(lmb_down_ && slider_drag_index_>=0 && !in.rmb_down && !video_fmv_block_osd()) {
      float sx,sy;osd_pixel_to_text(x,y,width_,height_,&sx,&sy);
      osd_update_slider_at(slider_drag_index_,sx,sy);
    }
    if (lmb_down_ && inventory_drag_source_ &&
        !inventory_dragging_ && !in.rmb_down &&
        (std::abs(x - lmb_x_) >= 5 || std::abs(y - lmb_y_) >= 5)) {
      inventory_dragging_ = true;
      inventory_drag_cursor_ = host_cursor_pointer();
      host_cursor_set_pointer('A');
    }
    if (have_mouse_) {
      const float dx = static_cast<float>(x - mouse_x_) / 200.f;
      const float dy = static_cast<float>(y - mouse_y_) / 200.f;
      if (in.rmb_down && !camera_cursor_clipped_) {
        // The options mouse sensitivity scales camera look only; the
        // pointer is the OS cursor.
        in.look_yaw -= dx * in.mouse_gain;
        in.look_pitch -= dy * in.mouse_gain;
        in.mouse_dx += static_cast<float>(x - mouse_x_) * in.mouse_gain;
        in.mouse_dy += static_cast<float>(y - mouse_y_) * in.mouse_gain;
      } else if (!in.rmb_down) {
        in.cursor_x = dx;
        in.cursor_y = dy;
      }
    }
    {
      mouse_x_ = x;
      mouse_y_ = y;
      have_mouse_ = true;
      in.pointer_x = x;
      in.pointer_y = y;
      in.pointer_valid = true;
      in.view_w = width_ > 0 ? width_ : 800;
      in.view_h = height_ > 0 ? height_ : 600;
      if (!in.rmb_down) {
        float ox = 0.f, oy = 0.f;
        osd_pixel_to_text(x, y, width_, height_, &ox, &oy);
        if (!video_fmv_block_osd() && osd_cursor_move(ox, oy)) {
          osd_set_hover_at(-100.f, -100.f);
        } else if (osd_set_hover_at(ox, oy)) {
          const OsdWidget* pointed = osd_widget_at(osd_hover_index());
          if (pointed && !pointed->hidden &&
              (osd_hover_widget() || pointed->disabled))
            host_sfx_play(HostSfx::MenuMove);
        }
      }
    }
    return;
  }
}

#ifndef _WIN32
void LibBgfxBackend::pump_desktop() {
  auto& input = host_input();
  auto* window = desktop_.window();
  if (!window) return;
  pointer_event(PointerEvent::Sync, 0, 0, 0);
  // A desktop IME can consume driving keys while composing text. Enable
  // it only while the OSD has a visible text field accepting characters.
  const bool editing = osd_accepts_text_input();
  if (editing != SDL_TextInputActive(window)) {
    if (editing) SDL_StartTextInput(window);
    else SDL_StopTextInput(window);
  }
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
      quit_ = true;
      continue;
    }
    const auto timestamp = static_cast<uint32_t>(event.common.timestamp / SDL_NS_PER_MS);
    int x = mouse_x_, y = mouse_y_;
    if (event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
      const auto density = SDL_GetWindowPixelDensity(window);
      const bool move = event.type == SDL_EVENT_MOUSE_MOTION;
      x = static_cast<int>((move ? event.motion.x : event.button.x) * density);
      y = static_cast<int>((move ? event.motion.y : event.button.y) * density);
    }
    if (debug_overlay_.handle_event(event, x, y, lmb_down_ || input.rmb_down)) {
      input.debug_mouse_capture = debug_overlay_.captures_mouse();
      if (event.type == SDL_EVENT_MOUSE_MOTION) {
        mouse_x_ = x;
        mouse_y_ = y;
        have_mouse_ = true;
        input.pointer_valid = false;
        osd_set_hover_at(-100.f, -100.f);
      }
      continue;
    }
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
      pointer_event(PointerEvent::Cancel, x, y, timestamp);
      host_cursor_lock(false);
      capture_pointer(false);
      have_mouse_ = input.pointer_valid = false;
      host_input_cancel_pointer_gestures();
      host_input_clear_keys();
      continue;
    }
    if (host_clock_frame_locked()) continue;
    switch (event.type) {
      case SDL_EVENT_KEY_DOWN:
      case SDL_EVENT_KEY_UP: {
        const auto key = event.key.scancode;
        host_input_key(game_scancode(key), event.key.down);
        if (!event.key.down) break;
        // Script key history remains available without engaging the IME.
        if (!editing && !(event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) &&
            event.key.key >= 32 && event.key.key < 127)
          host_input_char(static_cast<int>(event.key.key));
        if (key == SDL_SCANCODE_BACKSPACE) osd_on_char(8);
        if (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER) osd_on_char(13);
        if (key == SDL_SCANCODE_ESCAPE) osd_on_char(27);
        break;
      }
      case SDL_EVENT_TEXT_INPUT:
        if (!osd_accepts_text_input()) break;
        for (const char* text = event.text.text; text && *text; ++text) {
          const auto ch = static_cast<unsigned char>(*text);
          if (ch >= 32 && ch < 127) {
            host_input_char(ch);
            osd_on_char(ch);
          }
        }
        break;
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
      case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_LEFT)
          pointer_event(event.button.down ? PointerEvent::LeftDown : PointerEvent::LeftUp, x, y, timestamp);
        if (event.button.button == SDL_BUTTON_RIGHT)
          pointer_event(event.button.down ? PointerEvent::RightDown : PointerEvent::RightUp, x, y, timestamp);
        break;
      case SDL_EVENT_MOUSE_MOTION:
        if (camera_cursor_clipped_) {
          input.mouse_dx += event.motion.xrel * input.mouse_gain;
          input.mouse_dy += event.motion.yrel * input.mouse_gain;
        } else {
          pointer_event(PointerEvent::Move, x, y, timestamp);
        }
        break;
      case SDL_EVENT_MOUSE_WHEEL:
        input.look_zoom += event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
        break;
    }
  }
}
#endif

}  // namespace slrr
