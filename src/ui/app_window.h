#pragma once
// AppWindow: a UI (ui::Runtime) in a platform window, from startup to close.
//
//   int main() {
//     platform::init();
//     ui::AppWindow app;
//     app.open({.title = "Gallery", .width = 1200, .height = 800});
//     app.rt.mount(Gallery);
//     app.rt.theme.set_mode(ui::ThemeMode::System);  // light or dark as the system is, live
//     app.show();  // the first frame (the CPU rasterizer), then the window appears
//     return platform::run();
//   }
//
// Startup is the spike's (gpu/surface.h): the window shows its first frame drawn by the CPU
// rasterizer while the GPU device is created, then the GPU takes over (the runtime draws
// everything again on it). Frames run only when something asks: input that a handler, hover,
// focus or scrolling turned into work, state sets (Runtime::request_frame), timers, animations and
// overlay scrollbars fading out (Runtime::wake_at), resizes and exposes. An idle window uses no
// CPU (going idle, it gives the scratch arena's pages beyond 1 MB back to the OS). While something
// animates on screen, a GPU surface with vsync gets the next frame requested right after each one:
// its present waits for the display, so frames follow the refresh rate.
// Animations get no frames while the window does not show (Runtime::visible): minimized, fully
// covered by other windows, or on displays that are off. The window's occlusion is followed only
// while animations run or a component reads ui/window.h's use_window_visible
// (platform::window_track_occlusion), so a covered window with a spinner on screen uses no CPU either.
//
// Theme: show() passes the system theme (platform::system_theme) to the runtime before the first
// frame, and again on every EventKind::SystemTheme; apps that opted in (Theme::set_mode,
// set_root_classes) follow it in System mode, and reduced motion always does. The window chrome
// (title bar, its text, the border) takes the root's resolved theme colors whenever they change
// (Runtime::on_chrome -> platform::window_set_chrome), the first time before the window appears.
//
// Input: platform events go to the runtime (hit testing, DOM dispatch, focus, scrolling, text);
// the cursor follows what the pointer is over. Window events (resize, scale, expose, close, system
// theme) are handled here. Text controls get the window's input methods (composition at the caret,
// on only while one has focus) and the system clipboard (Runtime::text_input's host).
#include "gpu/surface.h"
#include "platform/platform.h"
#include "ui/runtime.h"

namespace iw::ui {

struct AppWindow final : platform::App {
  Runtime rt;
  platform::Window* window = nullptr;
  gpu::Surface* surface = nullptr;  // the backend: the CPU rasterizer until the GPU takes over
  platform::Cursor cursor = platform::Cursor::Arrow;  // the cursor shown
  // Called with every platform event before the runtime gets it; positions in UI logical px; true: consumed.
  Fn<bool(const platform::Event&)> on_event_first;
  // Animations get no frames while the window does not show (Runtime::visible). False: they run
  // regardless (benchmarks driving frames themselves).
  bool follow_visibility = true;
  // The platform's accessibility bridge (ui/a11y.h access_window_open). Null without an endpoint;
  // on Linux an explicitly configured bus can register the window before a client asks for its tree.
  void* access = nullptr;

  explicit AppWindow(const RuntimeOptions& o = {});
  ~AppWindow();
  AppWindow(const AppWindow&) = delete;
  AppWindow& operator=(const AppWindow&) = delete;

  // Creates the window and its surface (the GPU starts loading now) and sizes the runtime to the
  // window. Mount the UI next, then show(). The surface's changed callback is the window's own (the
  // runtime draws everything again on the new backend). False when the window cannot be created.
  bool open(const platform::WindowDesc& desc, const gpu::SurfaceOptions& surface = {});
  // Renders the first frame and shows the window (platform::window_show), with the system theme
  // and the window chrome applied first.
  void show(platform::ShowTiming* timing = nullptr);
  // Destroys the surface and the window; platform::run returns once every window is gone. The
  // runtime (and the mounted UI) stays until the AppWindow is destroyed.
  void close();
  // Requests a frame when the runtime has work (after input or changes made outside a frame).
  void schedule();
  // Render at this device scale; 0 restores the window DPI. Input stays in UI logical pixels.
  void set_scale_override(f32 scale);
  // Records a Chrome trace (base/profile.h: the profiler zones of the frame pipeline) of the next
  // `frames` frames and writes it to path when the last one ends, or when the window closes. False
  // when profiling is on already.
  bool trace_frames(Str path, u32 frames);
  // What the UI asked of the window (ui/window.h window_command: TitleBar's buttons): the
  // platform's window_minimize, window_maximize, window_restore, window_request_close (Close then
  // closes, like the system's button), window_show_system_menu, window_set_fullscreen,
  // window_set_title_bar.
  void command(WindowCommand c, V2 at = {});

  void on_event(platform::Window* w, const platform::Event& e) override;
  void on_frame(platform::Window* w) override;
  bool handle_wake(platform::Window* w) override;

  // Internal.
  void sized();
  void update_cursor();
  void track_occlusion();
  bool tracking = false;  // the window's occlusion is followed (animations run)
  void end_trace();
  String trace_path;
  u32 trace_left = 0;
  bool tracing = false;
  // Animation frame pacing (on_frame): frames starting less than kQuickFrameNs after the previous
  // one, three in a row, mean the present does not wait for the display (until animations stop).
  static constexpr u64 kQuickFrameNs = 2'000'000;
  u64 last_frame_at = 0;
  u8 quick_frames = 0;
  bool unpaced = false;
 private:
  void dispatch_event(const platform::Event& e);
  void sync_window_frame();
  void sync_hit_regions(Slice<const platform::HitRegion> regions);
  f32 scale_override = 0;
  f32 ui_per_window = 1;
  bool* active_frame_ = nullptr;  // stack flag invalidated by close(), including destruction
};

}  // namespace iw::ui
