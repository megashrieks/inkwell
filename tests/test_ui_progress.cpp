// Progress (ui/components/progress.h) on the real pipeline: the reference attributes, the indicator's
// offset, its transition to a new value, and that a settled bar asks for nothing.
#include "test.h"
#include "ui/components/progress.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::test_progress {

using namespace components;
using testing::Role;
using testing::Screen;
using testing::ScreenOptions;

static ProgressProps g_props;
static StateHandle<u32> g_tick;

Node* App() {
  g_tick = use_state(0u);
  return div("w-[400px] p-4", Progress(g_props)->test_id("p"));
}

static Str attr(Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str();
}

static void start(Screen& s, ProgressProps p) {
  g_props = p;
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
  s.mount(App);
}

static void set(Screen& s, ProgressProps p) {
  g_props = p;
  g_tick.set(g_tick.get() + 1);
  s.act();
}

static Element* indicator(Screen& s) { return s.get_by_test_id("p")->first; }

TEST(ui_progress_attributes) {
  Screen s;
  start(s, {.value = 13});
  Element* p = s.get_by_role(Role::ProgressBar);
  EXPECT(p == s.get_by_test_id("p"));
  EXPECT(attr(p, "aria-valuenow") == "13");
  EXPECT(attr(p, "aria-valuemin") == "0");
  EXPECT(attr(p, "aria-valuemax") == "100");
  EXPECT(attr(p, "aria-valuetext") == "13%");
  EXPECT(attr(p, "data-state") == "loading");
  EXPECT(attr(indicator(s), "data-value") == "13");
  EXPECT(attr(indicator(s), "data-slot") == "progress-indicator");
  set(s, {.value = 100});
  EXPECT(attr(p, "data-state") == "complete");
  set(s, {.indeterminate = true});
  EXPECT(attr(p, "data-state") == "indeterminate");
  EXPECT(!find_attr(p, "aria-valuenow"));
  EXPECT(!find_attr(indicator(s), "data-value"));
  set(s, {.value = 30, .max = 60});
  EXPECT(attr(p, "aria-valuetext") == "50%");
  EXPECT(attr(p, "aria-valuemax") == "60");
}

TEST(ui_progress_indicator_offset) {
  Screen s;
  start(s, {.value = 25});
  Rect track = s.box(s.get_by_test_id("p")), bar = s.box(indicator(s));
  EXPECT_NEAR(track.w(), 368, 0.5);  // 400 - p-4 on both sides
  EXPECT_NEAR(track.h(), 8, 0.5);    // h-2
  EXPECT_NEAR(bar.w(), track.w(), 0.5);
  EXPECT_NEAR(bar.x1, track.x0 + track.w() * 0.25f, 0.5);  // slid left by the missing 75 %
}

// Another max: the bar paints the fraction it announces (30 of 60 is half, not 30 %).
TEST(ui_progress_indicator_offset_reads_the_fraction_of_max) {
  Screen s;
  start(s, {.value = 30, .max = 60});
  Rect track = s.box(s.get_by_test_id("p")), bar = s.box(indicator(s));
  EXPECT(attr(s.get_by_test_id("p"), "aria-valuetext") == "50%");
  EXPECT_NEAR(bar.x1, track.x0 + track.w() * 0.5f, 0.5);
}

TEST(ui_progress_transitions_and_settles) {
  Screen s(ScreenOptions{.animate = true});
  start(s, {.value = 13});
  s.advance(500);
  Rect track = s.box(s.get_by_test_id("p"));
  f32 at13 = track.x0 + track.w() * 0.13f, at66 = track.x0 + track.w() * 0.66f;
  EXPECT_NEAR(s.box(indicator(s)).x1, at13, 0.5);
  EXPECT(!s.rt.animating());
  u64 a0 = heap_alloc_count();
  set(s, {.value = 13});
  const u64 same = heap_alloc_count() - a0;
  printf("  progress allocations: the same value %llu\n", (unsigned long long)same);
  // The first update may warm up pool slabs and grow the pool chunk table once (for example when
  // literal classes skip interning during mount, leaving the table at capacity 8). Repeats allocate nothing.
  EXPECT(same <= 5u);
  a0 = heap_alloc_count();
  set(s, {.value = 13});
  EXPECT(heap_alloc_count() == a0);
  a0 = heap_alloc_count();
  set(s, {.value = 66});
  const u64 changed = heap_alloc_count() - a0;
  printf("  progress allocations: a new value %llu\n", (unsigned long long)changed);
  EXPECT(changed <= 13);
  s.advance(75);  // Midway through the 150 ms translation.
  f32 mid = s.box(indicator(s)).x1;
  EXPECT(mid > at13 + 20);
  EXPECT(mid < at66 - 20);
  EXPECT(s.rt.animating());
  s.advance(200);
  EXPECT_NEAR(s.box(indicator(s)).x1, at66, 0.5);
  EXPECT(!s.rt.animating());
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.rt.content_wake_at(), 0);
}

static void expect_unknown_rail(Screen& s, Element* p, Color rail) {
  EXPECT(attr(p, "data-state") == "indeterminate");
  EXPECT(!find_attr(p, "aria-valuenow") && !find_attr(p, "aria-valuetext"));
  EXPECT(!s.rt.animating());
  Rect track = s.box(p);
  i32 y = (i32)((track.y0 + track.y1) / 2);
  bool ink = false, gap = false, unfilled = true;
  for (i32 x = (i32)track.x0 + 4; x < (i32)track.x1 - 4; ++x) {
    unfilled &= s.pixel(x, y) == rail;
    Color edge = s.pixel(x, (i32)track.y0);
    ink |= edge != rail;
    gap |= edge == rail;
  }
  EXPECT(unfilled);
  EXPECT(ink && gap);  // An unknown amount has a broken edge, not the solid rail of 0%.
}

TEST(ui_progress_168_private_theme_and_unknown_value) {
  Color light_track{};
  for (int dark = 0; dark < 2; ++dark) {
    Screen s({.viewport = {400, 40}, .pixels = true, .animate = true});
    s.rt.theme.set_mode(ThemeMode::System);
    s.rt.set_system_theme({.dark = dark != 0, .reduced_motion = true});
    start(s, {.value = 0});
    set(s, {.value = 30, .max = 60});
    Element* p = s.get_by_role(Role::ProgressBar);
    REQUIRE(p && p->first);
    Rect track = s.box(p);
    EXPECT_NEAR(s.box(p->first).x1, track.x0 + track.w() * 0.5f, 0.5);
    EXPECT(!s.rt.animating());
    EXPECT(attr(p, "aria-valuenow") == "30" && attr(p, "aria-valuetext") == "50%");
    Color fill = s.pixel(100, 20), rail = s.pixel(300, 20);
    EXPECT(fill != rail);
    if (dark) {
      EXPECT(rail != light_track);
    } else {
      light_track = rail;
    }

    set(s, {.indeterminate = true});
    expect_unknown_rail(s, p, rail);
  }
}

TEST(ui_progress_168_normal_motion_unknown_on_first_frame) {
  Screen s({.viewport = {400, 40}, .pixels = true, .animate = true});
  start(s, {.value = 30, .max = 60});
  s.advance(200);
  Element* p = s.get_by_role(Role::ProgressBar);
  REQUIRE(p);
  Color rail = s.pixel(300, 20);
  EXPECT(s.pixel(100, 20) != rail);
  u64 before = s.clock;
  set(s, {.indeterminate = true});
  EXPECT_EQ(s.clock, before);
  expect_unknown_rail(s, p, rail);
}

TEST(ui_progress_168_zero_rail_caller_background) {
  for (int dark = 0; dark < 2; ++dark) {
    Screen s({.viewport = {160, 40}, .pixels = true});
    s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
    s.mount(+[]() {
      return div("flex flex-col gap-2",
                    Progress({.value = 0, .classes = "bg-red-500"}),
                    div("w-full h-2 bg-red-500")->test_id("red-swatch"));
    });
    Element* rail = s.get_by_role(Role::ProgressBar);
    Element* swatch = s.get_by_test_id("red-swatch");
    REQUIRE(rail && swatch);
    EXPECT(attr(rail, "aria-valuenow") == "0");
    Rect r = s.box(rail), ref = s.box(swatch);
    Color actual = s.pixel((i32)r.x0 + 8, (i32)r.y0 + 4);
    Color red = s.pixel((i32)ref.x0 + 8, (i32)ref.y0 + 4);
    printf("  %s zero rail #%02x%02x%02x, swatch #%02x%02x%02x\n",
           dark ? "dark" : "light", actual.r, actual.g, actual.b, red.r, red.g, red.b);
    EXPECT(actual == red);
  }
}

// Non-finite value or max (NaN, +Inf, -Inf) never emit nan/inf in CSS variables or ARIA attributes.
TEST(ui_progress_non_finite_bounds_emit_valid_attributes) {
  auto clean = [](Str s) { return find(s, "nan") < 0 && find(s, "NaN") < 0 && find(s, "inf") < 0 && find(s, "Inf") < 0; };
  Screen s;
  start(s, {.value = __builtin_inff(), .max = __builtin_inff()});
  Element* p = s.get_by_role(Role::ProgressBar);
  REQUIRE(p);
  EXPECT_EQ(attr(p, "data-state"), Str("indeterminate"));
  EXPECT_EQ(attr(p, "aria-valuemax"), Str("100"));
  EXPECT_EQ(attr(p, "data-max"), Str("100"));
  EXPECT(!find_attr(p, "aria-valuenow"));
  EXPECT(!find_attr(p, "aria-valuetext"));
  EXPECT_EQ(attr(indicator(s), "--progress-x"), Str("-100%"));

  set(s, {.value = 50, .max = __builtin_inff()});
  EXPECT_EQ(attr(p, "data-state"), Str("loading"));
  EXPECT_EQ(attr(p, "aria-valuemax"), Str("100"));
  EXPECT_EQ(attr(p, "aria-valuenow"), Str("50"));
  EXPECT_EQ(attr(p, "aria-valuetext"), Str("50%"));
  EXPECT_EQ(attr(indicator(s), "--progress-x"), Str("-50%"));

  const ProgressProps cases[] = {
      {.value = __builtin_nanf(""), .max = 100},
      {.value = 50, .max = __builtin_nanf("")},
      {.value = -__builtin_inff(), .max = 100},
      {.value = 50, .max = -__builtin_inff()},
      {.value = __builtin_nanf(""), .max = __builtin_nanf("")},
      {.value = -__builtin_inff(), .max = __builtin_inff()},
  };
  for (u32 i = 0; i < IW_COUNT(cases); i++) {
    set(s, cases[i]);
    EXPECTF(clean(attr(p, "aria-valuemax")), "case %u aria-valuemax", i);
    EXPECTF(clean(attr(p, "aria-valuenow")), "case %u aria-valuenow", i);
    EXPECTF(clean(attr(p, "aria-valuetext")), "case %u aria-valuetext", i);
    EXPECTF(clean(attr(p, "data-max")), "case %u data-max", i);
    EXPECTF(clean(attr(p, "data-value")), "case %u data-value", i);
    EXPECTF(clean(attr(indicator(s), "--progress-x")), "case %u --progress-x", i);
  }
}

}  // namespace iw::ui::test_progress
