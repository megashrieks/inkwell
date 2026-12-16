// Gallery: inkwell ui components on the inkwell UI library, in a window. The seed of the component
// catalog and the playground.
//
//   gallery                    Interactive: hover and click, Tab through the controls (focus
//                              rings), scroll with the wheel. Everything animates as its inkwell ui
//                              classes say (hover and focus transitions, the switch thumb,
//                              accordion, collapsible, spinners, skeletons, a notification that
//                              enters and leaves). The theme follows the system's, live (switch
//                              the OS between light and dark): the buttons in the header choose
//                              it (System, Light, Dark), and the window's title bar takes the
//                              theme's colors. The panel in the bottom-right corner shows what
//                              the last frame cost.
//   gallery --bench out.json   Measures startup, memory and the frames of scripted interactions
//                              (hovering a button and the title bar's Maximize, switching the
//                              theme, toggling a switch, scrolling the 200-row list, opening a
//                              popover and scrolling the page under it, resizing, opening
//                              accordion items, spinners turning), waits until idle (the layer
//                              trim, 2 s), writes JSON and exits: 1 for quiet frames alone, 2 for other failures.
//                              The stats panel is off, so the numbers are the interactions' own.
//   --profile trace.json       With --bench: a Chrome trace (profiler zones) of the scripted
//                              interactions, for ui.perfetto.dev or edge://tracing
//   --sample out               With --bench: a sampled profile of the scripted interactions:
//                              out.folded, out.html (flame graph), out.lines.txt (hot lines)
//   --mem-report out.txt       Where the memory goes: the process (Task Manager's numbers split by
//                              what holds the pages), our heap and arenas, the GPU memory, the UI
//                              footprint, and what each step added (startup phases, the GPU
//                              driver's steps, 6 idle seconds). Written after the idle seconds (the
//                              app exits), or with --bench after the scripted interactions.
//   --size WxH                 The window's client size in logical px (default 1280x820)
//   --route /code-block        Start on a particular gallery page (benchmarks always start on /).
//   --screenshot ROUTE OUT.png Debug only: render a CPU-only headless PNG. See apps/gallery/README.md for
//                              state, scale, element crops, animation strips and revision pairs.
//   --trace out.json           A Chrome trace of the first frames (--trace-frames N, default 240),
//                              startup included. While running, F12 traces the next 240 frames
//                              into gallery-trace.json and Shift+F12 writes a memory report
//                              (gallery-mem.txt), both next to the executable.
//   --gl                       OpenGL instead of Direct3D 11 (Windows)
//   --warp                     Direct3D 11 on the software rasterizer (Windows)
//   --cpu                      The CPU rasterizer only
//   --no-render-thread         Direct3D 11 renders and presents on the UI thread instead of a
//                              render thread of its own (gpu::SurfaceOptions::render_thread)
//   --driver-threads           Direct3D 11 with the driver's worker threads: more memory, shorter
//   --no-driver-threads        frames on the thread that renders. By default only with
//                              --no-render-thread (gpu::DriverThreads::Auto)
//   --no-stats                 Without the stats panel
//   --system-title-bar         The system's title bar (the gallery draws its own on Windows and
//                              macOS: the Title Bar page switches between them live)
//
// F11 enters and leaves fullscreen, F12 traces the next 240 frames, Shift+F12 writes a memory report.
//
// Startup is ui::AppWindow's (gpu/surface.h): the CPU rasterizer draws the first frame while the
// GPU device is created, then the GPU takes over. Frames run only for input, state changes, timers
// and animations on screen: an idle gallery uses no CPU (the infinite animations below the fold
// ask for no frames).
//
// Components: the components are reusable (src/ui/components: the gallery, the tests and the
// playground share them); the demos that arrange them are the gallery's (apps/gallery/*.h).
//
// Routes (routes.h, ui/router.h): the sidebar's links go to each section's page; the arrows in the
// header, Alt+Left / Alt+Right and the mouse's back and forward buttons go back and forward. The
// overview links to every section. The benchmark measures startup and final idle there, using
// a private composite page only for the scripted interactions.
#include "base/base.h"
#include "perf/flame.h"
#include "perf/memory.h"
#include "perf/sampler.h"
#include "ui/app_window.h"
#include "ui/footprint.h"

#include "gallery_app.h"
#include "bench_series.h"
#include "bench_effects.h"
#if IW_DEBUG
#include "screenshot.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include "art/native_priority.h"
#if IW_DEBUG && IW_OS_WINDOWS
#include <corecrt_startup.h>
#endif

namespace gallery {

namespace pf = iw::platform;

// -----------------------------------------------------------------------------------------------
// Benchmark

// Keep the benchmark's mixed workload independent of the interactive component index.
inline Node* BenchPage() {
  return page(button_section(), overlay_section(), badge_section(), card_section(), form_section(),
              textarea_section(), signup_section(), separator_section(), scroll_area_section(),
              accordion_section(), collapsible_section(), spinner_section(), skeleton_section(),
              motion_section(), titlebar_section(), label_section(), kbd_section(), field_section(), native_select_section(),
              input_section(), otp_input_section(), message_section(), bubble_section(), marker_section(),
              trace_section(), input_group_section());
}

struct Startup {
  u64 process = 0;  // process creation
  u64 main = 0;     // main entered
  u64 shown = 0;    // first frame on the window, window shown
  u64 gpu_ready = 0;
  u64 gpu_frame = 0;
  const char* names[12] = {};
  f64 ms[12] = {};
  pf::MemoryUsage mem[12];
  u32 phases = 0;
  FrameStats first;      // the first frame (the CPU rasterizer)
  FrameStats gpu_first;  // the first frame on the GPU
  bool walk = false;  // --mem-report: memory checkpoints after each phase (perf::mem_checkpoint)
};

// The memory report: what each checkpoint step added (startup phases, the GPU driver's steps, idle
// seconds), then the whole picture now.
void write_mem_report(AppWindow* app, const char* path, const char* when) {
  if (!app->window || !app->surface) return;
  String o;
  V2i px = pf::window_size_px(app->window);
  o.appendf("gallery memory report, %s (window %dx%d px at scale %.2f, %.*s on %.*s)\n\n", when, px.x, px.y,
            (f64)app->rt.doc.scale, (int)app->surface->backend->name().len(), app->surface->backend->name().ptr,
            (int)app->surface->backend->device().len(), app->surface->backend->device().ptr);
  perf::mem_checkpoints_report(&o);
  memory_report(&app->rt, app->surface->backend, &o);
  if (!file_write(cstr(path), o.str().ptr, o.len())) log_info("gallery: cannot write %s", path);
}

// F12 and Shift+F12 write next to the executable (build\<config>\), never into the working directory,
// which is often the source tree: argv[0]'s folder (the working directory when it has none).
void beside_exe(String* out, const char* argv0, const char* name) {
  usize dir = 0;
  for (usize i = 0; argv0 && argv0[i]; i++)
    if (argv0[i] == '/' || argv0[i] == '\\') dir = i + 1;
  out->clear();
  out->append(Str(argv0 ? argv0 : "", dir));
  out->append(cstr(name));
}

// Idle with the window up: messages and the frames the runtime asks for, a checkpoint at each of
// the given seconds after the call.
void idle_checkpoints(AppWindow* app, const u32* seconds, u32 n) {
  u64 t0 = time_ns();
  for (u32 i = 0; i < n; i++) {
    u64 until = t0 + (u64)seconds[i] * 1000000000ull;
    while (time_ns() < until && pf::pump() && app->window && app->surface) {
      u64 at = app->rt.wake_at();
      if (app->rt.pending() || (at && at <= time_ns() && !app->rt.trim_idle(app->surface->backend)))
        app->rt.frame(app->surface->backend);
      perf::sleep_ms(5);
    }
    if (!app->window || !app->surface) return;
    char name[32];
    snprintf(name, sizeof name, "idle %u s", seconds[i]);
    perf::mem_checkpoint(cstr(name));
  }
}

f64 ms_between(u64 a, u64 b) { return (f64)(i64)(b - a) * 1e-6; }

struct Summary {
  f64 median = 0, p90 = 0, min = 0, max = 0;
};

Summary summarize(const Array<f64>& samples) {
  Summary s;
  if (samples.empty()) return s;
  ArenaScope scope(scratch());
  Slice<f64> v(arena_array<f64>(scratch(), samples.len), samples.len);
  memcpy(v.data, samples.data, samples.len * sizeof(f64));
  for (u32 i = 1; i < v.len; i++) {  // insertion sort: a few hundred samples
    f64 x = v[i];
    u32 j = i;
    for (; j > 0 && v[j - 1] > x; j--) v[j] = v[j - 1];
    v[j] = x;
  }
  u32 n = (u32)v.len;
  s.median = n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) * 0.5;
  s.p90 = v[(u32)ceil(0.9 * n) - 1];  // nearest rank
  s.min = v[0];
  s.max = v[n - 1];
  return s;
}

void json_str(String& o, Str s) {
  o.append('"');
  for (char c : s) {
    if (c == '"' || c == '\\') o.append('\\');
    if ((u8)c >= 0x20) o.append(c);
  }
  o.append('"');
}

void json_frame(String& o, const FrameStats& f) {
  o.appendf("{\"total_ms\": %.3f, \"render_ms\": %.3f, \"style_ms\": %.3f, \"layout_ms\": %.3f, \"paint_ms\": %.3f, "
            "\"submit_ms\": %.3f, \"components\": %u, \"elements_created\": %u, \"restyled\": %u, \"laid_out\": %u, "
            "\"repainted\": %u, \"quads\": %u, \"damage_kpx\": %.1f, \"glyph_rasters\": %u}",
            f.total_ms, f.render_ms, f.style_ms, f.layout_ms, f.paint_ms, f.gpu_ms, f.render.rendered, f.render.created,
            f.style.changed, (u32)f.layout.runs, f.paint.updated, f.paint.quads, (f64)f.paint.damage_px * 1e-3, f.glyph_rasters);
}

void json_series(String& o, Series& s) {
  struct Field {
    const char* key;
    Array<f64>* v;
  };
  Field fields[] = {{"total_ms", &s.total},     {"render_ms", &s.render},       {"style_ms", &s.style},
                    {"layout_ms", &s.layout},   {"paint_ms", &s.paint},         {"paint_update_ms", &s.paint_update},
                    {"paint_emit_ms", &s.paint_emit}, {"paint_visited", &s.visited}, {"submit_ms", &s.submit},
                    {"finish_ms", &s.finish},   {"gpu_ms", &s.gpu},             {"damage_kpx", &s.damage_kpx},
                    {"quads", &s.quads},        {"restyled", &s.restyled},      {"laid_out", &s.laid_out},
                    {"repainted", &s.repainted}};
  o.appendf("  \"%s\": {\"frames\": %u, \"empty_frames\": %u", s.name, s.total.len, s.empty_frames);
  if (s.work == BenchWork::Unavailable) o.append(", \"skipped\": true");
  for (const Field& f : fields) {
    Summary m = summarize(*f.v);
    o.appendf(", \"%s\": {\"median\": %.4f, \"p90\": %.4f, \"min\": %.4f, \"max\": %.4f}", f.key, m.median, m.p90, m.min,
              m.max);
  }
  o.append("}");
}

struct Bench {
  AppWindow* app;
  BenchDevice device;

  // The first element whose attribute name has this value, in tree order.
  Element* find(Element* el, Str name, Str value) {
    return effects::find(el, name, value);
  }
  Element* find(Str name, Str value) {
    Element* el = app->rt.doc.root ? find(app->rt.doc.root, name, value) : nullptr;
    if (!el) IW_PANIC("gallery bench: no element with %.*s=%.*s", (int)name.len(), name.ptr, (int)value.len(), value.ptr);
    return el;
  }
  Element* find(Str test_id) { return find("data-testid", test_id); }
  V2 center(Element* el) {
    Rect b = element_box(el, &app->rt.doc).border;
    return {(b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f};
  }
  void send(pf::Event e) {
    if (!app->window || !app->surface) return;
    e.time = time_ns();
    app->on_event(app->window, e);
  }
  void move_to(V2 p) { send({.kind = pf::EventKind::MouseMove, .pos = p}); }
  void click(V2 p) {
    move_to(p);
    send({.kind = pf::EventKind::MouseDown, .button = pf::MouseButton::Left, .clicks = 1, .pos = p});
    send({.kind = pf::EventKind::MouseUp, .button = pf::MouseButton::Left, .pos = p});
  }
  void wheel(V2 p, f32 notches) { send({.kind = pf::EventKind::Wheel, .pos = p, .wheel = {0, notches}}); }

  // A frame as the window runs it, then the GPU drained so the next one starts from rest. A close
  // answered during the frame (a message while a render thread waits) ends the series' frames.
  void frame(Series* s, f64 resize_ms = 0) {
    if (!app->window || !app->surface) return;
    app->rt.frame(app->surface->backend);
    if (app->window && app->surface) device.finish_frame(app->surface, gpu::surface_check, s, app->rt.stats, resize_ms);
  }
  void settle() {
    for (u32 i = 0; i < 8 && app->window && app->surface && app->rt.pending(); i++) frame(nullptr);
  }
  // Runs frames until nothing moves (the transitions an interaction started end), so the next
  // series starts from rest. Frames come back to back: the animations follow the clock.
  void drain() {
    u64 until = time_ns() + 1500 * 1000000ull;
    while (time_ns() < until && (app->rt.pending() || app->rt.animating()) && pf::pump() && app->window && app->surface)
      frame(nullptr);
  }
  // The n-th element (tree order) under root whose attribute name has this value.
  Element* find_nth(Element* root, Str name, Str value, u32 n) {
    for (Element* el = root; el;) {
      if (const Attr* a = find_attr(el, name); a && a->value == value && n-- == 0) return el;
      if (el->first) {
        el = el->first;
        continue;
      }
      while (el && el != root && !el->next) el = el->parent;
      if (!el || el == root) break;
      el = el->next;
    }
    IW_PANIC("gallery bench: no element with %.*s=%.*s", (int)name.len(), name.ptr, (int)value.len(), value.ptr);
    return nullptr;
  }
};

struct BenchProfile {
  const char* trace = nullptr;   // --profile
  const char* sample = nullptr;  // --sample
  const char* mem_report = nullptr;  // --mem-report: written after the script
  u32 hz = 2000;
};

// The sampled profile of the scripted interactions: collapsed stacks, flame graph, hot lines.
void write_sampled(const char* base, u64 frames, f64 seconds) {
  String folded, err;
  folded.appendf("# bench gallery\n# case scripted interactions\n# iterations %llu\n# ns_per_iteration %.6g\n",
                 (unsigned long long)frames, frames ? seconds * 1e9 / (f64)frames : 0.0);
  if (!perf::sampler_fold(&folded, "main", &err)) log_info("gallery: sampler: %s", err.c_str());
  String path;
  path.appendf("%s.folded", base);
  file_write(path.str(), folded.str().ptr, folded.len());
  perf::Flame* f = heap_new<perf::Flame>();
  perf::flame_add(f, folded.str());
  String html;
  perf::flame_html(&html, *f, "gallery --bench: scripted interactions");
  path.clear();
  path.appendf("%s.html", base);
  file_write(path.str(), html.str().ptr, html.len());
  String lines;
  perf::sampler_hot_lines(&lines, 60);
  path.clear();
  path.appendf("%s.lines.txt", base);
  file_write(path.str(), lines.str().ptr, lines.len());
  heap_delete(f);
}

i32 run_bench(AppWindow* app, const char* path, Startup& su, const BenchProfile& prof) {
  if (!app->window || !app->surface) return 2;
  Bench b{app};
  auto notify = app->surface->options.changed;
  app->surface->options.changed = [&] {
    b.device.replaced = true;
    if (notify) notify();
  };
  bool bench_trace = false;
  auto abort_bench = [&]() -> i32 {
    app->rt.on_paint = nullptr;
    app->rt.on_frame_start = nullptr;
    if (app->surface) app->surface->options.changed = notify;
    if (perf::sampler_running()) perf::sampler_stop();
    if (bench_trace) {
      profile_end();
      profile_reset();
      bench_trace = false;
    }
    return 2;
  };
  BenchCases cases;
  String errors;
  gpu::surface_set_vsync(app->surface, false);
  app->follow_visibility = false;  // a window covered by another one measures the same
  app->track_occlusion();
  app->rt.set_visible(true);
  auto motion = app->rt.system_theme;
  motion.reduced_motion = false;
  app->rt.set_system_theme(motion);
  auto alive = [&] { return pf::pump() && app->window && app->surface; };
  b.settle();
  if (!alive()) return abort_bench();
  u64 frame0 = app->rt.doc.frame;
  if (prof.trace) {
    bench_trace = profile_begin();
    if (bench_trace) profile_thread_name("ui");
  }
  if (prof.sample) {
    String err;
    if (!perf::sampler_start({.hz = prof.hz}, &err)) log_info("gallery: sampler: %s", err.c_str());
  }

  // Hover: the pointer enters and leaves the default button (the page scroller under it stays
  // hovered, so only the button changes).
  Series& hover_enter = cases.add("hover_enter"), &hover_leave = cases.add("hover_leave");
  Element* target = b.find("hover-target");
  V2 on = b.center(target);
  V2 off = {on.x, element_box(target, &app->rt.doc).border.y1 + 6};  // the gap below its row
  b.move_to(off);
  b.settle();
  for (u32 i = 0; i < 110 && alive(); i++) {
    b.move_to(on);
    b.frame(i >= 10 ? &hover_enter : nullptr);
    hover_enter.observe(effects::hovered(target, app->rt.doc.hover), "pointer did not enter the button");
    b.move_to(off);
    b.frame(i >= 10 ? &hover_leave : nullptr);
    hover_leave.observe(!effects::hovered(target, app->rt.doc.hover), "pointer did not leave the button");
  }
  b.drain();  // the button's hover transition (transition-all) ends
  if (!alive()) return abort_bench();

  // The title bar's Maximize button (where Windows 11 shows its snap layouts): the pointer enters
  // it from the bar and leaves (its hover background fades in and out over 150 ms, so each frame
  // here is mid-transition). Without the gallery's own title bar (--system-title-bar, other OSes)
  // the system draws its buttons and there is nothing to measure.
  auto wf = pf::window_frame(app->window);
  BenchWork caption = wf.title_bar == pf::TitleBar::Custom && !wf.fullscreen && wf.system_buttons.empty()
                          ? BenchWork::EveryFrame : BenchWork::Unavailable;
  Series& caption_enter = cases.add("caption_hover_enter", caption), &caption_leave = cases.add("caption_hover_leave", caption);
  Element* max = caption == BenchWork::Unavailable ? nullptr :
      b.find(b.find("data-slot", "titlebar"), "aria-label", wf.maximized ? Str("Restore") : Str("Maximize"));
  if (max) {
    Rect mb = element_box(max, &app->rt.doc).border;
    V2 mc = b.center(max), bar = {mb.x0 - 2 * mb.w(), mc.y};  // left of Minimize: the bar
    b.move_to(bar);
    b.settle();
    for (u32 i = 0; i < 110 && alive(); i++) {
      b.move_to(mc);
      b.frame(i >= 10 ? &caption_enter : nullptr);
      caption_enter.observe(effects::hovered(max, app->rt.doc.hover), "pointer did not enter the caption button");
      b.move_to(bar);
      b.frame(i >= 10 ? &caption_leave : nullptr);
      caption_leave.observe(!effects::hovered(max, app->rt.doc.hover), "pointer did not leave the caption button");
    }
    b.move_to(off);
    b.drain();
    if (!alive()) return abort_bench();
  }

  // A switch: one component's state changes (a re-render, a restyled thumb).
  Series& toggle = cases.add("switch_toggle");
  Element* airplane = b.find("id", "gallery-airplane");  // the switch labelled Airplane Mode
  scroll_into_view(airplane);
  b.settle();
  V2 sw = b.center(airplane);
  for (u32 i = 0; i < 70 && alive(); i++) {
    bool was_on = effects::attr_is(airplane, "aria-checked", "true");
    b.click(sw);
    b.frame(i >= 10 ? &toggle : nullptr);
    toggle.observe(effects::attr_is(airplane, "aria-checked", was_on ? Str("false") : Str("true")), "switch did not toggle");
  }
  b.drain();
  if (!alive()) return abort_bench();

  // The theme: every element restyles (the theme's variables change) and everything repaints.
  Series& dark = cases.add("theme_dark"), &light = cases.add("theme_light");
  V2 to_dark = b.center(b.find("theme-dark")), to_light = b.center(b.find("theme-light"));
  for (u32 i = 0; i < 44 && alive(); i++) {
    b.click(i % 2 ? to_light : to_dark);
    b.frame(i < 4 ? nullptr : i % 2 ? &light : &dark);
    (i % 2 ? light : dark).observe(app->rt.theme.mode() == (i % 2 ? ThemeMode::Light : ThemeMode::Dark), "theme did not change");
  }
  b.drain();
  if (!alive()) return abort_bench();

  // Tab and Shift+Tab move a visible focus ring between adjacent sidebar links. A free-running
  // Tab walk includes controls without a focus style, which measures unrelated empty frames.
  Series& tab = cases.add("focus_tab");
  b.move_to(off);
  Element* tab_start = b.find("href", "/code-block");
  Element* tab_next = b.find("href", "/calendar");
  scroll_into_view(tab_start);
  focus(&app->rt.doc, tab_start, true);
  b.settle();
  effects::RingProbe ring;
  app->rt.on_paint = [&ring](gpu::DrawList* dl) { ring.submitted(*dl); };
  for (u32 i = 0; i < 70 && alive(); i++) {
    // The platform pump may have delivered FocusOut. Model keyboard input to a focused
    // document without taking OS focus away from another window.
    b.send({.kind = pf::EventKind::FocusIn});
    Element* before = app->rt.doc.focus;
    u8 mods = i % 2 ? pf::ModShift : 0;
    b.send({.kind = pf::EventKind::KeyDown, .mods = mods, .key = pf::Key::Tab});
    b.send({.kind = pf::EventKind::KeyUp, .mods = mods, .key = pf::Key::Tab});
    Element* expected = i % 2 ? tab_start : tab_next;
    ring.arm(&app->rt.doc, expected);
    b.frame(i >= 10 ? &tab : nullptr);
    Element* after = app->rt.doc.focus;
    tab.observe(after == expected && before != after && (after->state & StateFocusVisible) && ring.seen,
                "Tab did not paint the expected link's focus ring");
  }
  app->rt.on_paint = nullptr;
  blur(&app->rt.doc);
  b.settle();
  b.drain();
  if (!alive()) return abort_bench();

  // Scrolling the list, one wheel notch per frame, down to the end and back up (no further: the
  // page would scroll instead).
  Series& scroll = cases.add("list_scroll");
  Element* list = b.find("list");
  Element* viewport = list->first;  // ScrollArea's viewport: the scroll container
  scroll_into_view(list);
  b.settle();
  V2 lc = b.center(list);
  for (u32 round = 0; round < 3 && alive(); round++) {
    for (u32 i = 0; i < 1000 && viewport->scroll().y < scroll_max(viewport).y && alive(); i++) {
      f32 before = viewport->scroll().y;
      b.wheel(lc, -1.0f);
      b.frame(round ? &scroll : nullptr);
      scroll.observe(viewport->scroll().y > before, "wheel did not scroll the list down");
    }
    for (u32 i = 0; i < 1000 && viewport->scroll().y > 0 && alive(); i++) {
      f32 before = viewport->scroll().y;
      b.wheel(lc, 1.0f);
      b.frame(round ? &scroll : nullptr);
      scroll.observe(viewport->scroll().y < before, "wheel did not scroll the list up");
    }
  }
  if (!alive()) return abort_bench();

  // Hovering list rows: the pointer moves down the visible rows.
  Series& row_hover = cases.add("list_row_hover");
  Element* rows[8];
  u32 nrows = effects::visible_release_rows(viewport, &app->rt.doc, rows);
  row_hover.observe(nrows >= 2, "fewer than two visible release rows");
  for (u32 i = 0; nrows >= 2 && i < 110 && alive(); i++) {
    Element* row = rows[i % nrows];
    b.move_to(b.center(row));
    b.frame(i >= 10 ? &row_hover : nullptr);
    row_hover.observe(effects::hovered(row, app->rt.doc.hover), "pointer did not enter the expected release row");
  }
  if (!alive()) return abort_bench();

  // Overlays: a popover opens (a portal into the top layer, anchored to its trigger, the focus moved
  // into it) and Escape closes it (the focus back on the trigger); then, open, it follows its
  // trigger while the page scrolls under it, half a wheel notch a frame.
  Series& pop_open = cases.add("popover_open"), &pop_close = cases.add("popover_close"), &pop_follow = cases.add("popover_follow");
  Element* pop = b.find("popover-trigger");
  scroll_into_view(pop);
  b.settle();
  Element* outlet = b.find("page");
  scroll_to(outlet, {0, outlet->scroll().y + b.center(pop).y - app->rt.doc.viewport.y * 0.45f});
  b.settle();
  V2 pc = b.center(pop);
  auto escape = [&] {
    b.send({.kind = pf::EventKind::KeyDown, .key = pf::Key::Escape});
    b.send({.kind = pf::EventKind::KeyUp, .key = pf::Key::Escape});
  };
  for (u32 i = 0; i < 44 && alive(); i++) {
    b.click(pc);
    b.frame(i >= 4 ? &pop_open : nullptr);
    pop_open.observe(b.find(app->rt.doc.root, "data-testid", "popover-content") && effects::attr_is(pop, "aria-expanded", "true"),
                     "popover did not open");
    escape();
    b.frame(i >= 4 ? &pop_close : nullptr);
    pop_close.observe(!b.find(app->rt.doc.root, "data-testid", "popover-content") && effects::attr_is(pop, "aria-expanded", "false"),
                      "Escape did not dismiss the popover");
  }
  if (!alive()) return abort_bench();
  b.click(pc);
  b.settle();
  V2 beside = {pc.x + 400, pc.y};  // the page, clear of the popover
  b.drain();
  if (!alive()) return abort_bench();
  auto popup = [&] { return b.find(app->rt.doc.root, "data-testid", "popover-content"); };
  Element* opened = popup();
  V2 offset = opened ? b.center(opened) - b.center(pop) : V2{};
  for (u32 round = 0; round < 3 && alive(); round++) {
    for (u32 i = 0; i < 20 && alive(); i++) {
      V2 before = b.center(pop);
      b.wheel(beside, i % 2 ? 0.5f : -0.5f);
      b.frame(round ? &pop_follow : nullptr);
      Element* content = popup();
      pop_follow.observe(opened && content && effects::follows(before, b.center(pop), b.center(content), offset),
                         "popover did not follow its moving anchor");
    }
  }
  escape();
  b.settle();
  if (!alive()) return abort_bench();

  // Resizing: the viewport and the swap chain alternate between two sizes (the window keeps its
  // own: the platform layer has no programmatic resize), each frame lays out and paints it all.
  Series& resize = cases.add("resize");
  V2 vp = app->rt.doc.viewport;
  f32 scale = app->rt.doc.scale;
  V2i px = pf::window_size_px(app->window);
  for (u32 i = 0; i < 44 && alive(); i++) {
    bool small = i % 2 == 0;
    V2 v = small ? V2{vp.x - 400, vp.y - 200} : vp;  // narrower than the content column: it reflows
    u64 t = time_ns();
    app->rt.resize(v, scale);
    gpu::surface_resize(app->surface, small ? V2i{(i32)(v.x * scale), (i32)(v.y * scale)} : px);
    f64 backend_ms = ms_since(t);
    b.frame(i >= 4 ? &resize : nullptr, backend_ms);
    resize.observe(app->rt.doc.viewport == v && element_box(app->rt.doc.root, &app->rt.doc).border.w() == v.x,
                   "root did not reflow to the requested width");
  }
  if (!alive()) return abort_bench();
  app->rt.resize(vp, scale);
  gpu::surface_resize(app->surface, px);
  b.frame(nullptr);
  if (!alive()) return abort_bench();

  // The accordion: an item opens while the open one closes (both heights laid out every frame, the
  // items below move, the chevrons turn), until the animations end. Frames come back to back, so
  // each toggle is a few hundred frames of 200 ms of animation.
  Series& accordion = cases.add("accordion");
  Element* acc = b.find("accordion");
  scroll_into_view(acc);  // from above: the sections below it stay off screen
  b.settle();
  for (u32 i = 0; i < 7 && alive(); i++) {
    Element* trigger = b.find_nth(acc, "data-slot", "accordion-trigger", i % 2 ? 0 : 1);
    effects::OpeningHeight opening;
    b.click(b.center(trigger));
    u64 until = time_ns() + 1000 * 1000000ull;
    do {
      b.frame(i ? &accordion : nullptr);
      accordion.observe(effects::attr_is(trigger, "aria-expanded", "true"), "expected accordion item did not open");
      const Attr* controls = find_attr(trigger, "aria-controls");
      Element* content = controls ? effects::find(acc, "id", controls->value) : nullptr;
      opening.sample(content ? content->rect.h() : 0, content ? anim_content_height(content) : 0);
    }
    while (time_ns() < until && app->rt.animating() && alive());
    accordion.observe(opening.complete(), "accordion content did not grow through an intermediate height to its final height");
  }
  b.drain();
  if (!alive()) return abort_bench();

  // Spinners: the Spinner section's ten Loader2 icons turn every frame; nothing else repaints.
  Series& spinners = cases.add("spinners");
  scroll_into_view(b.find("spinners"));
  b.settle();
  Element* spinner = b.find(b.find("spinners"), "role", "status");
  for (u32 i = 0; i < 130 && alive(); i++) {
    f32 angle = spinner->style->transform.rotate;
    b.frame(i >= 10 ? &spinners : nullptr);
    spinners.observe(spinner->style->transform.rotate != angle, "spinner did not rotate");
  }
  if (!alive()) return abort_bench();
  // Back to the top: the infinite animations below the fold stop asking for frames.
  scroll_into_view(target);
  b.settle();
  if (!alive()) return abort_bench();

  // Navigating: the sidebar's links between two sections (the shell stays, one page unmounts and
  // the other mounts), then back to the overview. Last: it remounts the overview, so the elements
  // found above (target, acc) are gone after it.
  Series& navigate = cases.add("route_navigate");
  auto navigate_to = [&](Str path, Str title, Series* sample) {
    Element* link = b.find("href", path);
    if (scroll_into_view(link)) {
      b.settle();  // sidebar scrolling is not part of the measured frame
      if (!app->window || !app->surface) return false;
    }
    bool already_shown = effects::page_is(outlet, title);
    b.click(b.center(link));
    b.frame(sample);
    if (!app->window || !app->surface) return false;
    const Attr* current = find_attr(b.find("href", path), "aria-current");
    bool changed = !already_shown && effects::page_is(outlet, title) && current && current->value == "page";
    navigate.observe(changed, "click did not activate the link and replace the outlet with the expected page");
    return changed;
  };
  for (u32 i = 0; i < 44 && alive(); i++) {
    if (!navigate_to(i % 2 ? Str("/card") : Str("/badge"), i % 2 ? Str("Card") : Str("Badge"), i >= 4 ? &navigate : nullptr))
      break;
  }
  if (!alive()) return abort_bench();
  navigate_to("/", "All components", nullptr);
  b.settle();
  if (!alive()) return abort_bench();

  // Settling: the frames the content asks for (the overlay scrollbars fading out) run when due,
  // then only the idle trim (Runtime::trim_at) is left.
  auto wait_until = [&](u64 at, u64 until) {
    u64 now = time_ns(), end = at && at < until ? at : until;
    if (end > now) perf::sleep_ms((u32)min<u64>((end - now) / 1000000, 5));
  };
  u64 until = time_ns() + 2 * kScrollbarHideNs;
  while (time_ns() < until && alive() && (app->rt.pending() || app->rt.content_wake_at())) {
    u64 at = app->rt.content_wake_at();
    if (app->rt.pending() || (at && at <= time_ns())) b.frame(nullptr);
    else wait_until(at, until);
  }
  if (!alive()) return abort_bench();
  if (perf::sampler_running()) {
    perf::sampler_stop();
    write_sampled(prof.sample, app->rt.doc.frame - frame0, perf::sampler_stats().seconds);
  }
  if (bench_trace) {
    profile_end();
    if (!profile_write_chrome(cstr(prof.trace))) log_info("gallery: cannot write %s", prof.trace);
    profile_reset();
    bench_trace = false;
  }
  // Idle: the trim releases layer targets without a frame kTrimIdleNs
  // after the last frame drawn, then nothing asks for a frame: none run in the quiet second after.
  u64 idle_from = time_ns(), idle_frame0 = app->rt.doc.frame;
  until = idle_from + kTrimIdleNs + 1000000000ull;
  while (time_ns() < until && alive() && (app->rt.pending() || app->rt.wake_at())) {
    u64 at = app->rt.wake_at();
    if (app->rt.pending() || (at && at <= time_ns() && !app->rt.trim_idle(app->surface->backend))) b.frame(nullptr);
    else wait_until(at, until);
  }
  if (!alive()) return abort_bench();
  bool idle = !app->rt.pending() && app->rt.wake_at() == 0;
  f64 idle_ms = ms_since(idle_from);
  u64 idle_frames = app->rt.doc.frame - idle_frame0, quiet_frames = 0;
  // The quiet second runs the platform's own loop (pf::run): it counts the frames anything asks
  // of the window (AppWindow::schedule, a native window_request_frame), which pf::pump never runs.
  // A first frame takes the requests left from the frames driven above; the one at the deadline
  // quits. Neither is counted.
  if (idle) {
    struct Quiet {
      u64 until = 0, frames = 0;
      bool done = false;
    } q;
    app->rt.on_frame_start = [app, &q] {
      u64 now = time_ns();
      if (!q.until) q.until = now + 1000000000ull;
      else if (now >= q.until) {
        q.done = true;
        pf::quit(0);
        return;
      } else {
        q.frames++;
      }
      if (app->window) pf::window_request_frame_at(app->window, q.until);  // a frame before it took the request
    };
    pf::window_request_frame(app->window);
    pf::run();
    app->rt.on_frame_start = nullptr;
    if (!q.done || !app->window || !app->surface) return abort_bench();
    quiet_frames = q.frames;
  }
  if (!app->window || !app->surface) return abort_bench();
  app->surface->options.changed = notify;
  if (b.device.replaced) errors.append("backend changed during the benchmark; discard all timings\n");

  String o;
  o.append("{\n  \"backend\": {\"name\": ");
  json_str(o, app->surface->backend->name());
  o.append(", \"device\": ");
  json_str(o, app->surface->backend->device());
  o.append("},\n");
  V2i size = pf::window_size_px(app->window);
  o.appendf("  \"window\": {\"width\": %d, \"height\": %d, \"scale\": %.2f},\n", size.x, size.y, (f64)scale);
  MemoryStats ms = app->rt.ui.memory();
  o.appendf("  \"document\": {\"elements\": %u, \"components\": %u, \"ui_bytes\": %llu},\n", ms.elements, ms.components,
            (unsigned long long)ms.pool_bytes);
  o.appendf("  \"startup_ms\": {\"process_to_main\": %.3f", ms_between(su.process, su.main));
  for (u32 i = 0; i < su.phases; i++) o.appendf(", \"%s\": %.3f", su.names[i], su.ms[i]);
  o.appendf(", \"process_to_shown\": %.3f", ms_between(su.process, su.shown));
  if (su.gpu_ready) o.appendf(", \"main_to_gpu_ready\": %.3f", ms_between(su.main, su.gpu_ready));
  if (su.gpu_frame) o.appendf(", \"process_to_gpu_frame\": %.3f", ms_between(su.process, su.gpu_frame));
  o.append("},\n  \"first_frame\": ");
  json_frame(o, su.first);
  o.append(",\n  \"gpu_first_frame\": ");
  json_frame(o, su.gpu_first);
  auto mb = [](u64 bytes) { return (f64)bytes / (1 << 20); };
  o.append(",\n  \"startup_mb\": {");
  for (u32 i = 0; i < su.phases; i++)
    o.appendf("%s\"%s\": {\"private\": %.2f, \"private_ws\": %.2f, \"working_set\": %.2f}", i ? ", " : "", su.names[i],
              mb(su.mem[i].private_bytes), mb(su.mem[i].private_working_set), mb(su.mem[i].working_set));
  pf::MemoryUsage end = pf::memory_usage();
  o.appendf("},\n  \"end_mb\": {\"private\": %.2f, \"private_ws\": %.2f, \"working_set\": %.2f, \"peak_working_set\": %.2f},\n",
            mb(end.private_bytes), mb(end.private_working_set), mb(end.working_set), mb(end.peak_working_set));
  o.appendf("  \"idle\": %s,\n", idle ? "true" : "false");
  o.appendf("  \"idle_after\": {\"ms\": %.1f, \"frames\": %llu, \"layers\": %u, \"quiet_frames\": %llu},\n", idle_ms,
            (unsigned long long)idle_frames, app->surface->backend->stats().layers, (unsigned long long)quiet_frames);
  for (u32 i = 0; i < cases.all.len; i++) {
    cases.all[i]->check_work(errors);
    json_series(o, *cases.all[i]);
    o.append(",\n");
  }
  int result = bench_exit(true, idle, quiet_frames, errors.len() != 0);
  o.appendf("  \"valid\": %s, \"retry_quiet_only\": %s, \"first_error\": ", result == 0 ? "true" : "false",
            result == 1 ? "true" : "false");
  Str first = errors.str();
  isize newline = find(first, '\n');
  if (first.len()) json_str(o, newline < 0 ? first : sub(first, 0, (usize)newline));
  else o.append("null");
  o.append("\n");
  if (errors.len()) fprintf(stderr, "gallery bench: %s", errors.c_str());
  o.append("}\n");
  bool ok = file_write(cstr(path), o.str().ptr, o.len());
  if (!ok) log_info("gallery: cannot write %s", path);
  if (prof.mem_report) {
    perf::mem_checkpoint("after the script");
    write_mem_report(app, prof.mem_report, "after the scripted interactions");
  }
  app->close();
  return ok ? result : 2;
}

bool parse_u32(Str s, u32 min_v, u32 max_v, u32& out) {
  if (s.empty()) return false;
  u64 v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
    v = v * 10 + (u64)(c - '0');
    if (v > max_v) return false;
  }
  if (v < min_v) return false;
  out = (u32)v;
  return true;
}

}  // namespace gallery

int main(int argc, char** argv) {
  using namespace iw;
  using namespace gallery;
#if IW_DEBUG
  if (argc > 1 && strcmp(argv[1], "--screenshot") == 0) {
    String err;
    Slice<const char* const> args{argv + 2, (usize)argc - 2};
#if IW_OS_WINDOWS
    // Only the ASCII mode flag is safe to inspect in main's code-page argv.
    if (_configure_wide_argv(_crt_argv_unexpanded_arguments) || !__wargv || __argc < 2) {
      fprintf(stderr, "gallery --screenshot: cannot read the Unicode command line\n");
      return 2;
    }
    ArenaScope scope(scratch());
    Array<const char*> utf8;
    for (int i = 2; i < __argc; i++)
      utf8.push(platform::util::utf16_to_utf8(scratch(), (const u16*)__wargv[i], wcslen(__wargv[i])).ptr);
    args = utf8.slice();
#endif
    int rc = shots::command(args, err);
    if (rc) fprintf(stderr, "gallery --screenshot: %s\n", err.c_str());
    return rc;
  }
#endif
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--screenshot") == 0) {
#if IW_DEBUG
      fprintf(stderr, "gallery: --screenshot must come first; use gallery --screenshot ROUTE OUT.png [options]\n");
#else
      fprintf(stderr, "--screenshot is only in debug builds: use build\\debug\\gallery.exe\n");
#endif
      return 2;
    }
  }
  u64 main_ns = time_ns();
  const char* bench = nullptr;
  const char* trace = nullptr;
  Str initial_route = "/";
  u32 trace_frames = 240;
  BenchProfile prof;
  bool gl = false, cpu_only = false, warp = false, stats = true, system_title_bar = false;
  bool render_thread = gpu::SurfaceOptions{}.render_thread;
  gpu::DriverThreads driver_threads = gpu::SurfaceOptions{}.driver_threads;
#if IW_DEBUG
  bool trace_renders = false, highlight_updates = false;
#endif
  u32 width = 1280, height = 820;  // --size WxH: the window's client size in DIPs
  for (int i = 1; i < argc; i++) {
    auto need_value = [&](Str option, Str& val) -> bool {
      if (i + 1 >= argc || !*argv[i + 1] || starts_with(cstr(argv[i + 1]), "--")) {
        fprintf(stderr, "gallery: %.*s needs a value\n", (int)option.len(), option.ptr);
        return false;
      }
      val = cstr(argv[++i]);
      return true;
    };
    if (strcmp(argv[i], "--bench") == 0 && i + 1 < argc) bench = argv[++i];
    else if (strcmp(argv[i], "--route") == 0 && i + 1 < argc) initial_route = cstr(argv[++i]);
    else if (strcmp(argv[i], "--profile") == 0 && i + 1 < argc) prof.trace = argv[++i];
    else if (strcmp(argv[i], "--sample") == 0 && i + 1 < argc) prof.sample = argv[++i];
    else if (strcmp(argv[i], "--hz") == 0) {
      Str val;
      if (!need_value("--hz", val)) return 2;
      if (!parse_u32(val, 1, 1000000, prof.hz)) {
        fprintf(stderr, "gallery: --hz '%s': use an integer in 1..1000000\n", val.ptr);
        return 2;
      }
    } else if (strcmp(argv[i], "--trace") == 0 && i + 1 < argc) trace = argv[++i];
    else if (strcmp(argv[i], "--mem-report") == 0 && i + 1 < argc) prof.mem_report = argv[++i];
    else if (strcmp(argv[i], "--trace-frames") == 0) {
      Str val;
      if (!need_value("--trace-frames", val)) return 2;
      if (!parse_u32(val, 1, ~0u, trace_frames)) {
        fprintf(stderr, "gallery: --trace-frames '%s': use a positive integer\n", val.ptr);
        return 2;
      }
    } else if (strcmp(argv[i], "--gl") == 0) gl = true;
    else if (strcmp(argv[i], "--cpu") == 0) cpu_only = true;
    else if (strcmp(argv[i], "--warp") == 0) warp = true;
    else if (strcmp(argv[i], "--no-driver-threads") == 0) driver_threads = gpu::DriverThreads::Off;
    else if (strcmp(argv[i], "--driver-threads") == 0) driver_threads = gpu::DriverThreads::On;
    else if (strcmp(argv[i], "--no-render-thread") == 0) render_thread = false;
    else if (strcmp(argv[i], "--no-stats") == 0) stats = false;
#if IW_DEBUG
    else if (strcmp(argv[i], "--trace-renders") == 0) trace_renders = true;
    else if (strcmp(argv[i], "--highlight-updates") == 0) highlight_updates = true;
#endif
    else if (strcmp(argv[i], "--size") == 0) {
      Str val;
      if (!need_value("--size", val)) return 2;
      isize x = find(val, 'x');
      u32 w = 0, h = 0;
      if (x < 0 || !parse_u32(sub(val, 0, x), 1, 8192, w) || !parse_u32(sub(val, x + 1), 1, 8192, h)) {
        fprintf(stderr, "gallery: --size '%s': use WIDTHxHEIGHT (1..8192 each), for example 1280x820\n", val.ptr);
        return 2;
      }
      width = w;
      height = h;
    } else if (strcmp(argv[i], "--system-title-bar") == 0) system_title_bar = true;
  }
  // Set only by the executable capture tests: a capture that missed the dispatch above must not
  // start the interactive window.
  if (getenv("IW_GALLERY_CAPTURE_ONLY_V1")) {
    fprintf(stderr, "gallery: capture-only mode refused interactive startup; use --screenshot ROUTE OUT.png\n");
    return 3;
  }
  Startup su;
  su.main = main_ns;
  art::Artwork artwork(art::idle_priority);
  artwork.start();
  su.process = pf::process_start_time_ns();
  if (bench || prof.mem_report) stats = false;
  su.walk = prof.mem_report != nullptr;
  if (su.walk) {
    perf::mem_checkpoint("start");
    gpu::init_step_hook = [](Str step) { perf::mem_checkpoint(step); };
  }

  u64 t = time_ns();
  auto phase = [&](const char* name, u64 end) {
    su.names[su.phases] = name;
    su.mem[su.phases] = pf::memory_usage();
    if (su.walk) perf::mem_checkpoint(cstr(name));  // only with --mem-report: a walk takes milliseconds
    su.ms[su.phases++] = (f64)(i64)(end - t) * 1e-6;
    t = time_ns();  // the memory query is not charged to the next phase
  };
  if (!pf::init()) IW_PANIC("platform init failed");
  phase("platform_init", time_ns());
  AppWindow* app = heap_new<AppWindow>();
  gpu::SurfaceOptions so;
  so.gpu = cpu_only ? gpu::SurfaceGpu::None : gl ? gpu::SurfaceGpu::OpenGL : warp ? gpu::SurfaceGpu::Warp : gpu::SurfaceGpu::Auto;
  so.auto_attach = !bench && !prof.mem_report;  // the benchmark attaches the GPU itself, to time each step
  so.driver_threads = driver_threads;
  so.render_thread = render_thread;
  if (!app->open({.title = "inkwell gallery",
                  .width = (i32)width,
                  .height = (i32)height,
                  .min_width = 480,
                  .min_height = 360,
                  .background = rgb(0xFFFFFF),
                  .title_bar = system_title_bar ? pf::TitleBar::System : pf::TitleBar::Auto},
                 so))
    IW_PANIC("cannot create the window");
  phase("window_create", time_ns());
  // Memory reports: the GPU worker finishes before the next phase, so its steps' checkpoints do
  // not overlap the main thread's.
  if (su.walk && app->surface->threaded) {
    gpu::surface_join(app->surface);
    phase("gpu_wait", time_ns());
  }
  // The stats panel and the --bench report show each stage's time (clock reads in every frame).
  // Traces (--trace, F12) do not need them: their profiler zones time the stages.
  app->rt.options.stage_times = stats || bench;
  const Route bench_route = {.path = "bench", .component = BenchPage, .title = "Benchmark"};
  const Route* bench_table[IW_COUNT(routes::kTable) + 1];
  Slice<const Route* const> table{routes::kTable, IW_COUNT(routes::kTable)};
  if (bench) {
    memcpy(bench_table, routes::kTable, sizeof(routes::kTable));
    bench_table[table.len] = &bench_route;
    table = {bench_table, IW_COUNT(bench_table)};
  }
  Router router(table, {.initial = bench ? Str("/") : initial_route});  // outlives the UI
#if IW_DEBUG
  app->rt.ui.set_render_logging(stats && (trace_renders || highlight_updates), {.highlight_updates = highlight_updates});
#endif
  app->rt.mount<Gallery>({.app = app, .router = &router, .artwork = &artwork, .stats = stats});
  // Light or dark as the system is, live; the scripted interactions start from light, as on every
  // machine their baselines came from.
  app->rt.theme.set_mode(bench ? ThemeMode::Light : ThemeMode::System);
  if (trace) app->trace_frames(cstr(trace), trace_frames);
  // F11: fullscreen. F12: a trace of the next frames (what an interaction costs, stage by stage).
  // Shift+F12: a memory report. Both files next to the executable.
  static String mem_path, trace_path;
  beside_exe(&mem_path, argv[0], "gallery-mem.txt");
  beside_exe(&trace_path, argv[0], "gallery-trace.json");
  app->on_event_first = [app, bench](const pf::Event& e) {
    if (bench && e.kind == pf::EventKind::SystemTheme) return true;  // keep the scripted motion policy
    if (e.kind != pf::EventKind::KeyDown || e.repeat || (e.key != pf::Key::F12 && e.key != pf::Key::F11)) return false;
    if (e.key == pf::Key::F11) {
      pf::window_set_fullscreen(app->window, !pf::window_frame(app->window).fullscreen);
    } else if (e.mods & pf::ModShift) {
      write_mem_report(app, mem_path.c_str(), "on Shift+F12");
      log_info("gallery: memory report written to %s", mem_path.c_str());
    } else {
      app->trace_frames(trace_path.str(), 240);
    }
    return true;
  };
  // The first frame's numbers (showing the window may run a second frame before it returns).
  FrameStats* first = &su.first;
  if (bench) app->rt.on_frame_start = [app, first] {
    if (app->rt.stats.frame == 1) *first = app->rt.stats;
  };
  phase("mount", time_ns());
  pf::ShowTiming show;
  app->show(&show);  // the first frame (the CPU rasterizer), then the window
  su.shown = show.shown;
  if (app->rt.stats.frame == 1) su.first = app->rt.stats;
  if (bench) app->rt.on_frame_start = nullptr;
  phase("show", show.shown);
  if (show.activated) {
    t = show.shown;
    phase("activate", show.activated);
  }

  i32 code = 0;
  if (bench || prof.mem_report) {
    if (!app->window || !app->surface) {
      code = bench ? 2 : 1;
    } else {
      if (app->surface->threaded && !su.walk) {
        gpu::surface_join(app->surface);
        phase("gpu_wait", time_ns());
      }
      su.gpu_ready = app->surface->gpu_ready;
      gpu::surface_attach(app->surface);
      phase("gpu_attach", time_ns());
      app->rt.frame(app->surface->backend);
      if (app->surface) app->surface->backend->finish();  // (closed during the frame: no surface)
      if (!app->window || !app->surface) {
        code = bench ? 2 : 1;
      } else {
        su.gpu_frame = time_ns();
        su.gpu_first = app->rt.stats;
        phase("gpu_first_frame", su.gpu_frame);
        if (bench) {
          router.navigate(bench_route);
          code = run_bench(app, bench, su, prof);
        } else {
          for (u32 i = 0; i < 8 && app->window && app->surface && app->rt.pending(); i++) app->rt.frame(app->surface->backend);
          perf::mem_checkpoint("settled");
          static const u32 kIdleSeconds[] = {1, 3, 6};
          idle_checkpoints(app, kIdleSeconds, IW_COUNT(kIdleSeconds));
          if (!app->window || !app->surface) {
            code = 1;
          } else {
            write_mem_report(app, prof.mem_report, "after startup and 6 s idle");
            app->close();
          }
        }
      }
    }
  } else {
    code = pf::run();
  }
  heap_delete(app);
  return code;
}
