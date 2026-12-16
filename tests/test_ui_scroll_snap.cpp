// Scroll snapping (scroll_snap, #13): every input path ends on a stop.
#include "test.h"
#include "ui/events.h"
#include "ui/events_internal.h"
#include "ui/scroll_motion_internal.h"
#include "ui/testing.h"

namespace iw::ui::test_scroll_snap {
using platform::Key;
using testing::Screen;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static V2 center(Screen& s, Str id) {
  Rect r = s.box(s.get_by_test_id(id));
  return {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
}

static bool moving(Screen& s) {
  u64 end = 0;
  return scroll_detail::motion_target(&s.doc, &end) != nullptr;
}

// 300 px pages, 4 of them: scroll_max x 900.
static const f32 kPages[] = {0, 300, 600, 900};

static Node* Carousel() {
  return div("w-[300px] h-[100px] overflow-x-auto", div("w-[1200px] h-[100px]"))->tab_index(0)->test_id("carousel");
}

static Element* carousel(Screen& s) {
  Element* el = s.get_by_test_id("carousel");
  scroll_snap(&s.doc, el, {.x = {kPages, IW_COUNT(kPages)}});
  return el;
}

static f32 wheel_px(bool precise) {
  return wheel_delta({.kind = platform::EventKind::Wheel, .precise = precise, .wheel = {1, 0}}).x;
}

// Precise touchpad wheel delivering `delta` logical px (positive x right, positive y down).
static void precise_wheel(Screen& s, V2 at, V2 delta) {
  f32 px = wheel_px(true);
  platform::Event e = {.kind = platform::EventKind::Wheel, .precise = true, .pos = at, .wheel = {delta.x / px, -delta.y / px}};
  e.time = s.clock;
  s.rt.input(e);
  s.act();
}

// A flick of contact 1 from p along x: 7 moves of `by` px, one every 8 ms (by = -16: the content
// at 2000 px/s to the left, the offset growing). Returns where the contact ends.
static V2 flick_x(Screen& s, V2 p, f32 by = -16) {
  s.touch_down(1, p);
  for (u32 i = 1; i <= 7; i++) {
    s.clock += 8'000'000;
    s.touch_move(1, {p.x + by * (f32)i, p.y});
  }
  return {p.x + by * 7, p.y};
}

TEST(ui_scroll_snap_wheel_notch_goes_to_the_next_stop) {
  Screen s({.animate = true});
  route(s);
  s.mount(Carousel);
  Element* el = carousel(s);
  s.wheel(el, {1, 0});  // a notch right: past 0, the next stop is 300
  EXPECT(moving(s));
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 300.f);
  EXPECT(!moving(s));
  // Quick notches add up from where the scroll is heading: two of them go two pages.
  s.wheel(el, {1, 0});
  s.advance(50);
  REQUIRE(el->scroll().x > 300 && el->scroll().x < 600);
  s.wheel(el, {1, 0});
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 900.f);
  s.wheel(el, {-1, 0});
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 600.f);
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
}

TEST(ui_scroll_snap_touchpad_settles_on_the_nearest_stop) {
  Screen s({.animate = true});
  route(s);
  s.mount(Carousel);
  Element* el = carousel(s);
  V2 p = center(s, "carousel");
  precise_wheel(s, p, {50, 0});  // follows the fingers: 50 px
  EXPECT_EQ(el->scroll().x, 50.f);
  s.advance(80);
  precise_wheel(s, p, {50, 0});
  precise_wheel(s, p, {50, 0});
  precise_wheel(s, p, {50, 0});
  EXPECT_EQ(el->scroll().x, 200.f);
  s.advance(80);  // within 120 ms of the last delta: still where the fingers left it
  EXPECT_EQ(el->scroll().x, 200.f);
  s.advance(400);
  EXPECT_EQ(el->scroll().x, 300.f);
  EXPECT(!moving(s));
  precise_wheel(s, p, {-120, 0});
  EXPECT_EQ(el->scroll().x, 180.f);
  s.advance(500);
  EXPECT_EQ(el->scroll().x, 300.f);
}

TEST(ui_scroll_snap_keys_go_to_the_next_stop) {
  Screen s({.animate = true});
  route(s);
  s.mount(Carousel);
  Element* el = carousel(s);
  s.focus(el);
  s.key(Key::Right);  // 40 px: the next stop is 300
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 300.f);
  s.key(Key::Right);
  s.key(Key::Right);  // a repeat counts from where the first one is heading
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 900.f);
  s.key(Key::Right);  // at the last stop: nothing
  EXPECT(!moving(s));
  s.key(Key::Left);
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 600.f);
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
}

// Vertical, under dir=rtl: Page Down, Home and End, and the wheel, on 250 px rows.
static const f32 kRows[] = {0, 250, 500, 750, 1000, 1250};

static Node* RtlList() {
  return div("w-40 h-[400px] overflow-y-auto", div("h-[1650px]"))->attr("dir", "rtl")->tab_index(0)->test_id("list");
}

TEST(ui_scroll_snap_vertical_keys_and_wheel_in_rtl) {
  Screen s({.animate = true});
  route(s);
  s.mount(RtlList);
  Element* el = s.get_by_test_id("list");
  scroll_snap(&s.doc, el, {.y = {kRows, IW_COUNT(kRows)}});
  s.focus(el);
  s.key(Key::PageDown);  // 350 px: of the stops past 0, 250 is nearest
  s.advance(300);
  EXPECT_EQ(el->scroll().y, 250.f);
  s.key(Key::End);
  s.advance(300);
  EXPECT_EQ(el->scroll().y, 1250.f);
  s.key(Key::Home);
  s.advance(300);
  EXPECT_EQ(el->scroll().y, 0.f);
  s.key(Key::Down);
  s.advance(300);
  EXPECT_EQ(el->scroll().y, 250.f);
  s.wheel(el, {0, -1});  // a notch down
  s.advance(300);
  EXPECT_EQ(el->scroll().y, 500.f);
  s.wheel(el, {0, 1});
  s.advance(300);
  EXPECT_EQ(el->scroll().y, 250.f);
}

TEST(ui_scroll_snap_touch_pan_release_settles) {
  Screen s({.animate = true});
  route(s);
  s.mount(Carousel);
  Element* el = carousel(s);
  V2 p = center(s, "carousel");
  // A slow pan to about 170 px, resting before lifting: no fling, it settles on 300.
  s.touch_down(1, p);
  V2 at = p;
  for (u32 i = 1; i <= 18; i++) {
    s.clock += 30'000'000;
    at.x -= 10;
    s.touch_move(1, at);
  }
  f32 x = el->scroll().x;
  REQUIRE(x > 150 && x < 300);
  s.clock += 80'000'000;
  s.touch_move(1, at);
  s.touch_up(1, at);
  EXPECT_EQ(el->scroll().x, x);
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 300.f);
  // Back to about 160: nearer 300 than 0 still.
  s.touch_down(1, p);
  at = p;
  for (u32 i = 1; i <= 15; i++) {
    s.clock += 30'000'000;
    at.x += 10;
    s.touch_move(1, at);
  }
  REQUIRE(el->scroll().x > 150);
  s.clock += 80'000'000;
  s.touch_move(1, at);
  s.touch_cancel(1, at);  // a cancelled pan settles too
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 300.f);
}

// The example in #13: 300 px pages flung at 2000 px/s from page 0 (96 px in at the release) would
// rest 643.5 px further, at 739.5: the glide ends exactly on page 2 (600), in the same 1.5 s.
TEST(ui_scroll_snap_fling_ends_on_a_stop) {
  Screen s({.animate = true});
  route(s);
  s.mount(Carousel);
  Element* el = carousel(s);
  V2 q = flick_x(s, center(s, "carousel"));
  REQUIRE(fabsf(el->scroll().x - 96) <= 1e-3);
  s.touch_up(1, q);
  EXPECT(moving(s));
  s.advance(100);
  f32 x = el->scroll().x;
  EXPECT(x > 96 + 100 && x < 600);
  s.advance(900);
  EXPECT(moving(s));  // still slowing down after 1 s, as without stops
  EXPECT(el->scroll().x > x && el->scroll().x < 600);
  s.advance(1000);
  EXPECT(!moving(s));
  EXPECT_EQ(el->scroll().x, 600.f);
  s.advance(500);
  EXPECT_EQ(el->scroll().x, 600.f);
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
  // A slower flick (1000 px/s: 48 px, then about 320 more) from page 2 goes to the next page, 900.
  s.touch_up(1, flick_x(s, center(s, "carousel"), -8));
  REQUIRE(fabsf(el->scroll().x - 648) <= 1e-3);
  s.advance(3000);
  EXPECT_EQ(el->scroll().x, 900.f);
  // Backwards: from 900 at 2000 px/s (804 at the release, about 160 at rest): page 1, not past 0.
  s.touch_up(1, flick_x(s, center(s, "carousel"), 16));
  REQUIRE(fabsf(el->scroll().x - 804) <= 1e-3);
  s.advance(3000);
  EXPECT_EQ(el->scroll().x, 300.f);
}

TEST(ui_scroll_snap_fling_frames_allocate_nothing) {
  Screen s({.animate = true});
  route(s);
  s.mount(Carousel);
  Element* el = carousel(s);
  s.touch_up(1, flick_x(s, center(s, "carousel")));
  s.advance(50);
  REQUIRE(moving(s));
  u64 before = heap_alloc_count();
  s.advance(2000);
  EXPECT_EQ(el->scroll().x, 600.f);
  EXPECT_EQ(heap_alloc_count() - before, 0u);
}

TEST(ui_scroll_snap_fling_with_reduced_motion_goes_to_its_stop) {
  Screen s({.animate = true});
  route(s);
  s.mount(Carousel);
  Element* el = carousel(s);
  s.rt.options.media.reduced_motion = true;
  s.touch_up(1, flick_x(s, center(s, "carousel")));
  s.advance(20);  // no glide: the stop it aimed at, on the next frame
  EXPECT_EQ(el->scroll().x, 600.f);
  EXPECT(!moving(s));
}

// A glide chaining from a list at its end to a snapped ancestor aims at a stop of the ancestor.
static const f32 kSections[] = {0, 200, 400, 600, 800, 1000, 1200, 1400, 1600, 1800};

static Node* NestedLists() {
  return div("pt-[300px]", div("h-[200px] w-40 overflow-y-auto",
                                     div("h-[100px] overflow-y-auto", div("h-[400px]"))->test_id("inner"),
                                     div("h-[2000px]"))
                                  ->test_id("outer"));
}

TEST(ui_scroll_snap_chained_fling_ends_on_the_ancestors_stop) {
  Screen s({.animate = true});
  route(s);
  s.mount(NestedLists);
  Element* inner = s.get_by_test_id("inner");
  Element* outer = s.get_by_test_id("outer");
  scroll_snap(&s.doc, outer, {.y = {kSections, IW_COUNT(kSections)}});
  inner->set_scroll({0, 280});
  s.act();
  // The pan takes the inner list to its end and the outer one to 76; the glide would rest at
  // 719.5 in the outer list: 800 is the stop its way nearest that.
  V2 p = center(s, "inner");
  s.touch_down(1, p);
  for (u32 i = 1; i <= 7; i++) {
    s.clock += 8'000'000;
    s.touch_move(1, {p.x, p.y - 16.f * (f32)i});
  }
  REQUIRE(fabsf(outer->scroll().y - 76) <= 1e-3);
  s.touch_up(1, {p.x, p.y - 112});
  s.advance(3000);
  EXPECT(!moving(s));
  EXPECT_NEAR(inner->scroll().y, 300, 1e-3);
  EXPECT_EQ(outer->scroll().y, 800.f);
}

// Other scroll containers do as before while one snaps: a fling rests where it would.
static Node* TwoScrollers() {
  return div("flex flex-col", div("w-[300px] h-[100px] overflow-x-auto", div("w-[1200px] h-[100px]"))->test_id("carousel"),
                div("h-[400px] w-40 overflow-y-auto", div("h-[5000px]"))->test_id("list"));
}

TEST(ui_scroll_snap_other_scrollers_are_unaffected) {
  Screen s({.animate = true});
  route(s);
  s.mount(TwoScrollers);
  carousel(s);
  Element* list = s.get_by_test_id("list");
  V2 p = center(s, "list");
  s.touch_down(1, p);
  for (u32 i = 1; i <= 7; i++) {
    s.clock += 8'000'000;
    s.touch_move(1, {p.x, p.y - 16.f * (f32)i});
  }
  s.touch_up(1, {p.x, p.y - 112});
  s.advance(3000);
  EXPECT_NEAR(list->scroll().y, 96 + 643.5f, 1);
  list->set_scroll({});
  s.act();
  s.wheel(list, {0, -1});
  EXPECT_EQ(list->scroll().y, wheel_px(false));  // at once, by a notch
  EXPECT(!moving(s));
  // A slow pan release rests where the finger left it.
  s.touch_down(1, p);
  V2 at = p;
  for (u32 i = 1; i <= 10; i++) {
    s.clock += 30'000'000;
    at.y -= 10;
    s.touch_move(1, at);
  }
  f32 y = list->scroll().y;
  s.clock += 80'000'000;
  s.touch_move(1, at);
  s.touch_up(1, at);
  EXPECT(!moving(s));
  s.advance(300);
  EXPECT_EQ(list->scroll().y, y);
}

TEST(ui_scroll_snap_scroll_to_options) {
  Screen s({.animate = true});
  route(s);
  s.mount(Carousel);
  Element* el = carousel(s);
  EXPECT(scroll_to(el, {250, 0}));  // exact unless asked
  EXPECT_EQ(el->scroll().x, 250.f);
  EXPECT(scroll_to(el, {380, 0}, {.snap = true}));
  EXPECT_EQ(el->scroll().x, 300.f);
  EXPECT(scroll_to(el, {el->scroll().x + 300, 0}, {.behavior = ScrollBehavior::Smooth, .snap = true}));
  EXPECT_EQ(el->scroll().x, 300.f);
  EXPECT(moving(s));
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 600.f);
  EXPECT(!scroll_to(el, {620, 0}, {.behavior = ScrollBehavior::Smooth, .snap = true}));  // already there
  EXPECT(!moving(s));
}

// Snapped containers settle independently: one's touchpad deltas, or its settle, never leave
// another between its stops.
static Node* CarouselInPage() {
  return div("h-[300px] w-[320px] overflow-y-auto",
                div("w-[300px] h-[100px] overflow-x-auto", div("w-[1200px] h-[100px]"))->test_id("carousel"),
                div("h-[2900px]"))
      ->test_id("page");
}

TEST(ui_scroll_snap_page_deltas_leave_the_carousels_settle) {
  Screen s({.animate = true});
  route(s);
  s.mount(CarouselInPage);
  Element* el = carousel(s);
  Element* page = s.get_by_test_id("page");
  scroll_snap(&s.doc, page, {.y = {kPages, IW_COUNT(kPages)}});
  V2 p = center(s, "carousel");
  precise_wheel(s, p, {140, 0});
  REQUIRE_EQ(el->scroll().x, 140.f);
  s.advance(50);
  precise_wheel(s, p, {0, 160});  // the carousel cannot scroll y: the page takes it
  REQUIRE_EQ(page->scroll().y, 160.f);
  REQUIRE_EQ(el->scroll().x, 140.f);
  s.advance(1000);
  EXPECT(!moving(s));
  EXPECT_EQ(el->scroll().x, 0.f);
  EXPECT_EQ(page->scroll().y, 300.f);
}

static Node* TwoCarousels() {
  return div("flex flex-col", div("w-[300px] h-[100px] overflow-x-auto", div("w-[1200px] h-[100px]"))->test_id("a"),
                div("w-[300px] h-[100px] overflow-x-auto", div("w-[1200px] h-[100px]"))->test_id("b"));
}

TEST(ui_scroll_snap_two_carousels_settle_independently) {
  for (u32 overlap = 0; overlap < 2; overlap++) {
    Screen s({.animate = true});
    route(s);
    s.mount(TwoCarousels);
    Element* a = s.get_by_test_id("a");
    Element* b = s.get_by_test_id("b");
    scroll_snap(&s.doc, a, {.x = {kPages, IW_COUNT(kPages)}});
    scroll_snap(&s.doc, b, {.x = {kPages, IW_COUNT(kPages)}});
    precise_wheel(s, center(s, "a"), {160, 0});
    REQUIRE_EQ(a->scroll().x, 160.f);
    // B's deltas come within A's 120 ms pause, or once A's 200 ms settle is under way (B's
    // settle then starts while A's is still moving).
    s.advance(overlap ? 130 : 50);
    if (overlap) REQUIRE(moving(s) && a->scroll().x > 160 && a->scroll().x < 300);
    precise_wheel(s, center(s, "b"), {140, 0});
    REQUIRE_EQ(b->scroll().x, 140.f);
    s.advance(1000);
    EXPECT(!moving(s));
    EXPECTF(a->scroll().x == 300, "overlap %u: a at %g", overlap, (f64)a->scroll().x);
    EXPECTF(b->scroll().x == 0, "overlap %u: b at %g", overlap, (f64)b->scroll().x);
  }
}

static StateHandle<bool> g_show;

static Node* Toggled() {
  g_show = use_state(true);
  return div("", g_show.get() ? div("w-[300px] h-[100px] overflow-x-auto", div("w-[1200px] h-[100px]"))->test_id("carousel")
                                 : nullptr,
                div("w-10 h-10")->test_id("plain"));
}

TEST(ui_scroll_snap_misuse_and_release) {
  Screen s({.animate = true});
  route(s);
  s.mount(Toggled);
  Element* el = s.get_by_test_id("carousel");
  // Not a scroll container: kept, counted (logged once in debug builds).
  u32 misuses = detail::g_scroll_snap_misuses;
  scroll_snap(&s.doc, s.get_by_test_id("plain"), {.x = {kPages, IW_COUNT(kPages)}});
  EXPECT_EQ(detail::g_scroll_snap_misuses, misuses + 1);
  scroll_snap(&s.doc, s.get_by_test_id("plain"), {});
  // A stop that is not finite: dropped, the others apply.
  const f32 odd[] = {0, __builtin_nanf(""), 600, __builtin_inff()};
  scroll_snap(&s.doc, el, {.x = {odd, IW_COUNT(odd)}});
  EXPECT_EQ(detail::g_scroll_snap_misuses, misuses + 2);
  s.wheel(el, {1, 0});
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 600.f);
  // The caller's array is copied: changing it later changes nothing.
  f32 mine[] = {0, 300};
  scroll_snap(&s.doc, el, {.x = {mine, 2}});
  mine[1] = 100;
  s.wheel(el, {-1, 0});
  s.advance(300);
  EXPECT_EQ(el->scroll().x, 300.f);
  // Cleared: free scrolling again.
  scroll_snap(&s.doc, el, {});
  EXPECT_EQ(s.doc.event_state->snaps.len, 0u);
  s.wheel(el, {1, 0});
  EXPECT_EQ(el->scroll().x, 300.f + wheel_px(false));
  // Dropped with the element, a pending touchpad settle too.
  scroll_snap(&s.doc, el, {.x = {kPages, IW_COUNT(kPages)}});
  precise_wheel(s, center(s, "carousel"), {50, 0});
  EXPECT_EQ(s.doc.event_state->settle, el);
  g_show.set(false);
  s.act();
  EXPECT_EQ(s.doc.event_state->snaps.len, 0u);
  EXPECT(s.doc.event_state->settle == nullptr);
  s.advance(300);
}

TEST(ui_scroll_snap_independent_two_finger_pan_settles_first_release) {
  Screen s({.animate = true});
  route(s);
  s.mount(TwoCarousels);
  Element* a = s.get_by_test_id("a");
  Element* b = s.get_by_test_id("b");
  scroll_snap(&s.doc, a, {.x = {kPages, IW_COUNT(kPages)}});
  scroll_snap(&s.doc, b, {.x = {kPages, IW_COUNT(kPages)}});
  V2 pa = center(s, "a"), pb = center(s, "b");
  // Contact 1 pans carousel A and stays held.
  s.touch_down(1, pa);
  s.touch_move(1, {pa.x - 12, pa.y});
  s.touch_move(1, {pa.x - 132, pa.y});
  REQUIRE_EQ(a->scroll().x, 120.f);
  // Contact 2 pans carousel B past the midpoint, rests, and lifts while contact 1 holds A.
  s.touch_down(2, pb);
  s.touch_move(2, {pb.x - 12, pb.y});
  s.touch_move(2, {pb.x - 182, pb.y});
  REQUIRE_EQ(b->scroll().x, 170.f);
  s.clock += 80'000'000;
  s.touch_up(2, {pb.x - 182, pb.y});
  s.advance(300);
  EXPECT_EQ(b->scroll().x, 300.f);
  // Contact 1 rests and lifts from A: A settles to 0 while B stays on 300.
  s.clock += 80'000'000;
  s.touch_up(1, {pa.x - 132, pa.y});
  s.advance(300);
  EXPECT(!moving(s));
  EXPECT_EQ(a->scroll().x, 0.f);
  EXPECT_EQ(b->scroll().x, 300.f);
}

static StateHandle<bool> g_snap_tall;

static Node* SnapShrinkList() {
  g_snap_tall = use_state(true);
  return div("h-[200px] w-40 overflow-y-auto", div(g_snap_tall.get() ? Str("h-[650px]") : Str("h-[550px]")))
      ->test_id("list");
}

TEST(ui_scroll_snap_fling_never_strands_on_tap_resize_or_cross_wheel) {
  // 1. Catch-tap (touch, mouse, secondary touch) without panning settles on the nearest stop.
  {
    Screen s({.animate = true});
    route(s);
    s.mount(Carousel);
    Element* el = carousel(s);
    V2 p = center(s, "carousel");
    // Touch catch-tap.
    s.touch_up(1, flick_x(s, p));
    s.advance(100);
    f32 caught = el->scroll().x;
    REQUIRE(caught > 100 && caught < 550 && fabsf(caught - 300) > 1);
    s.touch_down(1, p);
    EXPECT(!moving(s));
    s.advance(200);
    EXPECT_EQ(el->scroll().x, caught);
    s.touch_up(1, p);
    s.advance(300);
    EXPECT(!moving(s));
    EXPECT_EQ(el->scroll().x, caught < 150 ? 0.f : caught < 450 ? 300.f : 600.f);
    // Mouse catch-click.
    el->set_scroll({});
    s.act();
    s.touch_up(1, flick_x(s, p));
    s.advance(100);
    caught = el->scroll().x;
    REQUIRE(caught > 100 && caught < 550 && fabsf(caught - 300) > 1);
    s.pointer_down(p);
    EXPECT(!moving(s));
    s.pointer_up(p);
    s.advance(300);
    EXPECT(!moving(s));
    EXPECT_EQ(el->scroll().x, caught < 150 ? 0.f : caught < 450 ? 300.f : 600.f);
  }
  {
    // Secondary touch catch-tap while contact 1 holds another carousel.
    Screen s({.animate = true});
    route(s);
    s.mount(TwoCarousels);
    Element* a = s.get_by_test_id("a");
    scroll_snap(&s.doc, a, {.x = {kPages, IW_COUNT(kPages)}});
    V2 pa = center(s, "a"), pb = center(s, "b");
    s.touch_down(1, pb);
    s.touch_down(2, pa);
    for (u32 i = 1; i <= 7; i++) {
      s.clock += 8'000'000;
      s.touch_move(2, {pa.x - 16.f * (f32)i, pa.y});
    }
    s.touch_up(2, {pa.x - 112, pa.y});
    s.advance(100);
    f32 caught = a->scroll().x;
    REQUIRE(caught > 100 && caught < 550 && fabsf(caught - 300) > 1);
    s.touch_down(2, pa);
    EXPECT(!moving(s));
    s.advance(200);
    EXPECT_EQ(a->scroll().x, caught);
    s.touch_up(2, pa);
    s.advance(300);
    EXPECT(!moving(s));
    EXPECT_EQ(a->scroll().x, caught < 150 ? 0.f : caught < 450 ? 300.f : 600.f);
    s.touch_up(1, pb);
  }
  // 2. Mid-fling content shrink + live stops update settles on a live stop instead of stranding at limit.
  {
    Screen s({.animate = true});
    route(s);
    s.mount(SnapShrinkList);
    Element* el = s.get_by_test_id("list");
    static const f32 kFull[] = {0, 200, 400};
    static const f32 kShort[] = {0, 200};
    scroll_snap(&s.doc, el, {.y = {kFull, IW_COUNT(kFull)}});
    V2 p = center(s, "list");
    s.touch_down(1, p);
    for (u32 i = 1; i <= 7; i++) {
      s.clock += 8'000'000;
      s.touch_move(1, {p.x, p.y - 16.f * (f32)i});
    }
    s.touch_up(1, {p.x, p.y - 112});
    s.advance(100);
    REQUIRE(moving(s) && el->scroll().y > 100 && el->scroll().y < 340);
    g_snap_tall.set(false);
    scroll_snap(&s.doc, el, {.y = {kShort, IW_COUNT(kShort)}});
    s.act();
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(el->scroll().y, 200.f);
  }
  // 3. Blocked-axis wheel during a snapped fling leaves the fling running and scrolls the ancestor.
  {
    Screen s({.animate = true});
    route(s);
    s.mount(CarouselInPage);
    Element* el = carousel(s);
    Element* page = s.get_by_test_id("page");
    V2 p = center(s, "carousel");
    s.touch_up(1, flick_x(s, p));
    s.advance(100);
    REQUIRE(moving(s) && el->scroll().x > 100 && el->scroll().x < 550);
    s.wheel(el, {0, -1});  // vertical wheel: blocked on horizontal carousel, scrolls page
    EXPECT_EQ(page->scroll().y, wheel_px(false));
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(el->scroll().x, 600.f);
  }
  // 4. Secondary touch cancel on a snapped pan does not fling and settles onto nearest stop;
  //    window FocusOut with primary on snapped A and secondary on unsnapped B still settles A.
  {
    Screen s({.animate = true});
    route(s);
    s.mount(TwoCarousels);
    Element* a = s.get_by_test_id("a");
    Element* b = s.get_by_test_id("b");
    scroll_snap(&s.doc, a, {.x = {kPages, IW_COUNT(kPages)}});
    V2 pa = center(s, "a"), pb = center(s, "b");
    // Secondary cancel on snapped A settles A to 300 instead of flinging to 600.
    s.touch_down(1, pb);
    s.touch_down(2, pa);
    for (u32 i = 1; i <= 7; i++) {
      s.clock += 8'000'000;
      s.touch_move(2, {pa.x - 28.f * (f32)i, pa.y});
    }
    REQUIRE(fabsf(a->scroll().x - 168.f) <= 1e-3);
    s.touch_cancel(2, {pa.x - 196, pa.y});
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(a->scroll().x, 300.f);
    s.touch_up(1, pb);
    // FocusOut with primary on snapped A and secondary on unsnapped B settles A without flinging B.
    a->set_scroll({});
    b->set_scroll({});
    s.act();
    s.touch_down(1, pa);
    s.touch_move(1, {pa.x - 12, pa.y});
    s.touch_move(1, {pa.x - 182, pa.y});
    REQUIRE_EQ(a->scroll().x, 170.f);
    s.touch_down(2, pb);
    for (u32 i = 1; i <= 7; i++) {
      s.clock += 8'000'000;
      s.touch_move(2, {pb.x - 16.f * (f32)i, pb.y});
    }
    REQUIRE_EQ(b->scroll().x, 96.f);
    s.clock += 8'000'000;
    platform::Event blur{.kind = platform::EventKind::FocusOut, .time = s.clock};
    s.rt.input(blur);
    s.act();
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(a->scroll().x, 300.f);
    EXPECT_EQ(b->scroll().x, 96.f);
  }
}

static Node* FourScrollers() {
  return div("flex gap-2 p-2", div("w-[120px] h-[200px] overflow-y-auto", div("h-[1000px]"))->test_id("a"),
                div("w-[120px] h-[200px] overflow-y-auto", div("h-[1000px]"))->test_id("b"),
                div("w-[120px] h-[200px] overflow-y-auto", div("h-[1000px]"))->test_id("c"),
                div("w-[120px] h-[200px] overflow-y-auto", div("h-[1000px]"))->test_id("d"));
}

static V2 thumb_pos(Screen& s, Element* el) {
  Rect r = s.box(el);
  return {r.x1 - 5.f, r.y0 + 12.f};
}

TEST(ui_scroll_snap_cancel_press_clears_state_before_settle) {
  static const f32 kYStops[] = {0, 200, 400, 600, 800};
  // Part A: caught fling A + scrollbar drag B + smooth scroll C; FocusOut clears buttons/drag
  // before A's synchronous Scroll listener runs and preserves a new drag started on D.
  {
    Screen s({.viewport = {600, 300}, .animate = true});
    route(s);
    s.mount(FourScrollers);
    Element* a = s.get_by_test_id("a");
    Element* b = s.get_by_test_id("b");
    Element* c = s.get_by_test_id("c");
    Element* d = s.get_by_test_id("d");
    scroll_snap(&s.doc, a, {.y = {kYStops, IW_COUNT(kYStops)}});
    V2 pa = center(s, "a");
    s.touch_down(1, pa);
    for (u32 i = 1; i <= 7; i++) {
      s.clock += 8'000'000;
      s.touch_move(1, {pa.x, pa.y - 16.f * (f32)i});
    }
    s.touch_up(1, {pa.x, pa.y - 112.f});
    s.advance(32);
    REQUIRE(moving(s) && a->scroll().y > 100 && a->scroll().y < 195);
    V2 pb = thumb_pos(s, b);
    V2 pd = thumb_pos(s, d);
    s.pointer_move(pb);
    s.pointer_down(pb);
    EventState& es = *s.doc.event_state;
    REQUIRE(es.stopped_snap == a);
    REQUIRE(es.drag == b);
    REQUIRE(es.buttons != 0);
    scroll_to(c, {0, 300}, {.behavior = ScrollBehavior::Smooth});
    REQUIRE(es.motion.el == c);
    struct Ctx {
      Screen* s;
      EventState* es;
      Element* a;
      V2 pd;
      bool saw_scroll = false;
      u8 saw_buttons = 255;
      Element* saw_drag = nullptr;
    } ctx{&s, &es, a, pd};
    add_document_listener(
        &s.doc, EventType::Scroll,
        [&ctx](Event& e) {
          if (e.target != ctx.a || ctx.saw_scroll) return;
          ctx.saw_scroll = true;
          ctx.saw_buttons = ctx.es->buttons;
          ctx.saw_drag = ctx.es->drag;
          ctx.s->pointer_move(ctx.pd);
          ctx.s->pointer_down(ctx.pd);
        },
        true);
    s.clock += 8'000'000;
    s.rt.input({.kind = platform::EventKind::FocusOut, .time = s.clock});
    s.act();
    REQUIRE(ctx.saw_scroll);
    EXPECT_EQ(ctx.saw_buttons, 0);
    EXPECT(ctx.saw_drag == nullptr);
    EXPECT(es.drag == d);
  }
  // Part B: pan_el == A + motion.el == B handover variant on FocusOut.
  {
    Screen s({.viewport = {600, 300}, .animate = true});
    route(s);
    s.mount(FourScrollers);
    Element* a = s.get_by_test_id("a");
    Element* b = s.get_by_test_id("b");
    Element* d = s.get_by_test_id("d");
    scroll_snap(&s.doc, a, {.y = {kYStops, IW_COUNT(kYStops)}});
    scroll_snap(&s.doc, b, {.y = {kYStops, IW_COUNT(kYStops)}});
    V2 pa = center(s, "a");
    V2 pd = thumb_pos(s, d);
    s.touch_down(1, pa);
    s.touch_move(1, {pa.x, pa.y - 12.f});
    s.touch_move(1, {pa.x, pa.y - 112.f});
    EventState& es = *s.doc.event_state;
    REQUIRE(es.pan == events_detail::Pan::On && es.pan_el == a);
    REQUIRE(es.buttons != 0);
    scroll_to(b, {0, 200}, {.behavior = ScrollBehavior::Smooth});
    s.advance(32);
    REQUIRE(es.motion.el == b && b->scroll().y > 1 && b->scroll().y < 199);
    struct Ctx {
      Screen* s;
      EventState* es;
      Element* b;
      V2 pd;
      bool saw_scroll = false;
      u8 saw_buttons = 255;
    } ctx{&s, &es, b, pd};
    add_document_listener(
        &s.doc, EventType::Scroll,
        [&ctx](Event& e) {
          if (e.target != ctx.b || ctx.saw_scroll) return;
          ctx.saw_scroll = true;
          ctx.saw_buttons = ctx.es->buttons;
          ctx.s->pointer_move(ctx.pd);
          ctx.s->pointer_down(ctx.pd);
        },
        true);
    s.clock += 8'000'000;
    s.rt.input({.kind = platform::EventKind::FocusOut, .time = s.clock});
    s.act();
    REQUIRE(ctx.saw_scroll);
    EXPECT_EQ(ctx.saw_buttons, 0);
    EXPECT(es.drag == d);
  }
}

static StateHandle<bool> g_diag_tall;

static Node* DiagonalShrinkNested() {
  g_diag_tall = use_state(true);
  return div("w-[400px] h-[300px] overflow-y-auto", div("h-[50px]"),
           div("w-[200px] h-[200px] overflow-auto",
                  div(g_diag_tall.get() ? Str("w-[1200px] h-[650px]") : Str("w-[1200px] h-[550px]")))
               ->test_id("inner"),
           div("h-[2000px]"))
      ->test_id("outer");
}

TEST(ui_scroll_snap_diagonal_shrink_does_not_leak_snap_back_to_ancestor) {
  Screen s({.viewport = {600, 600}, .animate = true});
  route(s);
  s.mount(DiagonalShrinkNested);
  Element* inner = s.get_by_test_id("inner");
  Element* outer = s.get_by_test_id("outer");
  static const f32 kFull[] = {0, 200, 350};
  static const f32 kShort[] = {0, 200};
  scroll_snap(&s.doc, inner, {.y = {kFull, IW_COUNT(kFull)}});
  outer->set_scroll({0, 50});
  inner->set_scroll({0, 10});
  s.act();
  V2 p = center(s, "inner");
  // First chain Y up into outer (sets pan_chained |= 2), then flick down-right toward stop 350.
  s.touch_down(1, p);
  s.clock += 8'000'000;
  s.touch_move(1, {p.x, p.y + 12.f});
  s.clock += 8'000'000;
  s.touch_move(1, {p.x, p.y + 32.f});
  REQUIRE(outer->scroll().y < 50.f);
  V2 q = {p.x, p.y + 32.f};
  for (u32 i = 1; i <= 7; i++) {
    s.clock += 8'000'000;
    q = {q.x - 8.f, q.y - 16.f};
    s.touch_move(1, q);
  }
  f32 outer_before = outer->scroll().y;
  s.touch_up(1, q);
  s.advance(300);
  REQUIRE(moving(s) && inner->scroll().y > 200.f && inner->scroll().y < 350.f);
  // Shrink scroll_max.y from 450 to 350 and remove stop 350: final-frame snap_axis pulls inner
  // back to 200 and must not leak +150 px into outer.
  g_diag_tall.set(false);
  scroll_snap(&s.doc, inner, {.y = {kShort, IW_COUNT(kShort)}});
  s.act();
  s.advance(3000);
  EXPECT(!moving(s));
  EXPECT_EQ(inner->scroll().y, 200.f);
  EXPECT_NEAR(outer->scroll().y, outer_before, 1.f);
}

static Node* DiagonalOuterAndSibling() {
  return div("flex gap-2",
                div("w-[300px] h-[300px] overflow-y-auto",
                       div("w-[200px] h-[200px] overflow-auto", div("w-[800px] h-[500px]"))->test_id("inner"),
                       div("h-[2000px]"))
                    ->test_id("outer"),
                div("w-[200px] h-[200px] overflow-y-auto", div("h-[1000px]"))->test_id("sibling"));
}

TEST(ui_scroll_snap_chained_snap_settles_on_handover_and_interrupt) {
  static const f32 kOuterStops[] = {0, 200, 400, 600};
  auto start_diag_fling = [&](Screen& s, Element* inner, Element* outer) {
    outer->set_scroll({0, 0});
    inner->set_scroll({0, 260});
    s.act();
    V2 p = center(s, "inner");
    s.touch_down(1, p);
    V2 q = p;
    for (u32 i = 1; i <= 7; i++) {
      s.clock += 8'000'000;
      q = {q.x - 4.f, q.y - 16.f};
      s.touch_move(1, q);
    }
    s.touch_up(1, q);
    s.advance(32);
    REQUIRE(moving(s) && outer->scroll().y > 105.f && outer->scroll().y < 195.f);
  };
  // Part A: hand_over via smooth scroll on sibling settles outer to 200.
  {
    Screen s({.viewport = {600, 400}, .animate = true});
    route(s);
    s.mount(DiagonalOuterAndSibling);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    Element* sibling = s.get_by_test_id("sibling");
    scroll_snap(&s.doc, outer, {.y = {kOuterStops, IW_COUNT(kOuterStops)}});
    start_diag_fling(s, inner, outer);
    scroll_to(sibling, {0, 200}, {.behavior = ScrollBehavior::Smooth});
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(outer->scroll().y, 200.f);
    EXPECT_EQ(sibling->scroll().y, 200.f);
  }
  // Part B: horizontal wheel on inner interrupts the diagonal fling and settles outer to 200.
  {
    Screen s({.viewport = {600, 400}, .animate = true});
    route(s);
    s.mount(DiagonalOuterAndSibling);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    scroll_snap(&s.doc, outer, {.y = {kOuterStops, IW_COUNT(kOuterStops)}});
    start_diag_fling(s, inner, outer);
    s.wheel(inner, {1, 0});
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(outer->scroll().y, 200.f);
  }
  // Part C: hand_over when inner itself is snapped on the blocked chained Y axis keeps inner on its
  // stop (does not subtract chained m.to.y) and still settles outer to 200.
  {
    static const f32 kInnerStops[] = {0, 150, 300};
    Screen s({.viewport = {600, 400}, .animate = true});
    route(s);
    s.mount(DiagonalOuterAndSibling);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    Element* sibling = s.get_by_test_id("sibling");
    scroll_snap(&s.doc, inner, {.y = {kInnerStops, IW_COUNT(kInnerStops)}});
    scroll_snap(&s.doc, outer, {.y = {kOuterStops, IW_COUNT(kOuterStops)}});
    start_diag_fling(s, inner, outer);
    scroll_to(sibling, {0, 200}, {.behavior = ScrollBehavior::Smooth});
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(inner->scroll().y, 300.f);
    EXPECT_EQ(outer->scroll().y, 200.f);
    EXPECT_EQ(sibling->scroll().y, 200.f);
  }
}

static Node* ThreeLevelNested() {
  return div("w-[400px] h-[300px] overflow-y-auto",
           div("w-[300px] h-[250px] overflow-y-auto",
                  div("w-[200px] h-[200px] overflow-auto", div("w-[800px] h-[500px]"))->test_id("inner"),
                  div("h-[200px]"))  // total 400px -> scroll_max.y = 150
               ->test_id("parent"),
           div("h-[2000px]"))
      ->test_id("grandparent");
}

TEST(ui_scroll_snap_chain_fling_stops_on_interrupt_and_settles_three_levels) {
  // Part A: parent's Scroll listener interrupts inner's fling -> grandparent is never scrolled.
  {
    Screen s({.viewport = {600, 600}, .animate = true});
    route(s);
    s.mount(ThreeLevelNested);
    Element* inner = s.get_by_test_id("inner");
    Element* parent = s.get_by_test_id("parent");
    Element* grandparent = s.get_by_test_id("grandparent");
    inner->set_scroll({0, 260});
    parent->set_scroll({0, 80});  // after +56 pan, parent is at 136 (14 px from 150)
    s.act();
    V2 p = center(s, "inner");
    s.touch_down(1, p);
    V2 q = p;
    for (u32 i = 1; i <= 7; i++) {
      s.clock += 8'000'000;
      q = {q.x - 4.f, q.y - 16.f};
      s.touch_move(1, q);
    }
    REQUIRE(fabsf(parent->scroll().y - 136.f) <= 1e-3);
    REQUIRE_EQ(grandparent->scroll().y, 0.f);
    bool armed = true;
    add_document_listener(
        &s.doc, EventType::Scroll,
        [&](Event& e) {
          if (e.target == parent && armed) {
            armed = false;
            scroll_to(inner, inner->scroll());
          }
        },
        true);
    s.touch_up(1, q);
    s.advance(64);
    EXPECT(!armed);
    EXPECT(!moving(s));
    EXPECT_EQ(grandparent->scroll().y, 0.f);
  }
  // Part B: 3-level nested snap (parent scroll_max.y = 150 with stops {0, 100}; grandparent
  // stops {0, 200, 400, 600, 800}) -> both parent and grandparent end on valid stops.
  {
    Screen s({.viewport = {600, 600}, .animate = true});
    route(s);
    s.mount(ThreeLevelNested);
    Element* inner = s.get_by_test_id("inner");
    Element* parent = s.get_by_test_id("parent");
    Element* grandparent = s.get_by_test_id("grandparent");
    static const f32 kParentStops[] = {0, 100};
    static const f32 kGrandStops[] = {0, 200, 400, 600, 800};
    scroll_snap(&s.doc, parent, {.y = {kParentStops, IW_COUNT(kParentStops)}});
    scroll_snap(&s.doc, grandparent, {.y = {kGrandStops, IW_COUNT(kGrandStops)}});
    inner->set_scroll({0, 260});
    s.act();
    V2 p = center(s, "inner");
    s.touch_down(1, p);
    V2 q = p;
    for (u32 i = 1; i <= 7; i++) {
      s.clock += 8'000'000;
      q = {q.x - 4.f, q.y - 16.f};
      s.touch_move(1, q);
    }
    REQUIRE(fabsf(parent->scroll().y - 56.f) <= 1e-3);
    s.touch_up(1, q);
    s.advance(3000);
    EXPECT(!moving(s));
    EXPECT_EQ(parent->scroll().y, 100.f);
    f32 gy = grandparent->scroll().y;
    EXPECT(gy == 200.f || gy == 400.f || gy == 600.f || gy == 800.f);
  }
}

TEST(ui_scroll_snap_opposite_wheel_cancels_same_frame) {
  Screen s({.viewport = {200, 200}, .animate = true});
  route(s);
  s.mount(+[]() { return div("h-[200px] w-40 overflow-y-auto", div("h-[800px]"))->test_id("list"); });
  Element* el = s.get_by_test_id("list");
  static const f32 kStops[] = {0, 200, 400, 600};
  scroll_snap(&s.doc, el, {.y = {kStops, IW_COUNT(kStops)}});
  s.wheel(el, {0, -1});  // wheel down -> smooth scroll 0 -> 200
  s.wheel(el, {0, 1});   // wheel up same frame (still at y = 0) -> cancels motion
  s.advance(300);
  EXPECT(!moving(s));
  EXPECT_EQ(el->scroll().y, 0.f);
}

static StateHandle<bool> g_handover_show_sibling;

static Node* HandoverOuterAndSibling() {
  g_handover_show_sibling = use_state(true);
  return div("flex gap-2 p-2", div("w-[200px] h-[200px] overflow-y-auto", div("h-[1000px]"))->test_id("outer"),
                g_handover_show_sibling.get()
                    ? div("w-[200px] h-[200px] overflow-y-auto", div("h-[1000px]"))->test_id("sibling")
                    : nullptr);
}

TEST(ui_scroll_snap_handover_unmounts_target_in_smooth_to) {
  static const f32 kStops[] = {0, 200, 400, 600};
  // Part A: outer's handover Scroll listener unmounts sibling during smooth_to().
  {
    Screen s({.viewport = {500, 300}, .animate = true});
    route(s);
    s.mount(HandoverOuterAndSibling);
    Element* outer = s.get_by_test_id("outer");
    Element* sibling = s.get_by_test_id("sibling");
    scroll_snap(&s.doc, outer, {.y = {kStops, IW_COUNT(kStops)}});
    scroll_to(outer, {0, 200}, {.behavior = ScrollBehavior::Smooth});
    s.advance(32);
    REQUIRE(moving(s) && outer->scroll().y > 0.f && outer->scroll().y < 200.f);
    bool unmounted = false;
    add_document_listener(
        &s.doc, EventType::Scroll,
        [&](Event& e) {
          if (e.target != outer || unmounted) return;
          unmounted = true;
          g_handover_show_sibling.set(false);
          s.rt.ui.render();
        },
        true);
    scroll_to(sibling, {0, 200}, {.behavior = ScrollBehavior::Smooth});
    EXPECT(unmounted);
    EXPECT(s.query_by_test_id("sibling") == nullptr);
    EXPECT(!moving(s));
    EXPECT_EQ(outer->scroll().y, 200.f);
    s.advance(500);
  }
  // Part B: outer's handover Scroll listener interrupts sibling without unmounting -> no stale frame request.
  {
    Screen s({.viewport = {500, 300}, .animate = true});
    route(s);
    s.mount(HandoverOuterAndSibling);
    Element* outer = s.get_by_test_id("outer");
    Element* sibling = s.get_by_test_id("sibling");
    scroll_snap(&s.doc, outer, {.y = {kStops, IW_COUNT(kStops)}});
    scroll_to(outer, {0, 200}, {.behavior = ScrollBehavior::Smooth});
    s.advance(32);
    REQUIRE(moving(s) && outer->scroll().y > 0.f && outer->scroll().y < 200.f);
    u32 frame_requests = 0;
    s.rt.request_frame = [&] { frame_requests++; };
    bool canceled = false;
    add_document_listener(
        &s.doc, EventType::Scroll,
        [&](Event& e) {
          if (e.target != outer || canceled) return;
          canceled = true;
          scroll_to(sibling, sibling->scroll());
        },
        true);
    scroll_to(sibling, {0, 200}, {.behavior = ScrollBehavior::Smooth});
    EXPECT(canceled);
    EXPECT(!moving(s));
    EXPECT_EQ(frame_requests, 0u);
    s.rt.request_frame = nullptr;
  }
}

TEST(ui_scroll_snap_handover_unmounts_target_in_start_fling) {
  static const f32 kStops[] = {0, 200, 400, 600};
  Screen s({.viewport = {500, 300}, .animate = true});
  route(s);
  s.mount(HandoverOuterAndSibling);
  Element* outer = s.get_by_test_id("outer");
  Element* sibling = s.get_by_test_id("sibling");
  scroll_snap(&s.doc, outer, {.y = {kStops, IW_COUNT(kStops)}});
  V2 ps = center(s, "sibling");
  s.touch_down(1, ps);
  s.clock += 8'000'000;
  V2 q = {ps.x, ps.y - 12.f};
  s.touch_move(1, q);
  REQUIRE(s.doc.event_state && s.doc.event_state->pan == events_detail::Pan::On && s.doc.event_state->pan_el == sibling);
  scroll_to(outer, {0, 200}, {.behavior = ScrollBehavior::Smooth});
  s.advance(32);
  REQUIRE(moving(s) && outer->scroll().y > 0.f && outer->scroll().y < 200.f);
  for (u32 i = 0; i < 7; i++) {
    s.clock += 8'000'000;
    q.y -= 16.f;
    s.touch_move(1, q);
  }
  bool unmounted = false;
  add_document_listener(
      &s.doc, EventType::Scroll,
      [&](Event& e) {
        if (e.target != outer || unmounted) return;
        unmounted = true;
        g_handover_show_sibling.set(false);
        s.rt.ui.render();
      },
      true);
  s.touch_up(1, q);
  EXPECT(unmounted);
  EXPECT(s.query_by_test_id("sibling") == nullptr);
  EXPECT(!moving(s));
  EXPECT_EQ(outer->scroll().y, 200.f);
  s.advance(500);
}

TEST(ui_scroll_snap_handover_destroys_runtime_in_start_fling) {
  static const f32 kStops[] = {0, 200, 400, 600};
  Screen* sp = heap_new<Screen>(testing::ScreenOptions{.viewport = {500, 300}, .animate = true});
  route(*sp);
  sp->mount(HandoverOuterAndSibling);
  Element* outer = sp->get_by_test_id("outer");
  Element* sibling = sp->get_by_test_id("sibling");
  scroll_snap(&sp->doc, outer, {.y = {kStops, IW_COUNT(kStops)}});
  V2 ps = center(*sp, "sibling");
  sp->touch_down(1, ps);
  sp->clock += 8'000'000;
  V2 q = {ps.x, ps.y - 12.f};
  sp->touch_move(1, q);
  REQUIRE(sp->doc.event_state && sp->doc.event_state->pan == events_detail::Pan::On && sp->doc.event_state->pan_el == sibling);
  scroll_to(outer, {0, 200}, {.behavior = ScrollBehavior::Smooth});
  sp->advance(32);
  REQUIRE(moving(*sp) && outer->scroll().y > 0.f && outer->scroll().y < 200.f);
  for (u32 i = 0; i < 7; i++) {
    sp->clock += 8'000'000;
    q.y -= 16.f;
    sp->touch_move(1, q);
  }
  bool destroyed = false;
  add_document_listener(
      &sp->doc, EventType::Scroll,
      [&](Event& e) {
        if (e.target != outer || !sp) return;
        Screen* dead = sp;
        sp = nullptr;
        destroyed = true;
        heap_delete(dead);
      },
      true);
  sp->clock += 8'000'000;
  platform::Event up{
      .kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .clicks = 1, .pos = q, .time = sp->clock};
  up.pointer = {.id = 1, .type = platform::PointerType::Touch, .pressure = 0.5f};
  sp->rt.input(up);
  EXPECT(destroyed);
  EXPECT(sp == nullptr);
  if (sp) heap_delete(sp);
}

static Node* AutoCarouselInPage() {
  return div("h-[260px] w-[360px] overflow-y-auto", div("h-[200px]"),
           div("w-[300px] h-[160px] overflow-auto", div("w-[1500px] h-[160px]"))->test_id("carousel"), div("h-[1200px]"))
      ->test_id("page");
}

TEST(ui_scroll_snap_overflow_auto_carousel_wobble_ignores_vertical_wheel) {
  Screen s({.viewport = {400, 300}, .animate = true});
  route(s);
  s.mount(AutoCarouselInPage);
  Element* page = s.get_by_test_id("page");
  Element* el = s.get_by_test_id("carousel");
  scroll_snap(&s.doc, el, {.x = {kPages, IW_COUNT(kPages)}});
  page->set_scroll({0, 200});
  s.act();
  V2 p = center(s, "carousel");
  s.touch_down(1, p);
  V2 q = p;
  for (u32 i = 1; i <= 7; i++) {
    s.clock += 8'000'000;
    q = {q.x - 16.f, q.y - 3.f};  // horizontal flick with minor vertical wobble
    s.touch_move(1, q);
  }
  s.touch_up(1, q);
  s.advance(100);
  REQUIRE(moving(s) && el->scroll().x > 100.f && el->scroll().x < 550.f);
  // Vertical wheel up (opposing the +Y wobble) must scroll page, not stop the horizontal fling.
  s.wheel(el, {0, 1});
  EXPECT_EQ(page->scroll().y, 200.f - wheel_px(false));
  EXPECT(moving(s));
  s.advance(2000);
  EXPECT(!moving(s));
  EXPECT_EQ(el->scroll().x, 600.f);
}

static Node* Snapped2DContainer() {
  return div("w-[200px] h-[200px] overflow-auto", div("w-[800px] h-[600px]"))->test_id("box");
}

TEST(ui_scroll_snap_opposing_blocked_axis_wheel_settles_2d_container) {
  static const f32 kXStops[] = {0, 200, 400, 600};
  static const f32 kYStops[] = {0, 200, 400};
  // Part A: smooth scroll interrupted by opposing blocked-axis wheel settles X onto nearest stop 200.
  {
    Screen s({.viewport = {300, 300}, .animate = true});
    route(s);
    s.mount(Snapped2DContainer);
    Element* el = s.get_by_test_id("box");
    scroll_snap(&s.doc, el, {.x = {kXStops, IW_COUNT(kXStops)}, .y = {kYStops, IW_COUNT(kYStops)}});
    el->set_scroll({120, 0});
    s.act();
    scroll_to(el, {200, 200}, {.behavior = ScrollBehavior::Smooth});
    REQUIRE(moving(s));
    s.wheel(el, {0, 1});  // wheel up: blocked at y = 0, opposes +200 Y motion
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(el->scroll().x, 200.f);
    EXPECT_EQ(el->scroll().y, 0.f);
  }
  // Part B: diagonal fling interrupted at y = 0 by opposing blocked-axis wheel settles X onto stop 200.
  {
    Screen s({.viewport = {300, 300}, .animate = true});
    route(s);
    s.mount(Snapped2DContainer);
    Element* el = s.get_by_test_id("box");
    scroll_snap(&s.doc, el, {.x = {kXStops, IW_COUNT(kXStops)}, .y = {kYStops, IW_COUNT(kYStops)}});
    V2 p = center(s, "box");
    s.touch_down(1, p);
    s.clock += 8'000'000;
    V2 q = {p.x - 12.f, p.y};
    s.touch_move(1, q);
    for (u32 i = 0; i < 6; i++) {
      s.clock += 8'000'000;
      q.x -= 20.f;
      s.touch_move(1, q);
    }
    REQUIRE(fabsf(el->scroll().x - 120.f) <= 1e-3 && el->scroll().y == 0.f);
    s.clock += 8'000'000;
    s.touch_up(1, {q.x - 16.f, q.y - 24.f});  // diagonal velocity (+X, +Y) while still at {120, 0}
    REQUIRE(moving(s) && fabsf(el->scroll().x - 120.f) <= 1e-3 && el->scroll().y == 0.f);
    s.wheel(el, {0, 1});  // wheel up: blocked at y = 0, opposes +Y fling
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(el->scroll().x, 200.f);
    EXPECT_EQ(el->scroll().y, 0.f);
  }
}

static Node* ThreeLevelHandoffNested() {
  return div("w-[400px] h-[300px] overflow-y-auto",
           div("w-[300px] h-[250px] overflow-x-auto",
                  div("w-[900px] h-[250px]",
                         div("w-[200px] h-[200px] overflow-auto", div("w-[350px] h-[400px]"))->test_id("inner")))
               ->test_id("outer"),
           div("h-[2000px]"))
      ->test_id("grandparent");
}

static Node* FourLevelHandoffWithMid() {
  return div("w-[400px] h-[300px] overflow-y-auto",
           div("w-[300px] h-[250px] overflow-x-auto",
                  div("w-[900px] h-[250px]",
                         div("w-[220px] h-[220px] overflow-y-auto", div("h-[150px]"),
                                div("w-[200px] h-[200px] overflow-auto", div("w-[350px] h-[400px]"))->test_id("inner"),
                                div("h-[20px]"))  // total 370 -> scroll_max.y = 150
                             ->test_id("mid")))
               ->test_id("outer"),
           div("h-[2000px]"))
      ->test_id("grandparent");
}

TEST(ui_scroll_snap_handoff_keeps_chained_ancestor_without_mid_fling_snap_back) {
  static const f32 kGrandStops[] = {0, 400, 800, 1200};
  // Part A: 3-level nesting (inner -> horizontal outer -> snapped vertical grandparent).
  // When inner hits its X limit and hands off to outer while grandparent is below the midpoint
  // (200), grandparent must NOT snap backward to 0 mid-fling.
  {
    Screen s({.viewport = {600, 600}, .animate = true});
    route(s);
    s.mount(ThreeLevelHandoffNested);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    Element* grandparent = s.get_by_test_id("grandparent");
    scroll_snap(&s.doc, grandparent, {.y = {kGrandStops, IW_COUNT(kGrandStops)}});
    inner->set_scroll({130, 200});
    s.act();
    V2 p = center(s, "inner");
    s.touch_down(1, p);
    s.clock += 8'000'000;
    V2 q = {p.x - 14.f, p.y - 10.f};
    s.touch_move(1, q);
    REQUIRE(s.doc.event_state && s.doc.event_state->pan == events_detail::Pan::On && s.doc.event_state->pan_el == inner);
    // Chain X into outer and Y into grandparent, then pull X back slightly so inner stalls mid-fling.
    s.clock += 8'000'000;
    q = {q.x - 30.f, q.y - 10.f};
    s.touch_move(1, q);
    REQUIRE(outer->scroll().x > 0.f && grandparent->scroll().y > 0.f);
    s.clock += 8'000'000;
    q.x += 50.f;  // pulls inner.x back to 100
    s.touch_move(1, q);
    s.clock += 110'000'000;  // flush prior reversal out of the 100 ms velocity ring
    for (u32 i = 0; i < 4; i++) {
      s.clock += 8'000'000;
      q = {q.x - 10.f, q.y - 14.f};
      s.touch_move(1, q);
    }
    f32 gp_at_release = grandparent->scroll().y;
    REQUIRE(inner->scroll().x > 125.f && inner->scroll().x < 149.f);
    REQUIRE(gp_at_release > 20.f && gp_at_release < 150.f);
    bool snapped_back = false;
    f32 max_gp_seen = gp_at_release;
    add_document_listener(
        &s.doc, EventType::Scroll,
        [&](Event& e) {
          if (e.target != grandparent) return;
          f32 y = grandparent->scroll().y;
          if (moving(s) && y < max_gp_seen - 0.5f) snapped_back = true;
          if (y > max_gp_seen) max_gp_seen = y;
        },
        true);
    s.touch_up(1, q);
    s.advance(3000);
    EXPECT(!moving(s));
    EXPECT(!snapped_back);
    EXPECT(outer->scroll().x > 100.f);
    f32 gy = grandparent->scroll().y;
    EXPECT(gy == 400.f || gy == 800.f);
  }
  // Part B: 4-level nesting with a snapped mid between inner and outer. On handoff from inner to
  // outer, non-ancestor mid settles immediately onto stop 100 while ancestor grandparent keeps going.
  {
    static const f32 kMidStops[] = {0, 100};
    Screen s({.viewport = {600, 600}, .animate = true});
    route(s);
    s.mount(FourLevelHandoffWithMid);
    Element* inner = s.get_by_test_id("inner");
    Element* mid = s.get_by_test_id("mid");
    Element* outer = s.get_by_test_id("outer");
    Element* grandparent = s.get_by_test_id("grandparent");
    scroll_snap(&s.doc, mid, {.y = {kMidStops, IW_COUNT(kMidStops)}});
    scroll_snap(&s.doc, grandparent, {.y = {kGrandStops, IW_COUNT(kGrandStops)}});
    inner->set_scroll({130, 200});
    mid->set_scroll({0, 140});  // 10 px from mid's max 150 (off stop 100); inner sits at y=10..210
    s.act();
    V2 p = center(s, "inner");
    s.touch_down(1, p);
    s.clock += 8'000'000;
    V2 q = {p.x - 14.f, p.y - 10.f};
    s.touch_move(1, q);
    REQUIRE(s.doc.event_state && s.doc.event_state->pan == events_detail::Pan::On && s.doc.event_state->pan_el == inner);
    s.clock += 8'000'000;
    q = {q.x - 30.f, q.y - 15.f};
    s.touch_move(1, q);
    REQUIRE(outer->scroll().x > 0.f && grandparent->scroll().y > 0.f);
    s.clock += 8'000'000;
    q.x += 65.f;  // pulls inner.x back to 85
    s.touch_move(1, q);
    s.clock += 110'000'000;
    for (u32 i = 0; i < 4; i++) {
      s.clock += 8'000'000;
      q = {q.x - 10.f, q.y - 14.f};
      s.touch_move(1, q);
    }
    f32 gp_at_release = grandparent->scroll().y;
    REQUIRE(inner->scroll().x > 115.f && inner->scroll().x < 135.f);
    REQUIRE(gp_at_release > 10.f && gp_at_release < 150.f);
    // Ensure mid is displaced off stop 100 with 5 px left so tick 1 maxes mid out (recording it
    // in chained_snaps), and tick 2 hands off from inner directly to outer.
    mid->set_scroll({0, 145});
    bool gp_snapped_back = false;
    f32 max_gp_seen = gp_at_release;
    add_document_listener(
        &s.doc, EventType::Scroll,
        [&](Event& e) {
          if (e.target != grandparent) return;
          f32 y = grandparent->scroll().y;
          if (moving(s) && y < max_gp_seen - 0.5f) gp_snapped_back = true;
          if (y > max_gp_seen) max_gp_seen = y;
        },
        true);
    s.touch_up(1, q);
    s.advance(16);
    REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == inner);
    REQUIRE(mid->scroll().y == 150.f);
    s.advance(16);
    // Once outer took over, mid (non-ancestor of outer) is already settled on 100 while outer glides.
    REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == outer);
    EXPECT_EQ(mid->scroll().y, 100.f);
    s.advance(3000);
    EXPECT(!moving(s));
    EXPECT(!gp_snapped_back);
    EXPECT_EQ(mid->scroll().y, 100.f);
    f32 gy = grandparent->scroll().y;
    EXPECT(gy == 400.f || gy == 800.f);
  }
}

static Node* ThreeLevelWheelChainedNested() {
  return div("w-[400px] h-[300px] overflow-y-auto",
           div("w-[300px] h-[700px] overflow-x-auto",
                  div("w-[900px] h-[700px]",
                         div("w-[200px] h-[700px] overflow-auto", div("w-[350px] h-[900px]"))->test_id("inner")))
               ->test_id("outer"),
           div("h-[1200px]"))
      ->test_id("grandparent");
}

static void notch_wheel(Screen& s, V2 at, V2 notches) {
  platform::Event e = {.kind = platform::EventKind::Wheel, .precise = false, .pos = at, .wheel = notches};
  e.time = s.clock;
  s.rt.input(e);
  s.act();
}

static void start_outer_chained_fling(Screen& s, Element* inner, Element* outer, Element* grandparent, f32 gp_start) {
  inner->set_scroll({130, 200});
  grandparent->set_scroll({0, gp_start});
  s.act();
  V2 p = {100.f, 100.f};
  s.touch_down(1, p);
  s.clock += 8'000'000;
  V2 q = {p.x - 14.f, p.y - 10.f};
  s.touch_move(1, q);
  REQUIRE(s.doc.event_state && s.doc.event_state->pan == events_detail::Pan::On && s.doc.event_state->pan_el == inner);
  s.clock += 8'000'000;
  q = {q.x - 30.f, q.y - 10.f};
  s.touch_move(1, q);
  REQUIRE(outer->scroll().x > 0.f && grandparent->scroll().y > gp_start);
  s.clock += 8'000'000;
  q.x += 50.f;
  s.touch_move(1, q);
  s.clock += 110'000'000;
  for (u32 i = 0; i < 4; i++) {
    s.clock += 8'000'000;
    q = {q.x - 10.f, q.y - 14.f};
    s.touch_move(1, q);
  }
  s.touch_up(1, q);
  for (u32 i = 0; i < 8 && (!s.doc.event_state || s.doc.event_state->motion.el != outer); i++) s.advance(16);
  REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == outer);
  REQUIRE(s.doc.event_state->motion.velocity != V2{} && (s.doc.event_state->motion.chain & 2) != 0);
  bool gp_chained = false;
  for (Element* e : s.doc.event_state->chained_snaps)
    if (e == grandparent) gp_chained = true;
  REQUIRE(gp_chained);
}

TEST(ui_scroll_snap_opposing_wheel_defers_chained_ancestor_settle) {
  // Part A: 3-level touchpad wheel UP while X-snapped outer is flinging with Y chained into
  // Y-snapped grandparent at y = 250 (stops {0, 400, 800, 1200}). Grandparent must scroll up to
  // 150 and settle toward 0, never jumping forward to 400 and landing at 300.
  {
    static const f32 kOuterStops[] = {0, 200, 400, 600};
    static const f32 kGrandStops[] = {0, 400, 800, 1200};
    Screen s({.viewport = {600, 600}, .animate = true});
    route(s);
    s.mount(ThreeLevelWheelChainedNested);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    Element* grandparent = s.get_by_test_id("grandparent");
    scroll_snap(&s.doc, outer, {.x = {kOuterStops, IW_COUNT(kOuterStops)}});
    scroll_snap(&s.doc, grandparent, {.y = {kGrandStops, IW_COUNT(kGrandStops)}});
    start_outer_chained_fling(s, inner, outer, grandparent, 210.f);
    outer->set_scroll({120, 0});
    grandparent->set_scroll({0, 250});
    s.act();
    f32 max_gp_seen = 250.f;
    add_document_listener(
        &s.doc, EventType::Scroll,
        [&](Event& e) {
          if (e.target == grandparent && grandparent->scroll().y > max_gp_seen) max_gp_seen = grandparent->scroll().y;
        },
        true);
    precise_wheel(s, {250.f, 100.f}, {0, -100});  // 100 px wheel UP
    EXPECT_EQ(max_gp_seen, 250.f);
    EXPECT_EQ(grandparent->scroll().y, 150.f);
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(grandparent->scroll().y, 0.f);
    EXPECT_EQ(outer->scroll().x, 200.f);
  }
  // Part B: notch wheel UP while unsnapped outer is flinging with Y chained into Y-snapped
  // grandparent at y = 480 (stops {0, 200, 400, 600}). Notch UP must target 400, not skip to 200.
  {
    static const f32 kGrandStops[] = {0, 200, 400, 600};
    Screen s({.viewport = {600, 600}, .animate = true});
    route(s);
    s.mount(ThreeLevelWheelChainedNested);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    Element* grandparent = s.get_by_test_id("grandparent");
    scroll_snap(&s.doc, grandparent, {.y = {kGrandStops, IW_COUNT(kGrandStops)}});
    start_outer_chained_fling(s, inner, outer, grandparent, 440.f);
    grandparent->set_scroll({0, 480});
    s.act();
    notch_wheel(s, {250.f, 100.f}, {0, 1});  // notch UP
    REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == grandparent);
    EXPECT_EQ(s.doc.event_state->motion.to.y, 400.f);
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(grandparent->scroll().y, 400.f);
  }
  // Part C: notch wheel UP when outer is also X-snapped off a stop: grandparent smoothly targets
  // 400 while outer settles onto its nearest stop 200 without stealing motion.
  {
    static const f32 kOuterStops[] = {0, 200, 400, 600};
    static const f32 kGrandStops[] = {0, 200, 400, 600};
    Screen s({.viewport = {600, 600}, .animate = true});
    route(s);
    s.mount(ThreeLevelWheelChainedNested);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    Element* grandparent = s.get_by_test_id("grandparent");
    scroll_snap(&s.doc, outer, {.x = {kOuterStops, IW_COUNT(kOuterStops)}});
    scroll_snap(&s.doc, grandparent, {.y = {kGrandStops, IW_COUNT(kGrandStops)}});
    start_outer_chained_fling(s, inner, outer, grandparent, 440.f);
    outer->set_scroll({120, 0});
    grandparent->set_scroll({0, 480});
    s.act();
    notch_wheel(s, {250.f, 100.f}, {0, 1});  // notch UP
    REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == grandparent);
    EXPECT_EQ(s.doc.event_state->motion.to.y, 400.f);
    s.advance(2000);
    EXPECT(!moving(s));
    EXPECT_EQ(grandparent->scroll().y, 400.f);
    EXPECT_EQ(outer->scroll().x, 200.f);
  }
}

static Node* TwoLevelSnappedMiddleInOuter() {
  return div("w-[300px] h-[300px] overflow-y-auto",
           div("w-[300px] h-[300px] overflow-y-auto", div("w-[300px] h-[700px]"))->test_id("middle"),
           div("w-[300px] h-[5000px]"))
      ->test_id("outer");
}

static StateHandle<bool> g_three_level_mid_tall;

static Node* ThreeLevelSnappedMiddleInOuter() {
  g_three_level_mid_tall = use_state(true);
  return div("w-[300px] h-[300px] overflow-y-auto",
           div("w-[300px] h-[300px] overflow-y-auto",
                  div("w-[300px] h-[300px] overflow-y-auto", div("w-[300px] h-[600px]"))->test_id("inner"),
                  div(g_three_level_mid_tall.get() ? Str("w-[300px] h-[400px]") : Str("w-[300px] h-[350px]")))
               ->test_id("middle"),
           div("w-[300px] h-[5000px]"))
      ->test_id("outer");
}

TEST(ui_scroll_snap_rest_frame_rounding_does_not_phantom_handoff) {
  static const f32 kMidStops[] = {0, 400};
  // Part A: 2-level pan on snapped middle chained into unsnapped outer, releasing at y = 33.3
  // with v = 100 px/s. Rest-frame f32 rounding must not launch a phantom fling on outer.
  {
    Screen s({.viewport = {400, 400}, .animate = true});
    route(s);
    s.mount(TwoLevelSnappedMiddleInOuter);
    Element* outer = s.get_by_test_id("outer");
    Element* middle = s.get_by_test_id("middle");
    scroll_snap(&s.doc, middle, {.y = {kMidStops, IW_COUNT(kMidStops)}});
    middle->set_scroll({0, 395.f});
    s.act();
    V2 p = {150.f, 200.f};
    s.touch_down(1, p);
    s.clock += 8'000'000;
    V2 q = {p.x, p.y - 12.f};
    s.touch_move(1, q);
    s.clock += 8'000'000;
    q.y -= 25.f;
    s.touch_move(1, q);
    REQUIRE(outer->scroll().y > 0.f);
    s.clock += 110'000'000;
    outer->set_scroll({0, 0.f});
    middle->set_scroll({0, 28.5f});
    s.act();
    q.y -= 0.8f;
    s.touch_move(1, q);
    for (u32 i = 0; i < 5; i++) {
      s.clock += 8'000'000;
      q.y -= 0.8f;
      s.touch_move(1, q);
    }
    REQUIRE(fabsf(middle->scroll().y - 33.3f) < 1e-3f);
    s.touch_up(1, q);
    REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == middle);
    REQUIRE(fabsf(s.doc.event_state->motion.velocity.y - 100.f) < 0.1f);
    s.advance(1500);
    EXPECT(!moving(s));
    EXPECT_EQ(middle->scroll().y, 400.f);
    EXPECT_EQ(outer->scroll().y, 0.f);
  }
  // Part B: 3-level inner -> snapped middle -> unsnapped outer where inner hands ~30 px/s to
  // middle at y = 123.4. Rest-frame f32 rounding must not launch a phantom fling on outer.
  {
    Screen s({.viewport = {400, 400}, .animate = true});
    route(s);
    s.mount(ThreeLevelSnappedMiddleInOuter);
    Element* outer = s.get_by_test_id("outer");
    Element* middle = s.get_by_test_id("middle");
    Element* inner = s.get_by_test_id("inner");
    scroll_snap(&s.doc, middle, {.y = {kMidStops, IW_COUNT(kMidStops)}});
    inner->set_scroll({0, 295.f});
    s.act();
    V2 p = {150.f, 150.f};
    s.touch_down(1, p);
    s.clock += 8'000'000;
    V2 q = {p.x, p.y - 12.f};
    s.touch_move(1, q);
    s.clock += 8'000'000;
    q.y -= 25.f;
    s.touch_move(1, q);
    REQUIRE(middle->scroll().y > 0.f);
    s.clock += 110'000'000;
    outer->set_scroll({0, 0.f});
    middle->set_scroll({0, 123.4f});
    inner->set_scroll({0, 244.746f - 9.6f});
    s.act();
    q.y -= 1.6f;
    s.touch_move(1, q);
    for (u32 i = 0; i < 5; i++) {
      s.clock += 8'000'000;
      q.y -= 1.6f;
      s.touch_move(1, q);
    }
    REQUIRE(fabsf(inner->scroll().y - 244.746f) < 1e-3f);
    s.touch_up(1, q);
    REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == inner);
    REQUIRE(fabsf(s.doc.event_state->motion.velocity.y - 200.f) < 0.1f);
    s.advance(1500);
    EXPECT(!moving(s));
    EXPECT_EQ(inner->scroll().y, 300.f);
    EXPECT_EQ(middle->scroll().y, 400.f);
    EXPECT_EQ(outer->scroll().y, 0.f);
  }
  // Part C: Same as Part A with a snapped outer: zero phantom snap jump on outer.
  {
    Screen s({.viewport = {400, 400}, .animate = true});
    route(s);
    s.mount(TwoLevelSnappedMiddleInOuter);
    Element* outer = s.get_by_test_id("outer");
    Element* middle = s.get_by_test_id("middle");
    scroll_snap(&s.doc, middle, {.y = {kMidStops, IW_COUNT(kMidStops)}});
    scroll_snap(&s.doc, outer, {.y = {kMidStops, IW_COUNT(kMidStops)}});
    middle->set_scroll({0, 395.f});
    s.act();
    V2 p = {150.f, 200.f};
    s.touch_down(1, p);
    s.clock += 8'000'000;
    V2 q = {p.x, p.y - 12.f};
    s.touch_move(1, q);
    s.clock += 8'000'000;
    q.y -= 25.f;
    s.touch_move(1, q);
    REQUIRE(outer->scroll().y > 0.f);
    s.clock += 110'000'000;
    outer->set_scroll({0, 0.f});
    middle->set_scroll({0, 28.5f});
    s.act();
    q.y -= 0.8f;
    s.touch_move(1, q);
    for (u32 i = 0; i < 5; i++) {
      s.clock += 8'000'000;
      q.y -= 0.8f;
      s.touch_move(1, q);
    }
    s.touch_up(1, q);
    s.advance(1500);
    EXPECT(!moving(s));
    EXPECT_EQ(middle->scroll().y, 400.f);
    EXPECT_EQ(outer->scroll().y, 0.f);
  }
}

TEST(ui_scroll_snap_mid_fling_shrink_caps_handoff_velocity) {
  static const f32 kMidStops[] = {0, 400};
  // Part A: 3-level inner -> snapped middle -> unsnapped outer where inner hands ~20.1 px/s to
  // snapped middle (stops {0, 400}, scroll_max 400, y = 0, glide = 400), and middle's scroll_max
  // shrinks to 350 before the next tick. Outer's handed-off scroll must stay bounded by v = 20.1.
  {
    Screen s({.viewport = {400, 400}, .animate = true});
    route(s);
    s.mount(ThreeLevelSnappedMiddleInOuter);
    Element* outer = s.get_by_test_id("outer");
    Element* middle = s.get_by_test_id("middle");
    Element* inner = s.get_by_test_id("inner");
    scroll_snap(&s.doc, middle, {.y = {kMidStops, IW_COUNT(kMidStops)}});
    inner->set_scroll({0, 295.f});
    s.act();
    V2 p = {150.f, 150.f};
    s.touch_down(1, p);
    s.clock += 8'000'000;
    V2 q = {p.x, p.y - 12.f};
    s.touch_move(1, q);
    s.clock += 8'000'000;
    q.y -= 25.f;
    s.touch_move(1, q);
    REQUIRE(middle->scroll().y > 0.f);
    s.clock += 110'000'000;
    outer->set_scroll({0, 0.f});
    middle->set_scroll({0, 0.f});
    inner->set_scroll({0, 241.5325f - 9.6f});
    s.act();
    q.y -= 1.6f;
    s.touch_move(1, q);
    for (u32 i = 0; i < 5; i++) {
      s.clock += 8'000'000;
      q.y -= 1.6f;
      s.touch_move(1, q);
    }
    REQUIRE(fabsf(inner->scroll().y - 241.5325f) < 1e-3f);
    s.touch_up(1, q);
    REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == inner);
    REQUIRE(fabsf(s.doc.event_state->motion.velocity.y - 200.f) < 0.1f);
    // Advance right past inner's handoff (hit ~746.50 ms, middle rest ~1.62 ms).
    s.advance(747);
    REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == middle);
    REQUIRE(s.doc.event_state->motion.velocity.y > 20.f && s.doc.event_state->motion.velocity.y < 20.5f);
    REQUIRE(s.doc.event_state->motion.glide.y == 400.f);
    REQUIRE(middle->scroll().y < 350.f);
    // Shrink middle's scroll_max.y from 400 to 350 mid-fling before its next tick.
    g_three_level_mid_tall.set(false);
    s.act();
    s.advance(3000);
    EXPECT(!moving(s));
    EXPECT_EQ(middle->scroll().y, 350.f);
    EXPECTF(outer->scroll().y <= 10.f, "outer.y = %.2f", outer->scroll().y);
  }
  // Part B: Shortened-snap continuity is preserved when |glide speed| < |v_raw|: v = 2000 px/s
  // into snapped middle (stops {0, 400}, natural reach ~644 px, scroll_max 400 -> 350) hands off
  // at the slowed snap pace (~166 px/s, ~48 px scroll) rather than jumping to the unsnapped pace.
  {
    Screen s({.viewport = {400, 400}, .animate = true});
    route(s);
    s.mount(ThreeLevelSnappedMiddleInOuter);
    Element* outer = s.get_by_test_id("outer");
    Element* middle = s.get_by_test_id("middle");
    scroll_snap(&s.doc, middle, {.y = {kMidStops, IW_COUNT(kMidStops)}});
    middle->set_scroll({0, 395.f});
    s.act();
    V2 p = {150.f, 280.f};
    s.touch_down(1, p);
    s.clock += 8'000'000;
    V2 q = {p.x, p.y - 12.f};
    s.touch_move(1, q);
    s.clock += 8'000'000;
    q.y -= 25.f;
    s.touch_move(1, q);
    REQUIRE(outer->scroll().y > 0.f);
    s.clock += 110'000'000;
    q = {150.f, 280.f};
    s.touch_move(1, q);
    outer->set_scroll({0, 0.f});
    middle->set_scroll({0, 0.f});
    s.act();
    for (u32 i = 0; i < 5; i++) {
      s.clock += 8'000'000;
      q.y -= 16.f;
      s.touch_move(1, q);
    }
    middle->set_scroll({0, 0.f});
    s.touch_up(1, q);
    REQUIRE(s.doc.event_state && s.doc.event_state->motion.el == middle);
    REQUIRE(fabsf(s.doc.event_state->motion.velocity.y - 2000.f) < 1.f);
    REQUIRE(s.doc.event_state->motion.glide.y == 400.f);
    g_three_level_mid_tall.set(false);
    s.act();
    s.advance(3000);
    EXPECT(!moving(s));
    EXPECT_EQ(middle->scroll().y, 350.f);
    EXPECT(outer->scroll().y > 30.f && outer->scroll().y < 60.f);
  }
}

}  // namespace iw::ui::test_scroll_snap
