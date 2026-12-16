#pragma once
#include "base/math.h"
#if IW_OS_LINUX
#include <dlfcn.h>
#endif

struct wl_surface;
struct wl_egl_window;
struct xdg_surface;

namespace iw::platform::wayland_detail {

// xdg_toplevel.state enum values from stable xdg-shell v1/v2 (no protocol headers required).
constexpr u32 kXdgToplevelStateMaximized = 1;
constexpr u32 kXdgToplevelStateFullscreen = 2;
constexpr u32 kXdgToplevelStateResizing = 3;
constexpr u32 kXdgToplevelStateActivated = 4;
constexpr u32 kXdgToplevelStateTiledLeft = 5;
constexpr u32 kXdgToplevelStateTiledRight = 6;
constexpr u32 kXdgToplevelStateTiledTop = 7;
constexpr u32 kXdgToplevelStateTiledBottom = 8;

enum ToplevelState : u32 {
  StateNone = 0,
  StateMaximized = 1u << 0,
  StateFullscreen = 1u << 1,
  StateResizing = 1u << 2,
  StateActivated = 1u << 3,
  StateTiled = 1u << 4,
};

inline constexpr bool is_constrained_state(u32 state_mask) {
  return (state_mask & (StateMaximized | StateFullscreen | StateTiled)) != 0;
}

inline u32 decode_xdg_states(const u32* raw, usize count) {
  if (!raw) return StateNone;
  u32 mask = StateNone;
  for (usize i = 0; i < count; ++i) {
    switch (raw[i]) {
      case kXdgToplevelStateMaximized: mask |= StateMaximized; break;
      case kXdgToplevelStateFullscreen: mask |= StateFullscreen; break;
      case kXdgToplevelStateResizing: mask |= StateResizing; break;
      case kXdgToplevelStateActivated: mask |= StateActivated; break;
      case kXdgToplevelStateTiledLeft:
      case kXdgToplevelStateTiledRight:
      case kXdgToplevelStateTiledTop:
      case kXdgToplevelStateTiledBottom: mask |= StateTiled; break;
      default: break;
    }
  }
  return mask;
}

inline bool valid_scale(f32 scale) { return scale > 0.0f && scale <= 16.0f; }

// Converts a logical surface dimension to physical EGL buffer pixels at the active scale.
inline int scale_buffer_dim(int logical, f32 scale) {
  if (logical <= 0) return 0;
  f64 scaled = (f64)logical * (f64)scale;
  if (!(scaled >= 1.0)) return 1;
  if (scaled >= (f64)INT32_MAX) return INT32_MAX;
  return (int)llround(scaled);
}

struct WindowApi {
  wl_egl_window* (*create)(wl_surface*, int, int);
  void (*resize)(wl_egl_window*, int, int, int, int);
  void (*destroy)(wl_egl_window*);
};

#if IW_OS_LINUX
struct WindowLibrary {
  void* lib = nullptr;
  WindowApi api{};
  WindowLibrary() = default;
  WindowLibrary(const WindowLibrary&) = delete;
  WindowLibrary& operator=(const WindowLibrary&) = delete;
  ~WindowLibrary() {
    if (lib) dlclose(lib);
  }

  bool load() {
    if (lib) return true;
    void* handle = dlopen("libwayland-egl.so.1", RTLD_LOCAL | RTLD_NOW);
    if (!handle) return false;
    WindowApi found{
        (decltype(api.create))dlsym(handle, "wl_egl_window_create"),
        (decltype(api.resize))dlsym(handle, "wl_egl_window_resize"),
        (decltype(api.destroy))dlsym(handle, "wl_egl_window_destroy"),
    };
    if (!found.create || !found.resize || !found.destroy) {
      dlclose(handle);
      return false;
    }
    api = found;
    lib = handle;
    return true;
  }
};
#endif

// The library and wl_surface outlive this window. Release the rendering
// surface before destroying the native window.
// width/height and floating_width/floating_height are logical xdg_toplevel
// coordinates; wl_egl_window and glViewport use physical pixels (buffer_size()).
struct ToplevelWindow {
  WindowApi api;
  wl_surface* surface;
  wl_egl_window* native = nullptr;
  int width, height;
  int floating_width, floating_height;
  int maximized_width = 0, maximized_height = 0;
  int buffer_width = 0, buffer_height = 0;
  f32 scale = 1.0f;
  u32 states = StateNone;
  int pending_width = 0, pending_height = 0;
  u32 pending_states = StateNone;
  bool has_pending_states = false;

  ToplevelWindow(WindowApi a, wl_surface* s, int w, int h, f32 initial_scale = 1.0f)
      : api(a), surface(s), width(w), height(h), floating_width(w), floating_height(h),
        scale(valid_scale(initial_scale) ? initial_scale : 1.0f) {}
  ToplevelWindow(const ToplevelWindow&) = delete;
  ToplevelWindow& operator=(const ToplevelWindow&) = delete;
  ~ToplevelWindow() {
    if (native) api.destroy(native);
  }

  bool maximized() const { return (states & StateMaximized) != 0; }
  bool fullscreen() const { return (states & StateFullscreen) != 0; }
  bool resizing() const { return (states & StateResizing) != 0; }
  bool activated() const { return (states & StateActivated) != 0; }
  bool tiled() const { return (states & StateTiled) != 0; }

  // Authoritative physical EGL / GL buffer size. Use this instead of pre-draw
  // eglQuerySurface, which can report the pre-resize dimensions until the
  // first GL draw after wl_egl_window_resize.
  V2i buffer_size() const { return {scale_buffer_dim(width, scale), scale_buffer_dim(height, scale)}; }

  template<typename SetViewport>
  V2i apply_viewport(SetViewport&& gl_viewport) const {
    V2i px = buffer_size();
    if (px.x > 0 && px.y > 0) gl_viewport(0, 0, px.x, px.y);
    return px;
  }

  void suggest_configure(int w, int h, u32 next_states) {
    pending_width = w;
    pending_height = h;
    pending_states = next_states;
    has_pending_states = true;
  }

  void suggest_configure(int w, int h, const u32* raw_states, usize count) {
    suggest_configure(w, h, decode_xdg_states(raw_states, count));
  }

  // Updates the buffer scale without altering logical or saved floating dimensions.
  bool set_scale(f32 next_scale) {
    if (!valid_scale(next_scale)) return false;
    scale = next_scale;
    V2i px = buffer_size();
    if (native && (px.x != buffer_width || px.y != buffer_height) && px.x > 0 && px.y > 0) {
      api.resize(native, px.x, px.y, 0, 0);
      buffer_width = px.x;
      buffer_height = px.y;
      return true;
    }
    return false;
  }

  bool configure(xdg_surface* role, u32 serial, void (*ack)(xdg_surface*, u32)) {
    ack(role, serial);
    u32 next_states = has_pending_states ? pending_states : states;
    bool was_constrained = is_constrained_state(states);
    bool now_constrained = is_constrained_state(next_states);
    if (!was_constrained && now_constrained) {
      if (width > 0) floating_width = width;
      if (height > 0) floating_height = height;
    }

    int fallback_w = width, fallback_h = height;
    if (was_constrained && !now_constrained) {
      if (floating_width > 0) fallback_w = floating_width;
      if (floating_height > 0) fallback_h = floating_height;
    } else if ((states & StateFullscreen) && !(next_states & StateFullscreen) && (next_states & StateMaximized)) {
      if (maximized_width > 0) fallback_w = maximized_width;
      if (maximized_height > 0) fallback_h = maximized_height;
    }

    int w = pending_width > 0 ? pending_width : fallback_w;
    int h = pending_height > 0 ? pending_height : fallback_h;
    pending_width = pending_height = 0;
    pending_states = StateNone;
    has_pending_states = false;

    V2i px = {scale_buffer_dim(w, scale), scale_buffer_dim(h, scale)};
    if (!native) {
      if (px.x > 0 && px.y > 0) {
        native = api.create(surface, px.x, px.y);
        if (native) {
          buffer_width = px.x;
          buffer_height = px.y;
        }
      }
    } else if ((px.x != buffer_width || px.y != buffer_height) && px.x > 0 && px.y > 0) {
      api.resize(native, px.x, px.y, 0, 0);
      buffer_width = px.x;
      buffer_height = px.y;
    }

    // The size and state were acknowledged even if the native window could not be created.
    width = w;
    height = h;
    states = next_states;
    if (!now_constrained) {
      if (w > 0) floating_width = w;
      if (h > 0) floating_height = h;
      maximized_width = maximized_height = 0;
    } else if ((next_states & StateMaximized) && !(next_states & StateFullscreen)) {
      if (w > 0) maximized_width = w;
      if (h > 0) maximized_height = h;
    }
    return native != nullptr;
  }
};

}  // namespace iw::platform::wayland_detail
