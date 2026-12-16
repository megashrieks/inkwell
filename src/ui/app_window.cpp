// AppWindow: a runtime in a platform window (see app_window.h).
#include "ui/app_window.h"
#include "platform/platform_util.h"
#include "ui/runtime_frame_batch.h"
#include "ui/a11y.h"
#include "ui/file_input_internal.h"
#include "ui/input_dispatch_internal.h"
#include "ui/images.h"
#if IW_OS_LINUX
#include "ui/a11y_atspi.cpp"
#endif

namespace iw::ui {

static Rect app_scaled_rect(Rect r, f32 k) { return {r.x0 * k, r.y0 * k, r.x1 * k, r.y1 * k}; }

void AppWindow::sync_window_frame() {
  platform::WindowFrame f = platform::window_frame(window);
  f.system_buttons = app_scaled_rect(f.system_buttons, ui_per_window);
  f.top_border *= ui_per_window;
  rt.set_window_frame(f);
}

void AppWindow::sync_hit_regions(Slice<const platform::HitRegion> regions) {
  if (!window) return;
  if (ui_per_window == 1 || !regions.len) {
    platform::window_set_hit_regions(window, regions);
    return;
  }
  ArenaScope scope(scratch());
  auto* scaled = arena_array<platform::HitRegion>(scratch(), regions.len);
  for (usize i = 0; i < regions.len; i++)
    scaled[i] = {app_scaled_rect(regions[i].rect, 1 / ui_per_window), regions[i].area};
  platform::window_set_hit_regions(window, {scaled, regions.len});
}

AppWindow::AppWindow(const RuntimeOptions& o) : rt(o) {
  AppWindow* self = this;
  rt.text_input.host.ime_rect = [self](Rect r) {
    if (self->window) platform::window_set_ime_rect(self->window, app_scaled_rect(r, 1 / self->ui_per_window));
  };
  rt.request_frame = [self] {
    if (self->window) platform::window_request_frame(self->window);
  };
  rt.on_chrome = [self](const platform::WindowChrome& c) {
    if (self->window) platform::window_set_chrome(self->window, c);
  };
  // Decoder threads finishing images wake the UI thread, which asks the windows for frames.
  images_set_waker([] { platform::post([] { images_wake(); }); });
  rt.on_hit_regions = [self](Slice<const platform::HitRegion> regions) {
    self->sync_hit_regions(regions);
  };
  rt.on_window_command = [self](WindowCommand c, V2 at) { self->command(c, at); };
}

AppWindow::~AppWindow() { close(); }

bool AppWindow::open(const platform::WindowDesc& desc, const gpu::SurfaceOptions& so) {
  window = platform::window_create(desc, this);
  if (!window) return false;
  rt.host_wake_slot = platform::util::runtime_wake_slot(window);
  gpu::SurfaceOptions o = so;
  AppWindow* self = this;
  o.changed = [self] {  // the GPU took over, or the CPU after a device loss: draw everything
    self->rt.backend_changed();
    if (self->window) platform::window_request_frame(self->window);
  };
  surface = gpu::surface_create(window, o);
  // Text controls: the window's input methods and the system clipboard.
  TextInputHost& h = rt.text_input.host;
  h.choose_file = [self](Fn<void(Str)> done) {
    // The platform callback's inline capture cannot fit another Fn. It owns this copy
    // until the one completion, even if close() has already invalidated the request.
    auto* saved = heap_new<Fn<void(Str)>>(done);
    platform::file_dialog({.parent = self->window}, [saved](const platform::FileDialogResult& r) {
      auto deliver = *saved;
      heap_delete(saved);
      deliver(r.error.empty() && r.paths.len ? r.paths[0] : Str{});
    });
  };
  h.ime_enabled = [self](bool on) {
    if (self->window) platform::window_set_ime_enabled(self->window, on);
  };
  h.ime_finish = [self](bool commit) {
    if (self->window) platform::window_ime_finish(self->window, commit);
  };
  h.clipboard_write = [](Str text, platform::Selection s) {
    platform::TransferData d;
    d.text = text;
    return platform::clipboard_write(d, s);
  };
  h.clipboard_read = [](Arena& a, Str* out, platform::Selection s) {
    platform::TransferData d;
    if (!platform::clipboard_read(a, &d, platform::FormatText, {}, s)) return false;
    *out = d.text;
    return true;
  };
  // Assistive technologies: the accessibility tree and the platform's providers, on their first request.
  access_window_open(this);
#if IW_OS_LINUX
  if (access) ((atspi::View*)access)->set_title(desc.title);
#endif
  sized();
  return true;
}

void AppWindow::show(platform::ShowTiming* timing) {
  if (!window) return;
  // The theme is decided before the first frame: no flash of the other one. The first frame (on
  // Windows while the window is cloaked, on macOS before it is ordered front) reports the chrome,
  // so the window appears with it. X11 maps the window before its first frame (drawing before the
  // map is lost): the root's style is resolved now for the chrome (the decorations' variant, the
  // background shown until the frame arrives), which costs a style resolution before the frame.
  rt.set_system_theme(platform::system_theme());
  // State messages before show update the platform snapshot but do not reach the app.
  sync_window_frame();
#if IW_OS_LINUX
  rt.update_chrome();
#endif
  // A minimized launch has no first frame to announce that no text field owns the keyboard.
  if (rt.doc.focus_changed) rt.doc.focus_changed(&rt.doc, nullptr);
  platform::window_show(window, timing);
}

void AppWindow::close() {
  if (active_frame_) {
    *active_frame_ = false;
    active_frame_ = nullptr;
  }
  end_trace();
  rt.text_input.host.choose_file = nullptr;
  file_input_detail::cancel(&rt.doc);
  platform::Window* w = window;
  if (!w) return;
  access_window_close(this);  // the providers let go of the window and the elements first
  gpu::Surface* s = surface;
  // Unpublished first: handlers run while a render thread is joined (window messages it sends)
  // find no surface, and a close from one of them returns at once.
  surface = nullptr;
  window = nullptr;
  rt.detach_backend(s ? s->backend : nullptr);
  rt.host_wake_slot = nullptr;
  gpu::surface_destroy(s);  // an OpenGL context goes before its window
  platform::window_destroy(w);  // (stops tracking its occlusion)
  tracking = false;
}

// A frame when the runtime has work now, else one at its next wake time (a timer a handler started,
// a caret blink): input that changed nothing visible (the pointer over elements no style tests for
// hover) runs no frame.
void AppWindow::schedule() {
  if (!window) return;
#if IW_OS_LINUX
  if (auto* view = static_cast<atspi::View*>(access); view && view->hears() && !rt.pending()) view->finish_input();
#endif
  rt.schedule_work();
}

bool AppWindow::trace_frames(Str path, u32 frames) {
  if (tracing || !frames || !profile_begin()) return false;
  profile_thread_name("ui");
  trace_path.clear();
  trace_path.append(path);
  trace_left = frames;
  tracing = true;
  log_info("tracing the next %u frames into %s", frames, trace_path.c_str());
  return true;
}

void AppWindow::end_trace() {
  if (!tracing) return;
  tracing = false;
  trace_left = 0;
  profile_end();
  if (profile_write_chrome(trace_path.str())) log_info("trace written: %s", trace_path.c_str());
  else log_info("cannot write the trace %s", trace_path.c_str());
  profile_reset();
}

void AppWindow::command(WindowCommand c, V2 at) {
  if (!window) return;
  switch (c) {
    case WindowCommand::Minimize: platform::window_minimize(window); break;
    case WindowCommand::Maximize: platform::window_maximize(window); break;
    case WindowCommand::Restore: platform::window_restore(window); break;
    case WindowCommand::Close: platform::window_request_close(window); break;
    case WindowCommand::SystemMenu: platform::window_show_system_menu(window, at / ui_per_window); break;
    case WindowCommand::Fullscreen: platform::window_set_fullscreen(window, true); break;
    case WindowCommand::ExitFullscreen: platform::window_set_fullscreen(window, false); break;
    case WindowCommand::SystemTitleBar: platform::window_set_title_bar(window, platform::TitleBar::System); break;
    case WindowCommand::AppTitleBar: platform::window_set_title_bar(window, platform::TitleBar::Custom); break;
  }
}

void AppWindow::sized() {
  V2i px = platform::window_size_px(window);
  f32 window_scale = platform::window_scale(window);
  if (!(window_scale > 0)) window_scale = 1;
  f32 scale = scale_override > 0 ? scale_override : window_scale;
  f32 previous = ui_per_window;
  ui_per_window = window_scale / scale;
  if (previous != ui_per_window) {
    sync_hit_regions(window_regions(&rt.doc));
    rt.text_input.ime_rect = {};  // the same UI caret now maps to a different native rectangle
  }
  sync_window_frame();
  rt.resize({(f32)px.x / scale, (f32)px.y / scale}, scale);
  if (surface) gpu::surface_resize(surface, px);
}

void AppWindow::set_scale_override(f32 scale) {
  scale = isfinite(scale) && scale > 0 ? scale : 0;
  if (scale_override == scale) return;
  scale_override = scale;
  if (!window) return;
  sized();
  platform::window_request_frame(window);
}

void AppWindow::update_cursor() {
  if (!window || rt.cursor == cursor) return;
  cursor = rt.cursor;
  platform::window_set_cursor(window, cursor);
}

void AppWindow::on_event(platform::Window*, const platform::Event& event) {
  if (!window) return;
  if (ui_per_window == 1) return dispatch_event(event);
  platform::Event scaled = event;
  scaled.pos = scaled.pos * ui_per_window;
  dispatch_event(scaled);
}

void AppWindow::dispatch_event(const platform::Event& e) {
#if IW_OS_LINUX
  if (auto* view = (atspi::View*)access;
      view && (e.kind == platform::EventKind::FocusIn || e.kind == platform::EventKind::FocusOut))
    view->model->activate(view, e.kind == platform::EventKind::FocusIn);
#endif
  input_detail::capture(&rt.doc, e);  // bind the result before the application can redirect it
  if (on_event_first && on_event_first(e)) {
    schedule();
    return;
  }
  if (!window) return;  // the pre-dispatch hook may have closed it
  switch (e.kind) {
    case platform::EventKind::Close:
      close();
      return;
    case platform::EventKind::Resize:
    case platform::EventKind::Scale:
      sized();
      platform::window_request_frame(window);
      return;
    case platform::EventKind::Expose:
      rt.repaint();
      platform::window_request_frame(window);
      return;
    case platform::EventKind::Visibility:
      rt.set_visible(!follow_visibility || platform::window_visible(window));
      schedule();  // shown again: the animations' next frame
      return;
    case platform::EventKind::SystemTheme:
      rt.set_system_theme(platform::system_theme());  // a frame only when the theme changes
      return;
    case platform::EventKind::WindowState:
      sync_window_frame();  // what reads it renders again
      return;
    default:
      break;
  }
  // The pre-dispatch hook may pump a native modal loop; only batch ordinary input and its schedule.
  runtime_detail::FrameRequestBatch batch(rt);
  rt.input(e);
  if (!window) return;  // a handler closed the window
  update_cursor();
  schedule();
}

// While animations run, the window's occlusion decides whether they get frames, and while a
// component reads use_window_visible (Toaster's timers) it hears of it (the platform follows it at
// some cost on Windows: system-wide window event hooks).
void AppWindow::track_occlusion() {
  bool on = follow_visibility && rt.wants_visibility();
  if (on == tracking) return;
  tracking = on;
  platform::window_track_occlusion(window, on);
  rt.set_visible(!follow_visibility || platform::window_visible(window));
}

bool AppWindow::handle_wake(platform::Window*) {
  if (!surface) return true;
  if (!rt.trim_idle(surface->backend)) return false;
  arena_trim(scratch(), (usize)1 << 20);  // no frame used scratch; release the last frame's peak
  schedule();
  return true;
}

void AppWindow::on_frame(platform::Window*) {
  if (!surface) return;
  if (active_frame_) {  // asked from inside a frame (a message answered during a wait): after it
    platform::window_request_frame(window);
    return;
  }
  // A render thread still has the last frame on its way to the screen: this frame would wait behind
  // it with older input. Its ready callback requests the frame again.
  if (!surface->backend->ready()) return;
  Arena& sc = scratch();
  sc.peak = sc.pos;  // the frame's own peak use, for the trim below
  bool alive = true;
  active_frame_ = &alive;
  rt.frame(surface->backend);
  if (!alive) return;
  active_frame_ = nullptr;
#if IW_OS_LINUX
  if (access) ((atspi::View*)access)->finish_frame();
#endif
  if (!surface) return;
  gpu::surface_check(surface);
  update_cursor();
  track_occlusion();
  if (tracing && --trace_left == 0) end_trace();
  u64 at = rt.stats.at;
  quick_frames = at - last_frame_at < kQuickFrameNs ? (u8)min(quick_frames + 1, 255) : 0;
  last_frame_at = at;
  if (quick_frames >= 3) unpaced = true;
  // While something animates, a GPU surface presenting with vsync waits for the display in its
  // render call, so the next frame is requested at once and frames follow the display's refresh
  // (a timer would beat against it, and Windows timers wake in 15.6 ms steps). A frame that drew
  // nothing, the CPU rasterizer (it presents at once) and a present that does not wait (frames
  // start back to back) use the runtime's wake time instead.
  bool animating = rt.animating();
  if (!animating) unpaced = false;
  bool paced = animating && rt.stats.rendered && surface->on_gpu && surface->options.vsync && !unpaced;
  if (rt.pending() || paced) platform::window_request_frame(window);
  else {
    u64 at = rt.wake_at();
    if (rt.host_wake_slot) *rt.host_wake_slot = at;
    // Going idle: the pages a spike of temporary memory committed (the first frame of a big document,
    // a large paste) go back to the OS, so the scratch arena does not keep its peak for the life of
    // the process. Nothing user-visible waits for it now. It keeps twice what this frame used (at
    // least 1 MB): frames that need a lot every time (a big document) do not fault the same pages in
    // again each frame; a spike goes back after the next frame that used less than half of it.
    if (!at) arena_trim(sc, max((usize)1 << 20, 2 * sc.peak));
  }
}

}  // namespace iw::ui
