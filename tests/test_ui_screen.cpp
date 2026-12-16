// The testing toolkit on the frame pipeline: clicks and hovers land where hit testing says, Tab walks
// the real tab order, inkwell ui components (ui/components) get their computed styles, boxes and
// pixels checked, and the theme follows played system theme changes into the window chrome.
#include "test.h"
#include "text/text_layout.h"
#include "ui/components/components.h"
#include "ui/testing.h"
#include "ui/scroll_motion_internal.h"
#include "ui/runtime_frame_batch.h"
#include "platform/platform_util.h"
#include "screen_error_count.h"
#include "ui/diagnostics_internal.h"
#include <stdio.h>
#include <stdlib.h>

namespace iw::ui::test_screen {

using testing::Role;
using testing::Screen;
using testing::ScreenOptions;
using platform::Key;
using namespace components;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

#if IW_DEBUG
namespace trace_names {
namespace app { struct Item {}; }
template<typename T, int N> static Node* Cell(const int& n) { return div("", fmt("%d", n + N)); }
template<typename T> static Node* Row(const int& n) { return div("", fmt("%d", n)); }
static Node* Table() { return div("", component<Cell<app::Item, 2>>(1), component<Row<app::Item>>(2)); }
}

TEST(ui_render_trace_template_component_names) {
  Screen s;
  s.ui.set_render_logging(true);
  s.mount<trace_names::Table>();
  auto entries = s.ui.render_log();
  REQUIRE_EQ(entries.len, 3u);
  // Some clang versions omit function template arguments in pointer substitutions. Keep
  // exactly what the compiler supplies; exercise both full substitution spellings as well.
  constexpr Str cell = "iw::ui::test_screen::trace_names::Cell", row = "iw::ui::test_screen::trace_names::Row";
  EXPECT(entries[1].component == cell || (starts_with(entries[1].component, cell) && ends_with(entries[1].component, "Item, 2>")));
  EXPECT(entries[2].component == row || (starts_with(entries[2].component, row) && ends_with(entries[2].component, "app::Item>")));
  EXPECT_EQ(ui::detail::signature_function_name("Str function_name() [F = &Cell<Item, 2>]"), "Cell<Item, 2>");
  EXPECT_EQ(ui::detail::signature_function_name("Str function_name() [F = Row<app::Item>; T = int]"), "Row<app::Item>");
}
#endif

TEST(ui_screen_scroll_fade_edges_follow_content) {
  Screen s({.viewport = {72, 72}, .pixels = true});
  route(s);
  s.mount(+[]() {
    return div("size-16 overflow-auto rounded-lg bg-white isolate scroll-fade",
                  div("relative z-10 size-48 bg-[#18405c]"))->test_id("port");
  });
  Element* port = s.get_by_test_id("port");
  REQUIRE(port && port->first);
  REQUIRE_EQ(scroll_max(port), (V2{128, 128}));
  const Color ink = rgb(0x18405c);
  auto edges = [&](bool left, bool top, bool right, bool bottom) {
    Color px[] = {s.pixel(1, 32), s.pixel(32, 1), s.pixel(63, 32), s.pixel(32, 63)};
    const bool shown[] = {left, top, right, bottom};
    for (u32 i = 0; i < 4; ++i) {
      if (shown[i]) EXPECT(px[i].r > 165 && px[i].g > 175 && px[i].b > 185);
      else EXPECT_EQ(px[i], ink);
    }
    EXPECT_EQ(s.pixel(32, 32), ink);
    EXPECT_EQ(s.pixel(0, 0), s.pixel(70, 70));  // clipped to the rounded viewport
    EXPECT_EQ(hit_test(&s.doc, {1, 32}).el, port->first);
  };
  edges(false, false, true, true);
  s.wheel(port, {1, -1});
  REQUIRE(port->scroll().x > 0 && port->scroll().x < 128 && port->scroll().y > 0 && port->scroll().y < 128);
  edges(true, true, true, true);
  REQUIRE(scroll_to(port, {128, 128}));
  s.act();
  edges(true, true, false, false);
  s.unhover();
  s.advance(2000);  // the existing thumb hide and layer trim, not a fade timer
  EXPECT_EQ(s.rt.wake_at(), 0u);
  u64 frame = s.rt.stats.frame;
  s.advance(2000);
  EXPECT_EQ(s.rt.stats.frame, frame);
}

TEST(ui_screen_scroll_fade_scope_and_short_scroll) {
  Screen s({.viewport = {64, 160}, .pixels = true});
  route(s);
  s.mount(+[]() {
    return div("bg-white",
                  div("h-8 overflow-auto scroll-fade", div("h-8 bg-black")),
                  div("h-8 overflow-auto scroll-fade-x", div("w-32 h-16 bg-black")),
                  div("h-8 overflow-auto scroll-fade scroll-fade-none", div("h-16 bg-black")),
                  div("h-8 overflow-auto", div("h-16 bg-black")),
                  div("h-8 overflow-auto scroll-fade-y", div("h-[34px] bg-black"))->test_id("short"));
  });
  EXPECT_EQ(s.pixel(32, 31), rgb(0));       // exact fit
  EXPECT(s.pixel(63, 48).r > 165);          // horizontal only, a transparent port on white
  EXPECT_EQ(s.pixel(32, 63), rgb(0));
  EXPECT_EQ(s.pixel(32, 95), rgb(0));       // explicit none
  EXPECT_EQ(s.pixel(32, 127), rgb(0));      // no opt-in
  EXPECT(s.pixel(32, 159).r > 100);         // just two pixels left to scroll
  EXPECT_EQ(s.pixel(32, 157), rgb(0));
  Element* port = s.get_by_test_id("short");
  REQUIRE(port && scroll_to(port, {0, 2}));
  s.act();
  EXPECT(s.pixel(32, 128).r > 100);
  EXPECT_EQ(s.pixel(32, 130), rgb(0));
  EXPECT_EQ(s.pixel(32, 159), rgb(0));
}

TEST(ui_screen_scroll_fade_keeps_pixel_moves_exact) {
  Screen s({.viewport = {192, 160}, .pixels = true});
  route(s);
  s.mount(+[]() {
    return div("w-24 h-20 overflow-auto bg-[#203040] scroll-fade-y",
                  div("h-16 bg-white"), div("h-16 bg-[#fecc20]"), div("h-16 bg-white"))->test_id("port");
  });
  Element* port = s.get_by_test_id("port");
  REQUIRE(port);
  Array<u8> incremental, full;
  incremental.resize(96 * 80 * 4);
  full.resize(incremental.len);
  const f32 offsets[] = {5, 12, 20, 15, 7, 0};
  for (f32 y : offsets) {
    REQUIRE(scroll_to(port, {0, y}));
    s.rt.frame(s.canvas);
    EXPECT(s.rt.stats.paint.moved_px > 0);
    s.act();
    REQUIRE(s.canvas->read_pixels({0, 0, 96, 80}, incremental.data));
    s.rt.repaint();
    s.act();
    REQUIRE(s.canvas->read_pixels({0, 0, 96, 80}, full.data));
    EXPECT(memcmp(incremental.data, full.data, full.len) == 0);
  }
}

TEST(ui_screen_scroll_fade_review_track_click) {
  for (int fade = 0; fade != 2; ++fade) {
    Screen s({.viewport = {128, 96}});
    u32 clicks = 0;
    struct Props { bool fade; u32* clicks; };
    s.mount(+[](const Props& p) {
      return div(p.fade ? Str("w-[100px] h-16 overflow-auto scroll-fade-y") : Str("w-[100px] h-16 overflow-auto"),
                    el(Tag::Button, "relative z-10 block w-full h-16", "Press")->on_click([n = p.clicks] { ++*n; }),
                    div("h-32"))->test_id("port");
    }, Props{fade != 0, &clicks});
    Element* port = s.get_by_test_id("port");
    REQUIRE(port && scroll_max(port).y == 128);
    s.click_at({95, 40});
    EXPECT_EQ(clicks, 1u);
    EXPECT_EQ(port->scroll().y, 0.f);
  }
}

TEST(ui_screen_scroll_fade_review_contour) {
  Screen s({.viewport = {128, 72}, .pixels = true});
  s.mount(+[]() {
    return div("flex bg-black", div("size-16 rounded-[16px] overflow-y-auto bg-white scroll-fade-y",
                                         div("w-8 h-48 bg-black")),
                  div("size-16 border-[0.5px] border-black overflow-y-auto bg-white scroll-fade-y",
                         div("w-4 h-48 bg-black")));
  });
  EXPECT_EQ(s.pixel(0, 63), rgb(0));
  EXPECT_EQ(s.pixel(96, 63), rgb(0));
  EXPECT(s.pixel(16, 62).r > 200);
}

TEST(ui_screen_scroll_fade_review_transformed_damage) {
  Screen s({.viewport = {96, 80}, .pixels = true});
  s.mount(+[]() {
    return div("origin-top-left scale-[16] w-8 h-8 overflow-hidden bg-white scroll-fade-t",
                  div("h-24 bg-black"))->test_id("port");
  });
  Element* port = s.get_by_test_id("port");
  REQUIRE(port && scroll_to(port, {0, 0.51f}));
  s.act();
  Color full = s.pixel(32, 13);
  REQUIRE(full.r > 0 && full.r < 255);
  paint_damage(&s.doc, {32, 13, 33, 14});
  s.rt.frame(s.canvas);
  EXPECT(!s.rt.stats.paint.full);
  EXPECT_EQ(s.pixel(32, 13), full);
}

TEST(ui_screen_scroll_fade_review_outer_move) {
  for (int fade = 0; fade != 2; ++fade) {
    Screen s({.viewport = {192, 160}, .pixels = true});
    s.mount(+[](const bool& fade) {
      return div("w-24 h-20 overflow-auto", div("h-16 bg-white"), div("h-16 bg-black"),
                    div(fade ? Str("h-16 overflow-auto scroll-fade") : Str("h-16 overflow-auto"),
                           div("h-16 bg-white")))->test_id("list");
    }, fade != 0);
    Element* list = s.get_by_test_id("list");
    REQUIRE(list && scroll_max(list->last).y == 0 && s.box(list->last).y0 >= 80);
    REQUIRE(scroll_to(list, {0, 8}));
    s.rt.frame(s.canvas);
    EXPECT(s.rt.stats.paint.moved_px > 0);
    Array<u8> incremental, full;
    incremental.resize(96 * 80 * 4);
    full.resize(incremental.len);
    REQUIRE(s.canvas->read_pixels({0, 0, 96, 80}, incremental.data));
    s.rt.repaint();
    s.act();
    REQUIRE(s.canvas->read_pixels({0, 0, 96, 80}, full.data));
    EXPECT(memcmp(incremental.data, full.data, full.len) == 0);
  }
}

TEST(ui_screen_scroll_fade_culls_hidden_bands) {
  Screen s({.viewport = {128, 128}, .pixels = true});
  s.mount(+[]() {
    return div("flex pt-8", div("w-16 h-12 overflow-hidden",
                  div("relative -top-4 size-16 overflow-hidden bg-white scroll-fade-t",
                         div("h-48 bg-black"))->test_id("port")),
                  div("size-16 overflow-hidden bg-white hover:scroll-fade-t",
                         div("h-48 bg-black"))->test_id("visible"));
  });
  Element* port = s.get_by_test_id("port");
  REQUIRE(port && scroll_to(port, {0, 32}));
  s.act();
  s.rt.repaint();
  s.act();
  EXPECT_EQ(s.rt.dl.gradients.len, 0u);
  EXPECT_EQ(s.pixel(32, 32), rgb(0));
  Element* visible = s.get_by_test_id("visible");
  REQUIRE(visible && scroll_to(visible, {0, 32}));
  s.act();
  s.rt.repaint();
  s.act();
  EXPECT_EQ(s.rt.dl.gradients.len, 0u);  // the visible scrollport has no matching fade yet
  s.hover(visible);
  s.rt.repaint();
  s.act();
  EXPECT_EQ(s.rt.dl.gradients.len, 1u);
  paint_damage(&s.doc, {88, 60, 104, 68});
  s.rt.frame(s.canvas);
  EXPECT(!s.rt.stats.paint.full);
  EXPECT_EQ(s.rt.dl.gradients.len, 0u);
  s.unhover();
  s.rt.repaint();
  s.act();
  EXPECT_EQ(s.rt.dl.gradients.len, 0u);
}

TEST(ui_screen_scroll_fade_review_opacity_wake) {
  for (int mode = 0; mode != 3; ++mode) {
    Screen s({.viewport = {96, 80}, .pixels = true});
    s.mount(+[](const int& mode) {
      return div("size-full bg-black", div(
          mode ? Str("size-16 bg-white opacity-50 overflow-hidden scroll-fade-y") :
                 Str("size-16 bg-white opacity-50 overflow-hidden"),
          mode == 2 ? div("h-32 bg-black") : nullptr));
    }, mode);
    if (mode == 2) {
      EXPECT_EQ(s.pixel(32, 32), rgb(0));
      EXPECT(s.pixel(32, 63).r >= 115 && s.pixel(32, 63).r <= 130);
    } else {
      EXPECT_EQ(s.canvas->stats().layers, 0u);
      EXPECT_EQ(s.rt.wake_at(), 0u);
      EXPECT(s.pixel(32, 32).r >= 127 && s.pixel(32, 32).r <= 128);
    }
  }
}

static Node* MotionBands() {
  return div("h-[100px] w-[100px] overflow-auto", div("h-[100px] bg-red-500"),
                div("h-[100px] bg-blue-500"), div("h-[100px] bg-red-500"))->test_id("viewport");
}

TEST(ui_smooth_scroll_progress_and_idle) {
  Screen s({.viewport = {100, 100}, .pixels = true, .animate = true});
  route(s);
  s.mount(MotionBands);
  Element* el = s.get_by_test_id("viewport");
  const Color red = s.pixel(10, 50);
  REQUIRE(red.r > red.b);
  u32 requests = s.frames_requested;
  scroll_detail::smooth_to(s.rt, el, {-100, -100});
  EXPECT_EQ(s.frames_requested, requests);
  const f32 stops[] = {50, 300};
  scroll_detail::smooth_to(s.rt, el, {100, 160}, {}, {stops, 2});
  EXPECT_EQ(s.frames_requested, requests + 1);
  EXPECT(s.rt.anim_wake_at() != 0);
  EXPECT(el->scroll() == V2{});
  const f32 positions[] = {31.25f, 100.0f, 168.75f, 200.0f};
  for (f32 expected : positions) {
    s.advance(50);
    EXPECT_EQ(el->scroll().x, 0.0f);
    EXPECT_EQ(el->scroll().y, expected);
    Color center = s.pixel(10, 50);
    EXPECT(expected == 100 ? center.b > center.r : center == red);
    if (test::verbose()) {
      printf("  offset %6.2f, viewport column:", expected);
      for (i32 y = 10; y < 100; y += 20) {
        Color c = s.pixel(10, y);
        printf(" %02x%02x%02x", c.r, c.g, c.b);
      }
      printf("\n");
    }
  }
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
  s.advance(3000);  // let the ordinary overlay and CPU layer trim finish
  u64 frames = s.doc.frame;
  requests = s.frames_requested;
  s.advance(5000);
  EXPECT_EQ(s.doc.frame, frames);
  EXPECT_EQ(s.frames_requested, requests);
  EXPECT_EQ(s.rt.wake_at(), 0u);
}

TEST(ui_smooth_scroll_interruption) {
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(MotionBands);
  Element* el = s.get_by_test_id("viewport");
  scroll_detail::smooth_to(s.rt, el, {0, 200});
  s.advance(100);
  REQUIRE_EQ(el->scroll().y, 100.0f);
  scroll_detail::smooth_to(s.rt, el, {});
  s.advance(100);
  EXPECT_EQ(el->scroll().y, 50.0f);
  s.wheel(el, {0, -1});
  f32 wheel_y = el->scroll().y;
  EXPECT(wheel_y > 50);
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
  s.advance(250);
  EXPECT_EQ(el->scroll().y, wheel_y);
  scroll_detail::smooth_to(s.rt, el, {});
  EXPECT(!scroll_to(el, el->scroll()));  // even a stationary instant request supersedes motion
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
  scroll_detail::smooth_to(s.rt, el, {});
  s.ui.unmount();
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
}

TEST(ui_smooth_scroll_reduced_motion) {
  Screen s({.animate = true});
  route(s);
  s.mount(MotionBands);
  Element* el = s.get_by_test_id("viewport");
  scroll_detail::smooth_to(s.rt, el, {0, 1000});
  s.advance(50);
  REQUIRE(el->scroll().y > 0 && el->scroll().y < 200);
  s.rt.options.media.reduced_motion = true;
  s.advance(20);
  EXPECT_EQ(el->scroll().y, 200.0f);
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
}

TEST(ui_smooth_scroll_shrinking_bounds) {
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(+[]() {
    return div("h-screen overflow-auto", div("h-[300px]"))->test_id("viewport");
  });
  Element* el = s.get_by_test_id("viewport");
  scroll_detail::smooth_to(s.rt, el, {0, 200});
  s.advance(100);
  REQUIRE_EQ(el->scroll().y, 100.0f);
  s.resize({100, 180});
  s.advance(10);
  EXPECT(el->scroll().y > 100 && el->scroll().y <= 120);
  s.advance(30);
  EXPECT_EQ(el->scroll().y, 120.0f);
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
}

TEST(ui_smooth_scroll_axis_eligibility) {
  static StateHandle<bool> clipped;
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(+[]() {
    clipped = use_state(true);
    Str classes = clipped.get() ? Str("size-[100px] overflow-x-clip overflow-y-auto")
                                : Str("size-[100px] overflow-x-hidden overflow-y-auto");
    return div(classes, div("size-[300px] bg-red-500"))->test_id("viewport");
  });
  Element* el = s.get_by_test_id("viewport");
  // The content overflows the clipped axis, which still has no scroll range.
  REQUIRE(el->scroll_size().x >= 300);
  REQUIRE_EQ(scroll_max(el).x, 0.f);
  u32 events = 0;
  u32 listener = add_document_listener(&s.doc, EventType::Scroll, [&events](Event&) { events++; }, true);
  u32 requests = s.frames_requested;
  u64 frames = s.doc.frame;
  scroll_detail::smooth_to(s.rt, el, {100, 0});
  s.advance(200);
  EXPECT_EQ(el->scroll().x, 0.f);
  EXPECT_EQ(events, 0u);
  EXPECT_EQ(s.frames_requested, requests);
  EXPECT_EQ(s.doc.frame, frames);
  clipped.set(false);
  s.act();
  scroll_detail::smooth_to(s.rt, el, {180, 160});
  s.advance(50);
  EXPECT(el->scroll().x > 0);
  clipped.set(true);  // the remaining ticks cannot restore the now-ineligible offset
  s.act();
  s.advance(150);
  EXPECT_EQ(el->scroll().x, 0.f);
  EXPECT_EQ(el->scroll().y, 160.f);
  remove_document_listener(&s.doc, listener);
}

TEST(ui_smooth_scroll_focus_reveal) {
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(+[]() {
    return div("h-[100px] overflow-auto", el(Tag::Button, "h-8", "First")->test_id("button"),
                  div("h-[300px]"))->test_id("viewport");
  });
  Element* el = s.get_by_test_id("viewport");
  scroll_detail::smooth_to(s.rt, el, {0, 200});
  s.tab();  // first button already visible: reveal has no offset delta
  REQUIRE(s.doc.focus == s.get_by_test_id("button"));
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
  s.advance(250);
  EXPECT_EQ(el->scroll().y, 0.f);
  EXPECT(element_box(s.doc.focus).border.y0 >= element_box(el).padding.y0);
}

TEST(ui_smooth_scroll_rect_into_view_interrupts_motion_when_visible) {
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(+[]() {
    return div("h-[100px] overflow-auto", div("h-8")->test_id("item"), div("h-[300px]"))->test_id("viewport");
  });
  Element* el = s.get_by_test_id("viewport");
  Element* item = s.get_by_test_id("item");
  scroll_detail::smooth_to(s.rt, el, {0, 200});
  EXPECT(!scroll_rect_into_view(item, element_box(item).border));
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
  s.advance(250);
  EXPECT_EQ(el->scroll().y, 0.f);
}

TEST(ui_smooth_scroll_opposite_wheel_cancels_before_first_tick) {
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(+[]() { return div("h-[100px] overflow-auto", div("h-[800px]"))->test_id("viewport"); });
  Element* el = s.get_by_test_id("viewport");
  scroll_to(el, {0, 500}, {.behavior = ScrollBehavior::Smooth});
  s.wheel(el, {0, 1});  // wheel up at y = 0 opposes downward smooth scroll before its first tick
  s.advance(250);
  EXPECT_EQ(el->scroll().y, 0.f);
}

static Node* OffscreenMotion() {
  return div("", div("h-[300px]"), div("h-[100px] overflow-auto", div("h-[300px] bg-blue-500"))->test_id("off"));
}

TEST(ui_smooth_scroll_offscreen_settlement) {
  platform::util::FrameRequests queue;
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(OffscreenMotion);
  Element* el = s.get_by_test_id("off");
  REQUIRE(element_box(el).border.y0 >= s.doc.viewport.y);
  u64 frames = s.doc.frame;
  u32 requests = s.frames_requested;
  s.rt.host_wake_slot = &queue.runtime_at;
  u64 external = queue.wake_at = s.clock + 450000000;
  queue.content_at = external + 1;
  scroll_detail::smooth_to(s.rt, el, {0, 200});
  EXPECT_EQ(s.frames_requested, requests);
  u64 original = queue.next_at();
  REQUIRE_EQ(original, s.clock + 200000000);
  EXPECT_EQ(s.doc.frame, frames);
  EXPECT_EQ(el->scroll().y, 0.f);
  s.clock += 100000000;
  scroll_detail::smooth_to(s.rt, el, {0, 170});
  EXPECT_EQ(queue.next_at(), s.clock + 200000000);
  EXPECT(!queue.due(original));
  scroll_detail::smooth_to(s.rt, el, {});
  EXPECT_EQ(queue.runtime_at, 0u);
  EXPECT_EQ(queue.next_at(), external);
  EXPECT(!queue.due(s.clock + 200000000));

  scroll_detail::smooth_to(s.rt, el, {0, 200});
  EXPECT_EQ(s.frames_requested, requests);
  REQUIRE_EQ(queue.next_at(), s.clock + 200000000);
  s.clock = queue.next_at();
  queue.content_at = s.clock;  // content wins the coincident runtime wake, not the later external wake
  EXPECT(!queue.take_wake(s.clock));
  EXPECT_EQ(queue.next_at(), external);
  EXPECT(!queue.due(external - 1));
  EXPECT(queue.take_wake(external));
  EXPECT_EQ(queue.next_at(), 0u);
  s.rt.frame(s.canvas);
  EXPECT_EQ(s.doc.frame - frames, 1u);
  EXPECT_EQ(el->scroll().y, 200.f);
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);

  u32 arms = iw_test_runtime_wake_arms;
  requests = s.frames_requested;
  {
    runtime_detail::FrameRequestBatch event(s.rt);
    scroll_detail::smooth_to(s.rt, el, {0, 150});
    s.rt.request_work_frame();  // other work needs this frame regardless of the delayed motion
    scroll_detail::smooth_to(s.rt, el, {0, 100});
  }
  EXPECT_EQ(s.frames_requested - requests, 1u);
  EXPECT_EQ(iw_test_runtime_wake_arms, arms);
}

TEST(ui_smooth_scroll_offscreen_instant) {
  for (int pref = 0; pref < 2; pref++) {
    Screen s({.viewport = {100, 100}, .animate = true});
    route(s);
    s.mount(OffscreenMotion);
    Element* el = s.get_by_test_id("off");
    s.rt.options.instant_animations = pref == 0;
    s.rt.options.media.reduced_motion = pref == 1;
    u32 scrolls = 0;
    u32 listener = add_document_listener(&s.doc, EventType::Scroll, [&scrolls](Event&) { scrolls++; }, true);
    u32 requests = s.frames_requested;
    scroll_detail::smooth_to(s.rt, el, {0, 200});
    REQUIRE_EQ(s.frames_requested - requests, 1u);
    s.rt.frame(s.canvas);  // same clock as the request
    EXPECT_EQ(el->scroll().y, 200.f);
    EXPECT_EQ(scrolls, 1u);
    EXPECT_EQ(s.rt.anim_wake_at(), 0u);
    remove_document_listener(&s.doc, listener);
  }
}

TEST(ui_smooth_scroll_absorbed_startup) {
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(MotionBands);
  Element* el = s.get_by_test_id("viewport");
  u32 before = iw_test_motion_visibility;
  scroll_detail::smooth_to(s.rt, el, {0, 150});
  REQUIRE(iw_test_motion_visibility > before);
  struct Start { Runtime& rt; Element* el; } start{s.rt, el};
  s.rt.on_frame_start = [ctx = &start] {
    u32 walks = iw_test_motion_visibility;
    scroll_detail::smooth_to(ctx->rt, ctx->el, {0, 100});
    EXPECT_EQ(iw_test_motion_visibility, walks);
  };
  s.rt.frame(s.canvas);
  s.rt.on_frame_start = nullptr;
  s.advance(200);
  EXPECT_EQ(el->scroll().y, 100.f);
}

TEST(ui_smooth_scroll_owned_root) {
  Screen s({.viewport = {100, 100}, .animate = true}), other;
  route(s);
  route(other);
  s.mount(+[]() { return div("h-[300px] bg-blue-500"); });
  other.mount(MotionBands);
  s.rt.theme.set_root_classes("h-[100px] overflow-auto");
  s.act();
  Element* root = s.doc.root;
  REQUIRE(scroll_max(root).y >= 200);
  scroll_detail::smooth_to(other.rt, root, {0, 100});
  EXPECT_EQ(other.rt.anim_wake_at(), 0u);
  scroll_detail::smooth_to(s.rt, root, {0, 100});
  s.advance(100);
  EXPECT_EQ(root->scroll().y, 50.f);
  EXPECT(!scroll_to(root, root->scroll()));
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
  s.advance(250);
  EXPECT_EQ(root->scroll().y, 50.f);
  EXPECT(scroll_to(root, {0, 75}));
  s.advance(3000);  // the root's overlay expires on its owning runtime's clock as well
  EXPECT_EQ(s.rt.wake_at(), 0u);
}

TEST(ui_smooth_scroll_backend_generation) {
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(MotionBands);
  Element* el = s.get_by_test_id("viewport");
  u32 calls = 0;
  u32 listener = add_document_listener(&s.doc, EventType::Scroll, [&](Event&) {
    calls++;
    s.rt.backend_changed();  // invalidate generation only; no resource is destroyed
  }, true);
  u64 published = s.rt.stats.frame;
  scroll_detail::smooth_to(s.rt, el, {0, 100});
  s.clock += 100000000;
  s.rt.frame(nullptr);
  EXPECT_EQ(calls, 1u);
  EXPECT_EQ(s.rt.stats.frame, published);
  EXPECT(!s.rt.absorb_requests);
  remove_document_listener(&s.doc, listener);
  s.act();
  EXPECT(s.rt.stats.frame > published);
}

TEST(ui_smooth_scroll_retiring_target) {
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount(MotionBands);
  Element* el = s.get_by_test_id("viewport");
  auto notify = s.doc.on_destroy;
  bool checked = false;
  s.doc.on_destroy = [&](Element* retiring) {
    if (retiring == el) {
      checked = true;
      scroll_detail::smooth_to(s.rt, retiring, {0, 100});
      EXPECT_EQ(s.rt.anim_wake_at(), 0u);  // checked while the host is still attached and live
    }
    notify(retiring);
  };
  s.ui.unmount();
  s.doc.on_destroy = notify;
  EXPECT(checked);
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
}

TEST(ui_screen_scroll_fade_drawable_hairline) {
  Screen s({.viewport = {72, 72}, .pixels = true});
  s.mount(+[]() {
    return div("size-16 border-[0.5px] border-black overflow-y-auto bg-white scroll-fade-y",
                  div("h-16 w-12 bg-black"))->test_id("port");
  });
  Element* port = s.get_by_test_id("port");
  REQUIRE(port && scroll_max(port).y == 1 && port->scroll().y == 0);
  EXPECT_EQ(s.rt.dl.gradients.len, 1u);
  EXPECT(s.pixel(32, 62).r > 0 && s.pixel(32, 62).r < 255);
  EXPECT_EQ(s.pixel(32, 61), rgb(0));
  EXPECT_EQ(s.pixel(56, 63), rgb(0));  // border, clear of the child
}

TEST(ui_screen_scroll_fade_drawable_rounded_clip) {
  const int offsets[] = {0, 1, 6, 46};
  for (int offset : offsets) {
    Screen s({.viewport = {100, 100}, .pixels = true});
    s.mount(+[](const int& x) {
      return div(x == 1 ? Str("size-[100px] rounded-full border-l border-black overflow-hidden bg-white")
                           : Str("size-[100px] rounded-full overflow-hidden bg-white"),
                    div(x == 46 ? Str("ml-[46px] w-2 h-20 overflow-hidden bg-white scroll-fade-t") :
                           x == 6 ? Str("ml-[6px] w-2 h-20 overflow-hidden bg-white scroll-fade-t") :
                                    Str("w-2 h-20 overflow-hidden bg-white scroll-fade-t"),
                           div("h-48 bg-black"))->test_id("port"));
    }, offset);
    Element* port = s.get_by_test_id("port");
    REQUIRE(port && scroll_to(port, {0, 32}));
    s.act();
    s.rt.repaint();
    s.act();
    // At x=1 an unequal left border makes the ancestor's padding clip elliptical.
    // At x=6 the band's closest pixel center reaches only the AA fringe.
    EXPECT_EQ(s.rt.dl.gradients.len, offset >= 6 ? 1u : 0u);
    EXPECT_EQ(s.pixel(offset + 4, 40), rgb(0));  // the port itself is always visible
    if (offset == 46) EXPECT(s.pixel(50, 4).r > 100);
  }
}

TEST(ui_screen_scroll_fade_drawable_opacity) {
  const bool overflows[] = {false, true};
  for (bool visible : overflows) {
    Screen s({.viewport = {72, 72}, .pixels = true});
    s.mount(+[](const bool& overflow) {
      return div("size-full bg-black",
                    div("size-16 bg-white opacity-50 overflow-hidden scroll-fade-y",
                           div(overflow ? Str("h-20") : Str("h-[64.25px]")))->test_id("port"));
    }, visible);
    Element* port = s.get_by_test_id("port");
    REQUIRE(port && scroll_max(port).y == (visible ? 16.f : 0.25f));
    EXPECT_EQ(s.rt.dl.gradients.len, visible ? 1u : 0u);
    EXPECT_EQ(s.canvas->stats().layers, visible ? 1u : 0u);
    if (!visible) EXPECT_EQ(s.rt.wake_at(), 0u);
    Color center = s.pixel(32, 32);
    EXPECT(center.r >= 127 && center.r <= 128);
    EXPECT_EQ(s.pixel(32, 63), center);  // the group blends once, including at the band
  }
}

TEST(ui_screen_scroll_fade_drawable_opacity_revealed) {
  Screen s({.viewport = {72, 72}, .pixels = true});
  s.mount(+[]() {
    return div("size-16 overflow-hidden bg-black", div("h-8"),
                  div("opacity-50", div("size-16 bg-white overflow-hidden scroll-fade-b",
                                              div("h-20"))))->test_id("outer");
  });
  Element* outer = s.get_by_test_id("outer");
  REQUIRE(outer && scroll_max(outer).y == 32);
  EXPECT_EQ(s.rt.dl.gradients.len, 0u);
  EXPECT_EQ(s.canvas->stats().layers, 0u);
  EXPECT_EQ(s.rt.wake_at(), 0u);
  REQUIRE(scroll_to(outer, {0, 32}));
  s.act();
  EXPECT_EQ(s.rt.dl.gradients.len, 1u);
  EXPECT_EQ(s.canvas->stats().layers, 1u);
  Color edge = s.pixel(32, 63);
  EXPECT(edge.r >= 127 && edge.r <= 128);  // not two separately blended half-opacity whites
}

TEST(ui_screen_scroll_fade_repair_fractional_move) {
  Screen s({.viewport = {128, 128}, .pixels = true});
  s.mount(+[]() {
    return div("relative size-full bg-white", div("absolute top-px left-0 w-16 h-px bg-black"),
                  div("relative size-16 overflow-hidden border-[1.75px] border-black scroll-fade-y",
                         div("h-48 bg-black"))->test_id("port"));
  });
  Element* port = s.get_by_test_id("port");
  REQUIRE(port);
  const int offsets[] = {8, 0};
  for (int y : offsets) {
    REQUIRE(scroll_to(port, {0, (f32)y}));
    s.rt.frame(s.canvas);
    EXPECT(s.rt.stats.paint.moved_px > 0);
    Color incremental = s.pixel(32, 1);
    s.rt.repaint();
    s.act();
    Color full = s.pixel(32, 1);
    EXPECT_EQ(incremental, full);
    EXPECT(y ? full.r > 200 : full == rgb(0));
  }
}

TEST(ui_screen_scroll_fade_repair_local_damage) {
  Screen s({.viewport = {1024, 1024}, .pixels = true});
  s.mount(+[]() {
    return div("size-[1024px] bg-white", div("size-[1024px] opacity-50",
                  div("size-16 overflow-hidden scroll-fade-b", div("h-32"))->test_id("port"),
                  div("ml-4 size-1 bg-black hover:bg-[#ff0000]")->test_id("tile")));
  });
  Element* tile = s.get_by_test_id("tile");
  REQUIRE(tile && s.pixel(17, 65).r < 200);
  s.hover(tile);
  EXPECT_EQ(s.rt.stats.paint.damage_px, 36u);
  EXPECT(s.pixel(17, 65).r == 255);
  Element* port = s.get_by_test_id("port");
  REQUIRE(port && scroll_to(port, {0, 64}));
  s.rt.frame(s.canvas);
  EXPECT_EQ(s.rt.dl.gradients.len, 0u);
  EXPECT_EQ(s.rt.stats.paint.damage_px, 1024u * 1024u);  // switching to multiplied colors repaints the group
  REQUIRE(scroll_to(port, {0, 0}));
  s.rt.frame(s.canvas);
  EXPECT_EQ(s.rt.dl.gradients.len, 1u);
  EXPECT_EQ(s.rt.stats.paint.damage_px, 1024u * 1024u);
}

TEST(ui_screen_scroll_fade_repair_own_contour) {
  for (int mode = 0; mode != 4; ++mode) {
    Screen s({.viewport = {200, 200}, .pixels = true});
    s.mount(+[](const int& mode) {
      return div((mode & 1) ? Str("size-[200px] overflow-hidden bg-black") : Str("w-2 h-[200px] overflow-hidden bg-black"),
                    div(mode >= 2 ? Str("size-[100px] rounded-full opacity-50 overflow-hidden bg-white scroll-fade-b origin-top-left scale-[2]") :
                                       Str("size-[100px] rounded-full opacity-50 overflow-hidden bg-white scroll-fade-b"),
                           div("h-48")));
    }, mode);
    u32 visible = mode & 1;
    EXPECT_EQ(s.rt.dl.gradients.len, visible);
    EXPECT_EQ(s.canvas->stats().layers, visible);
    if (!visible) EXPECT_EQ(s.rt.wake_at(), 0u);
  }
}

TEST(ui_screen_scroll_fade_repair_viewport) {
  Screen s({.viewport = {64, 64}, .pixels = true});
  s.mount(+[]() {
    return div("w-16 h-32 opacity-50 overflow-hidden bg-white scroll-fade-b", div("h-48"));
  });
  EXPECT_EQ(s.rt.dl.gradients.len, 0u);
  EXPECT_EQ(s.canvas->stats().layers, 0u);
  EXPECT_EQ(s.rt.wake_at(), 0u);
  s.resize({64, 128});
  EXPECT_EQ(s.rt.dl.gradients.len, 1u);
  EXPECT_EQ(s.canvas->stats().layers, 1u);
}

TEST(ui_screen_scroll_fade_repair_hidden_siblings) {
  for (int offscreen = 0; offscreen <= 1; ++offscreen) {
    Screen s({.viewport = {64, 64}, .pixels = true});
    s.mount(+[](const int& offscreen) {
      Node** hidden = alloc<Node*>(10000);
      for (u32 i = 0; i < 10000; ++i) hidden[i] = div("hidden");
      return div(offscreen ? Str("w-16 h-32 opacity-50 overflow-hidden bg-white scroll-fade-b")
                              : Str("size-16 opacity-50 overflow-hidden bg-white scroll-fade-b"),
                    div(offscreen ? Str("h-48") : Str("h-[64.25px]")), Slice<Node*>{hidden, 10000});
    }, offscreen);
    u32 before = iw_test_fade_group_visits;
    paint_damage(&s.doc, {16, 16, 20, 20});
    s.rt.frame(s.canvas);
    u32 inspected = iw_test_fade_group_visits - before;
    if (test::verbose()) printf("  10000 trailing hidden siblings, %s: %u fade visits\n",
                                offscreen ? "off-window" : "subpixel", inspected);
    EXPECTF(inspected <= 1, "inspected %u nodes after the group's only fade was decided", inspected);
    EXPECT_EQ(s.rt.dl.gradients.len, 0u);
    EXPECT_EQ(s.canvas->stats().layers, 0u);
  }
}

TEST(ui_screen_scroll_fade_repair_late_candidate) {
  struct Case { u32 preceding; bool visible; };
  const Case cases[] = {{62, false}, {62, true}, {63, false}, {63, true}, {1000, true}};
  for (Case c : cases) {
    Screen s({.viewport = {64, 64}, .pixels = true});
    s.mount(+[](const Case& c) {
      u32 n = c.preceding;
      Node** kids = alloc<Node*>(n + 1);
      for (u32 i = 0; i < n; ++i) kids[i] = div("hidden");
      kids[n] = div("size-16 bg-white overflow-hidden scroll-fade-b",
                       div(c.visible ? Str("h-20") : Str("h-[64.25px]")))->test_id("port");
      return div("size-16 bg-black", div("size-16 opacity-50", Slice<Node*>{kids, n + 1}));
    }, c);
    Element* port = s.get_by_test_id("port");
    REQUIRE(port && scroll_max(port).y == (c.visible ? 16.f : .25f));
    u32 before = iw_test_fade_group_visits;
    paint_damage(&s.doc, {28, 60, 36, 64});
    s.rt.frame(s.canvas);
    u32 visits = iw_test_fade_group_visits - before;
    if (test::verbose())
      printf("  %u preceding, overflow %.2f: %u visits, %u gradients, %u layers, edge %u\n", c.preceding,
             scroll_max(port).y, visits, s.rt.dl.gradients.len, s.canvas->stats().layers, s.pixel(32, 63).r);
    EXPECT(visits <= 64);
    EXPECT_EQ(s.rt.dl.gradients.len, (u32)c.visible);
    EXPECT_EQ(s.rt.dl.layers.len, (u32)c.visible);
    EXPECT_EQ(s.canvas->stats().layers, (u32)c.visible);
    if (!c.visible) EXPECT_EQ(s.rt.wake_at(), 0u);
    EXPECT(s.pixel(32, 63).r >= 127 && s.pixel(32, 63).r <= 128);
  }
}

TEST(ui_screen_scroll_fade_half_pixel_opacity) {
  Screen s({.viewport = {64, 64}, .scale = 2, .pixels = true});
  s.mount(+[]() {
    return div("size-16 bg-black", div("size-16 opacity-50 bg-white overflow-hidden scroll-fade-y",
                  div("h-[64.25px]"))->test_id("port"));
  });
  Element* port = s.get_by_test_id("port");
  REQUIRE(port && scroll_max(port).y == .25f);
  EXPECT_EQ(s.rt.dl.gradients.len, 0u);  // the bottom half pixel rounds out
  EXPECT_EQ(s.rt.dl.layers.len, 0u);
  REQUIRE(scroll_to(port, {0, .25f}));
  s.rt.frame(s.canvas);
  EXPECT_EQ(s.rt.dl.gradients.len, 1u);  // the top half pixel rounds in
  EXPECT_EQ(s.rt.dl.layers.len, 1u);
  EXPECT_EQ(s.pixel(32, 0), s.pixel(32, 8));  // intermediate fade alpha still blends with the group
  EXPECT_EQ(s.pixel(32, 0).r, 128u);
}

TEST(ui_screen_scroll_fade_tiny_port_cutoff) {
  struct Case { u32 preceding; int height; };
  const Case cases[] = {{62, 1}, {63, 1}, {62, 2}, {63, 2}};
  for (Case c : cases) {
    Screen s({.viewport = {64, 64}, .pixels = true});
    s.mount(+[](const Case& c) {
      Node** kids = alloc<Node*>(c.preceding + 1);
      for (u32 i = 0; i < c.preceding; ++i) kids[i] = div("hidden");
      kids[c.preceding] = div(c.height == 1 ? Str("w-16 h-px overflow-hidden scroll-fade-b")
                                               : Str("w-16 h-[2px] overflow-hidden scroll-fade-b"),
                                 div("h-8 bg-black"));
      return div("size-16 bg-white", div("opacity-50", Slice<Node*>{kids, c.preceding + 1}));
    }, c);
    u32 visible = c.height == 2;
    Color edge = s.pixel(32, c.height - 1);
    if (test::verbose()) printf("  %u preceding, %dpx: %u gradients, %u layers, wake %llu, edge %u\n",
        c.preceding, c.height, s.rt.dl.gradients.len, s.rt.dl.layers.len, (unsigned long long)s.rt.wake_at(), edge.r);
    EXPECT_EQ(s.rt.dl.gradients.len, visible);
    EXPECT_EQ(s.rt.dl.layers.len, visible);
    EXPECT_EQ(s.canvas->stats().layers, visible);
    if (!visible) EXPECT_EQ(s.rt.wake_at(), 0u);
    EXPECT_EQ(edge.r, visible ? 191u : 127u);
  }
}

TEST(ui_screen_native_reset_dialog_follows_open_attribute) {
  Screen s;
  route(s);
  s.mount(+[]() {
    auto open = use_state(false);
    Node* dialog = el(Tag::Dialog, "", "Details");
    if (open.get()) dialog->attr("open", "");
    return div("", el(Tag::Button, "", "Toggle")->on_click([open] { open.set(!open.get()); }),
                  div("", dialog, div("", "After")->test_id("after"))->test_id("host"));
  });
  Element* host = s.get_by_test_id("host");
  Element* after = s.get_by_test_id("after");
  Element* toggle = s.get_by_role(Role::Button, "Toggle");
  REQUIRE(host && host->first && after && toggle);
  Element* dialog = host->first;
  EXPECT_EQ(dialog->style->layout.display, Display::None);
  EXPECT_EQ(s.box(after).y0, s.box(host).y0);
  s.click(toggle);
  REQUIRE(host->first == dialog);
  EXPECT(dialog->style->layout.display != Display::None);
  EXPECT(s.box(dialog).h() > 0);
  EXPECT_EQ(s.box(after).y0, s.box(dialog).y1);
  s.click(toggle);
  REQUIRE(host->first == dialog);
  EXPECT_EQ(dialog->style->layout.display, Display::None);
  EXPECT_EQ(s.box(after).y0, s.box(host).y0);
}

TEST(ui_screen_native_reset_table_rows_share_columns) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return el(Tag::Table, "", el(Tag::TBody, "",
        el(Tag::Tr, "", el(Tag::Td, "w-[32px]", "A")->test_id("item"),
                           el(Tag::Td, "", "1")->test_id("first-count")),
        el(Tag::Tr, "", el(Tag::Td, "w-[96px]", "B"),
                           el(Tag::Td, "", "2")->test_id("second-count"))));
  });
  Element* item = s.get_by_test_id("item");
  Element* first_count = s.get_by_test_id("first-count");
  Element* second_count = s.get_by_test_id("second-count");
  REQUIRE(item && first_count && second_count);
  Rect left = s.box(item), upper = s.box(first_count), lower = s.box(second_count);
  EXPECT(left.w() > 0 && upper.w() > 0 && lower.w() > 0);
  EXPECT_EQ(left.y0, upper.y0);
  EXPECT(upper.x0 >= left.x1);
  EXPECT(lower.y0 > upper.y0);
  EXPECT_EQ(upper.x0, lower.x0);
}

TEST(ui_screen_queried_label_hit_caret_and_selection) {
  Screen s;
  s.mount(+[]() {
    return div("text-right", txt("", "index")->test_id("query"), txt("", "peer")->test_id("peer"));
  });
  Element* peer = s.get_by_test_id("peer");
  REQUIRE(peer && peer->text_layout);
  Element* queried = s.get_by_test_id("query");
  REQUIRE(queried);
  TextLayout* t = s.rt.text_of(queried);
  Rect start = text::text_caret_rect(t, {0}), end = text::text_caret_rect(t, {3});
  EXPECT(end.x0 > start.x0);
  EXPECT_EQ(text::text_hit(t, {end.x0, (end.y0 + end.y1) * 0.5f}).index, 3u);
  Array<Rect> selection;
  text::text_selection_rects(t, 0, 3, &selection);
  EXPECT_EQ(selection.len, 1u);
  if (selection.len == 1) {
    EXPECT_EQ(selection[0].x0, start.x0);
    EXPECT_EQ(selection[0].x1, end.x0);
  }
  EXPECT_EQ(peer->text_layout->lines.cap, 0u);
  u64 before = heap_alloc_count();
  EXPECT(s.rt.text_of(queried) == t);
  EXPECT_EQ(heap_alloc_count() - before, 0u);
}

TEST(ui_screen_table_unmount_storage_gate) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return div("", repeat(1000, [&](u32) { return div("h-px")->attr("aria-label", "ordinary"); }));
  });
  REQUIRE(s.doc.root && s.doc.root->first);
  iw_test_table_layout_paths = 0;
  s.ui.unmount();
  EXPECT(!s.doc.root);
  EXPECT_EQ(iw_test_table_layout_paths, 0u);
}

static StateHandle<u32> table_edit;

TEST(ui_screen_fixed_table_local_edit_work) {
  Screen s;
  route(s);
  s.mount(+[]() {
    table_edit = use_state(0u);
    u32 edit = table_edit.get();
    return el(Tag::Table, "table-fixed w-[96px]", el(Tag::TBody, "", repeat(128, [&](u32 i) {
      Node* label = txt("", i != 64 || !edit ? Str("11") : edit == 4 ? Str("22 22 22 22 22 22 22 22") : Str("22"));
      Node* cell = el(Tag::Td, "", label);
      if (i == 64)
        cell->test_id("edited")->attr("aria-label", edit >= 2 ? Str("after") : Str("before"))
            ->attr("colspan", edit >= 3 ? Str("2") : Str("1"));
      return el(Tag::Tr, "h-[24px]", cell, el(Tag::Td, ""));
    })));
  });
  Element* cell = s.get_by_test_id("edited");
  REQUIRE(cell && cell->first);
  Rect before = cell->rect;
  table_edit.set(1);
  s.act();
  EXPECT_EQ(cell->first->text, "22");
  EXPECT_EQ(cell->rect, before);
  EXPECT(s.rt.stats.layout.visits > 0);
  EXPECTF(s.rt.stats.layout.visits <= 24, "%llu layout visits", (unsigned long long)s.rt.stats.layout.visits);
  EXPECT_EQ(s.rt.stats.layout.table_models, 0u);
  table_edit.set(2);
  s.act();
  EXPECT_EQ(find_attr(cell, "aria-label")->value, "after");
  EXPECT_EQ(s.rt.stats.layout.visits, 0u);
  EXPECT_EQ(s.rt.stats.layout.table_models, 0u);
  table_edit.set(3);
  s.act();
  EXPECT(cell->rect.w() > before.w());
  EXPECT(s.rt.stats.layout.visits >= 128u);
  EXPECT(s.rt.stats.layout.table_models > 0);
  table_edit.set(4);
  s.act();
  EXPECT(cell->rect.h() > before.h());
  table_edit.set(3);
  s.act();
  EXPECTF(cell->rect.h() == before.h(), "height %.2f (was %.2f); text height %.2f; %llu visits, %llu models",
          cell->rect.h(), before.h(), cell->first->rect.h(), (unsigned long long)s.rt.stats.layout.visits,
          (unsigned long long)s.rt.stats.layout.table_models);
}

TEST(ui_screen_native_reset_preserves_preformatted_lines) {
  Screen s;
  route(s);
  s.mount(+[]() {
    constexpr Str sample = "one    two\nthree four";
    return div("w-[40px] text-[16px] leading-[24px]",
                  div("overflow-x-auto", el(Tag::Pre, "", sample)->test_id("plain"))->test_id("pane"),
                  el(Tag::Pre, "whitespace-pre-wrap", sample)->test_id("wrapped"));
  });
  Element* plain = s.get_by_test_id("plain");
  Element* wrapped = s.get_by_test_id("wrapped");
  REQUIRE(plain && wrapped);
  EXPECT_EQ(s.box(plain).w(), 40);
  REQUIRE(plain->first && wrapped->first);
  TextLayout* plain_text = s.rt.text_of(plain->first);
  TextLayout* wrapped_text = s.rt.text_of(wrapped->first);
  EXPECT_EQ(plain_text->lines.len, 2);
  for (u32 i = 3; i < 7; ++i)
    EXPECT(text::text_caret_rect(plain_text, {i + 1}).x0 > text::text_caret_rect(plain_text, {i}).x0);
  EXPECT(wrapped_text->lines.len > plain_text->lines.len);
  Element* pane = s.get_by_test_id("pane");
  REQUIRE(pane);
  EXPECT(pane->scroll_size().x > s.box(pane).w());
  EXPECT(s.box(wrapped).h() > s.box(plain).h());
}

TEST(ui_screen_native_reset_inherits_prose_and_preserves_emphasis) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return div("text-[21px] leading-[32px] font-medium",
                  el(Tag::H2, "", "Title")->test_id("title"),
                  el(Tag::P, "", el(Tag::Strong, "", "Important")->test_id("strong"),
                                  el(Tag::Em, "", " aside")->test_id("em"))->test_id("paragraph"));
  });
  Element* title = s.get_by_test_id("title");
  Element* paragraph = s.get_by_test_id("paragraph");
  REQUIRE(title && paragraph);
  const Element* prose[] = {title, paragraph};
  for (const Element* e : prose) {
    EXPECT_EQ(e->style->text.size, 21);
    EXPECT_EQ(e->style->text.weight, 500);
  }
  EXPECT_EQ(s.box(title).y1, s.box(paragraph).y0);
  EXPECT(s.get_by_test_id("strong")->style->text.weight > paragraph->style->text.weight);
  EXPECT(s.get_by_test_id("em")->style->text.italic);
}

TEST(ui_screen_typeset_restyles_only_the_document_subtree) {
  Screen s({.fail_on_unknown_classes = false});
  s.mount(+[]() {
    auto active = use_state(false);
    return div("text-[16px]",
        el(Tag::Button, "", "Format")->on_click([active] { active.set(!active.get()); }),
        el(Tag::Article, active.get() ? Str("typeset") : Str(),
              el(Tag::Section, "",
                    el(Tag::H1, "", "Notebook"),
                    el(Tag::P, "", "First entry")->test_id("entry"),
                    el(Tag::H2, "text-[13px] font-normal", "Custom heading"))),
        el(Tag::H1, "", "Outside"));
  });
  Element* title = s.get_by_role(Role::Heading, "Notebook");
  Element* entry = s.get_by_test_id("entry");
  Element* custom = s.get_by_role(Role::Heading, "Custom heading");
  Element* outside = s.get_by_role(Role::Heading, "Outside");
  Element* toggle = s.get_by_role(Role::Button, "Format");
  REQUIRE(title && entry && custom && outside && toggle);
  EXPECT_EQ(title->style->text.size, outside->style->text.size);
  s.click(toggle);
  EXPECT(title->style->text.size > outside->style->text.size);
  EXPECT(title->style->text.weight > outside->style->text.weight);
  EXPECT_EQ(title->style->layout.margin[SideTop].px, 0);
  EXPECT(s.box(entry).y0 > s.box(title).y1);
  EXPECT_EQ(custom->style->text.size, 13);
  EXPECT_EQ(custom->style->text.weight, 400);
  EXPECT_EQ(s.unknown_classes().len, 0u);
  s.click(toggle);
  EXPECT(s.get_by_role(Role::Heading, "Notebook") == title);
  EXPECT_EQ(title->style->text.size, outside->style->text.size);
  EXPECT_EQ(s.box(entry).y0, s.box(title).y1);
}

TEST(ui_screen_typeset_wrapped_code_preserves_preceding_ink) {
  Screen s({.viewport = {140, 80}, .pixels = true});
  s.mount(+[]() {
    return el(Tag::Article, "typeset w-[112px] text-[16px] leading-[24px]",
        el(Tag::P, "",
              el(Tag::Span, "inline-block w-[60px] bg-[#18405a] text-white", "Lead")->test_id("lead"),
              el(Tag::Code, "", el(Tag::Span, "inline-block w-[36px]", "AB"),
                                  el(Tag::Span, "inline-block w-[36px]", "CD"))->test_id("code")));
  });
  Rect lead = s.box(s.get_by_test_id("lead")), code = s.box(s.get_by_test_id("code"));
  EXPECT(code.y0 >= lead.y1);
  EXPECT_EQ(s.pixel((i32)lead.x1 - 4, (i32)((lead.y0 + lead.y1) / 2)), rgb(0x18405a));
}

TEST(ui_screen_typeset_rtl_quote_paints_its_logical_edges) {
  Screen s({.viewport = {64, 16}, .pixels = true});
  s.mount(+[]() {
    return el(Tag::Article, "typeset",
        el(Tag::Blockquote, "border-s-4 border-s-[#18405a] border-e-2 border-e-[#a84e24] ps-2 bg-white",
              div("h-4 bg-black")))->attr("dir", "rtl");
  });
  EXPECT_EQ(s.pixel(1, 8), rgb(0xa84e24));   // end border at the left
  EXPECT_EQ(s.pixel(2, 8), rgb(0x000000));   // content touches the end border
  EXPECT_EQ(s.pixel(51, 8), rgb(0x000000));
  EXPECT_EQ(s.pixel(52, 8), rgb(0xffffff));  // 8px of padding before the start border
  EXPECT_EQ(s.pixel(60, 8), rgb(0x18405a));
}

struct UnknownProps { Str classes; };
static Node* UnknownView(const UnknownProps& props) {
  return div("", div(fmt("%.*s", (int)props.classes.len(), props.classes.ptr)));
}

ISOLATED_TEST(ui_screen_cached_unknown_parser_output_is_temporary) {
  const UnknownProps props{"[--probe:abc] test-marker"};
  const ScreenOptions opt{.fail_on_unknown_classes = false};
  Screen warm(opt);
  warm.mount(UnknownView, props);
  REQUIRE_EQ(warm.unknown_classes().len, 1u);
  // Substitute measurable storage for the process class arena after warming the same set.
  ClassMemory outer{};
  ClassMemory* previous = classes_memory_target(&outer);
  for (u32 i = 0; i < 8; ++i) {
    Screen screen(opt);
    screen.mount(UnknownView, props);
    auto hits = screen.unknown_classes();
    EXPECT_EQ(hits.len, 1u);
    if (hits.len) EXPECT_EQ(hits[0].token, "test-marker");
  }
  EXPECT(classes_memory_target(previous) == &outer);
  EXPECT_EQ(outer.bytes, 0u);
  classes_memory_free(&outer);
}

TEST(ui_screen_expected_query_error_does_not_consume_teardown_failure) {
  String failure;
  {
    Screen screen;
    screen.on_error = [&failure](const char* msg) { failure.append(cstr(msg)); };
    screen.mount(UnknownView, UnknownProps{"test-handler-typo"});
    auto query = [&] {
      test::ScreenErrorCount expected(screen);
      if (!screen.get_by_test_id("missing")) return expected.count;
      return 0u;
    };
    EXPECT_EQ(query(), 1u);
    EXPECT(failure.str().empty());
  }
  EXPECT(find(failure.str(), "unknown classes: test-handler-typo") >= 0);
}

ISOLATED_TEST(ui_screen_unknown_class_fails_without_error_handler) {
  {
    Screen screen;
    screen.mount(UnknownView, UnknownProps{"text-forground"});
    // Install only after mount: a failure before teardown must not pass this test.
    set_panic_hook([](const char* msg) { _Exit(strstr(msg, "unknown classes: text-forground") ? 0 : 73); });
  }
  _Exit(74);  // teardown returned without reporting the typo
}

ISOLATED_TEST(ui_screen_unknown_classes_are_private_and_fail_only_at_teardown) {
  String failure;
  u32 reports = 0;
  const Str classes = "p-2 test-unknown-first test-unknown-second";
  const bool was_logging = ui::detail::unknown_class_logging();
  {
    Screen normal;
    normal.on_error = [out = &failure, n = &reports](const char* m) { out->append(cstr(m)); ++*n; };
    {
      Screen fixture(ScreenOptions{.fail_on_unknown_classes = false});
      route(fixture);
      normal.mount(UnknownView, UnknownProps{classes});  // fresh compile, not the most recent Screen
      EXPECT(fixture.unknown_classes().empty());
      fixture.mount(UnknownView, UnknownProps{classes});  // same set, cache hit
      REQUIRE_EQ(fixture.unknown_classes().len, 2u);
      EXPECT_EQ(fixture.unknown_classes()[1].token, "test-unknown-second");
      fixture.ui.unmount();
      fixture.mount(UnknownView, UnknownProps{"another-test-marker"});
      EXPECT_EQ(fixture.unknown_classes().len, 3u);
    }
    normal.ui.unmount();
    normal.mount(UnknownView, UnknownProps{"flex"});
    style_sweep();
    style_sweep();  // the diagnostics must not borrow the released set or render's bytes
    auto hits = normal.unknown_classes();
    REQUIRE_EQ(hits.len, 2u);
    EXPECT_EQ(hits[0].token, "test-unknown-first");
#if IW_DEBUG
    EXPECT(find(hits[0].component, "UnknownProps") >= 0);
    EXPECT(find(hits[0].component, " > div > div") >= 0);
    EXPECT(find(hits[0].component, ".cpp:") < 0);
#else
    EXPECT(hits[0].component.empty());
#endif
    EXPECT_EQ(ui::detail::unknown_class_logging(), was_logging);
    EXPECT_EQ(reports, 0u);
  }
  EXPECT_EQ(reports, 1u);
  EXPECT(find(failure.str(), "test-unknown-first") >= 0);
  EXPECT(find(failure.str(), "test-unknown-second") >= 0);
  EXPECT_EQ(ui::detail::unknown_class_logging(), was_logging);
}

#if IW_DEBUG
ISOLATED_TEST(ui_screen_unknown_capture_does_not_redirect_standalone_logging) {
  const bool previous = ui::detail::unknown_class_logging();
  auto observer = iw_test_log_observer;
  static u32 lines;
  lines = 0;
  iw_test_log_observer = [](const char* msg) { if (strstr(msg, "unknown class")) ++lines; };
  classes_set_log_unknown(true);
  classes_compile(Str("outside-screen-before"));
  {
    Screen fixture(ScreenOptions{.fail_on_unknown_classes = false});
    classes_compile(Str("outside-screen-during"));
    EXPECT(fixture.unknown_classes().empty());
    classes_set_log_unknown(false);
    fixture.mount(UnknownView, UnknownProps{"outside-screen-during"});
    EXPECT_EQ(fixture.unknown_classes().len, 1u);
  }
  EXPECT(!ui::detail::unknown_class_logging());
  classes_set_log_unknown(true);
  classes_compile(Str("outside-screen-after"));
  classes_set_log_unknown(previous);
  iw_test_log_observer = observer;
  EXPECT_EQ(lines, 3u);
}
#endif

bool near(Color a, Color b, i32 tol = 3) {
  return abs((i32)a.r - (i32)b.r) <= tol && abs((i32)a.g - (i32)b.g) <= tol && abs((i32)a.b - (i32)b.b) <= tol &&
         abs((i32)a.a - (i32)b.a) <= tol;
}

// the component's light theme tokens (default zinc-and-blue palette).
constexpr Color kPrimary = rgb(0x2563eb), kSecondary = rgb(0xf4f4f5), kDestructive = rgb(0xef4444), kBorder = rgb(0xe4e4e7),
                kRing = rgb(0x3b82f6), kWhite = rgb(0xffffff), kAccent = rgb(0xf4f4f5);

// The ring layer of a box-shadow list (spread only, no blur), or null.
const Shadow* ring_of(const Style* s) {
  if (!s->shadows) return nullptr;
  for (u32 i = 0; i < s->shadows->count; i++) {
    const Shadow& l = s->shadows->layers[i];
    if (l.source == ShadowFromRing && l.spread > 0 && !l.inset) return &l;
  }
  return nullptr;
}

// ---------------------------------------------------------------------------------------------
// Pointer events land where hit testing says

static String g_log;

Node* Overlap() {
  return div("relative h-40 w-80",
                el(Tag::Button, "absolute top-0 left-0 h-20 w-40", "Under")->on_click([] { g_log.append("under;"); }),
                div("absolute top-10 left-20 h-20 w-40 bg-black/50")->test_id("veil")->on_click([] { g_log.append("veil;"); }),
                el(Tag::Button, "absolute top-24 left-0 h-10 w-20 pointer-events-none", "Ghost")
                    ->on_click([] { g_log.append("ghost;"); }));
}

TEST(ui_screen_clicks_land_where_hit_testing_says) {
  Screen s;
  route(s);
  g_log.clear();
  s.mount(Overlap);
  Element* under = s.get_by_role(Role::Button, "Under");
  Element* veil = s.get_by_test_id("veil");
  EXPECT_EQ(s.box(under), (Rect{0, 0, 160, 80}));
  EXPECT_EQ(s.box(veil), (Rect{80, 40, 240, 120}));
  s.click_at({20, 20});   // the button's uncovered corner
  s.click_at({100, 60});  // the veil covers the button there
  s.click_at({30, 110});  // pointer-events: none: the click falls through to the container
  EXPECT_EQ(g_log.str(), "under;veil;");
  // click(el) aims at the center of the element's visible box, which the veil covers: an error,
  // and nothing is clicked.
  {
    test::ScreenErrorCount errors(s);
    s.click(under);
    EXPECT_EQ(errors.count, 1);
  }
  EXPECT(find(s.last_error.str(), "covered") >= 0);
  EXPECT_EQ(g_log.str(), "under;veil;");
}

// A style change that moves nothing (a color) keeps the hover without a hit test; one that changes
// what hit testing reads without layout (visibility, pointer-events) hit tests again.
Node* PeerVeil() {
  return div("relative h-40 w-80", el(Tag::Button, "peer absolute top-0 left-0 h-20 w-40", "Under"),
                div("absolute top-10 left-20 h-20 w-40 peer-focus:bg-red-500 peer-focus-visible:invisible")
                    ->test_id("veil"));
}

TEST(ui_screen_hover_follows_styles_that_change_hit_testing) {
  Screen s;
  route(s);
  s.mount(PeerVeil);
  Element* under = s.get_by_role(Role::Button, "Under");
  Element* veil = s.get_by_test_id("veil");
  s.pointer_move({100, 60});
  EXPECT(s.doc.hover == veil);
  s.focus(under);  // from code after a pointer move: not shown, the veil only turns red
  EXPECT(veil->style->background.a > 0 && veil->style->visibility == Visibility::Visible);
  EXPECT_EQ(s.rt.stats.style.hit_changed, 0u);
  EXPECT(s.doc.hover == veil);
  s.blur();
  s.tab();  // keyboard focus shows: the veil hides, the button is under the pointer
  EXPECT(s.doc.focus == under && veil->style->visibility == Visibility::Hidden);
  EXPECT(s.rt.stats.style.hit_changed > 0);
  EXPECT(s.doc.hover == under);
}

static String g_hover_log;

Node* HoverRows() {
  return div("flex flex-col p-2", repeat(5, [&](u32 i) {
    return div("flex h-8 items-center px-2 hover:bg-accent", fmt("Row %u", i))
        ->key(i)
        ->on_pointer_enter([i](Event&) { g_hover_log.appendf("enter %u;", i); })
        ->on_pointer_leave([i](Event&) { g_hover_log.appendf("leave %u;", i); });
  }));
}

TEST(ui_screen_hover_follows_the_pointer) {
  Screen s;
  route(s);
  g_hover_log.clear();
  s.mount(HoverRows);
  Element* r1 = s.get_by_text("Row 1");
  Element* r2 = s.get_by_text("Row 2");
  EXPECT_EQ(s.box(r2), (Rect{8, 72, 1016, 104}));  // p-2, rows of h-8
  s.hover(r1);  // on the row's text node: the row is the target
  EXPECT(s.doc.hover == r1 && (r1->state & StateHover));
  EXPECT(near(r1->style->background, kAccent));
  s.pointer_move({500, 80});  // into row 2
  EXPECT(s.doc.hover == r2);
  EXPECT(!(r1->state & StateHover) && r1->style->background.a == 0);
  EXPECT(near(r2->style->background, kAccent));
  s.pointer_move({500, 500});  // below the document (shorter than the window): the root covers the viewport
  EXPECT(s.doc.hover == s.doc.root);
  s.pointer_move({500, 80});
  EXPECT(s.doc.hover == r2);
  s.unhover();
  EXPECT(!s.doc.hover);
  EXPECT_EQ(g_hover_log.str(), "enter 1;leave 1;enter 2;leave 2;enter 2;leave 2;");
}

// An app box smaller than the window, clipping its overflow: points outside it still route to the
// document. Fixed content there is hit (the viewport is its containing block, the box's clip is not
// its), the rest hits the document root, and leaving a hovered child for the outside clears its hover.
static u32 g_outside_clicks = 0;
TEST(ui_screen_hover_outside_the_root_box) {
  Screen s;
  route(s);
  g_outside_clicks = 0;
  s.mount([]() {
    Node* fixed = div("fixed left-[300px] top-[300px] size-10 hover:bg-accent")->test_id("fixed");
    fixed->on_click([](Event&) { g_outside_clicks++; });
    return div("w-[200px] h-[100px] overflow-hidden", div("size-10 hover:bg-accent")->test_id("inside"), fixed)
        ->test_id("app");
  });
  Element* app = s.get_by_test_id("app");
  Element* inside = s.get_by_test_id("inside");
  Element* fixed = s.get_by_test_id("fixed");
  s.pointer_move({20, 20});
  EXPECT(s.doc.hover == inside && near(inside->style->background, kAccent));
  s.pointer_move({600, 50});  // right of the app's box
  EXPECT(s.doc.hover == s.doc.root && !(app->state & StateHover));
  EXPECT(!(inside->state & StateHover) && inside->style->background.a == 0);
  s.pointer_move({310, 310});
  EXPECT(s.doc.hover == fixed && near(fixed->style->background, kAccent));
  s.pointer_move({600, 600});
  EXPECT(s.doc.hover == s.doc.root && fixed->style->background.a == 0);
  s.click_at({600, 600});
  EXPECT_EQ(g_outside_clicks, 0u);
  s.click_at({310, 310});
  EXPECT_EQ(g_outside_clicks, 1u);
}
// Hover state follows the pointer everywhere (PointerEnter and PointerLeave too), but only elements
// whose styles test it restyle: moving over plain elements, and leaving the window from one, runs
// no frame at all.
Node* QuietHover() {
  return div("flex flex-col p-2", div("h-8", "Plain one"), div("h-8", "Plain two"),
                div("group h-8", txt("group-hover:font-bold", "Group")), div("h-8 hover:bg-accent", "Hover"));
}

TEST(ui_screen_hover_runs_frames_only_for_styles_that_test_it) {
  Screen s;
  route(s);
  s.mount(QuietHover);
  Element* one = s.get_by_text("Plain one");
  Element* two = s.get_by_text("Plain two");
  s.hover(one);
  u64 frame = s.doc.frame;
  s.hover(two);
  EXPECT(s.doc.hover == two && (two->state & StateHover) && !(one->state & StateHover));
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.doc.frame, frame);
  s.unhover();
  EXPECT(!s.doc.hover && !(two->state & StateHover));
  EXPECT_EQ(s.doc.frame, frame);
  // An element with a hover: rule restyles.
  Element* hover = s.get_by_text("Hover");
  s.hover(hover);
  EXPECT(s.doc.frame > frame);
  EXPECT(near(hover->style->background, kAccent));
  // So does a group-hover: dependent when its group is hovered.
  Element* label = s.get_by_text("Group");
  EXPECT_EQ(label->style->text.weight, 400);
  s.hover(label);
  EXPECT_EQ(label->style->text.weight, 700);
  s.unhover();
  EXPECT_EQ(label->style->text.weight, 400);
  EXPECT(hover->style->background.a == 0);
}

// A scroll container's offsets survive layouts that measure it at another size first: a flex row
// lays its items out at their content height before stretching them, which once clamped a scrolled
// page to the top whenever something inside changed height (the gallery's accordion).
static StateHandle<bool> g_tall;

Node* ScrollShell() {
  StateHandle<bool> tall = g_tall = use_state(true);
  return div("flex h-[400px] flex-col", div("h-10 shrink-0", "Header"),
                div("flex min-h-0 flex-1", div("w-40 shrink-0", "Sidebar"),
                       el(Tag::Main, "min-h-0 flex-1 overflow-auto", div("h-[1500px]", "Top"),
                             tall.get() ? div("h-[500px]", "Changes") : div("h-[100px]", "Changes"))
                           ->test_id("scroller")));
}

TEST(ui_screen_scroll_offsets_survive_content_changes) {
  Screen s;
  route(s);
  s.mount(ScrollShell);
  Element* sc = s.get_by_test_id("scroller");
  EXPECT_EQ(sc->rect.h(), 360);  // 400 - the 40 px header
  EXPECT_EQ(sc->scroll_size().y, 2000);
  scroll_to(sc, {0, 1000});
  s.act();
  // The content below shrinks (2000 -> 1600, the end at 1240): the offset stays.
  g_tall.set(false);
  s.act();
  EXPECT_EQ(sc->scroll_size().y, 1600);
  EXPECT_EQ(sc->scroll().y, 1000);
  g_tall.set(true);
  s.act();
  EXPECT_EQ(sc->scroll().y, 1000);
  // At the end (1640), shrinking clamps the offset to the new end of the final box, not to 0.
  scroll_to(sc, {0, 5000});
  s.act();
  EXPECT_EQ(sc->scroll().y, 1640);
  g_tall.set(false);
  s.act();
  EXPECT_EQ(sc->scroll().y, 1240);
}

// The Scroll handler of the inner of two nested scroll containers unmounts both and renders while
// focus_into_view scrolls a button in the inner one into view: neither the Scroll dispatch nor the
// walk on to the outer container may read the released elements, and the page keeps taking keys.
static StateHandle<bool> g_nested_shown;
static Screen* g_nested_screen = nullptr;
static u32 g_nested_clicks = 0;

Node* NestedScrollers() {
  g_nested_shown = use_state(true);
  auto close = [](Event&) {
    if (!g_nested_shown.get()) return;
    g_nested_shown.set(false);
    g_nested_screen->act();
  };
  return div("flex flex-col",
                g_nested_shown.get()
                    ? div("h-24 shrink-0 overflow-y-auto", div("h-40", "Above"),
                             div("h-20 overflow-y-auto", div("h-40", "Lead"), el(Tag::Button, "h-8 w-20", "Deep"))
                                 ->on(EventType::Scroll, close))
                    : nullptr,
                el(Tag::Button, "h-8 w-20", "After")->on_click([] { g_nested_clicks++; }));
}

TEST(ui_screen_scroll_handler_unmounts_nested_scrollers) {
  Screen s;
  route(s);
  g_nested_screen = &s;
  g_nested_clicks = 0;
  s.mount(NestedScrollers);
  Element* deep = s.get_by_role(Role::Button, "Deep");
  REQUIRE(deep);
  EXPECT(!focus_into_view(&s.doc, deep));
  EXPECT(!g_nested_shown.get());
  EXPECT(!s.query_by_role(Role::Button, "Deep"));
  EXPECT(!s.doc.focus);
  s.key(Key::Tab);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "After"));
  s.key(Key::Enter);
  EXPECT_EQ(g_nested_clicks, 1u);
  g_nested_screen = nullptr;
}

// ---------------------------------------------------------------------------------------------
// Tab through a form

static StateHandle<bool> g_agree;
static String g_submitted;

Node* SignIn() {
  g_agree = use_state(false);
  StateHandle<bool> agree = g_agree;
  return Card({.classes = "w-96"},
              CardHeader({}, CardTitle({}, "Sign in"), CardDescription({}, "Use your work account")),
              CardContent({.classes = "grid gap-4"},
                          div("grid gap-2", Label({.for_id = "email"}, "Email"),
                                 Input({.placeholder = "m@example.com", .type = "email", .id = "email"})),
                          div("grid gap-2", Label({.for_id = "password"}, "Password"),
                                 Input({.type = "password", .id = "password", .invalid = true})),
                          div("flex items-center gap-2",
                                 Checkbox({.checked = agree.get(), .id = "terms", .on_checked_change = [agree](bool on) { agree.set(on); }}),
                                 Label({.for_id = "terms"}, "Accept terms"))),
              CardFooter({.classes = "flex-col gap-2"},
                         Button({.classes = "w-full", .on_click = [] { g_submitted.append("submit;"); }}, "Sign in"),
                         Button({.variant = ButtonVariant::Outline, .classes = "w-full", .disabled = true}, "Single sign-on")));
}

TEST(ui_screen_tab_through_a_form) {
  Screen s({.pixels = true});
  route(s);
  g_submitted.clear();
  s.mount(SignIn);
  Element* email = s.get_by_label_text("Email");
  Element* password = s.get_by_label_text("Password");
  Element* terms = s.get_by_role(Role::Checkbox, "Accept terms");
  Element* submit = s.get_by_role(Role::Button, "Sign in");
  REQUIRE(email && password && terms && submit);
  // Tab order: tree order, the disabled button skipped, then around again.
  s.tab();
  EXPECT(s.doc.focus == email);
  s.tab();
  EXPECT(s.doc.focus == password);
  s.tab();
  EXPECT(s.doc.focus == terms);
  s.tab();
  EXPECT(s.doc.focus == submit);
  s.tab();
  EXPECT(s.doc.focus == email);
  s.tab(true);
  EXPECT(s.doc.focus == submit);
  // Keyboard focus draws a crisp 1 px blue focus ring around the button.
  EXPECT((submit->state & StateFocusVisible) != 0);
  const Shadow* ring = ring_of(submit->style);
  REQUIRE(ring);
  EXPECT_EQ(ring->spread, 1);
  EXPECT(near(ring->color, rgb(0x3b82f6)));
  Rect b = s.box(submit);
  i32 rx = (i32)((b.x0 + b.x1) * 0.5f), ry = (i32)floorf(b.y0 + 0.5f) - 1;
  Color ring_px = s.pixel(rx, ry);
  EXPECTF(near(ring_px, rgb(0x3b82f6), 3), "ring pixel #%02x%02x%02x at (%d, %d), button [%g %g %g %g]", ring_px.r, ring_px.g,
          ring_px.b, rx, ry, (f64)b.x0, (f64)b.y0, (f64)b.x1, (f64)b.y1);
  // Space toggles the checkbox (a button), Enter submits.
  s.tab(true);
  EXPECT(s.doc.focus == terms);
  s.key(Key::Space);
  EXPECT(g_agree.get());
  EXPECT_EQ(find_attr(terms, "data-state")->value, "checked");
  EXPECT(near(terms->style->background, kPrimary));
  s.tab();
  s.key(Key::Enter);
  EXPECT_EQ(g_submitted.str(), "submit;");
  // A pointer press focuses without the ring.
  s.click(email);
  EXPECT(s.doc.focus == email);
  EXPECT(!(submit->state & StateFocus) && !ring_of(submit->style));
}

Node* TallPage() {
  return div("h-screen overflow-auto",
                div("flex flex-col gap-4 p-4", repeat(12, [&](u32 i) {
                         return Button({.variant = ButtonVariant::Outline}, fmt("Button %u", i + 1))->key(i);
                       })));
}

// Tab brings a control below the fold into view (the page scrolls the least amount), so its focus
// ring shows.
TEST(ui_screen_tab_scrolls_the_focus_into_view) {
  Screen s({.viewport = {300, 160}, .pixels = true});
  route(s);
  s.mount(TallPage);
  Element* page = s.doc.root->first;
  Element* last = nullptr;
  for (u32 i = 0; i < 6; i++) {
    s.tab();
    last = s.doc.focus;
  }
  REQUIRE(last);
  Rect b = s.box(last), port = element_box(page, &s.doc).padding;
  EXPECT(page->scroll().y > 0);
  EXPECT(b.y0 >= port.y0 && b.y1 <= port.y1 + 0.5f);
  EXPECT(near(s.pixel((i32)floorf(b.x0 + 0.5f) - 1, (i32)((b.y0 + b.y1) * 0.5f)), rgb(0x3b82f6), 3));  // the ring beside it
  EXPECT_EQ(s.rt.stats.paint.wake_at, s.clock + kScrollbarHideNs);
  s.advance(kScrollbarHideNs * 1e-6);
  EXPECT_EQ(s.rt.stats.paint.wake_at, 0u);
}

// ---------------------------------------------------------------------------------------------
// inkwell ui components: computed styles, boxes and pixels

Node* Buttons() {
  return div("flex flex-col items-start gap-4 p-4",
                div("flex items-center gap-2", Button({}, "Default"), Button({.variant = ButtonVariant::Destructive}, "Destructive"),
                       Button({.variant = ButtonVariant::Outline}, "Outline"),
                       Button({.variant = ButtonVariant::Secondary}, "Secondary"),
                       Button({.variant = ButtonVariant::Ghost}, "Ghost"), Button({.variant = ButtonVariant::Link}, "Link")),
                div("flex items-center gap-2", Button({.size = ButtonSize::Xs}, "Extra small"),
                       Button({.size = ButtonSize::Sm}, "Small"), Button({.size = ButtonSize::Lg}, "Large"),
                       Button({.size = ButtonSize::Icon}, icon("", icons::Settings))->aria("label", "Settings"),
                       Button({.variant = ButtonVariant::Outline}, icon("", icons::Mail), "Login with email"),
                       Button({.disabled = true}, "Disabled")));
}

Node* DestructiveContrastPanel() {
  auto row = [&](Str surface, Str button_id, Str badge_id) {
    return div(surface, Button({.variant = ButtonVariant::Destructive}, "Remove")->test_id(button_id),
                  Badge({.variant = BadgeVariant::Destructive, .as = Tag::A}, "Rejected")->test_id(badge_id));
  };
  return div("flex flex-col",
                row("flex items-center gap-4 bg-background p-4", "canvas-button", "canvas-badge"),
                row("flex items-center gap-4 bg-card p-4", "card-button", "card-badge"),
                row("flex items-center gap-4 bg-popover p-4", "popover-button", "popover-badge"));
}

TEST(ui_screen_destructive_composited_label_contrast) {
  auto luminance = [](Color c) {
    auto linear = [](u8 channel) {
      f64 v = channel / 255.;
      return v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4);
    };
    return .2126 * linear(c.r) + .7152 * linear(c.g) + .0722 * linear(c.b);
  };
  constexpr const char* ids[] = {"canvas-button", "canvas-badge", "card-button", "card-badge", "popover-button", "popover-badge"};
  Screen s({.pixels = true});
  route(s);
  s.rt.theme.set_mode(ThemeMode::Dark);
  s.mount(DestructiveContrastPanel);
  for (const char* id : ids) {
    Element* control = s.get_by_test_id(cstr(id));
    REQUIRE(control && control->first);
    for (u32 hovered = 0; hovered < 2; ++hovered) {
      if (hovered) s.hover(control);
      Rect b = s.box(control);
      // Past the Badge's destructive rail (border-l-4), on the surface under the label.
      Color fill = s.pixel((i32)ceilf(b.x0 + control->style->layout.border[SideLeft]) + 2, (i32)((b.y0 + b.y1) / 2));
      Color ink = control->first->style->text.color;
      f64 a = luminance(fill), z = luminance(ink);
      f64 ratio = (max(a, z) + .05) / (min(a, z) + .05);
      EXPECTF(ink.a == 255 && ratio >= 4.5, "%s hover=%u fill #%02x%02x%02x contrast %.2f", id, hovered, fill.r, fill.g, fill.b, ratio);
      if (test::verbose()) printf("  %s hover=%u #%02x%02x%02x %.2f:1\n", id, hovered, fill.r, fill.g, fill.b, ratio);
    }
  }
}

TEST(ui_screen_ui_buttons) {
  Screen s({.pixels = true});
  route(s);
  s.mount(Buttons);
  struct Want {
    const char* name;
    Color bg;
    Color fg;
    bool link;
  } variants[] = {{"Default", kPrimary, rgb(0xeff6ff), false},
                  {"Destructive", kDestructive, rgb(0xfafafa), false},
                  {"Outline", rgb(0xfafafa), rgb(0x09090b), false},
                  {"Secondary", kSecondary, rgb(0x18181b), false},
                  {"Ghost", Color{}, rgb(0x09090b), false},
                  {"Link", Color{}, kPrimary, true}};
  for (const Want& w : variants) {
    Element* b = s.get_by_role(Role::Button, cstr(w.name));
    REQUIRE(b);
    const Style* st = b->style;
    EXPECTF(near(st->background, w.bg), "%s background", w.name);
    EXPECTF(near(st->text.color, w.fg), "%s text", w.name);
    EXPECT_EQ(st->radius[CornerTopLeft], 0);  // rounded-none
    if (w.link) {
      EXPECT_EQ(st->layout.padding[SideLeft].px, 0);
      EXPECT(b->rect.h() < 32);
    } else {
      EXPECT_EQ(b->rect.h(), 32);
      EXPECT_EQ(st->layout.padding[SideLeft].px, 16);
      f32 border = st->layout.border[SideLeft];
      EXPECT_NEAR(b->first->rect.x0, 16 + border, 0.01);
      EXPECT_NEAR(b->rect.w(), b->first->rect.w() + 32 + 2 * border, 0.01);
    }
    if (w.bg.a == 255) {
      Rect r = s.box(b);
      EXPECTF(near(s.pixel((i32)r.x0 + 4, (i32)r.y1 - 4), w.bg), "%s pixel", w.name);
    }
  }
  Element* outline = s.get_by_role(Role::Button, "Outline");
  EXPECT_EQ(outline->style->layout.border[SideTop], 1);  // border
  EXPECT(outline->style->shadows == nullptr);
  Element* destructive = s.get_by_role(Role::Button, "Destructive");
  EXPECT_EQ(destructive->style->layout.border[SideBottom], 0);
  EXPECT(near(destructive->style->background, kDestructive));
  // Sizes.
  EXPECT_EQ(s.get_by_role(Role::Button, "Extra small")->rect.h(), 24);
  EXPECT_EQ(s.get_by_role(Role::Button, "Small")->rect.h(), 28);
  EXPECT_EQ(s.get_by_role(Role::Button, "Large")->rect.h(), 36);
  Element* icon_button = s.get_by_role(Role::Button, "Settings");
  EXPECT_EQ(icon_button->rect.w(), 32);
  EXPECT_EQ(icon_button->rect.h(), 32);
  Element* gear = icon_button->first;
  EXPECT_EQ(gear->rect, (Rect{8, 8, 24, 24}));
  Element* mail = s.get_by_role(Role::Button, "Login with email");
  EXPECT_EQ(mail->style->layout.padding[SideLeft].px, 16);
  EXPECT_EQ(mail->first->rect.x0, 17);
  EXPECT_EQ(mail->first->rect.w(), 16);
  EXPECT_NEAR(mail->first->next->rect.x0, 41, 0.01);
  // Disabled labels are painted at full opacity on a muted surface.
  Element* disabled = s.get_by_role(Role::Button, "Disabled");
  EXPECT_EQ(disabled->style->opacity, 1.0f);
  EXPECT(near(disabled->style->background, rgb(0xf4f4f5)));  // muted
  EXPECT(near(disabled->style->text.color, rgb(0x71717a)));  // muted-foreground
  EXPECT(disabled->style->pointer_events == PointerEvents::None);
  // Hover restyles one button (and its text) without layout.
  Element* ghost = s.get_by_role(Role::Button, "Ghost");
  s.hover(ghost);
  EXPECT_EQ(ghost->style->background, (Color{0x25, 0x63, 0xeb, 26}));
  EXPECT_EQ(ghost->style->text.color, kPrimary);
  EXPECT_EQ(s.rt.stats.layout.runs, 0);
  EXPECT(s.rt.stats.style.resolved <= 8);
}

Node* CardDemo() {
  return div("p-6",
                Card({.classes = "w-80"},
                     CardHeader({}, CardTitle({}, "Notifications"), CardDescription({}, "You have 3 unread messages."),
                                CardAction({}, Button({.variant = ButtonVariant::Link, .size = ButtonSize::Sm}, "Mark all"))),
                     CardContent({}, txt("text-sm", "Content")),
                     CardFooter({.classes = "border-t"}, Button({.classes = "w-full"}, "Done"))));
}

TEST(ui_screen_ui_card) {
  Screen s({.pixels = true});
  route(s);
  s.mount(CardDemo);
  Element* title = s.get_by_text("Notifications");
  Element* header = title->parent;
  Element* card = header->parent;
  Element* content = header->next;
  Element* footer = content->next;
  Element* action = s.get_by_role(Role::Button, "Mark all")->parent;
  EXPECT_EQ(card->rect.x0, 24);
  EXPECT_EQ(card->rect.w(), 320);                        // w-80
  EXPECT_EQ(card->style->radius[CornerTopLeft], 0);      // rounded-none
  EXPECT(card->style->shadows == nullptr);               // flat
  EXPECT_EQ(header->rect.y0, 1);                         // border
  EXPECT_EQ(header->rect.x0, 1);
  EXPECT_EQ(header->rect.w(), 318);
  // The header is a grid: the action takes a second column at the right, beside both lines.
  EXPECT_NEAR(action->rect.x1, 318 - 16, 0.01);          // px-4
  EXPECT_EQ(action->rect.y0, 12);                        // py-3
  EXPECT(title->rect.x1 <= action->rect.x0);
  EXPECT_NEAR(title->next->rect.y0, title->rect.y1 + 6, 0.01);  // gap-1.5
  // Header, content, and footer stack flush with 1 px hairline dividers.
  EXPECT_NEAR(content->rect.y0, header->rect.y1, 0.01);
  EXPECT_NEAR(footer->rect.y0, content->rect.y1, 0.01);
  EXPECT_EQ(footer->style->layout.padding[SideTop].px, 12);
  EXPECT_NEAR(card->rect.y1, 24 + footer->rect.y1 + 1, 0.01);  // card top offset + footer bottom + 1 px border
  // The card's border and background in pixels.
  Rect r = s.box(card);
  EXPECT(near(s.pixel((i32)r.x0 + 40, (i32)r.y0), kBorder, 4));
  EXPECT(near(s.pixel((i32)r.x0 + 40, (i32)r.y0 + 10), rgb(0xffffff)));
}

Node* Inputs() {
  return div("grid w-72 gap-3 p-4", Input({.placeholder = "Valid"}), Input({.placeholder = "Invalid", .invalid = true}),
                Input({.placeholder = "Disabled", .disabled = true}));
}

TEST(ui_screen_reads_control_state_without_display_text) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return div("flex flex-col", el(Tag::TextArea, "")->attr("placeholder", "Notes")->aria("disabled", "false"),
                  txt("text-sm", "Caption"));
  });
  Element* notes = s.get_by_placeholder("Notes");
  REQUIRE(notes);
  EXPECT(!testing::is_disabled(notes));
  EXPECT(testing::value(notes).empty());
  s.type(notes, "hello");
  EXPECT_EQ(testing::value(notes), "hello");
  EXPECT(testing::value(s.get_by_text("Caption")).empty());
  Element* missing = s.query_by_text("Missing");
  EXPECT(!testing::is_disabled(missing));
  EXPECT(testing::value(missing).empty());
}

TEST(ui_screen_ui_input_invalid_and_focus_ring) {
  Screen s({.pixels = true});
  route(s);
  s.mount(Inputs);
  Element* valid = s.get_by_placeholder("Valid");
  Element* invalid = s.get_by_placeholder("Invalid");
  Element* disabled = s.get_by_placeholder("Disabled");
  EXPECT_EQ(valid->rect, (Rect{16, 16, 272, 48}));  // w-72 (288) minus p-4, h-8
  EXPECT_EQ(valid->style->border_color[SideTop].a, 0);
  EXPECT_EQ(valid->style->text.size, 14);
  // Invalid inputs show a destructive border; disabled inputs use the muted surface.
  EXPECT(near(invalid->style->border_color[SideTop], kDestructive));
  EXPECT(!ring_of(invalid->style));
  EXPECT(near(disabled->style->background, rgb(0xf4f4f5)));
  // The placeholder draws in the muted foreground color.
  EXPECT(near(valid->style->text.placeholder, rgb(0x71717a)));
  // Focus reveals the border on a valid input, while an invalid input keeps its destructive border.
  s.click(valid);
  EXPECT(s.doc.focus == valid && (valid->state & StateFocusVisible));
  EXPECT(valid->style->border_color[SideTop].a >= 127 && valid->style->border_color[SideTop].a <= 128);
  Rect vb = s.box(valid);
  EXPECT(s.pixel((i32)vb.x0 + 20, (i32)vb.y0) != s.pixel((i32)vb.x0 + 20, (i32)vb.y0 - 2));
  Rect b = s.box(invalid);
  i32 rx = (i32)b.x0 + 20, ry = (i32)floorf(b.y0 + 0.5f) - 1;
  Color before_ring_px = s.pixel(rx, ry);
  EXPECT(!near(before_ring_px, kDestructive, 3));
  s.click(invalid);
  EXPECT(s.doc.focus == invalid && (invalid->state & StateFocusVisible));
  EXPECT(near(invalid->style->border_color[SideTop], kDestructive));
  const Shadow* iring = ring_of(invalid->style);
  REQUIRE(iring);
  EXPECT_EQ(iring->spread, 1);
  EXPECT(near(iring->color, kDestructive));
  EXPECT(near(s.pixel((i32)b.x0 + 20, (i32)b.y0), kDestructive));
  EXPECT(near(s.pixel(rx, ry), kDestructive, 3));
}

// ---------------------------------------------------------------------------------------------
// The theme: the system's (played platform events) or the app's, and the window chrome

constexpr Color kInk = rgb(0x09090b), kCanvas = rgb(0xfafafa), kNight = rgb(0x09090b), kNightText = rgb(0xfafafa);

Node* ThemedPage() { return div("flex gap-2 p-4", Button({}, "Save"), Badge({}, "New")); }

TEST(ui_screen_theme_hook_without_runtime_returns_null) {
  Document doc;
  Ui ui;
  ui.mount(&doc, +[]() {
    EXPECT(!use_theme());
    return div("");
  });
  ui.render();
}

static u32 theme_reads;
Node* ThemeReader() {
  ++theme_reads;
  return txt("", use_theme()->dark() ? Str("dark") : Str("light"));
}

static StateHandle<bool> read_theme;
static u32 conditional_renders;
Node* ConditionalThemeReader() {
  ++conditional_renders;
  read_theme = use_state(true);
  if (read_theme.get()) (void)use_theme();
  return div("");
}

TEST(ui_screen_theme_hook_omitted_reader_stops_and_resumes) {
  Screen s;
  route(s);
  theme_reads = conditional_renders = 0;
  s.mount(+[]() { return div("", component(ConditionalThemeReader), component(ThemeReader)); });
  read_theme.set(false);
  s.act();
  u32 omitted = conditional_renders, continuing = theme_reads;
  s.rt.theme.set_mode(ThemeMode::Dark);
  s.act();
  EXPECT_EQ(conditional_renders, omitted);
  EXPECT_EQ(theme_reads, continuing + 1);
  read_theme.set(true);
  s.act();
  s.rt.theme.set_mode(ThemeMode::Light);
  s.act();
  EXPECT_EQ(conditional_renders, omitted + 2);
  EXPECT_EQ(theme_reads, continuing + 2);
}

TEST(ui_screen_theme_host_can_unmount_readers_on_frame_request) {
  Screen s;
  route(s);
  theme_reads = 0;
  s.mount(+[]() { return div("", component(ThemeReader), component(ThemeReader), component(ThemeReader)); });
  REQUIRE_EQ(theme_reads, 3);
  u32 requests = 0;
  s.rt.request_frame = [&s, &requests] {
    ++requests;
    s.ui.unmount();
  };
  s.rt.theme.set_mode(ThemeMode::Light);  // same appearance: only the subscribers need a frame
  EXPECT_EQ(requests, 1);
  EXPECT(!s.doc.root && !s.ui.needs_render());
  s.rt.request_frame = nullptr;
}

TEST(ui_screen_theme_host_sees_completed_restyle_before_runtime_teardown) {
  enum Change { Mode, Classes, System };
  constexpr Change changes[] = {Mode, Classes, System};
  for (Change change : changes) {
    Screen* s = heap_new<Screen>();
    route(*s);
    s->mount(+[]() { return div("", component(ThemeReader), component(ThemeReader)); });
    u32 before = theme_reads, requests = 0;
    Str expected = change == Classes ? Str("[--primary:#2563eb]") : Str("dark");
    s->rt.request_frame = [&s, &requests, &expected] {
      ++requests;
      EXPECT_EQ(s->doc.root->classes, expected);
      s->ui.render();  // both subscribers must already be in the queue
      heap_delete(s);
      s = nullptr;
    };
    if (change == Mode) s->rt.theme.set_mode(ThemeMode::Dark);
    else if (change == Classes) s->rt.theme.set_root_classes(expected);
    else s->rt.set_system_theme({.dark = true, .reduced_motion = true});
    EXPECT_EQ(requests, 1);
    EXPECT_EQ(theme_reads, before + 2);
    if (s) heap_delete(s);
  }
}

TEST(ui_screen_theme_hook_follows_system_and_unregisters_on_remount) {
  Screen s;
  route(s);
  s.rt.set_system_theme({.dark = true});  // the platform preference arrives before mount
  theme_reads = 0;
  s.mount(ThemeReader);
  EXPECT(s.query_by_text("dark"));
  EXPECT_EQ(s.doc.root->classes, "dark");
  s.system_theme({});
  EXPECT(s.query_by_text("light"));
  u32 before = theme_reads;
  s.rt.theme.set_root_classes("[--primary:#2563eb]");
  s.act();
  EXPECT_EQ(theme_reads, before + 1);
  s.rt.theme.set_root_classes("[--primary:#2563eb]");
  s.act();
  EXPECT_EQ(theme_reads, before + 1);
  s.ui.unmount();
  s.mount(ThemedPage);
  EXPECT_EQ(s.doc.root->classes, "[--primary:#2563eb]");
  s.system_theme({.dark = true});
  EXPECT_EQ(s.doc.root->classes, "dark [--primary:#2563eb]");
  EXPECT_EQ(theme_reads, before + 1);
}

// System mode: the root gains and loses `dark` with the platform's theme, the chrome takes the
// theme's --background, --foreground and --border, and what changes nothing costs no frame.
TEST(ui_screen_theme_follows_the_system) {
  Screen s({.pixels = true});
  route(s);
  s.rt.theme.set_mode(ThemeMode::System);
  s.mount(ThemedPage);
  Element* root = s.doc.root;
  EXPECT_EQ(root->classes, "");
  EXPECT_EQ(s.chrome_changes, 1);  // the first frame's
  EXPECT(!s.rt.chrome.dark);
  EXPECT_EQ(s.rt.chrome.caption, kCanvas);
  EXPECT_EQ(s.rt.chrome.text, kInk);
  EXPECT_EQ(s.rt.chrome.border, kBorder);
  // The system goes dark: one frame restyles and repaints.
  u64 frame = s.doc.frame;
  s.system_theme({.dark = true});
  EXPECT_EQ(root->classes, "dark");
  EXPECT_EQ(s.doc.frame, frame + 1);
  EXPECT_EQ(s.chrome_changes, 2);
  EXPECT(s.rt.chrome.dark);
  EXPECT_EQ(s.rt.chrome.caption, kNight);
  EXPECT_EQ(s.rt.chrome.text, kNightText);
  EXPECT(near(s.rt.chrome.border, rgb(0x27272a), 2));  // opaque dark divider
  EXPECT(near(s.pixel(2, 2), kNight));
  EXPECT(near(s.get_by_role(Role::Button, "Save")->style->background, rgb(0x3b82f6)));  // dark primary
  // An accent color, the same mode again, the same classes: nothing to do, no frame.
  frame = s.doc.frame;
  u32 requested = s.frames_requested;
  s.system_theme({.dark = true, .accent = rgb(0x0078D7)});
  s.rt.theme.set_mode(ThemeMode::System);
  s.rt.theme.set_root_classes("");
  s.act();
  EXPECT_EQ(s.doc.frame, frame);
  EXPECT_EQ(s.frames_requested, requested);
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.chrome_changes, 2);
  // Back to light.
  s.system_theme({});
  EXPECT_EQ(root->classes, "");
  EXPECT_EQ(s.chrome_changes, 3);
  EXPECT_EQ(s.rt.chrome.caption, kCanvas);
  EXPECT(near(s.pixel(2, 2), kCanvas));
}

// Light and Dark hold whatever the system does; System follows it again. The root's other classes
// stay (a custom theme's tokens) and drive the chrome as well.
TEST(ui_screen_theme_modes_and_custom_tokens) {
  Screen s;
  route(s);
  s.rt.theme.set_mode(ThemeMode::Dark);  // before mounting: the first frame applies it
  s.mount(ThemedPage);
  Element* root = s.doc.root;
  EXPECT_EQ(root->classes, "dark");
  EXPECT(s.rt.chrome.dark);
  u64 frame = s.doc.frame;
  s.system_theme({.dark = false});
  EXPECT_EQ(root->classes, "dark");
  EXPECT_EQ(s.doc.frame, frame);
  s.rt.theme.set_mode(ThemeMode::Light);
  s.act();
  EXPECT_EQ(root->classes, "");
  EXPECT(!s.rt.chrome.dark && s.rt.chrome.caption == kCanvas);
  s.system_theme({.dark = true});
  EXPECT_EQ(root->classes, "");
  s.rt.theme.set_mode(ThemeMode::System);
  s.act();
  EXPECT_EQ(root->classes, "dark");
  EXPECT(s.rt.theme.dark() && s.rt.chrome.dark);
  s.rt.theme.set_root_classes("[--background:#fdf6e3] [--foreground:#586e75]");
  s.act();
  EXPECT_EQ(root->classes, "dark [--background:#fdf6e3] [--foreground:#586e75]");
  EXPECT_EQ(s.rt.chrome.caption, rgb(0xfdf6e3));
  EXPECT_EQ(s.rt.chrome.text, rgb(0x586e75));
  EXPECT(!s.rt.chrome.dark);  // a light background has dark caption buttons, whatever the class says
  EXPECT_EQ(s.chrome_changes, 4);
}

// A theme switch changes every color at once, whoever makes it (the system, the app's mode, its
// root classes): the controls' transition classes start nothing. Button has no transition of its
// own, so the caller adds one.
Node* TransitionPage() { return div("flex gap-2 p-4", Button({.classes = "transition-colors"}, "Save")); }

TEST(ui_screen_theme_switch_starts_no_transitions) {
  Screen s({.animate = true});
  route(s);
  s.rt.theme.set_mode(ThemeMode::System);
  s.mount(TransitionPage);
  Element* save = s.get_by_role(Role::Button, "Save");
  Color light = save->style->background;
  u64 frame = s.doc.frame;
  s.system_theme({.dark = true});
  EXPECT_EQ(s.doc.frame, frame + 1);
  EXPECT_EQ(s.rt.stats.anim.started, 0);
  EXPECT_EQ(s.rt.stats.anim.transitions, 0);
  EXPECT_EQ(s.rt.anim_wake_at(), 0);
  EXPECT(near(save->style->background, rgb(0x3b82f6)));  // the dark primary at once
  s.rt.theme.set_mode(ThemeMode::Light);
  s.act();
  EXPECT_EQ(s.rt.stats.anim.started, 0);
  EXPECT(save->style->background == light);
  s.rt.theme.set_root_classes("[--primary:#2563eb]");
  s.act();
  EXPECT_EQ(s.rt.stats.anim.started, 0);
  EXPECT(near(save->style->background, rgb(0x2563eb)));
  // Not a theme switch: the hover color transitions.
  s.hover(save);
  EXPECT(s.rt.stats.anim.transitions > 0);
}

Node* MotionPage() { return div("h-4 w-4 bg-red-500 motion-reduce:bg-blue-500"); }

struct MotionFixture {
  Runtime* host;
};
Node* LayoutMotionPage(const MotionFixture& p) {
  use_layout_effect([host = p.host] { host->set_system_theme({.reduced_motion = true}); });
  return MotionPage();
}

TEST(ui_screen_reduced_motion_from_layout_requests_and_settles_without_input) {
  Screen s;
  route(s);
  s.rt.mount(LayoutMotionPage, MotionFixture{&s.rt});
  u32 requests = s.frames_requested;
  s.rt.frame(nullptr);
  EXPECT(s.frames_requested > requests);
  s.act();
  EXPECT_EQ(s.doc.root->first->style->background, rgb(0x3881d6));
  EXPECT(!s.rt.pending());
}

// The system's reduced motion is prefers-reduced-motion, whether or not the app follows the
// system's theme (this one leaves its root classes to itself).
TEST(ui_screen_reduced_motion_follows_the_system) {
  Screen s;
  route(s);
  s.mount(MotionPage);
  Element* box = s.doc.root->first;
  Color red = box->style->background;
  s.system_theme({.dark = true, .reduced_motion = true});
  EXPECT(s.rt.options.media.reduced_motion);
  EXPECT(!(box->style->background == red));
  EXPECT_EQ(s.doc.root->classes, "");
  u64 frame = s.doc.frame;
  s.system_theme({.dark = true, .reduced_motion = true});
  EXPECT_EQ(s.doc.frame, frame);
  s.system_theme({});
  EXPECT(box->style->background == red);
}

// ---------------------------------------------------------------------------------------------
// Paint leaves changed rows far off screen out of date (PaintStats::deferred) without losing them

// A scroller of 200 rows (h-10: row 150 at y 6000), indexed by paint (over 32 children). Row 150
// shows (bit 1) or not (invisible), its child turns fixed at the window's corner (bit 2) or spins
// (bit 4).
static StateHandle<u32> g_far;
static u32 g_far_init = 0;

Node* FarRows() {
  StateHandle<u32> st = g_far = use_state(g_far_init);
  u32 v = st.get();
  return div("h-[400px] w-[400px] overflow-auto", repeat(200, [&](u32 i) {
    if (i != 150) return div("h-10")->key(i);
    const char* child = v & 2 ? "fixed top-0 left-0 size-5 bg-red-500" : v & 4 ? "size-5 animate-spin bg-red-500" : "size-5 bg-red-500";
    return div(cstr(v & 1 ? "h-10 bg-blue-500" : "invisible h-10 bg-blue-500"), div(cstr(child))->test_id("child"))
        ->key(i)
        ->test_id("row");
  }))->test_id("scroller");
}

static bool bluish(Color c) { return c.b > 200 && c.r < 150; }
static bool reddish(Color c) { return c.r > 200 && c.g < 100 && c.b < 100; }

TEST(ui_screen_table_body_loses_last_row) {
  Screen s({.pixels = true});
  route(s);
  s.mount(+[]() {
    auto filled = use_state(true);
    Node* row = filled.get() ? el(Tag::Tr, "", el(Tag::Td, "h-[24px]")) : nullptr;
    return div("h-[80px] bg-white",
        el(Tag::Table, "w-[100px]",
            el(Tag::TBody, "bg-red-500", row)->test_id("body")->on_click([filled] { filled.set(false); }),
            el(Tag::TBody, "bg-blue-500", el(Tag::Tr, "", el(Tag::Td, "h-[8px]")))->test_id("next")))
        ->test_id("host");
  });
  Element* body = s.get_by_test_id("body");
  Element* next = s.get_by_test_id("next");
  Element* host = s.get_by_test_id("host");
  REQUIRE(body && next && host);
  Rect old = s.box(body);
  V2 probe{old.x0 + 4, old.y1 - 2};
  REQUIRE_EQ(old.h(), 24);
  REQUIRE(s.box(next).y0 >= old.y1);
  REQUIRE(reddish(s.pixel((i32)probe.x, (i32)probe.y)));
  s.click_at(probe);
  REQUIRE(s.get_by_test_id("body") == body && !body->first);
  EXPECT_EQ(s.box(body).h(), 0);
  EXPECT_EQ(s.box(next).y0, old.y0);
  EXPECT(bluish(s.pixel((i32)probe.x, (i32)old.y0 + 2)));
  EXPECT(!reddish(s.pixel((i32)probe.x, (i32)probe.y)));
  EXPECT(hit_test(&s.doc, probe).el == host);
}

static StateHandle<u32> g_overflow_step;

Node* MovingOverflow() {
  g_overflow_step = use_state(0u);
  u32 step = g_overflow_step.get();
  const char* child = step == 0 ? "size-5 bg-blue-500" : step == 1 ? "size-5 bg-red-500" :
                      "size-5 mt-[-1000px] bg-red-500";
  return div("h-[100px] w-[100px] overflow-auto", div("h-[1040px]"),
                div("flex flex-col h-[100px]", div(cstr(child))->test_id("child")))->test_id("scroller");
}

TEST(ui_screen_deferred_child_moves_1000px_past_parent) {
  Screen s({.viewport = {100, 100}, .pixels = true});
  route(s);
  s.mount(MovingOverflow);
  g_overflow_step.set(1);
  s.act();
  EXPECT(paint_stale(s.get_by_test_id("child")));
  g_overflow_step.set(2);
  s.act();
  EXPECT(reddish(s.pixel(10, 50)));
  REQUIRE(scroll_to(s.get_by_test_id("scroller"), {0, 30}));
  s.act();
  EXPECT(reddish(s.pixel(10, 20)));
  Array<u8> incremental, full;
  incremental.resize(100 * 100 * 4);
  full.resize(incremental.len);
  REQUIRE(s.canvas->read_pixels({0, 0, 100, 100}, incremental.data));
  s.rt.paint_ctx.defer = false;
  paint_invalidate(&s.doc);
  paint(&s.doc, &s.rt.dl, s.rt.paint_ctx);
  s.canvas->render(s.rt.dl);
  REQUIRE(s.canvas->read_pixels({0, 0, 100, 100}, full.data));
  EXPECT_EQ(memcmp(incremental.data, full.data, full.len), 0);
}

// A row that turns visible far below: painted nothing before, so paint's child index had left it
// out. Scrolled to, it paints and is hit.
TEST(ui_screen_far_row_shown_paints_when_scrolled_to) {
  Screen s({.viewport = {400, 400}, .pixels = true});
  route(s);
  g_far_init = 0;
  s.mount(FarRows);
  Element* sc = s.get_by_test_id("scroller");
  g_far.set(1);
  s.act();
  Element* row = s.get_by_test_id("row");
  EXPECT(row->style->visibility == Visibility::Visible);
  EXPECT(s.rt.stats.paint.deferred > 0);
  scroll_to(sc, {0, 5900});  // the row at y 100
  s.act();
  EXPECT(bluish(s.pixel(200, 120)));
  s.pointer_move({200, 120});
  EXPECT(s.doc.hover == row);
}

// A child of a far row turns fixed at the window's corner: it paints there in the same frame.
TEST(ui_screen_far_child_turned_fixed_paints_at_once) {
  Screen s({.viewport = {400, 400}, .pixels = true});
  route(s);
  g_far_init = 1;
  s.mount(FarRows);
  EXPECT(!reddish(s.pixel(5, 5)));
  g_far.set(1 | 2);
  s.act();
  EXPECT(reddish(s.pixel(5, 5)));
  s.pointer_move({10, 10});
  EXPECT(s.doc.hover == s.get_by_test_id("child"));
}

// A row scrolled far away in the frame its child starts spinning: the spinner is off screen (no
// frames asked for), though paint left the row's last visible place in it. Back on screen, it spins.
// (scroll_to's overlay scrollbar fades out on the real clock: the animations' own wake is checked.)
TEST(ui_screen_spinner_started_in_a_row_scrolled_away_asks_no_frames) {
  Screen s({.viewport = {400, 400}});
  route(s);
  g_far_init = 1;
  s.mount(FarRows);
  Element* sc = s.get_by_test_id("scroller");
  scroll_to(sc, {0, 5900});
  s.act();
  scroll_to(sc, {0, 0});
  g_far.set(1 | 4);
  s.act();
  EXPECT(s.rt.stats.paint.deferred > 0);
  EXPECT_EQ(anim_stats(&s.doc).offscreen, 1u);
  EXPECT_EQ(anim_next_change(&s.doc), 0u);
  u64 frame = s.doc.frame;
  s.advance(100);
  EXPECT_EQ(s.doc.frame, frame);
  scroll_to(sc, {0, 5900});
  s.act();
  EXPECT_EQ(anim_stats(&s.doc).offscreen, 0u);
  EXPECT(anim_next_change(&s.doc) != 0);
}

// Tab scrolls an off-screen button into view under a pointer that does not move; its focus style
// is a color (no hit test for it): the hover follows the scroll.
Node* TabFar() {
  return div("h-[400px] w-[400px] overflow-auto", repeat(40, [&](u32 i) {
    if (i == 30) return el(Tag::Button, "block h-10 w-full outline-none focus:bg-red-500", "Far")->key(i);
    return div("h-10")->key(i);
  }));
}

TEST(ui_screen_hover_follows_a_tab_scroll) {
  Screen s({.viewport = {400, 400}});
  route(s);
  s.mount(TabFar);
  s.pointer_move({200, 20});
  Element* before = s.doc.hover;
  EXPECT(before && before != s.doc.root);
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Far"));
  EXPECT_EQ(s.rt.stats.style.hit_changed, 0u);
  EXPECT(s.doc.hover != before);
  EXPECT(s.doc.hover == hit_test(&s.doc, {200, 20}).el);
}

// An animation the theme switch starts moves the button away from the pointer: it leaves.
static String g_bounce_log;

Node* Bounce() {
  return div("p-20", el(Tag::Button, "block h-10 w-20 dark:animate-bounce", "Bounce")
                            ->on_pointer_enter([](Event&) { g_bounce_log.append("enter;"); })
                            ->on_pointer_leave([](Event&) { g_bounce_log.append("leave;"); }));
}

TEST(ui_screen_hover_follows_an_animated_transform) {
  Screen s;
  route(s);
  g_bounce_log.clear();
  s.mount(Bounce);
  Element* b = s.get_by_role(Role::Button, "Bounce");
  EXPECT_EQ(s.box(b), (Rect{80, 80, 160, 120}));
  s.pointer_move({100, 115});
  EXPECT(s.doc.hover == b);
  s.rt.theme.set_mode(ThemeMode::Dark);
  s.act();  // bounce starts at translateY(-25%): the button spans 70 to 110
  EXPECT(s.doc.hover != b);
  EXPECT_EQ(g_bounce_log.str(), "enter;leave;");
}

// ---------------------------------------------------------------------------------------------
// List markers

static StateHandle<u32> g_list_items;

static bool color_near(Color a, Color b, i32 tol) {
  return abs((i32)a.r - (i32)b.r) <= tol && abs((i32)a.g - (i32)b.g) <= tol && abs((i32)a.b - (i32)b.b) <= tol;
}

Node* ListsPage() {
  StateHandle<u32> n = use_state(3u);
  g_list_items = n;
  return div("flex flex-col gap-4 p-8",
                el(Tag::Ul, "ml-6 list-disc marker:text-red-500 [&>li]:mt-2",
                      el(Tag::Li, "", "One"), el(Tag::Li, "", "Two")),
                el(Tag::Ol, "ml-6 list-decimal", repeat(n.get(), [&](u32 i) {
                        return el(Tag::Li, "", fmt("Item %u", i))->key(i);
                      })),
                el(Tag::Ul, "list-none", el(Tag::Li, "", "Plain")));
}

TEST(ui_screen_list_markers) {
  Screen s({.viewport = {400, 300}, .pixels = true});
  route(s);
  s.mount(ListsPage);
  Element* ul = s.doc.root->first->first;
  Element* one = ul->first;
  REQUIRE(one->list_marker() && one->list_marker()->shown);
  const ListMarker& mk = *one->list_marker();
  EXPECT_EQ(mk.box.text, "\xE2\x80\xA2 ");
  EXPECT_EQ(mk.shape, MarkerShape::Disc);
  // Outside: before the item's start edge, in the ul's 24 px margin; red from marker:text-red-500.
  Rect m = mk.box.rect;
  EXPECT(m.x1 < 0 && m.x0 > -24);
  EXPECT(color_near(mk.box.style->text.color, rgb(0xc9555a), 8));
  Rect li = s.box(one);
  V2 dot = {li.x0 + m.x0 + (mk.symbol.x0 + mk.symbol.x1) * 0.5f, li.y0 + m.y0 + (mk.symbol.y0 + mk.symbol.y1) * 0.5f};
  EXPECT(color_near(s.pixel((i32)dot.x, (i32)dot.y), rgb(0xc9555a), 40));
  // The text keeps the item's color.
  EXPECT(!(one->style->text.color == mk.box.style->text.color));
  // The ol numbers its items, and renumbers when items come.
  Element* ol = ul->next;
  EXPECT_EQ(ol->first->list_marker()->box.text, "1. ");
  EXPECT_EQ(ol->last->list_marker()->box.text, "3. ");
  EXPECT(ol->last->list_marker()->box.rect.x1 <= 0.01f);
  g_list_items.set(12);
  s.act();
  EXPECT_EQ(ol->child_count, 12u);
  EXPECT_EQ(ol->last->list_marker()->box.text, "12. ");
  // list-none: no marker at all.
  EXPECT(!ol->next->first->list_marker());
  // Nothing left to do: markers leave no dirty bits behind.
  EXPECT(!s.rt.pending());
}

// An item that stops being a list item hides its marker. Example: <li class="block"> under
// <ul class="list-disc marker:text-sky-500"> paints no sky disc (also flex, and hidden then block).
static StateHandle<u32> g_marker_kind;

Node* MarkerKindPage() {
  static const char* const kinds[] = {"", "block", "flex", "hidden"};
  StateHandle<u32> k = use_state(0u);
  g_marker_kind = k;
  return div("p-8", el(Tag::Ul, "ml-6 list-disc marker:text-sky-500", el(Tag::Li, cstr(kinds[k.get()]), "a")));
}

TEST(ui_screen_list_marker_leaves_list_item) {
  Screen s({.viewport = {200, 100}, .pixels = true});
  route(s);
  s.mount(MarkerKindPage);
  Element* li = s.doc.root->first->first->first;
  REQUIRE(li->list_marker() && li->list_marker()->shown);
  const ListMarker& mk = *li->list_marker();
  Color sky = mk.box.style->text.color;
  Rect m = mk.box.rect, box = s.box(li);
  V2 dot = {box.x0 + m.x0 + (mk.symbol.x0 + mk.symbol.x1) * 0.5f, box.y0 + m.y0 + (mk.symbol.y0 + mk.symbol.y1) * 0.5f};
  REQUIRE(color_near(s.pixel((i32)dot.x, (i32)dot.y), sky, 40));
  const u32 steps[][2] = {{1, 1}, {2, 2}, {3, 1}};
  for (auto& st : steps) {
    g_marker_kind.set(st[0]);
    s.act();
    g_marker_kind.set(st[1]);
    s.act();
    EXPECTF(!li->list_marker()->shown, "kind %u then %u: marker still shown", st[0], st[1]);
    EXPECTF(!color_near(s.pixel((i32)dot.x, (i32)dot.y), sky, 40), "kind %u then %u: disc still painted", st[0], st[1]);
    g_marker_kind.set(0);
    s.act();
    EXPECT(li->list_marker()->shown && color_near(s.pixel((i32)dot.x, (i32)dot.y), sky, 40));
  }
}

// An inside marker that grows when items are renumbered widens its shrink-to-fit ancestors.
// Example: 9 items in a table cell, then a 10th inserted first: the last item's "9. " becomes
// "10. " and the cell is as wide as when it is built with 10 items. Reversed lists renumber
// every item on a plain append.
static StateHandle<u32> g_inside_items;
static u32 g_inside_start = 9;
static bool g_inside_reversed = false;

Node* InsideMarkersPage() {
  StateHandle<u32> n = use_state(g_inside_start);
  g_inside_items = n;
  u32 count = n.get();
  Node* ol = el(Tag::Ol, "list-decimal list-inside", repeat(count, [&](u32 i) {
    return el(Tag::Li, "", "x")->key(g_inside_reversed ? i : count - 1 - i);
  }));
  if (g_inside_reversed) ol->attr("reversed", "");
  return div("p-8", div("table", div("table-row", div("table-cell", ol))));
}

TEST(ui_screen_list_inside_marker_renumber_widens) {
  for (u32 pass = 0; pass < 2; pass++) {
    bool reversed = pass == 1;
    g_inside_reversed = reversed;
    g_inside_start = 10;
    f32 want;
    {
      Screen s({.viewport = {300, 400}});
      route(s);
      s.mount(InsideMarkersPage);
      want = s.box(s.doc.root->first->first).w();
    }
    g_inside_start = 9;
    Screen s({.viewport = {300, 400}});
    route(s);
    s.mount(InsideMarkersPage);
    Element* table = s.doc.root->first->first;
    f32 before = s.box(table).w();
    g_inside_items.set(10);
    s.act();
    EXPECT(want > before);
    EXPECTF(s.box(table).w() == want, "reversed %d: %g, want %g", (int)reversed, (f64)s.box(table).w(), (f64)want);
  }
  g_inside_reversed = false;
  g_inside_start = 9;
}

TEST(ui_screen_advance_and_pixel_bounds_guards) {
  Screen s({.viewport = {16, 16}, .pixels = true});
  route(s);
  s.mount(+[]() { return div("size-4 bg-white"); });
  u64 before = s.clock;
  s.advance(-1.0);
  EXPECT_EQ(s.clock, before);
  s.advance(__builtin_nan(""));
  EXPECT_EQ(s.clock, before);
  s.advance(0.0);
  EXPECT_EQ(s.clock, before);
  // Overflowing viewport byte size (32768 * 32768 * 4 == 2^32) must not overflow signed i32.
  V2 saved = s.doc.viewport;
  s.doc.viewport = {32768, 32768};
  EXPECT_EQ(s.pixel(0, 0), Color{});
  s.doc.viewport = saved;
}

}  // namespace iw::ui::test_screen
