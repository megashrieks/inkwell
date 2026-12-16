// Playground: everything the inkwell UI library offers in one app (apps/playground/app.h): the
// inkwell ui components with live prop controls (and the gallery's examples), the primitives (layout,
// typography, colors and tokens, every inkwell icons icon, effects, transforms, motion, overlays, text
// inputs), a live utility class editor, light and dark themes with accents, a DPI scale switch,
// and tools: an element inspector, an event log, damage flashes and a perf HUD.
//
//   playground                  Interactive. The header's buttons switch the theme, the DPI scale
//                               the UI renders at and the tools. Idle (no input, nothing animating
//                               on screen) it runs no frames and uses no CPU. Shortcuts:
//                               Ctrl+Shift+C picks an element to inspect, Ctrl+Shift+E shows the
//                               event log, Ctrl+Shift+D the damage flashes, Ctrl+Shift+H the HUD.
//   playground --smoke out.txt  Visits every page (a navigation each, frames until it settles),
//                               opens each tool, then checks that the app goes idle; writes the
//                               numbers and exits (non-zero when it does not go idle).
//   --page /components/button   Starts on that page.
//   --scale 1.5                 Renders at that DPI scale (the header's switch).
//   --no-hud                    Start without the perf HUD.
//   --timing                    Measure stages even without the interactive HUD; in captures, show the timed HUD.
//   --gl / --warp / --cpu       OpenGL, Direct3D 11 WARP, the CPU rasterizer only.
//   --screenshot ROUTE OUT.png  Debug only, and first: renders a page headlessly (CPU, no window) to a PNG;
//                               ROUTE all and a directory renders every page. Options: the gallery's
//                               (--size WxH, --scale, --theme, --mode, --state, --element, --at, --frames) and
//                               --timing, --tool inspector|events|hud, --inspect SELECTOR, --classes TEXT
//                               (screenshot.h).
#include "base/base.h"
#include "ui/app_window.h"

#include "app.h"
#include "smoke.h"
#if IW_DEBUG
#include "screenshot.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include "../gallery/art/native_priority.h"
#if IW_DEBUG && IW_OS_WINDOWS
#include <corecrt_startup.h>
#endif

namespace playground {

namespace pf = iw::platform;

constexpr const char* kHelp =
    "Usage: playground [--page ROUTE] [--scale N] [--no-hud] [--gl|--warp|--cpu] [--smoke OUT.txt] [--timing]\n"
    "  --scale N Override window DPI with a finite positive scale (for example 1.5).\n"
    "  --timing  Measure frame stages even when the interactive HUD is hidden (including --smoke).\n"
    "            Otherwise interactive stage timing follows HUD visibility.\n"
    "Debug capture: playground --screenshot ROUTE OUT.png [options] (or --screenshot all DIRECTORY)\n"
    "  --timing  Show the HUD with wall-clock timings. Off by default for repeatable PNGs.\n"
    "  --tool inspector|events|hud, --inspect SELECTOR, --classes TEXT\n"
    "  --size WxH, --scale N, --theme ID, --mode light|dark, --state STATE, --element SELECTOR, --at MS or --frames MS,MS\n";

struct Smoke {
  AppWindow* app;
  Router* router;
  String out;
  u32 frames = 0;

  bool live() const { return app->window && app->surface; }
  bool pump() const { return pf::pump() && live(); }

  // Frames until nothing is pending (animations on screen run to their end, a few seconds at most).
  bool settle() {
    return smoke_loop(time_ns() + 3000 * 1000000ull, [this] { return pump(); }, [this] {
      u64 at = app->rt.wake_at();
      if (app->rt.pending() || (at && at <= time_ns())) return frame() ? SmokeStep::More : SmokeStep::Closed;
      return at ? SmokeStep::More : SmokeStep::Done;
    });
  }
  bool frame() {
    if (!live()) return false;
    app->rt.frame(app->surface->backend);
    if (!live()) return false;
    gpu::surface_check(app->surface);
    frames++;
    return live();
  }
  bool visit(Str path) {
    if (!live()) return false;
    router->navigate(path);
    u64 t = time_ns();
    if (!frame()) return false;
    f64 first = ms_since(t);
    FrameStats f = app->rt.stats;
    if (!settle()) return false;
    MemoryStats m = app->rt.ui.memory();
    out.appendf("%-34.*s first frame %7.2f ms", (int)path.len(), path.ptr, first);
    smoke_append_stages(out, f);
    out.appendf("  %5u elements  %4u components\n", m.elements, m.components);
    return true;
  }
};

i32 run_smoke(AppWindow* app, Router* router, Tools* tools, const char* path) {
  Smoke s{app, router};
  if (!s.live()) return 1;
  gpu::surface_set_vsync(app->surface, false);
  if (!s.settle()) return 1;
  s.out.appendf("backend %.*s\n", (int)app->surface->backend->name().len(), app->surface->backend->name().ptr);
  for (const Route* r : routes::kTable) {
    if (r == &routes::Component || r == &routes::Missing) continue;
    char buf[64];
    snprintf(buf, sizeof buf, "/%.*s", r->index ? 0 : (int)r->path.len(), r->index ? "" : r->path.ptr);
    if (!s.visit(cstr(buf))) return 1;
  }
  for (const gallery::NavItem& it : gallery::kNavItems) {
    if (it.route->index) continue;
    char buf[96];
    snprintf(buf, sizeof buf, "/components/%.*s", (int)it.route->path.len(), it.route->path.ptr);
    if (!s.visit(cstr(buf))) return 1;
  }
  for (const ExtraComponent& c : kExtraComponents) {
    char buf[96];
    snprintf(buf, sizeof buf, "/components/%.*s", (int)c.path.len(), c.path.ptr);
    if (!s.visit(cstr(buf))) return 1;
  }
  // The tools on the overview: the inspector, the event log, damage flashes and the HUD.
  if (!s.visit("/")) return 1;
  tools_set_dock(tools, true, false);
  tools_select(tools, app->rt.doc.root);
  if (!s.settle()) return 1;
  tools_set_dock(tools, true, true);
  tools_set_damage(tools, true);
  if (!s.settle()) return 1;
  tools_set_dock(tools, false, false);
  tools_set_damage(tools, false);
  if (!s.settle()) return 1;
  // Idle: nothing pending, no wake-up, and no frame for a second.
  u32 before = s.frames;
  u64 until = time_ns() + 1000 * 1000000ull;
  if (!smoke_loop(until, [&s] { return s.pump(); }, [&] {
    u64 at = app->rt.wake_at();
    if ((app->rt.pending() || (at && at <= time_ns())) && !s.frame()) return SmokeStep::Closed;
    return SmokeStep::More;
  })) return 1;
  bool idle = !app->rt.pending() && app->rt.wake_at() == 0 && s.frames == before;
  pf::MemoryUsage mu = pf::memory_usage();
  s.out.appendf("idle: %s (%u frames in the idle second)\nmemory: %.1f MB private, %.1f MB working set\n", idle ? "yes" : "no",
                s.frames - before, (f64)mu.private_bytes / 1048576.0, (f64)mu.working_set / 1048576.0);
  bool ok = file_write(cstr(path), s.out.str().ptr, s.out.len());
  fputs(s.out.c_str(), stdout);
  app->close();
  return ok && idle ? 0 : 1;
}

}  // namespace playground

int main(int argc, char** argv) {
  using namespace iw;
  using namespace playground;
#if IW_DEBUG
  if (argc > 1 && strcmp(argv[1], "--screenshot") == 0) {
    String err;
    Slice<const char* const> args{argv + 2, (usize)argc - 2};
#if IW_OS_WINDOWS
    // Only the ASCII mode flag is safe to inspect in main's code-page argv.
    if (_configure_wide_argv(_crt_argv_unexpanded_arguments) || !__wargv || __argc < 2) {
      fprintf(stderr, "playground --screenshot: cannot read the Unicode command line\n");
      return 2;
    }
    ArenaScope scope(scratch());
    Array<const char*> utf8;
    for (int i = 2; i < __argc; i++)
      utf8.push(pf::util::utf16_to_utf8(scratch(), (const u16*)__wargv[i], wcslen(__wargv[i])).ptr);
    args = utf8.slice();
#endif
    int rc = shots::command(args, err);
    if (rc) fprintf(stderr, "playground --screenshot: %s\n", err.c_str());
    return rc;
  }
#endif
  // Before any option takes a value: "--scale --screenshot" must not hide the flag.
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--screenshot") == 0) {
#if IW_DEBUG
      fprintf(stderr, "playground: --screenshot must come first; use playground --screenshot ROUTE OUT.png [options]\n");
#else
      fprintf(stderr, "--screenshot is only in debug builds: use build\\debug\\playground.exe\n");
#endif
      return 2;
    }
  }
  const char* smoke = nullptr;
  const char* start = "/";
  f32 scale = 0;
  bool gl = false, cpu_only = false, warp = false, hud = true, timing = false;
  for (int i = 1; i < argc; i++) {
    Str option = cstr(argv[i]);
    if (option == "--smoke" || option == "--page" || option == "--scale") {
      if (++i == argc || !*argv[i] || starts_with(cstr(argv[i]), "--")) {
        fprintf(stderr, "playground: %s needs a value\n%s", option.ptr, kHelp);
        return 2;
      }
      if (option == "--smoke") smoke = argv[i];
      else if (option == "--page") start = argv[i];
      else {
        char* end;
        scale = strtof(argv[i], &end);
        if (*end || !__builtin_isfinite(scale) || scale <= 0) {
          fprintf(stderr, "playground: --scale '%s' must be a finite positive number\n%s", argv[i], kHelp);
          return 2;
        }
      }
    } else if (option == "--gl") gl = true;
    else if (option == "--cpu") cpu_only = true;
    else if (option == "--warp") warp = true;
    else if (option == "--no-hud") hud = false;
    else if (option == "--timing") timing = true;
    else if (option == "--help") {
      fputs(kHelp, stdout);
      return 0;
    }
  }
  // Set only by the executable capture tests: a capture that missed the dispatch above must not
  // start the interactive window.
  if (getenv("IW_PLAYGROUND_CAPTURE_ONLY_V1")) {
    fprintf(stderr, "playground: capture-only mode refused interactive startup; use --screenshot ROUTE OUT.png\n");
    return 3;
  }
  if (smoke) hud = false;
  if (!pf::init()) IW_PANIC("platform init failed");
  // Declared before the window: the router and the tools outlive the UI (heap_delete below).
  Router router(routes::kTable, {.initial = cstr(start)});
  Tools tools;
  if (timing) tools.timing = StageTiming::On;
  gallery::art::Artwork artwork(gallery::art::idle_priority);
  AppWindow* app = heap_new<AppWindow>();
  gpu::SurfaceOptions so;
  so.gpu = cpu_only ? gpu::SurfaceGpu::None : gl ? gpu::SurfaceGpu::OpenGL : warp ? gpu::SurfaceGpu::Warp : gpu::SurfaceGpu::Auto;
  if (!app->open({.title = "inkwell playground", .width = 1440, .height = 900, .min_width = 640, .min_height = 400,
                  .background = rgb(0xFFFFFF)},
                 so))
    IW_PANIC("cannot create the window");
  tools_attach(&tools, &app->rt, app);
  if (scale > 0) tools_set_scale(&tools, scale);
  tools_set_hud(&tools, hud);
  app->rt.mount(Playground, PlaygroundProps{&router, &tools, &artwork});
  app->rt.theme.set_mode(ThemeMode::System);
  app->show();
  i32 code = smoke ? run_smoke(app, &router, &tools, smoke) : pf::run();
  heap_delete(app);
  return code;
}
