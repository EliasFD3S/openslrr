#include "slrr/host_cursor.hpp"

#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <SDL3/SDL.h>
#endif

namespace slrr {
namespace {

std::string g_game_root;
#ifdef _WIN32
// shape 0..9 → HCURSOR from (shape+2).cur; nullptr = not loaded
HCURSOR g_shapes[10]{};
bool g_tried = false;
#else
SDL_Cursor* g_shapes[10]{};
SDL_Window* g_window = nullptr;
#endif
int32_t g_shape = 0;
char g_letter = 'J';
char g_saved_letter = 'J';
bool g_camera_drag = false;
bool g_visible = true;

// Soft PE cursor_shape_of @ jump table 0x4b83d4.
int32_t cursor_shape_of(char c) {
  switch (c) {
    case '1':
    case 'G':
      return 1;
    case '2':
    case 'M':
      return 2;
    case '3':
    case 'W':
      return 3;
    case '4':
    case 'A':
      return 4;
    case '5':
    case 'D':
      return 5;
    case '6':
      return 6;
    case '7':
      return 7;
    case '8':
      return 8;
    case '9':
      return 9;
    default:
      return 0;  // J, B, +, …
  }
}

#ifdef _WIN32
std::vector<std::string> candidate_dirs() {
  std::vector<std::string> dirs;
  auto add = [&](std::string d) {
    if (d.empty()) return;
    for (char& ch : d)
      if (ch == '/') ch = '\\';
    while (!d.empty() && (d.back() == '\\' || d.back() == '/')) d.pop_back();
    dirs.push_back(std::move(d));
  };

  char mod[MAX_PATH]{};
  if (GetModuleFileNameA(nullptr, mod, MAX_PATH)) {
    std::string exe = mod;
    const auto slash = exe.find_last_of("\\/");
    if (slash != std::string::npos) exe.resize(slash);
    add(exe + "\\..\\..\\assets\\StreetLegal_Redline_exe\\Cursor\\0409");
    add(exe + "\\..\\..\\..\\assets\\StreetLegal_Redline_exe\\Cursor\\0409");
  }
  if (!g_game_root.empty()) {
    add(g_game_root + "\\..\\host\\assets\\StreetLegal_Redline_exe\\Cursor\\0409");
  }
  return dirs;
}

void ensure_shapes_loaded() {
  if (g_tried) return;
  g_tried = true;
  const auto dirs = candidate_dirs();
  int loaded = 0;
  for (int shape = 0; shape < 10; ++shape) {
    const int file_id = shape + 2;  // 2.cur .. 11.cur
    for (const std::string& dir : dirs) {
      char path[MAX_PATH]{};
      std::snprintf(path, sizeof(path), "%s\\%d.cur", dir.c_str(), file_id);
      HCURSOR c = LoadCursorFromFileA(path);
      if (c) {
        g_shapes[shape] = c;
        ++loaded;
        break;
      }
    }
  }
  if (loaded > 0)
    std::printf("[cursor] loaded %d/10 shapes (2.cur..11.cur)\n", loaded);
  else
    std::printf("[cursor] shapes miss — IDC_ARROW fallback\n");
}

HCURSOR shape_handle(int32_t shape) {
  ensure_shapes_loaded();
  if (shape < 0 || shape > 9) shape = 0;
  if (g_shapes[shape]) return g_shapes[shape];
  if (g_shapes[0]) return g_shapes[0];
  return LoadCursorA(nullptr, IDC_ARROW);
}
#else
SDL_Cursor* shape_handle(int32_t shape) {
  // Native cursors also work for installations without extracted .cur files.
  constexpr SDL_SystemCursor styles[] = {
      SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_POINTER, SDL_SYSTEM_CURSOR_MOVE,
      SDL_SYSTEM_CURSOR_CROSSHAIR, SDL_SYSTEM_CURSOR_POINTER, SDL_SYSTEM_CURSOR_NOT_ALLOWED,
      SDL_SYSTEM_CURSOR_EW_RESIZE, SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_WAIT,
      SDL_SYSTEM_CURSOR_TEXT};
  if (!g_shapes[shape]) g_shapes[shape] = SDL_CreateSystemCursor(styles[shape]);
  return g_shapes[shape] ? g_shapes[shape] : SDL_GetDefaultCursor();
}
void apply_cursor() {
  if (!g_window) return;
  if (g_visible) {
    SDL_SetCursor(shape_handle(g_shape));
    SDL_ShowCursor();
  } else {
    SDL_HideCursor();
  }
}
#endif

}  // namespace

void host_cursor_set_search_roots(const std::string& game_root) {
  g_game_root = game_root;
#ifdef _WIN32
  g_tried = false;
  for (HCURSOR& h : g_shapes) h = nullptr;
#endif
  g_shape = 0;
  g_letter = 'J';
  g_saved_letter = 'J';
  g_camera_drag = false;
  g_visible = true;
#ifndef _WIN32
  apply_cursor();
#endif
}

#ifdef _WIN32
HostCursorHandle host_cursor_current() {
  return reinterpret_cast<HostCursorHandle>(shape_handle(g_shape));
}

HostCursorHandle host_cursor_arrow() {
  return reinterpret_cast<HostCursorHandle>(shape_handle(0));
}

#else
void host_cursor_attach(SDL_Window* window) {
  g_window = window;
  apply_cursor();
}

void host_cursor_shutdown() {
  host_cursor_lock(false);
  g_window = nullptr;
  SDL_ShowCursor();
  SDL_SetCursor(SDL_GetDefaultCursor());
  for (auto& cursor : g_shapes) {
    if (cursor) SDL_DestroyCursor(cursor);
    cursor = nullptr;
  }
  g_camera_drag = false;
  g_visible = true;
}
#endif

void host_cursor_set_pointer(char letter) {
  if (!letter) letter = 'J';
  g_letter = letter;
  if (!g_camera_drag) g_saved_letter = letter;
  g_shape = cursor_shape_of(letter);
#ifdef _WIN32
  HCURSOR c = shape_handle(g_shape);
  if (g_visible) SetCursor(c);
  std::printf("[cursor] pointer='%c' shape=%d file=%d.cur\n", g_letter, g_shape,
              g_shape + 2);
#else
  if (g_visible && g_window) SDL_SetCursor(shape_handle(g_shape));
#endif
}

char host_cursor_pointer() { return g_letter; }

void host_cursor_begin_camera_drag() {
  if (g_camera_drag) return;
  g_saved_letter = g_letter ? g_letter : 'J';
  g_camera_drag = true;
  host_cursor_set_pointer('M');
}

void host_cursor_end_camera_drag() {
  if (!g_camera_drag) return;
  g_camera_drag = false;
  host_cursor_set_pointer(g_saved_letter ? g_saved_letter : 'J');
}

void host_cursor_lock(bool locked) {
#ifdef _WIN32
  if (!locked) {
    ClipCursor(nullptr);
    return;
  }
  POINT at;
  if (!GetCursorPos(&at)) return;
  const RECT clip{at.x, at.y, at.x + 1, at.y + 1};
  ClipCursor(&clip);
#else
  // Focus may already be gone when a drag ends. Always unlock the game
  // window itself, so Alt-Tab cannot leave relative input enabled.
  if (g_window) SDL_SetWindowRelativeMouseMode(g_window, locked);
#endif
}

void host_cursor_set_visible(bool visible) {
  if (g_visible == visible) return;
  g_visible = visible;
  std::printf("[cursor] %s\n", visible ? "shown" : "hidden");
#ifdef _WIN32
  // WM_SETCURSOR only comes with the next move. Apply it now when the
  // pointer is over this process's client area.
  POINT at;
  HWND under = GetCursorPos(&at) ? WindowFromPoint(at) : nullptr;
  DWORD owner = 0;
  if (under) GetWindowThreadProcessId(under, &owner);
  if (owner == GetCurrentProcessId() &&
      SendMessageA(under, WM_NCHITTEST, 0, MAKELPARAM(at.x, at.y)) == HTCLIENT)
    SetCursor(visible ? shape_handle(g_shape) : nullptr);
#else
  apply_cursor();
#endif
}

bool host_cursor_visible() { return g_visible; }

}  // namespace slrr
