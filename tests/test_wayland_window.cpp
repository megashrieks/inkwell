#include "platform/wayland_window_internal.h"
#if IW_OS_LINUX
#include <errno.h>
#include <poll.h>
#include <time.h>
#endif

namespace iw::test_wayland_window {
using namespace platform::wayland_detail;

struct Recorder {
  int acks = 0, creates = 0, resizes = 0, destroys = 0;
  int width = 0, height = 0;
  bool fail = false;
  u32 serial = 0;
  static void ack(xdg_surface* role, u32 serial) {
    auto& r = *(Recorder*)role;
    ++r.acks;
    r.serial = serial;
  }
  static wl_egl_window* create(wl_surface* surface, int w, int h) {
    auto& r = *(Recorder*)surface;
    EXPECT(r.acks > r.creates);
    ++r.creates;
    r.width = w;
    r.height = h;
    return r.fail ? nullptr : (wl_egl_window*)surface;
  }
  static void resize(wl_egl_window* native, int w, int h, int dx, int dy) {
    auto& r = *(Recorder*)native;
    ++r.resizes;
    r.width = w;
    r.height = h;
    EXPECT_EQ(dx, 0);
    EXPECT_EQ(dy, 0);
  }
  static void destroy(wl_egl_window* native) { ++((Recorder*)native)->destroys; }
};

TEST(wayland_window_configure) {
  Recorder r;
  {
    ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 320, 240);
    win.suggest_configure(640, 480, StateNone);
    win.suggest_configure(0, 360, StateActivated);
    EXPECT_EQ(r.creates, 0);
    EXPECT(win.configure((xdg_surface*)&r, 0xffffffffu, r.ack));
    EXPECT_EQ(r.width, 320);
    EXPECT_EQ(r.height, 360);
    EXPECT(win.activated());
    EXPECT_EQ(win.floating_width, 320);
    EXPECT_EQ(win.floating_height, 360);
    win.suggest_configure(800, 0, StateActivated);
    EXPECT(win.configure((xdg_surface*)&r, 0, r.ack));
    EXPECT_EQ(r.serial, 0u);
    EXPECT_EQ(r.width, 800);
    EXPECT_EQ(r.height, 360);
    EXPECT_EQ(win.floating_width, 800);
    EXPECT_EQ(win.floating_height, 360);
    EXPECT(win.configure((xdg_surface*)&r, 1, r.ack));
    EXPECT_EQ(r.acks, 3);
    EXPECT_EQ(r.creates, 1);
    EXPECT_EQ(r.resizes, 1);
  }
  EXPECT_EQ(r.destroys, 1);
}

TEST(wayland_window_create_failure) {
  Recorder r;
  r.fail = true;
  {
    ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 320, 240);
    EXPECT(!win.configure((xdg_surface*)&r, 17, r.ack));
    EXPECT(!win.native);
  }
  EXPECT_EQ(r.serial, 17u);
  EXPECT_EQ(r.destroys, 0);
}

TEST(wayland_window_retry_uses_acknowledged_size) {
  Recorder r;
  {
    ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 320, 240);
    win.suggest_configure(800, 360, StateMaximized | StateActivated);
    r.fail = true;
    EXPECT(!win.configure((xdg_surface*)&r, 17, r.ack));
    EXPECT_EQ(r.acks, 1);
    EXPECT_EQ(r.serial, 17u);
    EXPECT_EQ(r.creates, 1);
    EXPECT_EQ(r.width, 800);
    EXPECT_EQ(r.height, 360);
    EXPECT(win.maximized());
    EXPECT_EQ(win.floating_width, 320);
    EXPECT_EQ(win.floating_height, 240);

    r.fail = false;
    EXPECT(win.configure((xdg_surface*)&r, 18, r.ack));
    EXPECT_EQ(r.acks, 2);
    EXPECT_EQ(r.serial, 18u);
    EXPECT_EQ(r.creates, 2);
    EXPECT_EQ(r.width, 800);
    EXPECT_EQ(r.height, 360);
    EXPECT_EQ(r.resizes, 0);
    EXPECT_EQ(r.destroys, 0);

    // Unmaximizing after a failed initial maximized create still restores 320x240.
    win.suggest_configure(0, 0, StateActivated);
    EXPECT(win.configure((xdg_surface*)&r, 19, r.ack));
    EXPECT(!win.maximized());
    EXPECT_EQ(win.width, 320);
    EXPECT_EQ(win.height, 240);
    EXPECT_EQ(r.width, 320);
    EXPECT_EQ(r.height, 240);
    EXPECT_EQ(r.resizes, 1);
  }
  EXPECT_EQ(r.destroys, 1);
}

TEST(wayland_window_unmaximize_and_unfullscreen_restore) {
  Recorder r;
  ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 320, 240);

  // Initial floating configure (0, 0, [ACTIVATED]) keeps 320x240.
  const u32 raw_act[] = {kXdgToplevelStateActivated};
  win.suggest_configure(0, 0, raw_act, IW_COUNT(raw_act));
  EXPECT(win.configure((xdg_surface*)&r, 1, r.ack));
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);
  EXPECT_EQ(r.width, 320);
  EXPECT_EQ(r.height, 240);

  // Maximize to 1920x1152 (including suspended/future state codes ignored cleanly).
  const u32 raw_max[] = {9, 99, kXdgToplevelStateMaximized, kXdgToplevelStateActivated};
  win.suggest_configure(1920, 1152, raw_max, IW_COUNT(raw_max));
  EXPECT(win.configure((xdg_surface*)&r, 2, r.ack));
  EXPECT(win.maximized());
  EXPECT(!win.fullscreen());
  EXPECT(!win.tiled());
  EXPECT_EQ(win.width, 1920);
  EXPECT_EQ(win.height, 1152);
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  EXPECT_EQ(r.width, 1920);
  EXPECT_EQ(r.height, 1152);

  // Unmaximize: compositor sends (0, 0, [ACTIVATED]) -> restores 320x240.
  win.suggest_configure(0, 0, raw_act, IW_COUNT(raw_act));
  EXPECT(win.configure((xdg_surface*)&r, 3, r.ack));
  EXPECT(!win.maximized());
  EXPECT(win.activated());
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);
  EXPECT_EQ(r.width, 320);
  EXPECT_EQ(r.height, 240);

  // Interactive floating resize updates the saved floating size.
  win.suggest_configure(500, 380, StateResizing | StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 4, r.ack));
  EXPECT(win.resizing());
  EXPECT_EQ(win.floating_width, 500);
  EXPECT_EQ(win.floating_height, 380);
  win.suggest_configure(540, 410, StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 5, r.ack));
  EXPECT(!win.resizing());
  EXPECT_EQ(win.floating_width, 540);
  EXPECT_EQ(win.floating_height, 410);

  // Fullscreen -> unfullscreen restores the latest floating size (540x410).
  const u32 raw_fs[] = {kXdgToplevelStateFullscreen, kXdgToplevelStateActivated};
  win.suggest_configure(1920, 1200, raw_fs, IW_COUNT(raw_fs));
  EXPECT(win.configure((xdg_surface*)&r, 6, r.ack));
  EXPECT(win.fullscreen());
  EXPECT_EQ(win.width, 1920);
  EXPECT_EQ(win.height, 1200);
  EXPECT_EQ(win.floating_width, 540);
  EXPECT_EQ(win.floating_height, 410);

  win.suggest_configure(0, 0, (const u32*)nullptr, 0);
  EXPECT(win.configure((xdg_surface*)&r, 7, r.ack));
  EXPECT(!win.fullscreen());
  EXPECT(!win.activated());
  EXPECT_EQ(win.width, 540);
  EXPECT_EQ(win.height, 410);
  EXPECT_EQ(r.width, 540);
  EXPECT_EQ(r.height, 410);

  // Per-axis zero on unmaximize restores the zeroed axis from floating size.
  win.suggest_configure(1920, 1152, StateMaximized | StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 8, r.ack));
  win.suggest_configure(800, 0, StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 9, r.ack));
  EXPECT_EQ(win.width, 800);
  EXPECT_EQ(win.height, 410);
  EXPECT_EQ(win.floating_width, 800);
  EXPECT_EQ(win.floating_height, 410);
}

TEST(wayland_window_constrained_transitions_preserve_floating) {
  Recorder r;
  ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 320, 240);
  EXPECT(win.configure((xdg_surface*)&r, 1, r.ack));

  // Case 1: maximize -> fullscreen -> unfullscreen (explicit maximized size) -> unmaximize.
  win.suggest_configure(1920, 1152, StateMaximized | StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 2, r.ack));
  win.suggest_configure(1920, 1200, StateMaximized | StateFullscreen | StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 3, r.ack));
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  win.suggest_configure(1920, 1152, StateMaximized | StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 4, r.ack));
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  win.suggest_configure(0, 0, StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 5, r.ack));
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);
  EXPECT_EQ(r.width, 320);
  EXPECT_EQ(r.height, 240);

  // Case 2: maximize -> fullscreen -> unfullscreen with (0, 0, [MAXIMIZED]) -> unmaximize.
  win.suggest_configure(1920, 1152, StateMaximized | StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 6, r.ack));
  // Deactivating while maximized sends (0, 0, [MAXIMIZED]): keep 1920x1152, no resize.
  int resizes_before = r.resizes;
  win.suggest_configure(0, 0, StateMaximized);
  EXPECT(win.configure((xdg_surface*)&r, 7, r.ack));
  EXPECT_EQ(win.width, 1920);
  EXPECT_EQ(win.height, 1152);
  EXPECT_EQ(r.resizes, resizes_before);
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);

  // Enter fullscreen (dropping MAXIMIZED bit), then unfullscreen back to MAXIMIZED with (0, 0).
  win.suggest_configure(1920, 1200, StateFullscreen | StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 8, r.ack));
  EXPECT_EQ(win.width, 1920);
  EXPECT_EQ(win.height, 1200);
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  win.suggest_configure(0, 0, StateMaximized | StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 9, r.ack));
  EXPECT_EQ(win.width, 1920);
  EXPECT_EQ(win.height, 1152);
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  win.suggest_configure(0, 0, StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 10, r.ack));
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);

  // Case 3: coalesced maximize then unmaximize before xdg_surface.configure keeps 320x240.
  resizes_before = r.resizes;
  win.suggest_configure(1920, 1152, StateMaximized | StateActivated);
  win.suggest_configure(0, 0, StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 11, r.ack));
  EXPECT(!win.maximized());
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);
  EXPECT_EQ(r.resizes, resizes_before);
}

TEST(wayland_window_egl_viewport_and_hidpi_scale) {
  Recorder r;
  // Invalid initial scale falls back to 1.0f; pre-configure set_scale applies to create.
  ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 320, 240, 0.0f);
  EXPECT_EQ(win.scale, 1.0f);
  EXPECT(!win.set_scale(2.0f));  // no live native window yet
  EXPECT_EQ(win.scale, 2.0f);
  EXPECT_EQ(win.buffer_size().x, 640);
  EXPECT_EQ(win.buffer_size().y, 480);

  EXPECT(win.configure((xdg_surface*)&r, 1, r.ack));
  EXPECT_EQ(r.width, 640);
  EXPECT_EQ(r.height, 480);

  // Simulate stale pre-draw eglQuerySurface remaining at 640x480 after maximize resize.
  int stale_egl_w = 640, stale_egl_h = 480;
  int vp_x = -1, vp_y = -1, vp_w = 0, vp_h = 0, vp_calls = 0;
  auto gl_viewport = [&](i32 x, i32 y, i32 w, i32 h) {
    vp_x = x;
    vp_y = y;
    vp_w = w;
    vp_h = h;
    ++vp_calls;
  };

  win.suggest_configure(1920, 1152, StateMaximized | StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 2, r.ack));
  EXPECT_EQ(win.width, 1920);
  EXPECT_EQ(win.height, 1152);
  EXPECT_EQ(r.width, 3840);
  EXPECT_EQ(r.height, 2304);
  V2i applied = win.apply_viewport(gl_viewport);
  EXPECT(applied.x != stale_egl_w && applied.y != stale_egl_h);
  EXPECT_EQ(vp_calls, 1);
  EXPECT_EQ(vp_x, 0);
  EXPECT_EQ(vp_y, 0);
  EXPECT_EQ(vp_w, 3840);
  EXPECT_EQ(vp_h, 2304);

  // Fractional scale change while maximized resizes EGL buffer without touching logical or floating size.
  EXPECT(win.set_scale(1.25f));
  EXPECT_EQ(win.width, 1920);
  EXPECT_EQ(win.height, 1152);
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  EXPECT_EQ(r.width, 2400);
  EXPECT_EQ(r.height, 1440);
  applied = win.apply_viewport(gl_viewport);
  EXPECT_EQ(applied.x, 2400);
  EXPECT_EQ(applied.y, 1440);
  EXPECT_EQ(vp_w, 2400);
  EXPECT_EQ(vp_h, 1440);

  // Repeating the same scale or passing invalid scales does not resize or mutate scale.
  int resizes_before = r.resizes;
  EXPECT(!win.set_scale(1.25f));
  EXPECT(!win.set_scale(0.0f));
  EXPECT(!win.set_scale(-1.5f));
  EXPECT(!win.set_scale(17.0f));
  EXPECT(!win.set_scale(NAN));
  EXPECT(!win.set_scale(INFINITY));
  EXPECT_EQ(win.scale, 1.25f);
  EXPECT_EQ(r.resizes, resizes_before);

  // Unmaximizing at 1.5x restores logical 320x240 -> physical 480x360.
  EXPECT(win.set_scale(1.5f));
  EXPECT_EQ(r.width, 2880);
  EXPECT_EQ(r.height, 1728);
  win.suggest_configure(0, 0, StateActivated);
  EXPECT(win.configure((xdg_surface*)&r, 3, r.ack));
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);
  EXPECT_EQ(r.width, 480);
  EXPECT_EQ(r.height, 360);
  applied = win.apply_viewport(gl_viewport);
  EXPECT_EQ(applied.x, 480);
  EXPECT_EQ(applied.y, 360);

  // Rounding and clamping edges for scale_buffer_dim.
  EXPECT_EQ(scale_buffer_dim(321, 1.5f), 482);
  EXPECT_EQ(scale_buffer_dim(241, 1.5f), 362);
  EXPECT_EQ(scale_buffer_dim(1, 0.25f), 1);
  EXPECT_EQ(scale_buffer_dim(0, 2.0f), 0);
  EXPECT_EQ(scale_buffer_dim(-5, 2.0f), 0);
  EXPECT_EQ(scale_buffer_dim(INT32_MAX, 2.0f), INT32_MAX);
}

TEST(wayland_window_nonpositive_initial_size_restore) {
  // Case 1: (0, 0) initial -> maximized (1920, 1152) -> unmaximized (0, 0) keeps 1920x1152 in sync with native.
  {
    Recorder r;
    ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 0, 0);
    win.suggest_configure(1920, 1152, StateMaximized | StateActivated);
    EXPECT(win.configure((xdg_surface*)&r, 1, r.ack));
    EXPECT_EQ(win.width, 1920);
    EXPECT_EQ(win.height, 1152);
    EXPECT_EQ(r.width, 1920);
    EXPECT_EQ(r.height, 1152);

    win.suggest_configure(0, 0, StateActivated);
    EXPECT(win.configure((xdg_surface*)&r, 2, r.ack));
    EXPECT(!win.maximized());
    EXPECT_EQ(win.width, 1920);
    EXPECT_EQ(win.height, 1152);
    EXPECT_EQ(win.buffer_size().x, r.width);
    EXPECT_EQ(win.buffer_size().y, r.height);
    EXPECT_EQ(win.floating_width, 1920);
    EXPECT_EQ(win.floating_height, 1152);
  }

  // Case 2: (0, 240) initial -> maximized (1920, 1152) -> unmaximized (0, 0) restores height 240 and keeps width 1920.
  {
    Recorder r;
    ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 0, 240);
    win.suggest_configure(1920, 1152, StateMaximized | StateActivated);
    EXPECT(win.configure((xdg_surface*)&r, 1, r.ack));
    EXPECT_EQ(r.width, 1920);
    EXPECT_EQ(r.height, 1152);

    win.suggest_configure(0, 0, StateActivated);
    EXPECT(win.configure((xdg_surface*)&r, 2, r.ack));
    EXPECT(!win.maximized());
    EXPECT_EQ(win.width, 1920);
    EXPECT_EQ(win.height, 240);
    EXPECT_EQ(r.width, 1920);
    EXPECT_EQ(r.height, 240);
    EXPECT_EQ(win.buffer_size().x, 1920);
    EXPECT_EQ(win.buffer_size().y, 240);
    EXPECT_EQ(win.floating_width, 1920);
    EXPECT_EQ(win.floating_height, 240);
  }

  // Case 3: per-axis maximized fallback when fullscreen exits back to maximized with (0, 0).
  {
    Recorder r;
    ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 0, 240);
    win.suggest_configure(0, 1152, StateMaximized | StateActivated);
    EXPECT(!win.configure((xdg_surface*)&r, 1, r.ack));
    win.suggest_configure(1920, 1200, StateFullscreen | StateActivated);
    EXPECT(win.configure((xdg_surface*)&r, 2, r.ack));
    EXPECT_EQ(r.width, 1920);
    EXPECT_EQ(r.height, 1200);

    win.suggest_configure(0, 0, StateMaximized | StateActivated);
    EXPECT(win.configure((xdg_surface*)&r, 3, r.ack));
    EXPECT_EQ(win.width, 1920);
    EXPECT_EQ(win.height, 1152);
    EXPECT_EQ(r.width, 1920);
    EXPECT_EQ(r.height, 1152);
  }
}

TEST(wayland_window_tiled_states_preserve_floating) {
  Recorder r;
  ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 320, 240);
  EXPECT(win.configure((xdg_surface*)&r, 1, r.ack));

  // Snap to left/top/bottom tile (xdg-shell v2 states 5, 7, 8) -> unsnap restores 320x240.
  const u32 raw_tiled[] = {5, 7, 8, kXdgToplevelStateActivated};
  const u32 raw_act[] = {kXdgToplevelStateActivated};
  win.suggest_configure(960, 1152, raw_tiled, IW_COUNT(raw_tiled));
  EXPECT(win.configure((xdg_surface*)&r, 2, r.ack));
  EXPECT(win.tiled());
  EXPECT(!win.maximized());
  EXPECT(!win.fullscreen());
  EXPECT_EQ(win.width, 960);
  EXPECT_EQ(win.height, 1152);
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);

  win.suggest_configure(0, 0, raw_act, IW_COUNT(raw_act));
  EXPECT(win.configure((xdg_surface*)&r, 3, r.ack));
  EXPECT(!win.tiled());
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);
  EXPECT_EQ(r.width, 320);
  EXPECT_EQ(r.height, 240);

  // Every individual tiled edge (5..8) preserves floating size across unsnap.
  for (u32 edge = 5; edge <= 8; ++edge) {
    const u32 raw_edge[] = {edge, kXdgToplevelStateActivated};
    win.suggest_configure(960, 576, raw_edge, IW_COUNT(raw_edge));
    EXPECT(win.configure((xdg_surface*)&r, 10 + edge, r.ack));
    EXPECT(win.tiled());
    EXPECT_EQ(win.floating_width, 320);
    EXPECT_EQ(win.floating_height, 240);
    win.suggest_configure(0, 0, raw_act, IW_COUNT(raw_act));
    EXPECT(win.configure((xdg_surface*)&r, 20 + edge, r.ack));
    EXPECT(!win.tiled());
    EXPECT_EQ(win.width, 320);
    EXPECT_EQ(win.height, 240);
  }

  // Tiled -> fullscreen -> unfullscreen -> unsnap never clobbers saved floating size.
  const u32 raw_fs[] = {kXdgToplevelStateFullscreen, kXdgToplevelStateActivated};
  win.suggest_configure(960, 1152, raw_tiled, IW_COUNT(raw_tiled));
  EXPECT(win.configure((xdg_surface*)&r, 30, r.ack));
  win.suggest_configure(1920, 1200, raw_fs, IW_COUNT(raw_fs));
  EXPECT(win.configure((xdg_surface*)&r, 31, r.ack));
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  win.suggest_configure(960, 1152, raw_tiled, IW_COUNT(raw_tiled));
  EXPECT(win.configure((xdg_surface*)&r, 32, r.ack));
  EXPECT(win.tiled());
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  win.suggest_configure(0, 0, raw_act, IW_COUNT(raw_act));
  EXPECT(win.configure((xdg_surface*)&r, 33, r.ack));
  EXPECT(!win.tiled());
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);
}

#if IW_OS_LINUX
namespace live_wayland {

struct wl_display;
struct wl_proxy;
struct wl_array {
  usize size;
  usize alloc;
  void* data;
};
struct wl_message {
  const char* name;
  const char* signature;
  const struct wl_interface** types;
};
struct wl_interface {
  const char* name;
  int version;
  int method_count;
  const wl_message* methods;
  int event_count;
  const wl_message* events;
};

using ConnectFn = wl_display* (*)(const char*);
using DisconnectFn = void (*)(wl_display*);
using RoundtripFn = int (*)(wl_display*);
using DispatchPendingFn = int (*)(wl_display*);
using PrepareReadFn = int (*)(wl_display*);
using ReadEventsFn = int (*)(wl_display*);
using CancelReadFn = void (*)(wl_display*);
using FlushFn = int (*)(wl_display*);
using GetFdFn = int (*)(wl_display*);
using MarshalFn = void (*)(wl_proxy*, u32, ...);
using MarshalCtorFn = wl_proxy* (*)(wl_proxy*, u32, const wl_interface*, ...);
using MarshalCtorVerFn = wl_proxy* (*)(wl_proxy*, u32, const wl_interface*, u32, ...);
using AddListenerFn = int (*)(wl_proxy*, void (**)(void), void*);
using DestroyFn = void (*)(wl_proxy*);

struct Client {
  void* lib = nullptr;
  ConnectFn connect = nullptr;
  DisconnectFn disconnect = nullptr;
  RoundtripFn roundtrip = nullptr;
  DispatchPendingFn dispatch_pending = nullptr;
  PrepareReadFn prepare_read = nullptr;
  ReadEventsFn read_events = nullptr;
  CancelReadFn cancel_read = nullptr;
  FlushFn flush = nullptr;
  GetFdFn get_fd = nullptr;
  MarshalFn marshal = nullptr;
  MarshalCtorFn marshal_ctor = nullptr;
  MarshalCtorVerFn marshal_ctor_ver = nullptr;
  AddListenerFn add_listener = nullptr;
  DestroyFn destroy = nullptr;
  const wl_interface* registry_iface = nullptr;
  const wl_interface* compositor_iface = nullptr;
  const wl_interface* surface_iface = nullptr;

  bool load() {
    lib = dlopen("libwayland-client.so.0", RTLD_LOCAL | RTLD_NOW);
    if (!lib) return false;
    connect = (ConnectFn)dlsym(lib, "wl_display_connect");
    disconnect = (DisconnectFn)dlsym(lib, "wl_display_disconnect");
    roundtrip = (RoundtripFn)dlsym(lib, "wl_display_roundtrip");
    dispatch_pending = (DispatchPendingFn)dlsym(lib, "wl_display_dispatch_pending");
    prepare_read = (PrepareReadFn)dlsym(lib, "wl_display_prepare_read");
    read_events = (ReadEventsFn)dlsym(lib, "wl_display_read_events");
    cancel_read = (CancelReadFn)dlsym(lib, "wl_display_cancel_read");
    flush = (FlushFn)dlsym(lib, "wl_display_flush");
    get_fd = (GetFdFn)dlsym(lib, "wl_display_get_fd");
    marshal = (MarshalFn)dlsym(lib, "wl_proxy_marshal");
    marshal_ctor = (MarshalCtorFn)dlsym(lib, "wl_proxy_marshal_constructor");
    marshal_ctor_ver = (MarshalCtorVerFn)dlsym(lib, "wl_proxy_marshal_constructor_versioned");
    add_listener = (AddListenerFn)dlsym(lib, "wl_proxy_add_listener");
    destroy = (DestroyFn)dlsym(lib, "wl_proxy_destroy");
    registry_iface = (const wl_interface*)dlsym(lib, "wl_registry_interface");
    compositor_iface = (const wl_interface*)dlsym(lib, "wl_compositor_interface");
    surface_iface = (const wl_interface*)dlsym(lib, "wl_surface_interface");
    return connect && disconnect && roundtrip && dispatch_pending && prepare_read && read_events && cancel_read && flush &&
           get_fd && marshal && marshal_ctor && marshal_ctor_ver && add_listener && destroy && registry_iface &&
           compositor_iface && surface_iface;
  }
};

static Client g_wl;

static const wl_interface* kNullTypes[4] = {nullptr, nullptr, nullptr, nullptr};
static wl_interface g_xdg_positioner_iface = {"xdg_positioner", 1, 0, nullptr, 0, nullptr};
static wl_interface g_xdg_popup_iface = {"xdg_popup", 1, 0, nullptr, 0, nullptr};
extern wl_interface g_xdg_surface_iface;
extern wl_interface g_xdg_toplevel_iface;
static const wl_interface* kWmBaseCreatePosTypes[1] = {&g_xdg_positioner_iface};
static const wl_interface* kWmBaseGetSurfTypes[2] = {&g_xdg_surface_iface, nullptr};
static const wl_message g_xdg_wm_base_reqs[] = {
    {"destroy", "", kNullTypes},
    {"create_positioner", "n", kWmBaseCreatePosTypes},
    {"get_xdg_surface", "no", kWmBaseGetSurfTypes},
    {"pong", "u", kNullTypes},
};
static const wl_message g_xdg_wm_base_evts[] = {{"ping", "u", kNullTypes}};
static wl_interface g_xdg_wm_base_iface = {"xdg_wm_base", 1, 4, g_xdg_wm_base_reqs, 1, g_xdg_wm_base_evts};
static const wl_interface* kSurfGetToplevelTypes[1] = {&g_xdg_toplevel_iface};
static const wl_interface* kSurfGetPopupTypes[3] = {&g_xdg_popup_iface, &g_xdg_surface_iface, &g_xdg_positioner_iface};
static const wl_message g_xdg_surface_reqs[] = {
    {"destroy", "", kNullTypes},
    {"get_toplevel", "n", kSurfGetToplevelTypes},
    {"get_popup", "n?oo", kSurfGetPopupTypes},
    {"set_window_geometry", "iiii", kNullTypes},
    {"ack_configure", "u", kNullTypes},
};
static const wl_message g_xdg_surface_evts[] = {{"configure", "u", kNullTypes}};
wl_interface g_xdg_surface_iface = {"xdg_surface", 1, 5, g_xdg_surface_reqs, 1, g_xdg_surface_evts};
static const wl_message g_xdg_toplevel_reqs[] = {
    {"destroy", "", kNullTypes},          {"set_parent", "?o", kNullTypes},         {"set_title", "s", kNullTypes},
    {"set_app_id", "s", kNullTypes},      {"show_window_menu", "ouii", kNullTypes}, {"move", "ou", kNullTypes},
    {"resize", "ouu", kNullTypes},        {"set_max_size", "ii", kNullTypes},       {"set_min_size", "ii", kNullTypes},
    {"set_maximized", "", kNullTypes},    {"unset_maximized", "", kNullTypes},      {"set_fullscreen", "?o", kNullTypes},
    {"unset_fullscreen", "", kNullTypes}, {"set_minimized", "", kNullTypes},
};
static const wl_message g_xdg_toplevel_evts[] = {{"configure", "iia", kNullTypes}, {"close", "", kNullTypes}};
wl_interface g_xdg_toplevel_iface = {"xdg_toplevel", 1, 14, g_xdg_toplevel_reqs, 2, g_xdg_toplevel_evts};

struct Session {
  wl_proxy* compositor = nullptr;
  wl_proxy* wm_base = nullptr;
  u32 compositor_ver = 0;
  ToplevelWindow* win = nullptr;
  int configures = 0;
};

static void on_global(void* data, wl_proxy* reg, u32 name, const char* iface, u32 ver) {
  auto* s = (Session*)data;
  if (strcmp(iface, "wl_compositor") == 0) {
    u32 v = ver < 4 ? ver : 4;
    s->compositor_ver = v;
    s->compositor = g_wl.marshal_ctor_ver(reg, 0, g_wl.compositor_iface, v, name, iface, v, nullptr);
  } else if (strcmp(iface, "xdg_wm_base") == 0) {
    s->wm_base = g_wl.marshal_ctor_ver(reg, 0, &g_xdg_wm_base_iface, 1, name, iface, 1, nullptr);
  }
}
static void on_global_remove(void*, wl_proxy*, u32) {}
static void on_wm_ping(void*, wl_proxy* wm, u32 serial) { g_wl.marshal(wm, 3, serial); }
static void on_toplevel_configure(void* data, wl_proxy*, i32 w, i32 h, wl_array* states) {
  auto* s = (Session*)data;
  s->win->suggest_configure(w, h, (const u32*)states->data, states->size / sizeof(u32));
}
static void on_toplevel_close(void*, wl_proxy*) {}
static void ack_xdg_surface(xdg_surface* role, u32 serial) { g_wl.marshal((wl_proxy*)role, 4, serial); }
static void on_surface_configure(void* data, wl_proxy* role, u32 serial) {
  auto* s = (Session*)data;
  s->win->configure((xdg_surface*)role, serial, ack_xdg_surface);
  ++s->configures;
}

static i64 monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (i64)ts.tv_sec * 1000 + (i64)(ts.tv_nsec / 1000000);
}

template<typename Api, typename PollFn, typename NowFn, typename Pred>
static bool pump_until_with(Api& api, wl_display* dpy, PollFn&& poll_fn, NowFn&& now_fn, Pred&& done, i64 timeout_ms) {
  int fd = api.get_fd(dpy);
  if (fd < 0) return false;
  i64 deadline = now_fn() + timeout_ms;
  for (;;) {
    while (api.prepare_read(dpy) != 0) {
      if (api.dispatch_pending(dpy) < 0) return false;
    }
    if (done()) {
      api.cancel_read(dpy);
      break;
    }
    int flushed = api.flush(dpy);
    int flush_err = flushed < 0 ? errno : 0;
    if (flushed < 0 && flush_err != EAGAIN) {
      api.cancel_read(dpy);
      return false;
    }
    i64 remaining = deadline - now_fn();
    if (remaining <= 0) {
      api.cancel_read(dpy);
      return false;
    }
    short events = (flushed < 0 && flush_err == EAGAIN) ? (short)(POLLIN | POLLOUT) : (short)POLLIN;
    pollfd pfd{fd, events, 0};
    int wait_ms = remaining > 150 ? 150 : (int)remaining;
    int pr = poll_fn(&pfd, 1, wait_ms);
    if (pr < 0) {
      int err = errno;
      api.cancel_read(dpy);
      if (err == EINTR) continue;
      return false;
    }
    if (pr == 0) {
      api.cancel_read(dpy);
      continue;
    }
    if (pfd.revents & POLLIN) {
      if (api.read_events(dpy) < 0) return false;
      if (api.dispatch_pending(dpy) < 0) return false;
    } else {
      api.cancel_read(dpy);
      if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return false;
    }
  }
  if (api.roundtrip(dpy) < 0) return false;
  return done();
}

template<typename Pred>
static bool pump_until(wl_display* dpy, Pred&& done, i64 timeout_ms = 3000) {
  return pump_until_with(g_wl, dpy, ::poll, monotonic_ms, done, timeout_ms);
}

}  // namespace live_wayland

TEST(wayland_window_live_pump_errors_and_predicate) {
  using namespace live_wayland;

  struct FakeWl {
    int fd = 7;
    int prepare_result = 0;
    int dispatch_result = 0;
    int flush_result = 0;
    int flush_errno = 0;
    int read_result = 0;
    int roundtrip_result = 0;
    int dispatches = 0;
    int cancels = 0;
    int reads = 0;
    void (*on_dispatch)(FakeWl*) = nullptr;

    int get_fd(wl_display*) { return fd; }
    int prepare_read(wl_display*) { return prepare_result; }
    int dispatch_pending(wl_display*) {
      ++dispatches;
      if (on_dispatch) on_dispatch(this);
      return dispatch_result;
    }
    int flush(wl_display*) {
      if (flush_result < 0) errno = flush_errno;
      return flush_result;
    }
    int read_events(wl_display*) {
      ++reads;
      return read_result;
    }
    void cancel_read(wl_display*) { ++cancels; }
    int roundtrip(wl_display*) { return roundtrip_result; }
  };

  // 1. dispatch_pending failure aborts immediately instead of spinning in prepare_read.
  {
    FakeWl wl;
    wl.prepare_result = -1;
    wl.dispatch_result = -1;
    i64 now = 0;
    auto poll_never = [](pollfd*, nfds_t, int) { return 0; };
    auto clock = [&] { return now; };
    EXPECT(!pump_until_with(wl, nullptr, poll_never, clock, [] { return false; }, 1000));
    EXPECT_EQ(wl.dispatches, 1);
  }

  // 2. Non-EAGAIN flush error cancels the pending read and aborts.
  {
    FakeWl wl;
    wl.flush_result = -1;
    wl.flush_errno = EPIPE;
    i64 now = 0;
    auto poll_never = [](pollfd*, nfds_t, int) { return 0; };
    auto clock = [&] { return now; };
    EXPECT(!pump_until_with(wl, nullptr, poll_never, clock, [] { return false; }, 1000));
    EXPECT_EQ(wl.cancels, 1);
  }

  // 3. read_events failure aborts without double-canceling.
  {
    FakeWl wl;
    wl.read_result = -1;
    i64 now = 0;
    auto poll_in = [](pollfd* pfd, nfds_t, int) {
      pfd->revents = POLLIN;
      return 1;
    };
    auto clock = [&] { return now; };
    EXPECT(!pump_until_with(wl, nullptr, poll_in, clock, [] { return false; }, 1000));
    EXPECT_EQ(wl.reads, 1);
    EXPECT_EQ(wl.cancels, 0);
  }

  // 4. Async activation configure before maximized configure: predicate waits for maximized().
  {
    Recorder r;
    ToplevelWindow win({r.create, r.resize, r.destroy}, (wl_surface*)&r, 320, 240);
    EXPECT(win.configure((xdg_surface*)&r, 1, r.ack));

    struct Script {
      Recorder* rec;
      ToplevelWindow* win;
      int step = 0;
    } sc{&r, &win, 0};

    struct ScriptWl : FakeWl {
      Script* sc = nullptr;
      int dispatch_pending(wl_display*) {
        ++dispatches;
        ++sc->step;
        if (sc->step == 1) {
          sc->win->suggest_configure(320, 240, StateActivated);
          sc->win->configure((xdg_surface*)sc->rec, 2, Recorder::ack);
        } else if (sc->step == 2) {
          sc->win->suggest_configure(1920, 1152, StateMaximized | StateActivated);
          sc->win->configure((xdg_surface*)sc->rec, 3, Recorder::ack);
        }
        return 0;
      }
    } wl;
    wl.sc = &sc;
    i64 now = 0;
    auto poll_in = [&](pollfd* pfd, nfds_t, int) {
      now += 10;
      pfd->revents = POLLIN;
      return 1;
    };
    auto clock = [&] { return now; };
    EXPECT(pump_until_with(wl, nullptr, poll_in, clock, [&] { return win.maximized(); }, 1000));
    EXPECT_EQ(sc.step, 2);
    EXPECT(win.maximized());
    EXPECT_EQ(win.width, 1920);
    EXPECT_EQ(win.height, 1152);
  }

  // 5. Monotonic deadline expires cleanly when predicate never becomes true.
  {
    FakeWl wl;
    i64 now = 1000;
    auto poll_timeout = [&](pollfd*, nfds_t, int wait_ms) {
      now += wait_ms;
      return 0;
    };
    auto clock = [&] { return now; };
    EXPECT(!pump_until_with(wl, nullptr, poll_timeout, clock, [] { return false; }, 250));
    EXPECT(now >= 1250);
    EXPECT(wl.cancels >= 2);
  }
}

ISOLATED_TEST(wayland_window_live_unmaximize_and_egl_viewport) {
  using namespace live_wayland;
  // Only a private compositor started by the fixture, never a shared desktop.
  const char* fixture = getenv("IW_PRIVATE_WAYLAND_FIXTURE");
  if (!fixture || strcmp(fixture, "1") != 0) {
    return test::skip("requires IW_PRIVATE_WAYLAND_FIXTURE=1 on a private compositor");
  }
  const char* wayland_display = getenv("WAYLAND_DISPLAY");
  if (!wayland_display || !*wayland_display) return test::skip("WAYLAND_DISPLAY not set");
  if (!g_wl.load()) return test::skip("libwayland-client.so.0 unavailable");
  kWmBaseGetSurfTypes[1] = g_wl.surface_iface;

  WindowLibrary egl_win_lib;
  if (!egl_win_lib.load()) return test::skip("libwayland-egl.so.1 unavailable");

  void* egl = dlopen("libEGL.so.1", RTLD_LOCAL | RTLD_NOW);
  if (!egl) return test::skip("libEGL.so.1 unavailable");

  using EGLDisplay = void*;
  using EGLConfig = void*;
  using EGLContext = void*;
  using EGLSurface = void*;
  using EGLint = i32;
  constexpr EGLint kEglSurfaceType = 0x3033, kEglWindowBit = 0x0004, kEglRenderableType = 0x3040;
  constexpr EGLint kEglOpenglBit = 0x0008, kEglRedSize = 0x3024, kEglGreenSize = 0x3023, kEglBlueSize = 0x3022;
  constexpr EGLint kEglNone = 0x3038, kEglOpenglApi = 0x30A2, kEglWidth = 0x3057, kEglHeight = 0x3056;
  constexpr EGLint kEglMajor = 0x3098, kEglMinor = 0x30FB, kEglProfileMask = 0x30FD, kEglCoreProfile = 0x0001;
  constexpr u32 kGlColorBufferBit = 0x4000, kGlRgba = 0x1908, kGlUnsignedByte = 0x1401;
  constexpr u32 kGlFramebuffer = 0x8D40, kGlReadFramebuffer = 0x8CA8, kGlDrawFramebuffer = 0x8CA9;
  constexpr u32 kGlColorAttachment0 = 0x8CE0, kGlRenderbuffer = 0x8D41, kGlRgba8 = 0x8058;
  constexpr u32 kGlNearest = 0x2600, kGlScissorTest = 0x0C11;

  auto eglGetDisplay = (EGLDisplay (*)(void*))dlsym(egl, "eglGetDisplay");
  auto eglInitialize = (u32 (*)(EGLDisplay, EGLint*, EGLint*))dlsym(egl, "eglInitialize");
  auto eglBindAPI = (u32 (*)(u32))dlsym(egl, "eglBindAPI");
  auto eglChooseConfig = (u32 (*)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*))dlsym(egl, "eglChooseConfig");
  auto eglCreateContext = (EGLContext (*)(EGLDisplay, EGLConfig, EGLContext, const EGLint*))dlsym(egl, "eglCreateContext");
  auto eglCreateWindowSurface = (EGLSurface (*)(EGLDisplay, EGLConfig, void*, const EGLint*))dlsym(egl, "eglCreateWindowSurface");
  auto eglMakeCurrent = (u32 (*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext))dlsym(egl, "eglMakeCurrent");
  auto eglSwapBuffers = (u32 (*)(EGLDisplay, EGLSurface))dlsym(egl, "eglSwapBuffers");
  auto eglQuerySurface = (u32 (*)(EGLDisplay, EGLSurface, EGLint, EGLint*))dlsym(egl, "eglQuerySurface");
  auto eglGetProcAddress = (void* (*)(const char*))dlsym(egl, "eglGetProcAddress");
  auto eglDestroySurface = (u32 (*)(EGLDisplay, EGLSurface))dlsym(egl, "eglDestroySurface");
  auto eglDestroyContext = (u32 (*)(EGLDisplay, EGLContext))dlsym(egl, "eglDestroyContext");
  auto eglTerminate = (u32 (*)(EGLDisplay))dlsym(egl, "eglTerminate");
  if (!eglGetDisplay || !eglInitialize || !eglBindAPI || !eglChooseConfig || !eglCreateContext || !eglCreateWindowSurface ||
      !eglMakeCurrent || !eglSwapBuffers || !eglQuerySurface || !eglGetProcAddress || !eglDestroySurface || !eglDestroyContext ||
      !eglTerminate) {
    return test::skip("EGL entry points unavailable");
  }

  wl_display* dpy = g_wl.connect(nullptr);
  if (!dpy) return test::skip("wl_display_connect failed");

  struct WaylandGuard {
    wl_display* dpy = nullptr;
    wl_proxy* reg = nullptr;
    wl_proxy* compositor = nullptr;
    wl_proxy* wm_base = nullptr;
    wl_proxy* surf = nullptr;
    wl_proxy* xdg_surf = nullptr;
    wl_proxy* toplevel = nullptr;
    ~WaylandGuard() {
      if (toplevel) {
        g_wl.marshal(toplevel, 0);
        g_wl.destroy(toplevel);
      }
      if (xdg_surf) {
        g_wl.marshal(xdg_surf, 0);
        g_wl.destroy(xdg_surf);
      }
      if (surf) {
        g_wl.marshal(surf, 0);
        g_wl.destroy(surf);
      }
      if (wm_base) {
        g_wl.marshal(wm_base, 0);
        g_wl.destroy(wm_base);
      }
      if (compositor) g_wl.destroy(compositor);
      if (reg) g_wl.destroy(reg);
      if (dpy) g_wl.disconnect(dpy);
    }
  } wg{dpy};

  Session st{};
  wg.reg = g_wl.marshal_ctor((wl_proxy*)dpy, 1, g_wl.registry_iface, nullptr);
  void (*reg_l[2])(void) = {(void (*)(void))on_global, (void (*)(void))on_global_remove};
  g_wl.add_listener(wg.reg, reg_l, &st);
  g_wl.roundtrip(dpy);
  wg.compositor = st.compositor;
  wg.wm_base = st.wm_base;
  if (!wg.compositor || !wg.wm_base) {
    return test::skip("Wayland compositor missing wl_compositor or xdg_wm_base");
  }
  void (*wm_l[1])(void) = {(void (*)(void))on_wm_ping};
  g_wl.add_listener(wg.wm_base, wm_l, &st);

  wg.surf = g_wl.marshal_ctor(wg.compositor, 0, g_wl.surface_iface, nullptr);
  wg.xdg_surf = g_wl.marshal_ctor(wg.wm_base, 2, &g_xdg_surface_iface, nullptr, wg.surf);
  wg.toplevel = g_wl.marshal_ctor(wg.xdg_surf, 1, &g_xdg_toplevel_iface, nullptr);

  // Destruction order: EglGuard -> ToplevelWindow -> WaylandGuard.
  ToplevelWindow win(egl_win_lib.api, (wl_surface*)wg.surf, 320, 240);
  st.win = &win;
  void (*xs_l[1])(void) = {(void (*)(void))on_surface_configure};
  g_wl.add_listener(wg.xdg_surf, xs_l, &st);
  void (*xt_l[2])(void) = {(void (*)(void))on_toplevel_configure, (void (*)(void))on_toplevel_close};
  g_wl.add_listener(wg.toplevel, xt_l, &st);
  g_wl.marshal(wg.surf, 6);  // wl_surface.commit
  REQUIRE(pump_until(dpy, [&] { return st.configures >= 1; }));
  REQUIRE(win.native != nullptr);
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);

  struct EglGuard {
    EGLDisplay edpy = nullptr;
    EGLContext ctx = nullptr;
    EGLSurface esurf = nullptr;
    u32 (*make_current)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = nullptr;
    u32 (*destroy_surface)(EGLDisplay, EGLSurface) = nullptr;
    u32 (*destroy_context)(EGLDisplay, EGLContext) = nullptr;
    u32 (*terminate)(EGLDisplay) = nullptr;
    ~EglGuard() {
      if (edpy) {
        if (make_current) make_current(edpy, nullptr, nullptr, nullptr);
        if (esurf && destroy_surface) destroy_surface(edpy, esurf);
        if (ctx && destroy_context) destroy_context(edpy, ctx);
        if (terminate) terminate(edpy);
      }
    }
  } eg{nullptr, nullptr, nullptr, eglMakeCurrent, eglDestroySurface, eglDestroyContext, eglTerminate};

  eg.edpy = eglGetDisplay(dpy);
  EGLint maj = 0, min = 0;
  if (!eg.edpy || !eglInitialize(eg.edpy, &maj, &min) || !eglBindAPI(kEglOpenglApi)) {
    return test::skip("EGL OpenGL display unavailable");
  }
  EGLint cfg_attr[] = {
      kEglSurfaceType, kEglWindowBit, kEglRenderableType, kEglOpenglBit, kEglRedSize, 8, kEglGreenSize, 8, kEglBlueSize, 8,
      kEglNone};
  EGLConfig cfg = nullptr;
  EGLint ncfg = 0;
  EGLint ctx_attr[] = {kEglMajor, 3, kEglMinor, 3, kEglProfileMask, kEglCoreProfile, kEglNone};
  if (!eglChooseConfig(eg.edpy, cfg_attr, &cfg, 1, &ncfg) || ncfg < 1 ||
      !(eg.ctx = eglCreateContext(eg.edpy, cfg, nullptr, ctx_attr)) ||
      !(eg.esurf = eglCreateWindowSurface(eg.edpy, cfg, win.native, nullptr)) ||
      !eglMakeCurrent(eg.edpy, eg.esurf, eg.esurf, eg.ctx)) {
    return test::skip("EGL OpenGL 3.3 Core context unavailable");
  }
  EGLDisplay edpy = eg.edpy;
  EGLSurface esurf = eg.esurf;
  wl_proxy* surf = wg.surf;
  wl_proxy* toplevel = wg.toplevel;

  auto glViewport = (void (*)(i32, i32, i32, i32))eglGetProcAddress("glViewport");
  auto glClearColor = (void (*)(f32, f32, f32, f32))eglGetProcAddress("glClearColor");
  auto glClear = (void (*)(u32))eglGetProcAddress("glClear");
  auto glFinish = (void (*)(void))eglGetProcAddress("glFinish");
  auto glGetError = (u32 (*)(void))eglGetProcAddress("glGetError");
  auto glReadPixels = (void (*)(i32, i32, i32, i32, u32, u32, void*))eglGetProcAddress("glReadPixels");
  auto glDisable = (void (*)(u32))eglGetProcAddress("glDisable");
  auto glGenFramebuffers = (void (*)(i32, u32*))eglGetProcAddress("glGenFramebuffers");
  auto glBindFramebuffer = (void (*)(u32, u32))eglGetProcAddress("glBindFramebuffer");
  auto glGenRenderbuffers = (void (*)(i32, u32*))eglGetProcAddress("glGenRenderbuffers");
  auto glBindRenderbuffer = (void (*)(u32, u32))eglGetProcAddress("glBindRenderbuffer");
  auto glRenderbufferStorage = (void (*)(u32, u32, i32, i32))eglGetProcAddress("glRenderbufferStorage");
  auto glFramebufferRenderbuffer = (void (*)(u32, u32, u32, u32))eglGetProcAddress("glFramebufferRenderbuffer");
  auto glBlitFramebuffer = (void (*)(i32, i32, i32, i32, i32, i32, i32, i32, u32, u32))eglGetProcAddress("glBlitFramebuffer");
  auto glDeleteFramebuffers = (void (*)(i32, const u32*))eglGetProcAddress("glDeleteFramebuffers");
  auto glDeleteRenderbuffers = (void (*)(i32, const u32*))eglGetProcAddress("glDeleteRenderbuffers");
  REQUIRE(glViewport && glClearColor && glClear && glFinish && glGetError && glReadPixels && glDisable && glGenFramebuffers &&
          glBindFramebuffer && glGenRenderbuffers && glBindRenderbuffer && glRenderbufferStorage && glFramebufferRenderbuffer &&
          glBlitFramebuffer && glDeleteFramebuffers && glDeleteRenderbuffers);

  // Map initial 320x240 floating surface.
  win.apply_viewport(glViewport);
  glClearColor(1.0f, 0.0f, 0.0f, 1.0f);
  glClear(kGlColorBufferBit);
  EXPECT(eglSwapBuffers(edpy, esurf) != 0);
  g_wl.roundtrip(dpy);

  // 1. Maximize: verify immediate GL presentation using ToplevelWindow::buffer_size()
  //    even while pre-draw eglQuerySurface still holds the pre-resize 320x240 size.
  g_wl.marshal(toplevel, 9);  // set_maximized
  REQUIRE(pump_until(dpy, [&] { return win.maximized(); }));
  EXPECT(win.maximized());
  EXPECT(win.width > 320 && win.height > 240);
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);

  EGLint pre_qw = 0, pre_qh = 0;
  eglQuerySurface(edpy, esurf, kEglWidth, &pre_qw);
  eglQuerySurface(edpy, esurf, kEglHeight, &pre_qh);
  V2i max_px = win.buffer_size();
  if (test::verbose()) {
    printf("    maximize pre-draw eglQuerySurface=(%d,%d), buffer_size=(%d,%d)\n", pre_qw, pre_qh, max_px.x, max_px.y);
  }

  u32 fbo = 0, rbo = 0;
  glGenFramebuffers(1, &fbo);
  glGenRenderbuffers(1, &rbo);
  glBindRenderbuffer(kGlRenderbuffer, rbo);
  glRenderbufferStorage(kGlRenderbuffer, kGlRgba8, max_px.x, max_px.y);
  glBindFramebuffer(kGlFramebuffer, fbo);
  glFramebufferRenderbuffer(kGlFramebuffer, kGlColorAttachment0, kGlRenderbuffer, rbo);
  win.apply_viewport(glViewport);
  glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
  glClear(kGlColorBufferBit);
  glDisable(kGlScissorTest);
  glBindFramebuffer(kGlReadFramebuffer, fbo);
  glBindFramebuffer(kGlDrawFramebuffer, 0);
  glBlitFramebuffer(0, 0, max_px.x, max_px.y, 0, max_px.y, max_px.x, 0, kGlColorBufferBit, kGlNearest);
  glFinish();
  EXPECT_EQ(glGetError(), 0u);
  EGLint qw = 0, qh = 0;
  eglQuerySurface(edpy, esurf, kEglWidth, &qw);
  eglQuerySurface(edpy, esurf, kEglHeight, &qh);
  EXPECT_EQ(qw, max_px.x);
  EXPECT_EQ(qh, max_px.y);
  glBindFramebuffer(kGlReadFramebuffer, 0);
  u8 px[4] = {};
  glReadPixels(max_px.x - 10, max_px.y - 10, 1, 1, kGlRgba, kGlUnsignedByte, px);
  EXPECT_EQ(px[0], 0u);
  EXPECT_EQ(px[1], 255u);
  EXPECT_EQ(px[2], 0u);
  EXPECT(eglSwapBuffers(edpy, esurf) != 0);
  glDeleteFramebuffers(1, &fbo);
  glDeleteRenderbuffers(1, &rbo);
  g_wl.roundtrip(dpy);

  // 2. Unmaximize: compositor sends (0, 0, [ACTIVATED]) -> restores 320x240.
  g_wl.marshal(toplevel, 10);  // unset_maximized
  REQUIRE(pump_until(dpy, [&] { return !win.maximized(); }));
  EXPECT(!win.maximized());
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);
  glBindFramebuffer(kGlFramebuffer, 0);
  win.apply_viewport(glViewport);
  glClearColor(0.0f, 0.0f, 1.0f, 1.0f);
  glClear(kGlColorBufferBit);
  glFinish();
  EXPECT_EQ(glGetError(), 0u);
  eglQuerySurface(edpy, esurf, kEglWidth, &qw);
  eglQuerySurface(edpy, esurf, kEglHeight, &qh);
  EXPECT_EQ(qw, 320);
  EXPECT_EQ(qh, 240);
  memset(px, 0, sizeof(px));
  glReadPixels(310, 230, 1, 1, kGlRgba, kGlUnsignedByte, px);
  EXPECT_EQ(px[0], 0u);
  EXPECT_EQ(px[1], 0u);
  EXPECT_EQ(px[2], 255u);
  EXPECT(eglSwapBuffers(edpy, esurf) != 0);
  g_wl.roundtrip(dpy);

  // 3. Fullscreen -> unfullscreen restores 320x240.
  g_wl.marshal(toplevel, 11, nullptr);  // set_fullscreen(null)
  REQUIRE(pump_until(dpy, [&] { return win.fullscreen(); }));
  EXPECT(win.fullscreen());
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  win.apply_viewport(glViewport);
  glClear(kGlColorBufferBit);
  EXPECT(eglSwapBuffers(edpy, esurf) != 0);
  g_wl.roundtrip(dpy);

  g_wl.marshal(toplevel, 12);  // unset_fullscreen
  REQUIRE(pump_until(dpy, [&] { return !win.fullscreen(); }));
  EXPECT(!win.fullscreen());
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);
  win.apply_viewport(glViewport);
  glClear(kGlColorBufferBit);
  EXPECT(eglSwapBuffers(edpy, esurf) != 0);
  g_wl.roundtrip(dpy);

  // 4. Maximize -> fullscreen -> unfullscreen -> unmaximize preserves floating 320x240.
  g_wl.marshal(toplevel, 9);
  REQUIRE(pump_until(dpy, [&] { return win.maximized(); }));
  EXPECT(win.maximized());
  win.apply_viewport(glViewport);
  glClear(kGlColorBufferBit);
  EXPECT(eglSwapBuffers(edpy, esurf) != 0);
  g_wl.roundtrip(dpy);

  g_wl.marshal(toplevel, 11, nullptr);
  REQUIRE(pump_until(dpy, [&] { return win.fullscreen(); }));
  EXPECT(win.fullscreen());
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  win.apply_viewport(glViewport);
  glClear(kGlColorBufferBit);
  EXPECT(eglSwapBuffers(edpy, esurf) != 0);
  g_wl.roundtrip(dpy);

  g_wl.marshal(toplevel, 12);
  REQUIRE(pump_until(dpy, [&] { return !win.fullscreen() && win.maximized(); }));
  EXPECT(!win.fullscreen());
  EXPECT(win.maximized());
  EXPECT_EQ(win.floating_width, 320);
  EXPECT_EQ(win.floating_height, 240);
  win.apply_viewport(glViewport);
  glClear(kGlColorBufferBit);
  EXPECT(eglSwapBuffers(edpy, esurf) != 0);
  g_wl.roundtrip(dpy);

  g_wl.marshal(toplevel, 10);
  REQUIRE(pump_until(dpy, [&] { return !win.maximized(); }));
  EXPECT(!win.maximized());
  EXPECT_EQ(win.width, 320);
  EXPECT_EQ(win.height, 240);

  // 5. HiDPI 2x buffer scale: logical 320x240 -> physical 640x480 viewport and draw.
  if (st.compositor_ver >= 3) {
    g_wl.marshal(surf, 8, 2);  // wl_surface.set_buffer_scale(2)
    EXPECT(win.set_scale(2.0f));
    V2i hidpi_px = win.apply_viewport(glViewport);
    EXPECT_EQ(win.width, 320);
    EXPECT_EQ(win.height, 240);
    EXPECT_EQ(hidpi_px.x, 640);
    EXPECT_EQ(hidpi_px.y, 480);
    glClearColor(1.0f, 1.0f, 0.0f, 1.0f);
    glClear(kGlColorBufferBit);
    glFinish();
    EXPECT_EQ(glGetError(), 0u);
    eglQuerySurface(edpy, esurf, kEglWidth, &qw);
    eglQuerySurface(edpy, esurf, kEglHeight, &qh);
    EXPECT_EQ(qw, 640);
    EXPECT_EQ(qh, 480);
    memset(px, 0, sizeof(px));
    glReadPixels(630, 470, 1, 1, kGlRgba, kGlUnsignedByte, px);
    EXPECT_EQ(px[0], 255u);
    EXPECT_EQ(px[1], 255u);
    EXPECT_EQ(px[2], 0u);
    EXPECT(eglSwapBuffers(edpy, esurf) != 0);
    g_wl.roundtrip(dpy);
  }
}
#endif

}  // namespace iw::test_wayland_window
