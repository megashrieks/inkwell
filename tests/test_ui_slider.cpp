#include "test.h"
#include "ui/components/slider.h"
#include "ui/testing.h"

namespace iw::ui::test_slider {
using components::Slider;
using components::SliderProps;
using testing::Role;
using testing::Screen;

static SliderProps props;
static Node* App() { return div("w-64 p-4", Slider(props)); }
static Str value(Element* el) { return find_attr(el, "aria-valuenow")->value; }

TEST(ui_slider_track_press_drag_past_end_and_escape) {
  Screen s;
  props = {.min = -5, .max = 15, .step = 2.5f, .default_value = -2.5f, .label = "Mix"};
  s.mount(App);
  Element* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el && el->first && el->first->first && el->first->first->first);
  Rect rail = s.box(el->first);
  V2 press{rail.x0 + rail.w() * 0.53f, (rail.y0 + rail.y1) / 2};
  s.pointer_down(press);
  EXPECT(value(el) == "5");
  Rect thumb = s.box(el->first->first->first);
  EXPECT_NEAR((thumb.x0 + thumb.x1) / 2, rail.x0 + rail.w() / 2, 1);
  s.pointer_move({rail.x1 + 100, press.y});
  EXPECT(value(el) == "15");
  s.key(platform::Key::Escape);
  EXPECT(value(el) == "-2.5");
  s.pointer_up(press);
  EXPECT(value(el) == "-2.5");
  EXPECT(!s.rt.pending());
}

TEST(ui_slider_keyboard_controlled_and_disabled) {
  using platform::Key;
  static f32 requested;
  requested = -1;
  props = {.step = 0.5f, .value = 10, .label = "Mix", .on_value_change = [](f32 v) { requested = v; }};
  {
    Screen s;
    s.mount(App);
    Element* el = s.get_by_role(Role::Slider, "Mix");
    REQUIRE(el);
    s.key(Key::Tab);
    s.key(Key::Right);
    EXPECT_EQ(requested, 10.5f);
    s.key(Key::PageDown);
    EXPECT_EQ(requested, 5.f);
    s.key(Key::End);
    EXPECT_EQ(requested, 100.f);
    s.key(Key::Home);
    EXPECT_EQ(requested, 0.f);
    EXPECT(value(el) == "10");
  }

  props.disabled = true;
  Screen s;
  s.mount(App);
  Element* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  s.click(el);
  s.key(Key::Tab);
  s.key(Key::End);
  EXPECT_EQ(requested, 0.f);
  EXPECT(value(el) == "10");
}

TEST(ui_slider_thumb_grab_offset_and_distinct_drag_requests) {
  static int changes;
  static f32 proposed;
  changes = 0;
  props = {.value = 50, .label = "Mix", .on_value_change = [](f32 v) { ++changes; proposed = v; }};
  Screen s;
  s.mount(App);
  Element* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el && el->first);
  Rect rail = s.box(el->first);
  V2 press{rail.x0 + rail.w() * .5f + 6, (rail.y0 + rail.y1) / 2};
  s.pointer_down(press);
  EXPECT_EQ(changes, 0);
  press.x += rail.w() * .25f;
  s.pointer_move(press);
  s.pointer_up(press);
  EXPECT_EQ(changes, 1);
  EXPECT_EQ(proposed, 75.f);
  EXPECT(value(el) == "50");
}

TEST(ui_slider_keyboard_from_off_grid_upper_endpoint) {
  Screen s;
  props = {.max = 9, .step = 4, .label = "Mix"};
  s.mount(App);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  s.focus(el);
  s.key(platform::Key::End);
  EXPECT(value(el) == "9");
  s.key(platform::Key::Left);
  EXPECT(value(el) == "8");
}

TEST(ui_slider_invalid_step_disables_adjustments) {
  Screen s;
  props = {.step = 0, .label = "Mix"};
  s.mount(App);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  EXPECT(find_attr(el, "aria-disabled")->value == "true");
  s.click(el);
  EXPECT(value(el) == "0");
}

static StateHandle<int> tick;
static Node* Mutable() {
  tick = use_state(0);
  return div(tick.get() == 1 ? Str("w-32") : Str("w-64"), Slider(props))->attr("dir", tick.get() == 2 ? Str("rtl") : Str("ltr"));
}
static V2 at(Screen& s, Element* el, f32 t) {
  Rect b = s.box(el->first);
  return {b.x0 + t * b.w(), (b.y0 + b.y1) * .5f};
}

TEST(ui_slider_pending_controlled_proposals_and_current_cancel_bounds) {
  Screen s;
  f32 pending = 0;
  props = {.value = 20, .label = "Mix", .on_value_change = [&pending](f32 v) { pending = v; }};
  s.mount(Mutable);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  s.pointer_down(at(s, el, .7f));
  EXPECT_EQ(pending, 70.f);
  s.pointer_move(at(s, el, .2f));
  EXPECT_EQ(pending, 20.f);
  s.pointer_move(at(s, el, .7f));
  s.key(platform::Key::Escape);
  EXPECT_EQ(pending, 20.f);
  s.pointer_up(at(s, el, .7f));
  s.pointer_down(at(s, el, .7f));
  props.min = 40;
  tick.set(1);
  s.act();
  s.key(platform::Key::Escape);
  EXPECT_EQ(pending, 40.f);
}

TEST(ui_slider_press_can_synchronously_unmount) {
  Screen s;
  bool removed = false;
  props = {.value = 20, .label = "Mix", .on_value_change = [&](f32) {
    if (!removed) { removed = true; s.ui.unmount(); }
  }};
  s.mount(App);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  s.pointer_down(at(s, el, .7f));
  EXPECT(removed && !s.doc.root);
}

TEST(ui_slider_current_geometry_capture_transfer_and_button_free_hover) {
  Screen s;
  props = {.default_value = 10, .label = "Mix"};
  s.mount(Mutable);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  s.pointer_down(at(s, el, .6f));
  tick.set(1);
  s.act();
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = at(s, el, 1)});
  s.act();
  EXPECT(value(el) == "100");
  s.pointer_down(at(s, el, .4f));
  set_pointer_capture(&s.doc, el->parent);
  s.pointer_up({400, 200});
  s.pointer_move(at(s, el, .2f));
  EXPECT(value(el) == "100");
}

TEST(ui_slider_precision_direction_vertical_and_equal_bounds) {
  using platform::Key;
  Screen s;
  props = {.max = .3f, .step = .1f, .label = "Mix"};
  s.mount(Mutable);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  s.focus(el);
  s.key(Key::End);
  s.key(Key::Left);
  EXPECT(value(el) == "0.200000003");
  props = {.min = 1000000, .max = 1000002, .label = "Mix"};
  tick.set(2);
  s.act();
  s.key(Key::Left);
  EXPECT(value(el) == "1000001");
  s.pointer_down(at(s, el, .01f));
  s.pointer_up(at(s, el, .01f));
  EXPECT(value(el) == "1000002");
  props.orientation = components::Orientation::Vertical;
  tick.set(3);
  s.act();
  Rect b = s.box(el->first);
  EXPECT(b.h() > b.w());
  EXPECT(find_attr(el, "aria-orientation")->value == "vertical");
  V2 bottom{(b.x0 + b.x1) * .5f, b.y1};
  s.pointer_down(bottom);
  s.pointer_move({bottom.x, b.y0});
  EXPECT(value(el) == "1000002");
  s.pointer_up(bottom);
  EXPECT(value(el) == "1000000");
  props.min = props.max = 5;
  tick.set(4);
  s.act();
  EXPECT(find_attr(el, "aria-disabled")->value == "true");
  EXPECT(find_attr(el, "aria-valuemin")->value == "5");
  EXPECT(find_attr(el, "aria-valuemax")->value == "5");
  EXPECT(value(el) == "5");
}

TEST(ui_slider_unrelated_parent_update_skips_equal_props) {
  Screen s;
  props = {.label = "Mix"};
  s.mount(Mutable);
  tick.set(5);
  s.act();
  EXPECT_EQ(s.rt.stats.render.rendered, 1);
  props.label = "Gain";
  tick.set(6);
  s.act();
  EXPECT(s.get_by_role(Role::Slider, "Gain") != nullptr);
}

TEST(ui_slider_invalid_step_preserves_fractional_fill_and_value) {
  Screen s;
  props = {.max = 1, .step = 0, .value = .25f, .label = "Mix"};
  s.mount(App);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el && el->first && el->first->first);
  EXPECT(value(el) == "0.25");
  EXPECT(find_attr(el, "aria-disabled")->value == "true");
  EXPECT_NEAR(s.box(el->first->first).w(), s.box(el->first).w() * .25f, 1);
}

TEST(ui_slider_active_pointer_owns_value_until_escape) {
  Screen s;
  props = {.default_value = 20, .label = "Mix"};
  s.mount(App);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  s.pointer_down(at(s, el, .2f));
  s.key(platform::Key::Right);
  EXPECT(value(el) == "20");
  s.key(platform::Key::Escape);
  s.pointer_up(at(s, el, .2f));
  s.key(platform::Key::Right);
  EXPECT(value(el) == "21");
}

static Node* Rotated() {
  return div("p-24", div("h-40 w-8 rotate-90", Slider(props)));
}

TEST(ui_slider_rotated_vertical_maps_rail_ends_and_offcenter_grab) {
  Screen s;
  props = {.default_value = 50, .label = "Mix", .orientation = components::Orientation::Vertical};
  s.mount(Rotated);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el && el->first);
  Rect b = s.box(el->first);
  REQUIRE(b.w() > 5 * b.h());
  f32 y = (b.y0 + b.y1) * .5f;
  V2 grip{b.x0 + .5f * b.w() + 5, y};
  s.pointer_down(grip);
  s.pointer_move({grip.x + .25f * b.w(), y});
  EXPECT(value(el) == "75");
  s.pointer_up({grip.x + .25f * b.w(), y});
  s.pointer_down({b.x0, y});
  EXPECT(value(el) == "0");
  s.pointer_up({b.x1, y});
  EXPECT(value(el) == "100");
}

TEST(ui_slider_scales_grip_and_ignores_samples_after_ancestor_collapses) {
  int calls = 0;
  f32 proposed = 0;
  props = {.value = 50, .label = "Mix", .on_value_change = [&](f32 v) { ++calls; proposed = v; }};
  Screen s({.viewport = {600, 200}});
  s.mount(+[]() {
    tick = use_state(0);
    return div(tick.get() ? Str("origin-top-left scale-x-0") : Str("origin-top-left scale-200"),
                  div(tick.get() ? Str("w-[216px] rotate-45") : Str("w-[216px]"), Slider(props)));
  });
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el && el->first);
  Rect rail = s.box(el->first);
  REQUIRE(rail.w() == 400 && el->first->rect.w() == 200);
  V2 grip{rail.x0 + 206, (rail.y0 + rail.y1) * .5f};
  s.pointer_down(grip);
  s.pointer_move({grip.x + 100, grip.y});
  EXPECT_EQ(calls, 1);
  EXPECT_EQ(proposed, 75.f);
  tick.set(1);
  s.act();
  V2 local{12, 34};
  EXPECT(!element_local_point(el->first, &s.doc, grip, &local));
  EXPECT_EQ(local, (V2{12, 34}));
  s.pointer_move({grip.x + 120, grip.y});
  s.pointer_up({grip.x + 150, grip.y});
  EXPECT_EQ(calls, 1);
  EXPECT(value(el) == "50");
}

TEST(ui_slider_grid_precision_and_bounds) {
  struct Case { f32 lo, hi, step; bool valid; };
  constexpr Case cases[] = {
    {16777216, 16777220, 1, false}, {0, 16777220, 1, false}, {-1, -1e-20f, 1, false},
    {-1e20f, 1, 1, false}, {16777216, 16777220, 2, true}, {.3f, 4, .1f, true},
    {0, 1, 4, true}, {-1e20f, 1, 1e20f, true},
    {0, 200000, .01f, false}, {-200000, 0, .01f, false}, {0, 200000, .015625f, true},
    {.5f, 10000000, 1, false}, {.25f, 10000000, 1, true}
  };
  for (auto c : cases) {
    Screen s;
    props = {.min = c.lo, .max = c.hi, .step = c.step, .value = c.hi, .label = "Mix"};
    s.mount(App);
    auto* el = s.get_by_role(Role::Slider, "Mix");
    REQUIRE(el && el->first && el->first->first);
    EXPECT_EQ(find_attr(el, "aria-disabled") == nullptr, c.valid);
    EXPECT_NEAR(s.box(el->first->first).w(), s.box(el->first).w(), 1);
  }
}

TEST(ui_slider_stationary_painted_thumb_and_exact_track_endpoints) {
  int calls = 0;
  f32 proposed = 0;
  props = {.max = 10000000, .value = 5000001, .label = "Mix",
           .on_value_change = [&](f32 v) { ++calls; proposed = v; }};
  {
    Screen s;
    s.mount(App);
    auto* el = s.get_by_role(Role::Slider, "Mix");
    REQUIRE(el && el->first && el->first->first && el->first->first->first);
    Rect b = s.box(el->first->first->first);
    V2 pos{(b.x0 + b.x1) * .5f, (b.y0 + b.y1) * .5f};
    s.pointer_down(pos);
    s.pointer_up(pos);
    EXPECT_EQ(calls, 0);
    EXPECT(value(el) == "5000001");
    s.pointer_down(pos);
    pos.x += s.box(el->first).w() * .25f;
    s.pointer_up(pos);
    EXPECT_EQ(proposed, 7500001.f);
  }
  Screen s;
  props.min = -1e20f;
  props.max = 1;
  props.step = 1e20f;
  props.value = props.min;
  s.mount(App);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  s.pointer_down(at(s, el, 1));
  EXPECT_EQ(proposed, 1.f);
  s.pointer_up(at(s, el, -.25f));
  EXPECT_EQ(proposed, props.min);
}

static Node* Resizable() {
  tick = use_state(0);
  return div(tick.get() == 1 ? Str("w-[116px]") : Str("w-[216px]"), Slider(props));
}

TEST(ui_slider_offcenter_grip_survives_rail_resize) {
  int calls = 0;
  f32 proposed = 0;
  props = {.max = 10000000, .value = 5000001, .label = "Mix", .on_value_change = [&](f32 v) { ++calls; proposed = v; }};
  Screen s;
  s.mount(Resizable);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el && el->first && el->first->first && el->first->first->first);
  auto* thumb = el->first->first->first;
  auto grip = [&]() {
    Rect b = s.box(thumb);
    return V2{(b.x0 + b.x1) * .5f + 6, (b.y0 + b.y1) * .5f};
  };
  REQUIRE(s.box(el->first).w() == 200);
  s.pointer_down(grip());
  tick.set(1);
  s.act();
  REQUIRE(s.box(el->first).w() == 100);
  s.pointer_up(grip());
  EXPECT_EQ(calls, 0);
  EXPECT_EQ(proposed, 0.f);
  EXPECT(value(el) == "5000001");
}

TEST(ui_slider_resize_reanchors_an_accepted_move_without_replaying_it) {
  int calls = 0;
  f32 proposed = 0;
  props = {.max = 10000000, .default_value = 5000001, .label = "Mix",
           .on_value_change = [&](f32 v) { ++calls; proposed = v; }};
  Screen s;
  s.mount(Resizable);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el && el->first && el->first->first && el->first->first->first);
  auto grip = [&]() {
    Rect b = s.box(el->first->first->first);
    return V2{(b.x0 + b.x1) * .5f + 6, (b.y0 + b.y1) * .5f};
  };
  V2 pos = grip();
  s.pointer_down(pos);
  s.pointer_move({pos.x + 50, pos.y});
  EXPECT_EQ(proposed, 7500001.f);
  tick.set(1);
  s.act();
  pos = grip();
  s.pointer_move(pos);
  EXPECT_EQ(calls, 1);
  s.pointer_up({pos.x - 25, pos.y});
  EXPECT_EQ(calls, 2);
  EXPECT_EQ(proposed, 5000001.f);
}

TEST(ui_slider_parent_rebase_does_not_echo_or_replace_escape_origin) {
  for (int cancel = 0; cancel < 2; ++cancel) {
    int calls = 0;
    f32 proposed = 0;
    props = {.value = 50, .label = "Mix", .on_value_change = [&](f32 v) { ++calls; proposed = v; }};
    Screen s;
    s.mount(Resizable);
    auto* el = s.get_by_role(Role::Slider, "Mix");
    REQUIRE(el && el->first && el->first->first && el->first->first->first);
    auto grip = [&]() {
      Rect b = s.box(el->first->first->first);
      return V2{(b.x0 + b.x1) * .5f + 6, (b.y0 + b.y1) * .5f};
    };
    s.pointer_down(grip());
    props.value = 75;
    tick.set(1);
    s.act();
    V2 pos = grip();
    if (cancel) {
      s.pointer_move(pos);
      EXPECT_EQ(calls, 0);
      pos.x += 5;
      s.pointer_move(pos);
      EXPECT_EQ(calls, 1);
      EXPECT_EQ(proposed, 80.f);
      s.key(platform::Key::Escape);
      EXPECT_EQ(proposed, 50.f);
    }
    s.pointer_up(pos);
    EXPECT_EQ(calls, cancel ? 2 : 0);
    EXPECT(value(el) == "75");
  }
}

TEST(ui_slider_parent_rebase_distinguishes_pending_from_accepted_proposal) {
  for (int accepted = 0; accepted < 2; ++accepted) {
    int calls = 0;
    f32 proposed = 0;
    props = {.value = 50, .label = "Mix", .on_value_change = [&](f32 v) { ++calls; proposed = v; }};
    Screen s;
    s.mount(Resizable);
    auto* el = s.get_by_role(Role::Slider, "Mix");
    REQUIRE(el);
    s.pointer_down(at(s, el, .5f));
    s.pointer_move(at(s, el, .6f));
    EXPECT_EQ(proposed, 60.f);
    if (accepted) {
      props.value = 60;
      tick.set(2);
      s.act();
      EXPECT(value(el) == "60");
    }
    props.value = 75;
    tick.set(1);
    s.act();
    s.pointer_up(at(s, el, .75f));
    EXPECT_EQ(calls, accepted ? 1 : 2);
    EXPECT_EQ(proposed, accepted ? 60.f : 75.f);
    EXPECT(value(el) == "75");
  }
}

TEST(ui_slider_fixed_rail_parent_update_does_not_make_release_a_move) {
  for (int cancel = 0; cancel < 2; ++cancel) {
    int calls = 0;
    f32 proposed = 0;
    props = {.value = 50, .label = "Mix", .on_value_change = [&](f32 v) { ++calls; proposed = v; }};
    Screen s;
    s.mount(Resizable);
    auto* el = s.get_by_role(Role::Slider, "Mix");
    REQUIRE(el && el->first);
    V2 pos = at(s, el, .5f);
    s.pointer_down(pos);
    props.value = 75;
    tick.set(2);
    s.act();
    REQUIRE(s.box(el->first).w() == 200);
    EXPECT(value(el) == "75");
    if (cancel) s.key(platform::Key::Escape);
    s.pointer_up(pos);
    EXPECT_EQ(calls, cancel ? 1 : 0);
    if (cancel) EXPECT_EQ(proposed, 50.f);
    EXPECT(value(el) == "75");
  }
}

TEST(ui_slider_fixed_rail_parent_update_after_accepted_track_press) {
  int calls = 0;
  f32 proposed = 0;
  props = {.value = 50, .label = "Mix", .on_value_change = [&](f32 v) { ++calls; proposed = v; }};
  Screen s;
  s.mount(Resizable);
  auto* el = s.get_by_role(Role::Slider, "Mix");
  REQUIRE(el);
  V2 pos = at(s, el, .6f);
  s.pointer_down(pos);
  EXPECT_EQ(proposed, 60.f);
  props.value = 60;
  tick.set(2);
  s.act();
  props.value = 75;
  tick.set(0);
  s.act();
  s.pointer_up(pos);
  EXPECT_EQ(calls, 1);
  EXPECT(value(el) == "75");
  // A new press at the previous sample is still a new pointer request.
  s.pointer_down(pos);
  s.pointer_up(pos);
  EXPECT_EQ(calls, 2);
  EXPECT_EQ(proposed, 60.f);
}

TEST(ui_slider_precision_diagnostic_once_and_price_keys) {
  // Capture this process's diagnostic only; keep it separate from the test runner's reports.
  int fd[2];
#if IW_OS_WINDOWS
  REQUIRE(_pipe(fd, 4096, _O_BINARY) == 0);
  int err = _fileno(stderr), saved = _dup(err);
  REQUIRE(saved >= 0 && _dup2(fd[1], err) == 0);
  _close(fd[1]);
#else
  REQUIRE(pipe(fd) == 0);
  int err = fileno(stderr), saved = dup(err);
  REQUIRE(saved >= 0 && dup2(fd[1], err) >= 0);
  close(fd[1]);
#endif
  Screen s;
  props = {.min = 16777216, .max = 16777220, .step = 1.75f, .label = "Mix"};
  s.mount(Mutable);
  props.label = "Price"; // force this same disabled instance to render again
  tick.set(1);
  s.act();
  fflush(stderr);
  char buf[1024]{};
#if IW_OS_WINDOWS
  int restored = _dup2(saved, err);
  _close(saved);
  int bytes = _read(fd[0], buf, sizeof(buf) - 1);
  _close(fd[0]);
#else
  int restored = dup2(saved, err);
  close(saved);
  auto bytes = read(fd[0], buf, sizeof(buf) - 1);
  close(fd[0]);
#endif
  REQUIRE(restored >= 0 && bytes >= 0);
  if (bytes && buf[bytes - 1] == '\n') --bytes;
  if (bytes && buf[bytes - 1] == '\r') --bytes;
  Str message(buf, (usize)bytes);
#if IW_DEBUG
  EXPECT_EQ(message, Str("Slider: step 1.75 is not representable between 16777216 and 16777220 (float spacing 2)"));
#else
  EXPECT(message.empty());
#endif
  auto* el = s.get_by_role(Role::Slider, "Price");
  REQUIRE(el && find_attr(el, "aria-disabled"));
  props = {.step = .25f, .label = "Price"};
  tick.set(3);
  s.act();
  s.focus(el);
  s.key(platform::Key::Home);
  EXPECT(value(el) == "0");
  s.key(platform::Key::Right);
  EXPECT(value(el) == "0.25");
  s.key(platform::Key::Right);
  EXPECT(value(el) == "0.5");
}

}  // namespace iw::ui::test_slider
