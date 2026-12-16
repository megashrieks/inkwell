#include "test.h"
#include "../apps/gallery/bench_series.h"
#include "../apps/gallery/bench_effects.h"
#include "../apps/gallery/anim_demo.h"
#include "../bench/raster_check.h"
#include "../bench/harness.h"

namespace gallery {
TEST(gallery_bench_resize_rejects_missing_sample_without_changing_previous_total) {
  struct Backend {
    u32 drains = 0;
    void finish() { drains++; }
    struct Stats { f64 gpu_ms = -1; };
    Stats stats() const { return {}; }
  };
  struct Surface { Backend* backend; };
  ui::FrameStats stats{};
  stats.total_ms = 2;
  stats.layout.runs = 1;
  for (int loss = 3; loss <= 5; loss++) {  // last warmup, first measured resize, one valid sample
    Backend gpu, cpu;
    Surface surface{&gpu};
    Surface* window = &surface;  // the window's slot
    BenchDevice device;
    BenchCases cases;
    Series& resize = cases.add("resize");
    for (int i = 0; i < 7; i++) {
      device.finish_frame(window, [&](Surface* s) {
        if (i == loss) {
          s->backend = &cpu;
          device.replaced = true;
        } else if (i > loss) {
          s->backend = &gpu;
        }
      }, i >= 4 ? &resize : nullptr, stats, i == 4 ? 3.0 : 7.0);
      resize.observe(true, "resize did not reflow");
    }
    EXPECT_EQ(bench_exit(true, true, 0, device.replaced), 2);
    EXPECT_EQ(gpu.drains, (u32)loss);
    EXPECT_EQ(cpu.drains, 0u);
    REQUIRE(resize.total.len == (loss == 5 ? 1u : 0u));
    EXPECT_EQ(resize.restyled.len, resize.total.len);
    if (resize.total.len) EXPECT_EQ(resize.total[0], 5.0);
  }
}

// A close answered while finish waits (a render thread's wait answers the window's messages) clears
// the window's surface and frees it with its backend: the frame reads nothing from them after, and
// records nothing (the close ends the series' frames).
TEST(gallery_bench_close_during_finish_reads_no_freed_backend) {
  struct Surface;
  struct Backend {
    Surface** window = nullptr;
    bool closed = false;
    u32 reads_after_close = 0;
    void finish() {  // the close, answered during the wait
      *window = nullptr;
      closed = true;
    }
    struct Stats { f64 gpu_ms = 1; };
    Stats stats() {
      if (closed) reads_after_close++;
      return {};
    }
  };
  struct Surface { Backend* backend; };
  ui::FrameStats stats{};
  stats.total_ms = 2;
  stats.layout.runs = 1;
  Backend gpu;
  Surface surface{&gpu};
  Surface* window = &surface;
  gpu.window = &window;
  BenchDevice device;
  BenchCases cases;
  Series& s = cases.add("close");
  device.finish_frame(window, [](Surface*) {}, &s, stats, 0.0);
  EXPECT(!window);
  EXPECT_EQ(gpu.reads_after_close, 0u);
  EXPECT_EQ(s.total.len, 0u);
  EXPECT_EQ(s.gpu.len, 0u);
}

TEST(gallery_bench_quiet_noise_cannot_hide_semantic_failure) {
  BenchCases cases;
  Series& s = cases.add("popover_follow");
  s.record_work(1, 0, 0);
  s.observe(false, "popover did not follow its moving anchor");
  String errors;
  s.check_work(errors);
  REQUIRE(find(errors.str(), "popover did not follow") >= 0);
  EXPECT_EQ(bench_exit(true, true, 1, errors.len() != 0), 2);
  EXPECT_EQ(bench_exit(true, true, 1, false), 1);
}

TEST(gallery_bench_accordion_requires_content_progress_and_completion) {
  const bool policies[] = {false, true};
  for (bool animate : policies) {
    ui::testing::Screen screen({.animate = animate});
    screen.mount(AccordionDemo);
    auto* trigger = screen.get_by_role(ui::testing::Role::Button, "Shipping Details");
    screen.click(trigger);
    auto* region = screen.get_by_role(ui::testing::Role::Region, "Shipping Details");
    REQUIRE(region);
    effects::OpeningHeight opening;
    auto sample = [&] { opening.sample(region->rect.h(), anim_content_height(region)); };
    sample();
    screen.advance(100);
    sample();
    EXPECT(!opening.complete());
    screen.advance(100);
    sample();
    EXPECT_EQ(opening.complete(), animate);
  }
}
TEST(gallery_bench_rejects_missing_empty_and_partly_empty_work) {
  BenchCases cases;
  Series& hover = cases.add("hover");
  cases.add("caption", BenchWork::Unavailable);
  String errors;
  for (Series* s : cases.all) s->check_work(errors);
  EXPECT(find(errors.str(), "case hover did no work (frames: 0)") >= 0);
  EXPECT(find(errors.str(), "caption") < 0);
  hover.record_work(0, 0, 0);
  errors.clear();
  hover.check_work(errors);
  EXPECT(find(errors.str(), "case hover did no work (frames: 1)") >= 0);
  hover.record_work(1, 0, 0);
  hover.record_work(0, 1, 0);
  hover.record_work(0, 0, 1);
  errors.clear();
  hover.check_work(errors);
  EXPECT(find(errors.str(), "case hover did no work in 1 of 4") >= 0);

  Series& mixed = cases.add("mixed", BenchWork::AllowSomeEmpty);
  mixed.record_work(0, 0, 0);
  mixed.observe(true, "mixed case missing effect");
  errors.clear();
  mixed.check_work(errors);
  EXPECT(find(errors.str(), "case mixed did no work (frames: 1)") >= 0);
  mixed.record_work(0, 1, 0);
  mixed.observe(true, "mixed case missing effect");
  errors.clear();
  mixed.check_work(errors);
  EXPECT(!errors.len() && mixed.empty_frames == 1);
}
TEST(gallery_repaint_does_not_prove_popover_followed_anchor) {
  BenchCases cases;
  Series& s = cases.add("popover_follow");
  s.record_work(0, 0, 12);
  String errors;
  s.check_work(errors);
  EXPECT(find(errors.str(), "missing interaction check") >= 0);
  s.observe(effects::follows({50, 80}, {50, 65}, {50, 100}, {0, 20}), "popover stayed behind");
  errors.clear();
  s.check_work(errors);
  EXPECT(find(errors.str(), "popover stayed behind") >= 0);
  EXPECT(effects::follows({50, 80}, {50, 65}, {50, 85}, {0, 20}));
  EXPECT(!effects::follows({50, 80}, {50, 80}, {50, 100}, {0, 20}));
}

TEST(gallery_tab_rejects_ring_on_another_link) {
  gpu::DrawList dl;
  dl.reset();
  Rect target = {10, 40, 100, 72};
  dl.shadow({10, 4, 100, 36}, 3, {}, 0, 2, rgb(0x4477ff));
  EXPECT(!effects::painted_ring(dl, target, 1));
  dl.shadow(target, 3, {}, 0, 2, rgb(0x4477ff));
  EXPECT(effects::painted_ring(dl, target, 1));
}

// focus_tab's check reads the list each frame submits (Runtime::on_paint): after the frame a
// render thread has taken it and rt.dl holds an older frame's (with two targets in turn, the one
// two frames back: the same target). The focus alternates between two buttons; each frame shows
// the ring on the focused one, and a probe armed on the other fails that frame.
static ui::Node* TwoRingButtons() {
  Str c = "h-8 w-24 outline-none focus-visible:ring-[3px] focus-visible:ring-blue-500";
  return ui::div("flex flex-col gap-4 p-4", ui::el(ui::Tag::Button, c, "one"), ui::el(ui::Tag::Button, c, "two"));
}

TEST(gallery_tab_ring_probe_reads_the_submitted_frame) {
  ui::Runtime rt;
  gpu::Backend* b = gpu::create_render_thread(gpu::create_cpu_backend(nullptr));
  REQUIRE(b);
  rt.resize({200, 140}, 1);
  b->resize({200, 140});
  rt.mount(TwoRingButtons);
  rt.frame(b);
  ui::Element* one = rt.doc.root;
  while (one && one->tag != ui::Tag::Button) one = one->first;
  ui::Element* two = one ? one->next : nullptr;
  REQUIRE(one && two && two->tag == ui::Tag::Button);
  effects::RingProbe on, off;
  rt.on_paint = [&on, &off](gpu::DrawList* dl) {
    on.submitted(*dl);
    off.submitted(*dl);
  };
  for (u32 i = 0; i < 6; i++) {
    ui::Element* to = i % 2 ? one : two;
    ui::Element* other = i % 2 ? two : one;
    ui::focus(&rt.doc, to, true);
    on.arm(&rt.doc, to);
    off.arm(&rt.doc, other);
    rt.frame(b);
    EXPECT(on.seen);
    EXPECT(!off.seen);
  }
  rt.on_paint = nullptr;
  rt.ui.unmount();
  rt.detach_backend(b);
  heap_delete(b);
}

TEST(gallery_bench_rejects_stale_outlet) {
  ui::testing::Screen screen;
  screen.mount(+[]() {
    return ui::div("", ui::el(ui::Tag::A, "", "Badge")->aria("current", "page"),
                  ui::div("", ui::el(ui::Tag::H2, "", "Badge"), ui::div("")->data("slot", "card"))->test_id("outlet"));
  });
  EXPECT(!effects::page_is(screen.get_by_test_id("outlet"), "Badge"));
}

TEST(gallery_bench_visible_release_rows_exclude_heading) {
  ui::testing::Screen screen;
  screen.mount(ListDemo);
  Element* viewport = screen.get_by_test_id("list")->first;
  Element* rows[8];
  u32 n = effects::visible_release_rows(viewport, &screen.doc, rows);
  REQUIRE(n >= 2);
  screen.hover(viewport->first->first);  // the Releases heading
  for (u32 i = 0; i < n; i++) EXPECT(!effects::hovered(rows[i], screen.doc.hover));
  for (u32 i = 0; i < n; i++) {
    screen.hover(rows[i]);
    EXPECT(effects::hovered(rows[i], screen.doc.hover));
    if (i) EXPECT(!effects::hovered(rows[i-1], screen.doc.hover));
  }
}

TEST(raster_dispatch_rejects_clear_only_and_unrelated_ink) {
  u32 canvas[64] = {};
  Rect label = {2, 2, 7, 5};
  EXPECT(!bench::raster_label_has_ink(canvas, {8, 8}, label));
  canvas[8] = 255;
  EXPECT(!bench::raster_label_has_ink(canvas, {8, 8}, label));
  canvas[27] = 255;
  EXPECT(bench::raster_label_has_ink(canvas, {8, 8}, label));
}

TEST(bench_iteration_excludes_setup_and_observation) {
  u64 ticks = 0;
  auto work = bench::steps([&] { ticks += 100; }, [&] { ticks += 7; }, [&] {
    ticks += 300;
    heap_free(heap_alloc(16));
  });
  auto clock = [&] { return ticks; };
  auto t = bench::IterOf<decltype(work)>::sample(work, 3, {1, 0}, clock, clock);
  EXPECT_EQ(ticks, 1221u);
  EXPECT_EQ(t.ns, 21.0);
  EXPECT_EQ(t.untimed_allocs, 3u);
  auto entire = +[](void* ctx, u64 n) -> bench::Bench::IterTime {
    u64& ticks = *(u64*)ctx;
    auto steps = bench::steps([&] { ticks += 100; }, [&] { ticks += 7; }, [&] { ticks += 300; });
    auto clock = [&] { return ticks; };
    return bench::IterOf<decltype(steps)>::sample(steps, n, {1, 0}, clock, clock);
  };
  EXPECT_EQ(bench::profile_iteration_ns(entire, &ticks, 3, clock), 407.0);
}
}  // namespace gallery
