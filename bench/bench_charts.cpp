// Fresh mount on an initialized private CPU screen, or a move between two already seen samples.
// Both include every frame through idle. Setup, queries and draw-list inspection are untimed.
#include "heap_probe.h"
static thread_local unsigned chart_mask_builds;
#define IW_TEST_CHART_MASK_BUILD() (++chart_mask_builds)
#include "../tests/chart_bench_fixture.h"

namespace iw::bench {
using namespace test_chart_bench;

static void chart_case(Bench& b, CartesianKind kind, bool hover) {
  testing::Screen* screen = nullptr;
  auto reset = [&] {
    heap_delete(screen);
    screen = heap_new<testing::Screen>(testing::ScreenOptions{.viewport = viewport, .pixels = true});
  };
  auto mount = [&] { screen->mount(chart, kind); };
  V2 first{}, second{};
  if (hover) {
    reset();
    mount();
    Rect box = hit_box(*screen, screen->root());
    IW_CHECK(!box.empty());
    first = point(box, kind, false);
    second = point(box, kind, true);
    screen->pointer_move(first);
    screen->pointer_move(second);
    screen->pointer_move(first);
  }
  auto prepare = [&] {
    if (hover) screen->pointer_move(first);
    else reset();
  };
  auto work = [&] {
    if (hover) screen->pointer_move(second);
    else mount();
  };
  auto check = [&] {
    b.require_work(hover ? tooltip_matches(*screen, kind, true) : !hit_box(*screen, screen->root()).empty(),
                   "the chart must mount and the hover must show the second sample");
  };
  b.run(steps(prepare, work, check));
  prepare();
  DrawCounts draw;
  screen->rt.on_paint = [&draw](gpu::DrawList* dl) { draw.add(*dl); };
  const u32 before = chart_mask_builds;
  HeapProbe::measure(b, work);
  check();
  b.require_work(draw.quads && (hover || (draw.series && chart_mask_builds > before)), "missing chart draw list");
  b.metric("quads", draw.quads);
  b.metric("series_quads", draw.series);
  b.metric("series_mask_builds", chart_mask_builds - before);
  heap_delete(screen);
}

BENCH(chart_line_1k_first_render) { chart_case(b, CartesianKind::Line, false); }
BENCH(chart_line_1k_hover) { chart_case(b, CartesianKind::Line, true); }
BENCH(chart_bar_50_first_render) { chart_case(b, CartesianKind::Bar, false); }
BENCH(chart_bar_50_hover) { chart_case(b, CartesianKind::Bar, true); }
}  // namespace iw::bench

#include "ui/testing.cpp"
#include "unity_ui.inc"
