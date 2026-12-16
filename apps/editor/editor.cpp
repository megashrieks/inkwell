// Editor: a rich text editor on the inkwell UI library, in which plugins provide every behavior
// (apps/editor/plugins.h): marks, headings, lists, quotes, code blocks, tables, links, mentions.
//
//   editor [path.md]           Opens a window with the file (a missing file opens empty, and the
//                              first save creates it). Ctrl+S saves, Ctrl+Shift+S saves as,
//                              Ctrl+O opens another file, Ctrl+N starts a new document.
//   --plugins all|none         The plugin set: all of them (the default), or none (paragraphs,
//                              headings and plain text, with undo).
//   --theme ID                 Start with that theme for this run (not saved).
//   --mode light|dark|system   Start with that mode for this run (not saved).
//   --bench OUT.json --scenario type|open|memory [--blocks N] [file.md]
//                              Measures typing, opening or memory (apps/editor/bench.h) in the
//                              window and writes the numbers to OUT.json; exits 1 when the run is
//                              rejected. Without a file: a seeded document of 10,000 blocks (or N),
//                              written beside OUT.json as editor-bench-10000.md and removed after.
//   --screenshot ROUTE OUT.png [options]
//                              Debug only, and first: the app with a document in memory, captured
//                              headlessly (CPU, no window, file read or file dialog) with the
//                              gallery's capture options (apps/gallery/README.md). The routes
//                              ("/", "/mention", "/palette", "/theme", ...) are in
//                              apps/editor/screenshot.h.
//
// The window: the menus (File, Edit, Format, Insert, View), the document's name and the Theme
// button in the title bar, the document below with its text across the window, the save's status
// at the bottom (apps/editor/editor_app.h). Reading, saving and the file changing on disk:
// apps/editor/document.h. Theme settings: apps/editor/settings.h. Closing with unsaved changes
// asks first; closing during a save waits for it, so the save's temporary file never stays beside
// the document. A save that would remove HTML comments or tags the document does not show asks
// first too.
#include "base/base.h"
#include "gpu/surface.h"
#include "perf/memory.h"
#include "platform/platform_util.h"
#include "ui/app_window.h"

#include "bench.h"
#include "editor_app.h"
#if IW_DEBUG
#include "screenshot.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if IW_OS_WINDOWS
#include <corecrt_startup.h>
#else
#include <unistd.h>
#endif

namespace editor_app {

// The arguments after the program's name, in UTF-8 (in scratch()). On Windows main's argv is in
// the code page, which cannot hold every name (a Greek file name in a Western code page): the
// arguments come from the wide command line instead.
static bool utf8_args(int argc, char** argv, Array<const char*>& out) {
#if IW_OS_WINDOWS
  (void)argc, (void)argv;
  if (_configure_wide_argv(_crt_argv_unexpanded_arguments) || !__wargv) return false;
  for (int i = 1; i < __argc; i++) out.push(pf::util::utf16_to_utf8(scratch(), (const u16*)__wargv[i], wcslen(__wargv[i])).ptr);
#else
  for (int i = 1; i < argc; i++) out.push(argv[i]);
#endif
  return true;
}

struct Options {
  String path;
  PluginSet plugins = PluginSet::All;
  const ui::ThemeRow* theme = nullptr;
  ui::ThemeMode mode = ui::ThemeMode::System;
  bool mode_set = false;
  bench::Options bench;
};

// False for an argument the usage does not list (err carries the detail for bad --theme/--mode).
static bool parse_args(Slice<const char*> args, Options& o, String& err) {
  for (usize i = 0; i < args.len; i++) {
    const char* a = args[i];
    const bool value = i + 1 < args.len;
    if (const bench::Arg b = bench::parse_option(args, i, o.bench); b != bench::Arg::Other) {
      if (b == bench::Arg::Bad) return false;
    } else if (strcmp(a, "--plugins") == 0 && value) {
      if (!parse_plugin_set(cstr(args[++i]), &o.plugins)) return false;
    } else if (const ThemeFlag tf = parse_theme_flag({args.data, args.len}, i, o.theme, o.mode, o.mode_set, err);
               tf != ThemeFlag::Other) {
      if (tf == ThemeFlag::Bad) return false;
    } else if (a[0] && a[0] != '-' && !o.path.len()) {
      o.path.append(cstr(a));
    } else {
      return false;
    }
  }
  return true;
}

static int usage() {
  fprintf(stderr, "usage: editor [path.md] [--plugins all|none] [--theme ID] [--mode light|dark|system]\n");
  fprintf(stderr, "       editor --bench OUT.json --scenario type|open|memory [--blocks N] [--plugins all|none] [path.md]\n");
#if IW_DEBUG
  fprintf(stderr, "       editor --screenshot ROUTE OUT.png [options]\n");
#endif
  return 2;
}

// path made absolute against the current folder, without "." or ".." components (fs::read_file
// and fs::save_file take absolute paths): "notes.md" in C:\docs is "C:\docs\notes.md".
static void absolute_path(Str path, String& out) {
  out.clear();
#if IW_OS_WINDOWS
  ArenaScope scope(scratch());
  const u16* wide = pf::util::utf8_to_utf16(scratch(), path);
  if (wchar_t* full = wide ? _wfullpath(nullptr, (const wchar_t*)wide, 0) : nullptr) {
    out.append(pf::util::utf16_to_utf8(scratch(), (const u16*)full, wcslen(full)));
    free(full);
    return;
  }
  out.append(path);
#else
  String joined;
  if (!path.len() || path[0] != '/') {
    char cwd[4096];
    if (getcwd(cwd, sizeof cwd)) joined.append(cstr(cwd));
    joined.append('/');
  }
  joined.append(path);
  const Str s = joined.str();
  Array<Str> parts;
  for (usize i = 0; i < s.len();) {
    usize j = i;
    while (j < s.len() && s[j] != '/') ++j;
    const Str part = sub(s, i, j - i);
    if (part == Str("..")) {
      if (parts.len) parts.pop();
    } else if (part.len() && !(part == Str("."))) {
      parts.push(part);
    }
    i = j + 1;
  }
  for (const Str& part : parts) {
    out.append('/');
    out.append(part);
  }
  if (!out.len()) out.append('/');
#endif
}

// Removes the bench's seeded file (base and platform/fs.h have no synchronous delete).
static void remove_file(Str path) {
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  if (const u16* wide = pf::util::utf8_to_utf16(scratch(), path)) _wremove((const wchar_t*)wide);
#else
  char* z = arena_array<char>(scratch(), path.len() + 1);
  memcpy(z, path.ptr, path.len());
  z[path.len()] = 0;
  remove(z);
#endif
}

// The bench's window (bench.h run's Host): input through the window's event path, a frame as the
// window runs it with the GPU's work finished, the process's memory.
struct WindowHost {
  ui::AppWindow* win;
  bool backend_changed = false;

  u64 now() const { return time_ns(); }
  void send(const pf::Event& e) { win->on_event(win->window, e); }
  // A close answered during the frame (a message while a render thread waits) takes the surface.
  void frame() {
    if (backend_changed || !win->surface) return;
    gpu::Backend* b = win->surface->backend;
    win->rt.frame(b);
    if (!win->surface) return;
    gpu::surface_check(win->surface);
    if (win->surface->backend != b) backend_changed = true;
    else b->finish();
  }
  bool pending() { return win->rt.pending(); }
  bool alive() { return !backend_changed && pf::pump() && win->window && !backend_changed; }
  template<typename F> bool wait(F&& done, f64 seconds) {
    const u64 end = time_ns() + (u64)(seconds * 1e9);
    while (!done()) {
      if (!alive() || time_ns() > end) return false;
      if (pending()) frame();
      else perf::sleep_ms(1);
    }
    return true;
  }
  pf::MemoryUsage memory() { return pf::memory_usage(); }
};

// Runs the bench on the shown window, writes its report to out and closes the window: 0, or 1 for
// a rejected run or a report that cannot be written. A backend replaced from inside a message pump
// (not only inside frame()) rejects the run too.
static int run_bench(ui::AppWindow* win, App* app, bench::Run& r, Str out) {
  if (win->surface->threaded) gpu::surface_join(win->surface);
  gpu::surface_attach(win->surface);
  win->rt.frame(win->surface->backend);
  if (win->surface) win->surface->backend->finish();
  gpu::Surface* surface = win->surface;
  if (!surface) {
    fprintf(stderr, "editor --bench: the window closed before the run\n");
    return 1;
  }
  WindowHost h{win};
  auto redraw = surface->options.changed;
  surface->options.changed = [&h, &redraw] {
    h.backend_changed = true;
    if (redraw) redraw();
  };
  gpu::surface_set_vsync(surface, false);
  r.gpu = surface->on_gpu;
  String report;
  int code = bench::run(h, app, r, report);
  if (win->surface == surface) surface->options.changed = redraw;  // a pump may have closed the window
  if (!file_write(out, report.str().ptr, report.len())) {
    fprintf(stderr, "editor --bench: cannot write %.*s\n", (int)out.len(), out.ptr);
    code = 1;
  }
  if (win->window) win->close();
  return code;
}

}  // namespace editor_app

int main(int argc, char** argv) {
  using namespace iw;
  using namespace editor_app;
  const u64 main_ns = time_ns();
#if IW_DEBUG
  if (argc > 1 && strcmp(argv[1], "--screenshot") == 0) {
    ArenaScope scope(scratch());
    Array<const char*> args;
    if (!utf8_args(argc, argv, args) || !args.len) {
      fprintf(stderr, "editor --screenshot: cannot read the Unicode command line\n");
      return 2;
    }
    String err;
    const int rc = shots::command({args.data + 1, args.len - 1}, err);
    if (rc) fprintf(stderr, "editor --screenshot: %s\n", err.c_str());
    return rc;
  }
#endif
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--screenshot") == 0) {
#if IW_DEBUG
      fprintf(stderr, "editor: --screenshot must come first; use editor --screenshot ROUTE OUT.png [options]\n");
#else
      fprintf(stderr, "--screenshot is only in debug builds: use build\\debug\\editor.exe\n");
#endif
      return 2;
    }
  }
  Options o;
  bool bad_arg = false;
  {
    ArenaScope scope(scratch());
    Array<const char*> args;
    if (!utf8_args(argc, argv, args)) {
      fprintf(stderr, "editor: cannot read the Unicode command line\n");
      return 2;
    }
    String err;
    if (!parse_args(args.slice(), o, err)) {
      if (err.len()) {
        fprintf(stderr, "editor: %s\n", err.c_str());
        return 2;
      }
      bad_arg = true;
    }
  }
  // Set only by the executable capture tests: a capture that missed the dispatch above must not
  // open the window or read a file.
  if (getenv("IW_EDITOR_CAPTURE_ONLY_V1")) {
    fprintf(stderr, "editor: capture-only mode refused interactive startup; use --screenshot ROUTE OUT.png\n");
    return 3;
  }
  if (bad_arg) return usage();
  if (const char* err = bench::check(o.bench, o.path.len() != 0)) {
    fprintf(stderr, "editor: %s\n", err);
    return usage();
  }
  // The bench's document: the file, or the seeded one written beside OUT.json (removed at the end).
  const bool bench = o.bench.out.len() != 0;
  bench::Run run;
  String bench_out, file, seed;
  if (o.path.len()) absolute_path(o.path.str(), file);
  if (bench) {
    absolute_path(o.bench.out.str(), bench_out);
    run.scenario = o.bench.scenario;
    run.plugins = o.plugins;
    if (!file.len()) {
      const u64 t = time_ns();
      if (!bench::write_seed(bench_out.str(), o.bench.blocks ? o.bench.blocks : bench::kBlocks, seed)) {
        fprintf(stderr, "editor --bench: cannot write %s\n", seed.c_str());
        return 1;
      }
      run.startup.seed = time_ns() - t;
      run.seeded = true;
      file.append(seed.str());
    }
  }

  if (!pf::init()) IW_PANIC("platform init failed");
  run.startup.process = pf::process_start_time_ns();
  run.startup.main = main_ns;
  // Benchmarks (--bench) neither read nor write user settings so every run starts the same.
  Settings saved;
  String sp;
  if (!bench) {
    ArenaScope scope(scratch());
    const Str path = settings_path(scratch());
    sp.append(path);
    settings_load(path, &saved);
  }
  App* app = heap_new<App>();
  app->settings = saved;
  if (!bench && sp.len()) {
    app->settings_path.append(sp.str());
    app->settings_written = settings_text(saved);
  }
  // memory opens the file after measuring the empty document.
  if (bench && run.scenario == bench::Scenario::Memory) run.path = file.str();
  else app->path.append(file.str());
  app->plugins = o.plugins;
  String title;
  title.append(name_of(app));
  title.append(" - Editor");

  ui::AppWindow* win = heap_new<ui::AppWindow>();
  win->rt.set_system_theme(pf::system_theme());
  win->rt.theme.set_row(*(o.theme ? o.theme : saved.theme));
  win->rt.theme.set_mode(o.mode_set ? o.mode : saved.mode);
  const pf::WindowDesc desc = {.title = title.str(),
                               .width = 1280,
                               .height = 800,
                               .min_width = 480,
                               .min_height = 320,
                               .background = window_background(win->rt.theme),
                               .title_bar = pf::TitleBar::Auto};
  // The bench attaches the GPU itself once the window shows (run_bench).
  gpu::SurfaceOptions so;
  so.auto_attach = !bench;
  if (!win->open(desc, so)) IW_PANIC("cannot create the window");
  if (bench) win->follow_visibility = false;  // a window covered by another one measures the same
  app->host.set_title = [win](Str text) {
    if (win->window) pf::window_set_title(win->window, text);
  };
  app->host.close = [win] {
    if (win->window) pf::window_request_close(win->window);
  };
  app->host.file_dialog = [win](const pf::FileDialogDesc& d, Fn<void(const pf::FileDialogResult&)> done) {
    pf::FileDialogDesc desc = d;
    desc.parent = win->window;
    pf::file_dialog(desc, done);
  };
  // The close button (or the system) asks the app first: unsaved changes, a save in flight.
  win->on_event_first = [app](const pf::Event& e) {
    if (e.kind == pf::EventKind::Close) return !request_close(app);
    if (e.kind == pf::EventKind::EndSession) settings_flush_now(app);
    return false;
  };
  win->rt.mount(EditorApp, EditorAppProps{app});
  start(app);
  // The first frame shows the document: wait for the read a little (a slow volume does not hold the
  // window back for long; the document comes in when the read ends). The bench waits for it: its
  // open numbers end at the first frame showing the file.
  {
    const u64 until = time_ns() + (bench ? 60000 : 200) * 1000000ull;
    while (app->loading && time_ns() < until) {
      pf::pump();
      perf::sleep_ms(1);
    }
  }
  pf::ShowTiming shown;
  win->show(&shown);
  run.startup.shown = shown.shown;
  const int code = bench ? run_bench(win, app, run, bench_out.str()) : pf::run();
  // A save still in flight (the system ended the loop) finishes first: its temporary is renamed or
  // removed before its on_done.
  while (app->saving || app->settings_saving) {
    if (!pf::pump()) break;
    perf::sleep_ms(1);
  }
  // pf::quit() makes pf::pump() return false without running posted callbacks, so join any
  // in-flight settings worker and flush newer changes synchronously before shutting down.
  settings_flush_now(app);
  stop(app);
  {
    const u64 until = time_ns() + 2000 * 1000000ull;
    while ((!fs::idle() || app->dialog) && time_ns() < until) {
      pf::pump();
      perf::sleep_ms(1);
    }
  }
  heap_delete(win);
  heap_delete(app);
  if (seed.len()) remove_file(seed.str());
  return code;
}
