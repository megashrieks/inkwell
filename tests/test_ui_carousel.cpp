#include "../apps/gallery/carousel_demo.h"
#include "test.h"
#include "ui/testing.h"

namespace iw::ui::test_carousel {
using testing::Role;
using testing::Screen;

TEST(ui_carousel_flick_snap_cancel_and_bounds) {
  Screen s({.viewport = {600, 400}, .animate = true});
  s.mount(gallery::CarouselExample);
  Element* root = s.get_by_test_id("sky-studies");
  Element* viewport = root->first;
  Element* track = viewport->first;
  Rect box = s.box(viewport);
  EXPECT_NEAR(box.w(), 256, 0.1);
  s.drag(viewport, {-50, 0}, 6, 600);
  s.advance(650);
  EXPECT_NEAR(s.box(track).x0, box.x0, 0.1);
  s.drag(viewport, {-50, 0}, 3, 30);
  EXPECT(s.query_by_text("Slide 2 of 3"));
  s.advance(650);
  EXPECT_NEAR(s.box(track).x0, box.x0 - box.w(), 0.1);
  V2 c = {box.x0 + 100, box.y0 + 30};
  s.pointer_down(c);
  s.pointer_move({c.x - 160, c.y});
  EXPECT_NEAR(s.box(track).x0, box.x0 - box.w() - 160, 0.5);
  s.key(platform::Key::Right);
  EXPECT(s.query_by_text("Slide 2 of 3"));
  s.key(platform::Key::Escape);
  s.pointer_up({c.x - 160, c.y});
  s.advance(650);
  EXPECT_NEAR(s.box(track).x0, box.x0 - box.w(), 0.1);
  s.pointer_down(c);
  s.pointer_move({c.x - 160, c.y});
  s.pointer_up({c.x - 160, c.y});
  EXPECT(s.query_by_text("Slide 3 of 3"));
  s.focus(root);
  s.key(platform::Key::Right);
  EXPECT(s.query_by_text("Slide 3 of 3"));
  s.click(s.get_by_role(Role::Button, "Previous slide"));
  EXPECT(s.query_by_text("Slide 2 of 3"));
}

static StateHandle<u32> count;
static u32 builds, clicks;
static Node* Mutable() {
  count = use_state(5u);
  return components::Carousel({.count = count.get()}, [&](u32 i) {
    ++builds;
    return el(Tag::Button, "h-12 w-full text-center", fmt("Action %u", i))->on_click([] { ++clicks; });
  })->test_id("mutable");
}

TEST(ui_carousel_inactive_slides_cannot_focus_or_activate) {
  clicks = 0;
  Screen s;
  s.mount(Mutable);
  Element* root = s.get_by_test_id("mutable"), *item = root->first->first->first;
  s.focus(root);
  s.tab();
  EXPECT(s.doc.focus == item->first);
  s.focus(item->next->first);
  EXPECT(s.doc.focus == item->first);
  EXPECT(is_inert(&s.doc, item->next->first));
  EXPECT(!ui::click(&s.doc, item->next->first));
  EXPECT_EQ(clicks, 0);
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Next slide"));
  s.drag(item->first, {-600, 0}, 4, 800);
  EXPECT(s.query_by_text("Slide 2 of 5"));
  EXPECT(s.doc.focus == root);
}

TEST(ui_carousel_moves_only_paint_and_snaps_across_slides) {
  Screen s({.viewport = {200, 300}});
  s.mount(Mutable);
  auto* track = s.get_by_test_id("mutable")->first->first;
  u32 built = builds;
  s.pointer_down({100, 15});
  s.pointer_move({90, 15});
  u64 allocated = heap_alloc_count();
  for (int i = 1; i <= 60; ++i) s.pointer_move({90.f - i, 15});
  EXPECT_EQ(builds, built);
  EXPECT_EQ(heap_alloc_count() - allocated, 0);
  EXPECT_NEAR(s.box(track).x0, -70, 0.5);
  s.pointer_move({-300, 15});
  s.advance(150);
  s.pointer_up({-300, 15});
  EXPECT(s.query_by_text("Slide 3 of 5"));
}

TEST(ui_carousel_resize_and_shrink_during_capture) {
  Screen s({.viewport = {200, 300}});
  s.mount(Mutable);
  auto* root = s.get_by_test_id("mutable"), *track = root->first->first;
  s.pointer_down({150, 15});
  s.pointer_move({130, 15});
  s.resize({400, 300});
  s.pointer_move({30, 15});
  EXPECT_NEAR(s.box(track).x0, -120, 0.5);
  s.pointer_up({30, 15});
  EXPECT(s.query_by_text("Slide 1 of 5"));
  s.focus(root);
  for (int i = 0; i < 3; ++i) s.key(platform::Key::Right);
  EXPECT(s.query_by_text("Slide 4 of 5"));
  s.pointer_down({150, 15});
  s.pointer_move({50, 15});
  count.set(1);
  s.act();
  EXPECT_NEAR(s.box(track).x0, 0, 0.5);
  count.set(4);
  s.act();
  s.pointer_up({50, 15});
  EXPECT(s.query_by_text("Slide 1 of 4"));
}

TEST(ui_carousel_inherited_rtl_and_nested_ownership) {
  Screen s({.viewport = {240, 300}});
  s.mount(+[]() {
    return div("", components::Carousel({.count = 2}, [&](u32 i) -> Node* {
      if (i) return div("h-20");
      return components::Carousel({.count = 3}, [&](u32) { return div("h-20"); })->test_id("inner");
    })->test_id("outer"))->attr("dir", "rtl");
  });
  auto* inner = s.get_by_test_id("inner"), *outer = s.get_by_test_id("outer");
  auto* t = inner->first->first;
  s.focus(inner);
  s.key(platform::Key::Left);
  EXPECT(s.query_by_text("Slide 2 of 3"));
  EXPECT_NEAR(s.box(t->first->next).x0, s.box(inner).x0, 0.5);
  s.pointer_down({90, 20});
  s.pointer_move({230, 20});
  s.pointer_up({230, 20});
  EXPECT(s.query_by_text("Slide 3 of 3"));
  EXPECT(s.query_by_text("Slide 1 of 2"));
  s.focus(outer);
  s.key(platform::Key::Left);
  EXPECT(s.query_by_text("Slide 2 of 2"));
}

TEST(ui_carousel_rotated_nested_viewport_yields_to_outer_axis) {
  Screen s({.viewport = {100, 220}});
  s.mount(+[]() {
    return components::Carousel({.count = 2}, [&](u32 i) -> Node* {
      if (i) return div("h-20");
      return div("size-[100px] rotate-90", components::Carousel({.count = 3},
          [&](u32) { return div("h-20"); })->test_id("inner"));
    });
  });
  s.pointer_down({75, 75});
  s.pointer_move({75, 15});
  s.advance(150);
  s.pointer_up({75, 15});
  REQUIRE(s.query_by_text("Slide 2 of 3"));
  REQUIRE(s.query_by_text("Slide 1 of 2"));
  s.pointer_down({75, 75});
  s.pointer_move({15, 75});  // across inner X, along outer X
  s.advance(150);
  s.pointer_up({15, 75});
  EXPECT(s.query_by_text("Slide 2 of 2"));
  Element* inner_second = s.get_by_test_id("inner")->first->first->first->next;
  EXPECT(!find_attr(inner_second, "inert"));
}

static StateHandle<bool> shown;
TEST(ui_carousel_conditional_sibling_and_stable_slide_keys) {
  Screen s;
  s.mount(+[]() {
    shown = use_state(true);
    auto content = [&](u32 i) { return div("h-12")->key(i); };
    auto* a = shown.get() ? components::Carousel({.count = 4}, content)->key("a") : nullptr;
    auto* b = components::Carousel({.count = shown.get() ? 4u : 3u}, [&](u32 i) {
      return el(Tag::Input, "")->key((i + (shown.get() ? 0u : 1u)) % 4);
    })->key("b")->test_id("b");
    return div("", a, b);
  });
  auto* b = s.get_by_test_id("b"), *t = b->first->first, *second = t->first->next->first;
  s.type(t->first->first, "first");
  s.focus(b);
  s.key(platform::Key::Right);
  s.type(second, "second");
  s.focus(b);
  s.key(platform::Key::Right);
  shown.set(false);
  s.act();
  EXPECT(s.query_by_text("Slide 3 of 3"));
  EXPECT(t->first->first == second);
  EXPECT_EQ(t->first->first->text, "second");
}

TEST(ui_carousel_quarter_turn_drag_owns_vertical_motion) {
  Screen s({.viewport = {240, 240}, .pixels = true});
  s.mount(+[]() {
    return div("p-24", div("w-[100px] origin-top-left rotate-90", components::Carousel({.count = 2},
        [&](u32 i) { return div(i ? Str("h-12 bg-[#0000ff]") : Str("h-12 bg-[#ff0000]")); })));
  });
  REQUIRE_EQ(s.pixel(72, 142), rgb(0xff0000));
  s.pointer_down({72, 176});
  s.pointer_move({72, 116});
  EXPECT_EQ(s.pixel(72, 132), rgb(0xff0000));
  EXPECT_EQ(s.pixel(72, 142), rgb(0x0000ff));
  s.advance(150);
  s.pointer_up({72, 116});
  EXPECT(s.query_by_text("Slide 2 of 2"));
}

TEST(ui_carousel_scaled_drag_paints_window_distance) {
  Screen s({.viewport = {300, 240}, .pixels = true});
  s.mount(+[]() {
    return div("w-[100px] origin-top-left scale-200", components::Carousel({.count = 2}, [&](u32 i) {
      return div(i ? Str("h-12 bg-[#0000ff]") : Str("h-12 bg-[#ff0000]"));
    }));
  });
  EXPECT_EQ(s.pixel(198, 20), rgb(0xff0000));
  s.pointer_down({100, 20});
  s.pointer_move({60, 20});
  EXPECT_EQ(s.pixel(158, 20), rgb(0xff0000));
  EXPECT_EQ(s.pixel(162, 20), rgb(0x0000ff));
  s.pointer_up({60, 20});
}

TEST(ui_carousel_mirrored_drag_paints_and_selects_in_local_direction) {
  Screen s({.viewport = {200, 300}, .pixels = true});
  s.mount(+[]() {
    return div("scale-x-[-1]", components::Carousel({.count = 2}, [&](u32 i) {
      return div(i ? Str("h-12 bg-[#0000ff]") : Str("h-12 bg-[#ff0000]"));
    }));
  });
  REQUIRE_EQ(s.pixel(20, 20), rgb(0xff0000));
  s.pointer_down({40, 20});
  s.pointer_move({160, 20});
  EXPECT_EQ(s.pixel(118, 20), rgb(0x0000ff));
  EXPECT_EQ(s.pixel(122, 20), rgb(0xff0000));
  s.advance(150);
  s.pointer_up({160, 20});
  EXPECT(s.query_by_text("Slide 2 of 2"));
  s.pointer_down({160, 20});
  s.pointer_move({130, 20});
  s.advance(150);
  s.pointer_up({130, 20});
  EXPECT(s.query_by_text("Slide 2 of 2"));  // start this drag at slide 2's signed origin
}

TEST(ui_carousel_fling_projects_full_window_velocity) {
  Screen s({.viewport = {200, 300}});
  s.mount(+[]() {
    auto* slides = components::Carousel({.count = 2}, [&](u32) { return div("h-12"); });
    return div("", div("origin-top-left skew-x-45", slides),
                  div("size-8 scale-x-0")->test_id("flat"));
  });
  EXPECT(!element_space(s.get_by_test_id("flat"), &s.doc).ok);
  s.pointer_down({100, 12});
  s.advance(10);
  s.pointer_move({94, 12});  // claim in local X before moving diagonally in local space
  s.advance(20);
  s.pointer_move({94, 42});
  s.pointer_up({94, 42});
  // Local dx = -6 - 30. The full velocity projects to -1200 px/s; window X alone is -200 px/s.
  EXPECT(s.query_by_text("Slide 2 of 2"));
}

TEST(ui_carousel_release_after_resize_keeps_displayed_position) {
  Screen s({.viewport = {200, 300}, .animate = true});
  s.mount(Mutable);
  auto* track = s.get_by_test_id("mutable")->first->first;
  s.pointer_down({150, 15});
  s.pointer_move({30, 15});
  s.resize({400, 300});
  s.advance(150);
  f32 displayed = s.box(track).x0;
  EXPECT_NEAR(displayed, -120, 0.5);
  s.pointer_up({30, 15});
  EXPECT_NEAR(s.box(track).x0, displayed, 0.5);
  s.advance(650);
  EXPECT_NEAR(s.box(track).x0, 0, 0.5);
}

TEST(ui_carousel_key_swap_restores_only_deactivated_focus) {
  Screen s;
  s.mount(+[]() {
    shown = use_state(false);
    auto* region = components::Carousel({.count = 2}, [&](u32 i) {
      return el(Tag::Button, "h-12")->key(shown.get() ? 1 - i : i);
    })->test_id("keyed");
    return div("", region, el(Tag::Button, "")->test_id("outside"));
  });
  auto* region = s.get_by_test_id("keyed"), *outside = s.get_by_test_id("outside");
  auto* a = region->first->first->first->first;
  s.focus(a);
  REQUIRE(s.doc.focus == a);
  shown.set(true);
  s.act();
  EXPECT(is_inert(&s.doc, a));
  EXPECT(s.doc.focus == region);
  s.focus(outside);
  shown.set(false);
  s.act();
  EXPECT(s.doc.focus == outside);
}

TEST(ui_carousel_release_builds_only_for_changed_selection) {
  Screen s({.viewport = {200, 300}, .animate = true});
  s.mount(Mutable);
  u32 built = builds;
  const int distances[] = {40, 120};
  for (int dx : distances) {
    s.pointer_down({150, 15});
    s.pointer_move({150.f - dx, 15});
    s.advance(150);
    s.pointer_up({150.f - dx, 15});
    s.advance(650);
    EXPECT(s.query_by_text(dx == 40 ? Str("Slide 1 of 5") : Str("Slide 2 of 5")));
    EXPECT_EQ(builds - built, dx == 40 ? 0u : 5u);
    built = builds;
  }
}

TEST(ui_carousel_empty_has_no_navigation) {
  Screen s;
  s.mount(+[]() {
    return components::Carousel({.count = 0}, [&](u32) { return txt("", "Unexpected slide"); });
  });
  EXPECT(s.query_by_text("No slides"));
  EXPECT(!s.query_by_text("Unexpected slide"));
  EXPECT(find_attr(s.get_by_role(Role::Button, "Next slide"), "disabled"));
  EXPECT(find_attr(s.get_by_role(Role::Button, "Previous slide"), "disabled"));
}

TEST(ui_carousel_non_finite_drag_coords_stay_finite_and_safe) {
  auto clean = [](const Element* el, Str name) {
    const Attr* a = find_attr(el, name);
    Str v = a ? a->value : Str();
    return find(v, "nan") < 0 && find(v, "NaN") < 0 && find(v, "inf") < 0 && find(v, "Inf") < 0;
  };
  Screen s({.viewport = {200, 300}, .animate = true});
  s.mount(Mutable);
  Element* track = s.get_by_test_id("mutable")->first->first;
  const f32 bad[] = {__builtin_nanf(""), __builtin_inff(), -__builtin_inff()};
  for (f32 x : bad) {
    s.pointer_down({100, 15});
    s.pointer_move({90, 15});
    s.pointer_move({x, 15});
    EXPECT(__builtin_isfinite(track->offset().x));
    s.pointer_up({x, 15});
    EXPECT(__builtin_isfinite(track->offset().x));
    EXPECT(clean(track, "--slide-x"));
    EXPECT(clean(track, "--slide-rtl"));
    EXPECT(clean(track, "--slide-ms"));
    EXPECT(s.query_by_text("Slide 1 of 5"));
    s.advance(650);
  }
}

TEST(ui_carousel_restore_focus_guards_detached_track) {
  Screen s({.viewport = {200, 300}});
  s.mount(Mutable);
  Element* root = s.get_by_test_id("mutable");
  Element* viewport = root->first;
  Element* track = viewport->first;
  s.click(s.get_by_role(Role::Button, "Next slide"));
  s.click(s.get_by_role(Role::Button, "Next slide"));
  Element* slide2_btn = track->first->next->next->first;
  s.focus(slide2_btn);
  REQUIRE(s.doc.focus == slide2_btn);
  count.set(1);
  s.rt.ui.render();
  remove_child(track);
  s.rt.ui.flush_layout_effects();
  append_child(viewport, track);
  EXPECT(s.query_by_text("Slide 1 of 1"));
}
}  // namespace iw::ui::test_carousel
