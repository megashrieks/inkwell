// bench_anim: the animation module (ui/anim.h) on the testing toolkit's Screen (the real frame
// pipeline, headless, a clock the benchmark steps):
//   anim_1000_transitions_frame  a frame while 1000 elements run two transitions each (a color and
//                                a transform): every animated style written, the damage painted
//   anim_1000_transitions_start  the frame of the style change that starts them (and the one that
//                                sends them back), with the records it allocates
//   anim_spinner_busy_screen     a spinner turning over 2000 rows: one small damage per frame
//   anim_empty_frame             a frame with nothing to do on a 2000-row screen: the fixed cost of
//                                the pipeline (timers, the animation tick, the dirty checks), which
//                                every frame pays
#include "harness.h"
#include "ui/testing.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;
using iw::bench::Bench;

namespace {

StateHandle<bool> g_bench_many;

// Long transitions (1000 s): they run for the whole measurement.
Node* BenchManyTransitions() {
  g_bench_many = use_state(false);
  Str on = g_bench_many.get() ? Str("true") : Str("false");
  return div("flex flex-wrap gap-1 p-2", repeat(1000, [&](u32 i) {
    return div("size-5 rounded-sm bg-red-500 transition-[color,background-color,transform] duration-[1000s] ease-linear "
                  "data-[on=true]:translate-x-1 data-[on=true]:bg-blue-500")
        ->data("on", on)
        ->key(i);
  }));
}

Node* BenchBusyRows(bool spinner) {
  return div("flex flex-col gap-1 p-2", spinner ? icon("size-6 animate-spin", icons::Loader2) : nullptr,
                repeat(2000, [&](u32 i) {
                  return div("flex h-6 items-center gap-2 border-b px-2 text-sm", fmt("Row %u", i), icon("size-4", icons::Check))
                      ->key(i);
                }));
}
Node* BenchSpinnerRows() { return BenchBusyRows(true); }
Node* BenchQuietRows() { return BenchBusyRows(false); }

void count_frame(Bench& b, const FrameStats& f) {
  b.count("total_ns", f.total_ms * 1e6);
  if (f.timed) {  // the stage times cost clock reads: not in the empty frame, the fixed cost
    b.count("anim_ns", f.anim_ms * 1e6);
    b.count("paint_ns", f.paint_ms * 1e6);
  }
  b.count("animated", f.anim.elements);
  b.count("written", f.anim.written);
  b.count("started", f.anim.started);
  b.count("style_visited", f.style.visited);
  b.count("layout_runs", (f64)f.layout.runs);
  b.count("paint_updated", f.paint.updated);
  b.count("quads", f.paint.quads);
  b.count("damage_kpx", (f64)f.paint.damage_px * 1e-3);
  b.count("allocs", (f64)f.allocs);
}

}  // namespace

BENCH(anim_1000_transitions_frame) {
  Screen* s = heap_new<Screen>(ScreenOptions{.viewport = {1280, 900}, .animate = true});
  s->rt.options.stage_times = true;
  s->mount(BenchManyTransitions);
  g_bench_many.set(true);
  s->act();                   // 1000 elements start two transitions each
  s->advance(1000.0 / 60);    // the first frame grows the paint arrays to a thousand damage rects
  u64 before;
  b.run(iw::bench::steps([&] { before = s->doc.frame; }, [&] {
    s->advance(1000.0 / 60);  // every element moves and changes color
  }, [&] {
    b.require_work(before != s->doc.frame && s->rt.stats.anim.elements == 1000 && s->rt.stats.anim.written,
                   "transitions should update 1000 animated elements");
    count_frame(b, s->rt.stats);
  }));
  b.metric("bytes_per_animated_element", (f64)s->rt.stats.anim.bytes / max(1u, s->rt.stats.anim.elements), "B");
  heap_delete(s);
}

BENCH(anim_1000_transitions_start) {
  Screen* s = heap_new<Screen>(ScreenOptions{.viewport = {1280, 900}, .animate = true});
  s->rt.options.stage_times = true;
  s->mount(BenchManyTransitions);
  b.run(iw::bench::steps([&] {
    // Jump past the previous duration without simulating 60,000 intermediate frames.
    s->clock += 1001ull * 1000000000;
    s->rt.frame(s->canvas);
  }, [&] {
    g_bench_many.set(!g_bench_many.get());
    s->rt.frame(s->canvas);
  }, [&] {
    b.require_work(s->rt.stats.anim.started == 2000, "expected 2000 newly started transitions");
    count_frame(b, s->rt.stats);
  }));
  heap_delete(s);
}

BENCH(anim_spinner_busy_screen) {
  Screen* s = heap_new<Screen>(ScreenOptions{.viewport = {1280, 900}, .animate = true});
  s->rt.options.stage_times = true;
  s->mount(BenchSpinnerRows);
  s->advance(100);
  u64 before;
  b.run(iw::bench::steps([&] { before = s->doc.frame; }, [&] {
    s->advance(1000.0 / 60);
  }, [&] {
    b.require_work(before != s->doc.frame && s->rt.stats.anim.written, "the spinner should advance");
    count_frame(b, s->rt.stats);
  }));
  heap_delete(s);
}

BENCH(anim_empty_frame) {
  Screen* s = heap_new<Screen>(ScreenOptions{.viewport = {1280, 900}, .animate = true});
  s->mount(BenchQuietRows);
  s->advance(100);
  b.run(iw::bench::steps([] {}, [&] { s->rt.frame(nullptr); }, [&] {
    b.require_work(!s->rt.stats.style.changed && !s->rt.stats.layout.runs && !s->rt.stats.paint.updated,
                   "the idle control should have no style, layout or paint work");
    count_frame(b, s->rt.stats);
  }));
  heap_delete(s);
}

// Implementation files last (unity build).
#include "ui/testing.cpp"
#include "unity_ui.inc"
