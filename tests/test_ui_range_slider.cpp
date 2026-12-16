#include "test.h"
#include "slider_diagnostic.h"
#include "ui/components/range_slider.h"
#include "ui/testing.h"

namespace iw::ui::test_range_slider {
using components::RangeSlider;
using components::RangeSliderProps;
using components::RangeSliderValue;
using testing::Role;
using testing::Screen;
using platform::Key;

static RangeSliderProps props;
static bool rtl;
static Node* App() {
  return div("w-64 p-4", RangeSlider(props))->attr("dir", rtl ? Str("rtl") : Str("ltr"));
}
static Str attr(Element* el, Str name = "aria-valuenow") {
  const Attr* a = find_attr(el, name);
  return a ? a->value : Str{};
}
static V2 center(Screen& s, Element* el) {
  Rect b = s.box(el);
  return {(b.x0 + b.x1) * .5f, (b.y0 + b.y1) * .5f};
}

TEST(ui_range_slider_track_selects_nearest_clamps_crossing_and_cancels) {
  Screen s;
  rtl = false;
  props = {.step = 5, .min_steps_between = 2, .default_value = {20, 80}};
  s.mount(App);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(lo && hi && lo->parent && lo->parent->parent);
  Rect rail = s.box(lo->parent->parent);
  V2 press{rail.x0 + .7f * rail.w(), center(s, hi).y};
  s.pointer_down(press);
  EXPECT(s.doc.focus == hi);
  EXPECT(attr(hi) == "70");
  EXPECT(attr(lo, "aria-valuemax") == "60");
  s.pointer_move({rail.x0 - 20, press.y});
  EXPECT(attr(hi) == "30");
  EXPECT(attr(lo) == "20");
  s.key(Key::Escape);
  s.pointer_up(press);
  EXPECT(attr(hi) == "80");
  V2 from = center(s, lo);
  s.drag_at(from, {rail.w(), 0});
  EXPECT(attr(lo) == "70");
  EXPECT(attr(hi) == "80");
  EXPECT(!s.rt.pending());
}

TEST(ui_range_slider_rtl_geometry_keyboard_and_pointer_selection) {
  Screen s;
  rtl = true;
  props = {.default_value = {10, 60}, .low_label = "Start", .high_label = "End"};
  s.mount(App);
  auto* lo = s.get_by_role(Role::Slider, "Start");
  auto* hi = s.get_by_role(Role::Slider, "End");
  REQUIRE(lo && hi);
  Rect b = s.box(lo->parent->parent);
  EXPECT_NEAR(center(s, lo).x, b.x1 - .1f * b.w(), 1);
  EXPECT_NEAR(center(s, hi).x, b.x1 - .6f * b.w(), 1);
  s.key(Key::Tab);
  EXPECT(s.doc.focus == lo);
  s.key(Key::Left);
  EXPECT(attr(lo) == "11");
  s.key(Key::Tab);
  EXPECT(s.doc.focus == hi);
  s.key(Key::Home);
  EXPECT(attr(hi) == "11");
  V2 pt{b.x0 + .2f * b.w(), center(s, hi).y};
  s.pointer_down(pt);
  s.pointer_up(pt);
  EXPECT(attr(hi) == "80");
  EXPECT(attr(lo) == "11");
}

TEST(ui_range_slider_controlled_drag_allocations_and_gap_misuse) {
  static int changes;
  static f32 low, high;
  rtl = false;
  changes = 0;
  props = {.value = RangeSliderValue{20, 80}, .on_value_change = [](RangeSliderValue v) { ++changes; low = v.low; high = v.high; }};
  {
    Screen s;
    s.mount(App);
    auto* lo = s.get_by_role(Role::Slider, "Minimum");
    REQUIRE(lo);
    V2 pt = center(s, lo);
    s.pointer_down(pt);
    s.pointer_move({pt.x + 4, pt.y});
    u64 baseline = heap_alloc_count();
    for (int i = 5; i <= 105; ++i) s.pointer_move({pt.x + i, pt.y});
    EXPECT_EQ(heap_alloc_count() - baseline, 0);
    s.pointer_up({pt.x + 105, pt.y});
    EXPECT(changes > 10 && low > 20 && low <= 80 && high == 80);
    EXPECT(attr(lo) == "20");
    EXPECT_EQ(s.rt.content_wake_at(), 0);
  }
  props.min_steps_between = 101;
  Screen s;
  s.mount(App);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  REQUIRE(lo);
  EXPECT(attr(lo, "aria-disabled") == "true");
}

TEST(ui_range_slider_reopens_coincident_handles_and_accepts_fractional_gap) {
  rtl = false;
  props = {.max = 1, .step = .1f, .default_value = {.4f, .4f}};
  {
    Screen s;
    s.mount(App);
    auto* lo = s.get_by_role(Role::Slider, "Minimum");
    auto* hi = s.get_by_role(Role::Slider, "Maximum");
    REQUIRE(lo && hi);
    f32 w = s.box(lo->parent->parent).w();
    s.drag_at(center(s, lo), {w * .2f, 0});
    EXPECT(s.doc.focus == hi);
    EXPECT(attr(lo) == "0.400000006");
    EXPECT(attr(hi) == "0.600000024");
  }
  props.min_steps_between = 10; // ten tenths fit the representable endpoints
  Screen s;
  s.mount(App);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(lo && hi);
  EXPECT(attr(lo, "aria-disabled").empty());
  EXPECT(attr(lo) == "0");
  EXPECT(attr(hi) == "1");
}

TEST(ui_range_slider_final_sample_reopens_without_pointer_move) {
  Screen s;
  rtl = false;
  props = {.default_value = {40, 40}};
  s.mount(App);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(lo && hi);
  V2 pt = center(s, lo);
  s.pointer_down(pt);
  pt.x += s.box(lo->parent->parent).w() * .2f;
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = pt});
  s.act();
  EXPECT(attr(lo) == "40");
  EXPECT(attr(hi) == "60");
  EXPECT(s.doc.focus == hi);
}

TEST(ui_range_slider_controlled_cancel_emits_restored_pair) {
  Screen s;
  rtl = false;
  int count = 0;
  f32 values[2][2]{};
  props = {.value = RangeSliderValue{20, 80}, .on_value_change = [&](RangeSliderValue v) {
    if (count < 2) { values[count][0] = v.low; values[count][1] = v.high; }
    ++count;
  }};
  s.mount(App);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  REQUIRE(lo);
  V2 pt = center(s, lo);
  pt.x += s.box(lo->parent->parent).w() * .2f;
  s.pointer_down(pt);
  s.key(Key::Escape);
  s.pointer_up(pt);
  EXPECT_EQ(count, 2);
  EXPECT_EQ(values[0][0], 40.f);
  EXPECT_EQ(values[1][0], 20.f);
  EXPECT_EQ(values[0][1], 80.f);
  EXPECT_EQ(values[1][1], 80.f);
}

TEST(ui_range_slider_rejects_indistinct_grid_without_moving_endpoints) {
  Screen s;
  rtl = false;
  props = {.min = 16777216, .max = 16777218, .step = 1, .min_steps_between = 1,
           .default_value = {16777216, 16777216}};
  s.mount(App);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(lo && hi);
  EXPECT(attr(lo) == "16777216");
  EXPECT(attr(hi) == "16777216");
  EXPECT(attr(hi, "aria-disabled") == "true");
  s.focus(lo);
  s.key(Key::End);
  EXPECT(attr(lo) == "16777216");
  EXPECT(attr(lo, "aria-valuemax") == "16777216");
  EXPECT(attr(hi, "aria-valuemin") == "16777216");
}

TEST(ui_range_slider_focus_can_unmount_on_track_press) {
  Screen s;
  rtl = false;
  props = {.value = RangeSliderValue{20, 80}};
  s.mount(App);
  bool removed = false;
  auto id = add_document_listener(&s.doc, EventType::FocusIn, [&](Event&) {
    if (!removed) { removed = true; s.ui.unmount(); }
  });
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(hi);
  V2 pt = center(s, hi);
  pt.x -= 20;
  s.pointer_down(pt);
  EXPECT(removed && !s.doc.root);
  remove_document_listener(&s.doc, id);
}

static StateHandle<int> callback_revision;
static Screen* callback_screen;
static int observed_capture;
static Node* CallbackApp() {
  callback_revision = use_state(1);
  return RangeSlider({.value = RangeSliderValue{20, 80}, .on_value_change = [revision = callback_revision.get()](RangeSliderValue) {
    callback_revision.set(2);
    callback_screen->act();
    observed_capture = revision;
  }});
}
TEST(ui_range_slider_callback_keeps_original_capture_during_rerender) {
  Screen s;
  callback_screen = &s;
  observed_capture = 0;
  s.mount(CallbackApp);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  REQUIRE(lo);
  s.focus(lo);
  s.key(Key::Right);
  EXPECT_EQ(observed_capture, 1);
  s.key(Key::Right);
  EXPECT_EQ(observed_capture, 2);
  callback_screen = nullptr;
}

static StateHandle<RangeSliderValue> committed_pair;
static Node* DecimalRange() {
  committed_pair = use_state(RangeSliderValue{.2f, .4f});
  return RangeSlider({.value = committed_pair.get(), .max = 1, .step = .1f, .min_steps_between = 1,
                          .on_value_change = [](RangeSliderValue v) { committed_pair.set(v); }});
}
TEST(ui_range_slider_decimal_proposal_round_trips_without_moving_other_thumb) {
  Screen s;
  s.mount(DecimalRange);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(lo && hi);
  s.focus(lo);
  s.key(Key::End);
  EXPECT_EQ(committed_pair.get().low, .3f);
  EXPECT_EQ(committed_pair.get().high, .4f);
  EXPECT(attr(lo) == "0.300000012");
  EXPECT(attr(hi) == "0.400000006");
  EXPECT(attr(lo, "aria-valuemax") == attr(lo));
  EXPECT(attr(hi, "aria-valuemin") == attr(hi));
}

TEST(ui_range_slider_fractional_full_span_or_unenforceable_scale) {
  rtl = false;
  props = {.min = .3f, .max = .4f, .step = .1f, .min_steps_between = 1};
  {
    Screen s;
    s.mount(App);
    auto* lo = s.get_by_role(Role::Slider, "Minimum");
    auto* hi = s.get_by_role(Role::Slider, "Maximum");
    REQUIRE(lo && hi);
    EXPECT(attr(lo, "aria-disabled").empty());
    EXPECT(attr(lo, "aria-valuemax") == attr(lo));
    EXPECT(attr(hi, "aria-valuemin") == attr(hi));
    EXPECT(attr(lo) == "0.300000012");
    EXPECT(attr(hi) == "0.400000006");
  }
  props = {.min = 0x1p53f, .max = 0x1p54f, .step = 1, .min_steps_between = 1};
  Screen s;
  s.mount(App);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  REQUIRE(lo);
  EXPECT(attr(lo, "aria-disabled") == "true");
}

static StateHandle<u32> parent_tick;
static Node* FocusRange() {
  parent_tick = use_state(0u);
  return div("w-64", el(Tag::Button, "", "Other"), RangeSlider(props));
}
TEST(ui_range_slider_redirected_focus_rejects_all_remaining_samples) {
  Screen s;
  int changes = 0;
  props = {.default_value = {20, 80}, .on_value_change = [&changes](RangeSliderValue) { ++changes; }};
  s.mount(FocusRange);
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  auto* other = s.get_by_role(Role::Button, "Other");
  REQUIRE(hi && other);
  auto id = add_document_listener(&s.doc, EventType::FocusIn, [&](Event& e) { if (e.target == hi) s.focus(other); });
  V2 pt = center(s, hi);
  pt.x -= 24;
  s.pointer_down(pt);
  EXPECT(s.doc.focus == other);
  s.pointer_move({pt.x - 10, pt.y});
  s.pointer_up(pt);
  EXPECT_EQ(changes, 0);
  EXPECT(attr(hi) == "80");
  remove_document_listener(&s.doc, id);
}
TEST(ui_range_slider_equal_props_skip_unrelated_parent_renders) {
  Screen s;
  props = {.default_value = {20, 80}};
  s.mount(FocusRange);
  parent_tick.set(1);
  s.act();
  EXPECT_EQ(s.rt.stats.render.rendered, 1);
  props.low_label = "Start";
  parent_tick.set(2);
  s.act();
  EXPECT(s.get_by_role(Role::Slider, "Start") != nullptr);
}

static Node* TranslatedFill() {
  return div("w-64 p-4 [&_.bg-primary]:translate-x-8", RangeSlider(props));
}
TEST(ui_range_slider_chooses_painted_thumb_or_nearest_painted_center) {
  rtl = false;
  for (int track = 0; track < 2; ++track) {
    Screen s;
    int calls = 0;
    f32 low = 0, high = 0;
    props = {.value = RangeSliderValue{40, 60}, .on_value_change = [&](RangeSliderValue v) { ++calls; low = v.low; high = v.high; }};
    s.mount(TranslatedFill);
    auto* lo = s.get_by_role(Role::Slider, "Minimum");
    auto* hi = s.get_by_role(Role::Slider, "Maximum");
    REQUIRE(lo && hi && lo->parent && lo->parent->parent);
    auto* fill = lo->parent;
    Rect rail = s.box(fill->parent);
    V2 pos = center(s, lo);
    EXPECT_NEAR(pos.x, rail.x0 + rail.w() * .4f + 32, 1);
    if (track) pos.x -= 9; // outside the low thumb, but nearer its painted center
    REQUIRE(pos.x > rail.x0 + .5f * rail.w());
    s.pointer_down(pos);
    EXPECT(s.doc.focus == lo);
    if (track) {
      EXPECT_EQ(calls, 1);
      EXPECT_EQ(low, (f32)__builtin_round(100. * (pos.x - rail.x0) / rail.w()));
      EXPECT_EQ(high, 60.f);
    } else EXPECT_EQ(calls, 0);
    s.pointer_up(pos);
  }
}

TEST(ui_range_slider_disabled_values_keep_bounds_and_painted_centers) {
  rtl = false;
  for (int overshoots = 0; overshoots < 2; ++overshoots) {
    Screen s;
    props = overshoots ? RangeSliderProps{.min = -1, .max = -1e-20f, .step = 1, .min_steps_between = 1}
                       : RangeSliderProps{.value = RangeSliderValue{12, 18}, .min = 10, .max = 20, .step = -1};
    s.mount(App);
    auto* lo = s.get_by_role(Role::Slider, "Minimum");
    auto* hi = s.get_by_role(Role::Slider, "Maximum");
    REQUIRE(lo && hi);
    Rect rail = s.box(lo->parent->parent);
    EXPECT(attr(lo, "aria-disabled") == "true" && attr(hi, "aria-disabled") == "true");
    if (overshoots) {
      EXPECT(attr(lo) == "-1");
      EXPECT(attr(hi) == "-9.99999968e-21");
      EXPECT(attr(hi, "aria-valuemax") == attr(hi));
    } else {
      EXPECT(attr(lo, "aria-valuemin") == "10" && attr(hi, "aria-valuemax") == "20");
      EXPECT(attr(lo) == "12" && attr(hi) == "18");
    }
    EXPECT_NEAR(center(s, lo).x, rail.x0 + (overshoots ? 0.f : .2f) * rail.w(), 1);
    EXPECT_NEAR(center(s, hi).x, rail.x1 - (overshoots ? 0.f : .2f) * rail.w(), 1);
  }
}

TEST(ui_range_slider_disables_grid_with_indistinct_interior_steps) {
  int calls = 0;
  props = {.value = RangeSliderValue{140000, 180000}, .max = 200000, .step = .01f,
           .on_value_change = [&](RangeSliderValue) { ++calls; }};
  rtl = false;
  Screen s;
  s.mount(App);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(lo && hi);
  EXPECT(attr(lo, "aria-disabled") == "true" && attr(hi, "aria-disabled") == "true");
  s.focus(lo);
  s.key(Key::Right);
  EXPECT_EQ(calls, 0);
  EXPECT(attr(lo) == "140000" && attr(hi) == "180000");
}

static Node* ResizableRange() {
  parent_tick = use_state(0u);
  return div(parent_tick.get() ? Str("w-[116px]") : Str("w-[216px]"), RangeSlider(props));
}
ISOLATED_TEST(ui_range_slider_resized_coincident_raw_release_uses_painted_grip) {
  for (int dx = 0; dx <= 5; dx += 5) {
    Screen s;
    int calls = 0;
    f32 low = 0, high = 0;
    props = {.default_value = {50, 50},
             .on_value_change = [&](RangeSliderValue v) { ++calls; low = v.low; high = v.high; }};
    s.mount(ResizableRange);
    auto* lo = s.get_by_role(Role::Slider, "Minimum");
    auto* hi = s.get_by_role(Role::Slider, "Maximum");
    REQUIRE(lo && hi);
    auto rail = [&]() { return s.box(hi->parent->parent); };
    REQUIRE(rail().w() == 200);
    V2 pos = center(s, hi);
    pos.x = rail().x0 + 106;
    s.pointer_down(pos);
    REQUIRE(s.doc.focus == hi);
    parent_tick.set(1);
    s.act();
    REQUIRE(rail().w() == 100);
    pos.x = rail().x0 + 56 + dx;
    s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = pos});
    s.act();
    EXPECT(s.doc.focus == hi);
    EXPECT_EQ(calls, dx ? 1 : 0);
    if (dx) {
      EXPECT_EQ(low, 50.f);
      EXPECT_EQ(high, 55.f);
    }
    EXPECT(attr(lo) == "50" && attr(hi) == (dx ? Str("55") : Str("50")));
  }
}

ISOLATED_TEST(ui_range_slider_controlled_split_keeps_grabbed_minimum_on_raw_release) {
  Screen s;
  int calls = 0;
  f32 low = 0, high = 0;
  props = {.value = RangeSliderValue{50, 50},
           .on_value_change = [&](RangeSliderValue v) { ++calls; low = v.low; high = v.high; }};
  s.mount(ResizableRange);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(lo && hi);
  auto rail = [&]() { return s.box(lo->parent->parent); };
  REQUIRE(rail().w() == 200);
  V2 pos = center(s, lo);
  pos.x = rail().x0 + 94;
  s.pointer_down(pos);
  REQUIRE(s.doc.focus == lo);
  props.value = RangeSliderValue{50, 80};
  parent_tick.set(1);
  s.act();
  REQUIRE(rail().w() == 100 && attr(lo) == "50" && attr(hi) == "80");
  REQUIRE(calls == 0);
  pos.x = rail().x0 + 49;
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = pos});
  s.act();
  EXPECT_EQ(calls, 1);
  EXPECT_EQ(low, 55.f);
  EXPECT_EQ(high, 80.f);
  EXPECT(s.doc.focus == lo);
  EXPECT(attr(lo) == "50" && attr(hi) == "80");
}

ISOLATED_TEST(ui_range_slider_resized_low_grip_keeps_both_values) {
  int calls = 0;
  f32 proposed = 0;
  props = {.value = RangeSliderValue{5000001, 8000000}, .max = 10000000,
           .on_value_change = [&](RangeSliderValue v) { ++calls; proposed = v.low; }};
  Screen s;
  s.mount(ResizableRange);
  auto* lo = s.get_by_role(Role::Slider, "Minimum");
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(lo && hi);
  auto grip = [&]() { V2 pos = center(s, lo); pos.x += 6; return pos; };
  REQUIRE(s.box(lo->parent->parent).w() == 200);
  s.pointer_down(grip());
  EXPECT(s.doc.focus == lo);
  parent_tick.set(1);
  s.act();
  REQUIRE(s.box(lo->parent->parent).w() == 100);
  s.pointer_up(grip());
  EXPECT_EQ(calls, 0);
  EXPECT_EQ(proposed, 0.f);
  EXPECT(s.doc.focus == lo);
  EXPECT(attr(lo) == "5000001" && attr(hi) == "8000000");
}

ISOLATED_TEST(ui_range_slider_controlled_resize_keeps_focus_and_cancel_origin) {
  for (int cancel = 0; cancel < 2; ++cancel) {
    Screen s;
    int calls = 0;
    f32 low = 0, high = 0;
    props = {.value = RangeSliderValue{50, 90},
             .on_value_change = [&](RangeSliderValue v) { ++calls; low = v.low; high = v.high; }};
    s.mount(ResizableRange);
    auto* lo = s.get_by_role(Role::Slider, "Minimum");
    auto* hi = s.get_by_role(Role::Slider, "Maximum");
    REQUIRE(lo && hi);
    auto grip = [&]() { V2 pos = center(s, lo); pos.x += 6; return pos; };
    s.pointer_down(grip());
    props.value = RangeSliderValue{75, 90};
    parent_tick.set(1);
    s.act();
    V2 pos = grip();
    if (cancel) {
      s.pointer_move({pos.x + 5, pos.y});
      EXPECT_EQ(calls, 1);
      EXPECT_EQ(low, 80.f);
      EXPECT_EQ(high, 90.f);
      s.key(Key::Escape);
    }
    s.pointer_up(pos);
    EXPECT_EQ(calls, cancel ? 2 : 0);
    if (cancel) {
      EXPECT_EQ(low, 50.f);
      EXPECT_EQ(high, 90.f);
    }
    EXPECT(s.doc.focus == lo);
    EXPECT(attr(lo) == "75" && attr(hi) == "90");
  }
}

ISOLATED_TEST(ui_range_slider_grid_diagnostic_once_and_price_keys) {
  Screen s;
  props = {.min = 16777216, .max = 16777220, .step = 1.75f};
  check_slider_diagnostic([&]() {
    s.mount(FocusRange);
    props.low_label = "Price";
    parent_tick.set(1);
    s.act();
  }, "RangeSlider: step 1.75 is not representable between 16777216 and 16777220 (float spacing 2)");
  auto* lo = s.get_by_role(Role::Slider, "Price");
  auto* hi = s.get_by_role(Role::Slider, "Maximum");
  REQUIRE(lo && hi);
  EXPECT(attr(lo, "aria-disabled") == "true" && attr(hi, "aria-disabled") == "true");
  props = {.step = .25f, .low_label = "Price"};
  parent_tick.set(2);
  s.act();
  s.focus(lo);
  s.key(Key::Home);
  s.key(Key::Right);
  EXPECT(attr(lo) == "0.25");
  s.key(Key::Right);
  EXPECT(attr(lo) == "0.5" && attr(hi) == "100");
  EXPECT(s.doc.focus == lo);
}

}  // namespace iw::ui::test_range_slider
