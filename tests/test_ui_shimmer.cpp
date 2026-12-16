// Shimmer (ui/components/shimmer.h) and the background-clip: text it is made of, on the real
// pipeline with the CPU rasterizer: the glyphs take the background, the box shows none, the band
// crosses the text, and a frame of it allocates nothing and stops off screen.
#include "../apps/gallery/shimmer_demo.h"
#include "test.h"
#include "ui/components/shimmer.h"
#include "ui/footprint.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::test_shimmer {

using namespace components;
using testing::Screen;
using testing::ScreenOptions;

static ShimmerProps g_props;

Node* App() {
  return div("bg-background p-4 font-bold text-4xl", Shimmer(g_props)->test_id("s"));
}

// A text far below the viewport's bottom edge.
Node* Below() {
  return div("bg-background", div("h-[2000px]"), Shimmer({.text = "mmmm"})->test_id("s"));
}

// A plain text child of a clipping element (no Shimmer): the parent's background fills it.
Node* Child() {
  return div("bg-white p-4 text-4xl font-bold", div("inline-block bg-clip-text text-transparent bg-red-500 p-2", "mmmm")->test_id("c"));
}

static void start(Screen& s, Node* (*app)(), ShimmerProps p = {}) {
  g_props = p;
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
  s.mount(app);
}

static i32 lum(Color c) { return ((i32)c.r * 299 + (i32)c.g * 587 + (i32)c.b * 114) / 1000; }

// The darkest pixel of columns [x0, x1) of the element's content rows.
static i32 darkest(Screen& s, Rect r, f32 x0, f32 x1) {
  i32 m = 255;
  for (i32 y = (i32)r.y0; y < (i32)r.y1; y++)
    for (i32 x = (i32)x0; x < (i32)x1; x++) m = lum(s.pixel(x, y)) < m ? lum(s.pixel(x, y)) : m;
  return m;
}

TEST(ui_background_repeat_x_20px_mask) {
  Screen s({.viewport = {52, 52}, .scale = 1, .pixels = true});
  s.mount(+[]() {
    return div("size-[52px] bg-white bg-[linear-gradient(90deg,red_50%,blue_50%)] bg-[length:20px_20px] bg-repeat-x");
  });
  u32 mismatches = 0;
  for (i32 y = 0; y < 52; y++)
    for (i32 x = 0; x < 52; x++) {
      Color expected = y >= 20 ? rgb(0xffffff) : x % 20 < 10 ? rgb(0xff0000) : rgb(0x0000ff);
      mismatches += s.pixel(x, y) != expected;
    }
  EXPECT_EQ(mismatches, 0u);
}

TEST(ui_shimmer_classes) {
  Screen s;
  start(s, App, {.text = "Thinking"});
  Element* el = s.get_by_test_id("s");
  REQUIRE(el && el->tag == Tag::Text);
  const Style* st = el->style;
  EXPECT(st->bg_clip_text);
  EXPECT_EQ(st->text.color.a, 0);
  REQUIRE(st->gradient);
  EXPECT_EQ(st->gradient->count, 3);
  EXPECT(st->gradient->size_x.pct == 250 && st->gradient->size_x.px == 0);
  EXPECT(st->animation.name == AnimationName::Shimmer);
  EXPECT_NEAR(st->animation.duration_ms, 2000, 0.01);
  Screen t;
  start(t, App, {.text = "Thinking", .duration_s = 0.5f});
  EXPECT_NEAR(t.get_by_test_id("s")->style->animation.duration_ms, 500, 0.01);
}

TEST(ui_shimmer_sanitizes_non_finite_and_non_positive_props) {
  const ShimmerProps invalid[] = {
      {.text = "Thinking", .duration_s = __builtin_nanf(""), .spread = __builtin_nanf("")},
      {.text = "Thinking", .duration_s = __builtin_inff(), .spread = __builtin_inff()},
      {.text = "Thinking", .duration_s = -__builtin_inff(), .spread = -__builtin_inff()},
      {.text = "Thinking", .duration_s = 0.f, .spread = -2.f},
      {.text = "Thinking", .duration_s = -1.f, .spread = 1e38f},
      {.text = "Thinking", .duration_s = 1e36f, .spread = 2.f},
      {.text = "Thinking", .duration_s = 1e38f, .spread = 2.f},
  };
  for (const ShimmerProps& props : invalid) {
    Screen s;
    start(s, App, props);
    Element* el = s.get_by_test_id("s");
    REQUIRE(el);
    auto* spread = find_attr(el, "--spread");
    REQUIRE(spread);
    EXPECT_EQ(spread->value, "16px");
    EXPECT(!find_attr(el, "--shimmer-duration"));
    EXPECT_NEAR(el->style->animation.duration_ms, 2000, 0.01);
  }
  const f32 zeros[] = {0.f, -0.f};
  for (f32 z : zeros) {
    Screen s;
    start(s, App, {.text = "Thinking", .duration_s = 0.5f, .spread = z});
    Element* el = s.get_by_test_id("s");
    REQUIRE(el);
    EXPECT_EQ(find_attr(el, "--spread")->value, "0px");
    EXPECT_EQ(find_attr(el, "--shimmer-duration")->value, "0.5s");
    EXPECT_NEAR(el->style->animation.duration_ms, 500, 0.01);
  }
}

TEST(ui_shimmer_band_crosses_the_text) {
  Screen s({.viewport = {500, 120}, .pixels = true, .animate = true});
  start(s, App, {.text = "mmmmmmmmmm"});
  Rect r = s.box(s.get_by_test_id("s"));
  f32 mid = (r.x0 + r.x1) / 2;
  s.advance(1000.0 / 60);  // the band starts left of the text: all of it muted
  i32 left0 = darkest(s, r, r.x0, r.x0 + 30), mid0 = darkest(s, r, mid - 3, mid + 3);
  EXPECT(mid0 < 160);  // glyph ink there, in the muted foreground
  EXPECT(left0 < 160);
  i32 paper = lum(s.pixel((i32)r.x0 - 2, (i32)r.y0));  // the container's bg-background
  EXPECT(abs(lum(s.pixel((i32)mid, (i32)r.y0)) - paper) <= 1);  // the box itself shows no background
  s.advance(1000 - 1000.0 / 60);  // half way: background-position 50%, the band over the middle
  i32 left1 = darkest(s, r, r.x0, r.x0 + 30), mid1 = darkest(s, r, mid - 3, mid + 3);
  printf("  shimmer darkest glyph luminance: middle %d -> %d, left %d -> %d\n", mid0, mid1, left0, left1);
  EXPECT(mid1 - mid0 > (paper - mid0) * 2 / 3);  // the band lifts the middle most of the way to the paper
  EXPECT(left1 < 160);
  u64 a0 = heap_alloc_count(), f0 = s.rt.stats.frame;
  s.advance(500);
  u64 frames = s.rt.stats.frame - f0, allocs = heap_alloc_count() - a0;
  printf("  shimmer allocations per frame: %llu over %llu frames\n", (unsigned long long)allocs, (unsigned long long)frames);
  EXPECT(frames >= 20);
  EXPECT_EQ(allocs, 0);
  EXPECT_EQ(s.rt.stats.layout.runs, 0);  // a frame repaints the text, no layout
}

TEST(ui_shimmer_sleeps_off_screen) {
  Screen s({.viewport = {400, 300}, .animate = true});
  start(s, Below);
  s.advance(100);
  EXPECT_EQ(s.rt.stats.anim.animations, 1);
  EXPECT_EQ(s.rt.stats.anim.offscreen, 1);
  EXPECT_EQ(s.rt.anim_wake_at(), 0);
  u64 frame = s.rt.stats.frame;
  s.advance(1000);
  EXPECT_EQ(s.rt.stats.frame, frame);
}

// Identical Shimmers started together (a list of loading rows) share one animated style, though
// each element's gradient is its own copy.
Node* Rows() {
  return div("bg-background p-4 flex flex-col gap-2",
                repeat(6, [&](u32 i) { return Shimmer({.text = "Loading rows"})->key(i); }));
}

TEST(ui_shimmer_identical_shimmers_share_a_body) {
  Screen s({.viewport = {400, 300}, .animate = true});
  start(s, Rows);
  s.advance(100);
  EXPECT_EQ(s.rt.stats.anim.elements, 6);
  EXPECT_EQ(s.rt.stats.anim.bodies, 1);
}

TEST(ui_bg_clip_text_child_text) {
  Screen s({.viewport = {400, 120}, .pixels = true});
  start(s, Child);
  Element* c = s.get_by_test_id("c");
  Rect r = s.box(c);
  Color ink;
  REQUIRE(theme_palette("red-500", &ink));
  i32 red = 0, other = 0;
  for (i32 y = (i32)r.y0; y < (i32)r.y1; y++)
    for (i32 x = (i32)r.x0; x < (i32)r.x1; x++) {
      Color p = s.pixel(x, y);
      if (p == ink) red++;
      else if (p.r < ink.r || p.g < ink.g || p.b < ink.b) other++;  // darker than red over white
    }
  EXPECT(red > 100);   // the glyphs, in the parent's background
  EXPECT_EQ(other, 0);  // no dark ink: the transparent text color draws nothing
  EXPECT_EQ(s.pixel((i32)r.x0 + 1, (i32)r.y0 + 1), rgb(0xffffff));  // bg-white through the padding
}

TEST(ui_background_repeat_and_layers) {
  Screen s({.viewport = {64, 32}, .pixels = true});
  s.mount(+[]() {
    return div("h-8 w-16 bg-white bg-size-[16px_16px] bg-[linear-gradient(90deg,red_50%,transparent_50%),linear-gradient(blue,blue)]");
  });
  EXPECT(s.pixel(3, 5) == rgb(0xff0000));
  EXPECT(s.pixel(12, 5) == rgb(0x0000ff));
  EXPECT(s.pixel(19, 21) == rgb(0xff0000));
}

TEST(ui_background_position_transition) {
  Screen s({.viewport = {100, 100}, .pixels = true, .animate = true});
  s.mount(+[]() {
    return div("size-[100px] bg-white bg-no-repeat bg-size-[50%_50%] bg-[linear-gradient(red,red)] "
                  "hover:bg-position-[100%_100%] transition-[background-position] duration-1000 ease-linear")->test_id("tile");
  });
  EXPECT(s.pixel(65, 65) == rgb(0xffffff));
  s.hover(s.get_by_test_id("tile"));
  s.advance(500);
  EXPECT(s.pixel(30, 30) == rgb(0xff0000));
  EXPECT(s.pixel(65, 65) == rgb(0xff0000));
  u64 a = heap_alloc_count();
  s.advance(250);
  EXPECT_EQ(heap_alloc_count() - a, 0);
  EXPECT_EQ(s.rt.stats.layout.runs, 0);
  s.advance(250);
  EXPECT(s.pixel(30, 30) == rgb(0xffffff));
}

static void check_clipped_label(bool half) {
  struct Label { Str classes; bool half; };
  auto label = +[](const Label& p) {
    return div("size-full bg-white", div(p.classes, div("", txt(p.half ? Str("opacity-50") : Str(), "Nested ink"))));
  };
  Screen red({.viewport = {180, 56}, .pixels = true}), layered({.viewport = {180, 56}, .pixels = true});
  red.mount(label, Label{"bg-clip-text text-transparent text-3xl bg-[linear-gradient(red,red)]", half});
  layered.mount(label, Label{"bg-blue-500 bg-clip-text text-transparent text-3xl "
                             "bg-[linear-gradient(red,red),linear-gradient(blue,blue)]", half});
  u32 diff = 0, edges = 0;
  u8 darkest_green = 255;
  for (i32 y = 0; y < 56; y++)
    for (i32 x = 0; x < 180; x++) {
      Color ref = red.pixel(x, y);
      darkest_green = min(darkest_green, ref.g);
      edges += ref.r == 255 && ref.g > (half ? 128 : 0) && ref.g < 255 && ref.g == ref.b;
      diff += ref != layered.pixel(x, y);
    }
  EXPECT(edges > 0);
  if (half) EXPECT(darkest_green >= 126 && darkest_green <= 129);
  EXPECT_EQ(diff, 0u);
}

TEST(ui_background_clip_composites_before_glyph_coverage) { check_clipped_label(false); }

TEST(ui_background_clip_nested_opacity_after_composite) { check_clipped_label(true); }

TEST(ui_background_position_transition_adds_image) {
  Screen s({.viewport = {100, 40}, .pixels = true, .animate = true});
  s.mount(+[]() {
    return div("w-[100px] h-[40px] bg-white bg-no-repeat bg-size-[50px_40px] hover:bg-[linear-gradient(red,red)] "
                  "hover:bg-position-[100%_0%] transition-[background-position] duration-1000 ease-linear")->test_id("tile");
  });
  EXPECT(s.pixel(30, 20) == rgb(0xffffff));
  s.hover(s.get_by_test_id("tile"));
  s.advance(500);
  EXPECT(s.pixel(24, 20) == rgb(0xffffff));
  EXPECT(s.pixel(25, 20) == rgb(0xff0000));
  EXPECT(s.pixel(74, 20) == rgb(0xff0000));
  EXPECT(s.pixel(75, 20) == rgb(0xffffff));
  s.advance(500);
  EXPECT(s.pixel(49, 20) == rgb(0xffffff));
  EXPECT(s.pixel(50, 20) == rgb(0xff0000));
}

TEST(ui_background_repeat_modes) {
  const struct {
    Str classes;
    i32 x, y;
    bool red;
  } cases[] = {
      {"bg-repeat-x", 19, 3, true}, {"bg-repeat-x", 3, 19, false},
      {"bg-repeat-y", 3, 19, true}, {"bg-repeat-y", 19, 3, false},
      {"bg-repeat-space", 17, 3, false}, {"bg-repeat-space", 22, 3, true},
      {"bg-repeat-round", 18, 3, false}, {"bg-repeat-round", 22, 3, true},
      {"[background-repeat:space]", 17, 3, false}, {"[background-repeat:round]", 22, 3, true},
  };
  for (auto c : cases) {
    Screen s({.viewport = {38, 38}, .pixels = true});
    s.mount(+[](const Str& cls) {
      return div(components::detail::merge("size-[38px] bg-white bg-size-[16px_16px] bg-[linear-gradient(90deg,red_50%,blue_50%)]", cls));
    }, c.classes);
    EXPECTF((s.pixel(c.x, c.y) == rgb(0xff0000)) == c.red, "%.*s (%d,%d)", (int)c.classes.len(), c.classes.ptr, c.x, c.y);
  }
}

TEST(ui_background_clip_nested_scroll) {
  Screen s({.viewport = {120, 80}, .pixels = true});
  s.mount(+[]() {
    return div("size-full bg-white", div("h-10 overflow-y-auto bg-clip-text text-transparent text-2xl font-bold "
                  "bg-[linear-gradient(red_50%,blue_50%)]",
                  div("h-5 shrink-0"), div("h-20 shrink-0", txt("", "MMMM")))->test_id("clip"));
  });
  auto ink = [&](i32 start, i32 end, Color color) {
    u32 n = 0;
    for (i32 y = start; y < end; y++)
      for (i32 x = 0; x < 90; x++) n += s.pixel(x, y) == color;
    return n;
  };
  EXPECT(ink(20, 40, rgb(0x0000ff)) > 8);
  REQUIRE(scroll_to(s.get_by_test_id("clip"), {0, 20}));
  s.act();
  EXPECT(ink(0, 20, rgb(0xff0000)) > 8);
  EXPECT_EQ(ink(40, 80, rgb(0x0000ff)), 0u);
}

TEST(ui_background_nonuser_distinct_style_storage_control) {
  Footprint shared{}, distinct{};
  const bool modes[] = {false, true};
  for (bool vary_width : modes) {
    Screen s;
    s.mount(+[](const bool& vary) {
      return div("flex", div("w-4"), vary ? div("w-5") : div("w-4"));
    }, vary_width);
    footprint(&s.rt, vary_width ? &distinct : &shared);
  }
  REQUIRE_EQ(distinct.elements, shared.elements);
  REQUIRE_EQ(distinct.styles_count_used, shared.styles_count_used + 1);
  EXPECT_EQ(distinct.styles_used - shared.styles_used, 712u);  // r22 x64 Style before background layers
}

TEST(ui_background_single_image_quad_snapshot) {
  Screen s({.viewport = {32, 24}, .pixels = true});
  s.mount(+[]() { return div("w-8 h-6 bg-[linear-gradient(red,blue)]"); });
  const gpu::DrawList& dl = s.rt.dl;
  REQUIRE(dl.gradients.len == 1 && dl.quads.len > 0);
  const gpu::Quad& actual = dl.quads.last();
  // Original rect({0,0,32,24}, {}) + fill_gradient(0); the clip id belongs to the enclosing window.
  gpu::Quad snapshot = {.x1 = 32, .y1 = 24, .v0 = 1, .clip = actual.clip, .kind = gpu::QuadRect};
  EXPECT(memcmp(&actual, &snapshot, sizeof snapshot) == 0);
  u32 images = 0;
  for (const auto& q : dl.quads) images += q.kind == gpu::QuadRect && q.v0 != 0;
  EXPECT_EQ(images, 1u);
}

// The gallery's examples: every label sweeps, the slow one on its own duration, and a wider
// spread widens the band.
Node* Gallery() { return div("p-4", component(gallery::ShimmerDemo), component(gallery::ShimmerVariants)); }

TEST(ui_shimmer_gallery_examples) {
  Screen s({.animate = true});
  start(s, Gallery);
  Array<Element*> found = s.get_all_by_text("e", testing::Match::Substring);
  u32 n = 0;
  for (Element* e : found)
    if (const Attr* a = find_attr(e, "data-slot"); a && a->value == "shimmer") found[n++] = e;
  REQUIRE_EQ(n, 4);
  for (u32 i = 0; i < n; i++) {
    EXPECT(found[i]->style->bg_clip_text);
    EXPECT(found[i]->style->animation.name == AnimationName::Shimmer);
  }
  EXPECT_NEAR(found[1]->style->animation.duration_ms, 4000, 0.01);
  EXPECT_NEAR(found[0]->style->animation.duration_ms, 2000, 0.01);
  s.advance(100);
  EXPECT_EQ(s.rt.stats.anim.animations, 4);
}

}  // namespace iw::ui::test_shimmer
