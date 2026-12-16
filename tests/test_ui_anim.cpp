// Animations (ui/anim.h) on the real pipeline with fake time: transitions (colors, shadows,
// transforms, sizes, retargeting, reversal, inherited colors), keyframe animations (spin, enter,
// exit, accordion heights), presence, reduced motion, idle behavior, and benchmarks of many
// simultaneous transitions and of a spinner on a busy screen.
#include "test.h"
#include "ui/anim.h"
#include "ui/components/components.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::test_anim {

using testing::Screen;
using testing::ScreenOptions;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

bool near_color(Color a, Color b, i32 tol = 2) {
  return abs((i32)a.r - (i32)b.r) <= tol && abs((i32)a.g - (i32)b.g) <= tol && abs((i32)a.b - (i32)b.b) <= tol &&
         abs((i32)a.a - (i32)b.a) <= tol;
}

// cubic-bezier(x1, y1, x2, y2) at x, by bisection in double precision (the reference).
f64 bezier_ref(f64 x1, f64 y1, f64 x2, f64 y2, f64 x) {
  auto bx = [&](f64 t) { return 3 * (1 - t) * (1 - t) * t * x1 + 3 * (1 - t) * t * t * x2 + t * t * t; };
  auto by = [&](f64 t) { return 3 * (1 - t) * (1 - t) * t * y1 + 3 * (1 - t) * t * t * y2 + t * t * t; };
  f64 lo = 0, hi = 1;
  for (u32 i = 0; i < 100; i++) {
    f64 m = (lo + hi) / 2;
    if (bx(m) < x) lo = m;
    else hi = m;
  }
  return by((lo + hi) / 2);
}

Element* by_id(Screen& s, Str id) { return s.get_by_test_id(id); }

// "116px": how the components publish a measured size in a custom property.
String px_text(f32 v) {
  String s;
  s.appendf("%gpx", (f64)v);
  return s;
}

// ---------------------------------------------------------------------------------------------
// Transitions

static StateHandle<bool> g_on;

Node* Swatch() {
  g_on = use_state(false);
  return div("p-4", div("h-10 w-10 bg-red-500 transition-colors duration-200 ease-linear data-[on=true]:bg-blue-500")
                           ->data("on", g_on.get() ? Str("true") : Str("false"))
                           ->test_id("swatch"));
}

TEST(ui_anim_color_transition_start_middle_end) {
  Screen s({.animate = true});
  route(s);
  s.mount(Swatch);
  Element* el = by_id(s, "swatch");
  Color red = el->style->background;
  EXPECT(!el->computed_style());  // nothing animates: the computed style
  g_on.set(true);
  s.act();
  Color blue = computed_style(el)->background;
  EXPECT(!(red == blue));
  // The change starts the transition at the frame's time: the old value shows.
  EXPECT(el->computed_style() != nullptr);
  EXPECT(el->style->background == red);
  EXPECT(s.rt.wake_at() == s.rt.stats.at + kAnimFrameNs);
  s.advance(100);  // halfway, linear: the Oklab midpoint
  EXPECT(near_color(el->style->background, mix_oklab(red, blue, 0.5f)));
  EXPECT(s.rt.stats.anim.elements == 1 && s.rt.stats.anim.transitions == 1);
  EXPECT(s.rt.stats.paint.damage_rects > 0);
  // The style did not resolve again for the frames in between: only the animated element repaints.
  EXPECT_EQ(s.rt.stats.style.visited, 0);
  EXPECT_EQ(s.rt.stats.layout.runs, 0);
  s.advance(100);
  EXPECT(el->style->background == blue);
  EXPECT(!el->computed_style());  // done: the computed style again
  // Idle: no frame requested, nothing pending, a frame draws nothing.
  EXPECT_EQ(s.rt.wake_at(), 0);
  EXPECT(!s.rt.pending());
  u32 requested = s.frames_requested;
  s.advance(500);
  EXPECT_EQ(s.frames_requested, requested);
  EXPECT_EQ(s.rt.stats.anim.elements, 0);
}

TEST(ui_anim_query_tracks_used_percentage_padding) {
  Screen s({.viewport = {100, 100}, .animate = true});
  route(s);
  s.mount([]() {
    g_on = use_state(false);
    return div("@container w-[100px] overflow-auto scrollbar-gutter-stable transition-all duration-200 ease-linear data-[on=true]:px-[10%]",
                  div("h-px bg-black @[60px]:bg-white")->test_id("probe"))
        ->data("on", g_on.get() ? Str("true") : Str("false"));
  });
  Element* probe = by_id(s, "probe");
  g_on.set(true);
  s.act();
  s.advance(100);
  s.resize({180, 100});
  EXPECT_NEAR(probe->rect.w(), 72.f, 1e-4);
  EXPECT_EQ(probe->style->background, rgb(0xffffff));
  s.advance(100);
  EXPECT_NEAR(probe->rect.w(), 54.f, 1e-4);
  EXPECT_EQ(probe->style->background, rgb(0x000000));
}

TEST(ui_anim_offset_and_color_change_respects_explicit_snap) {
  Screen s({.animate = true});
  route(s);
  s.mount(Swatch);
  Element* el = by_id(s, "swatch");
  Color red = el->style->background;
  el->set_offset({4, 0});
  g_on.set(true);
  s.act();
  Color blue = computed_style(el)->background;
  EXPECT(!(red == blue));
  EXPECT(el->style->background == red);
  s.advance(100);
  EXPECT(near_color(el->style->background, mix_oklab(red, blue, 0.5f)));
  s.advance(100);
  EXPECT(el->style->background == blue);

  el->set_offset({8, 0});
  mark_dirty(el, DirtyStyle | DirtySnapTransitions);
  g_on.set(false);
  s.act();
  EXPECT(el->style->background == red);
  EXPECT(!el->computed_style());
}

// The Screen's default: transitions jump to their end, so end states show at once.
TEST(ui_anim_screen_default_shows_end_states) {
  Screen s;
  route(s);
  s.mount(Swatch);
  Element* el = by_id(s, "swatch");
  g_on.set(true);
  s.act();
  EXPECT(el->style == computed_style(el) && !el->computed_style());
  EXPECT(near_color(el->style->background, rgb(0x3881d6), 3));  // blue-500
  EXPECT_EQ(s.rt.wake_at(), 0);
}

static StateHandle<u32> g_ease;

Node* Fader() {
  g_ease = use_state(0u);
  static const Str kEase[] = {"ease-linear", "ease-in", "ease-out", "ease-in-out", "ease-[cubic-bezier(0.25,0.1,0.25,1)]"};
  StateHandle<bool> on = use_state(false);
  g_on = on;
  return div("p-4", div(fmt("h-10 w-10 bg-black opacity-0 transition-opacity duration-1000 %.*s data-[on=true]:opacity-100",
                                     (int)kEase[g_ease.get()].len(), kEase[g_ease.get()].ptr))
                           ->data("on", on.get() ? Str("true") : Str("false"))
                           ->test_id("fader"));
}

TEST(ui_anim_easing_curves) {
  struct Curve {
    f64 x1, y1, x2, y2;
  } curves[] = {{0, 0, 1, 1}, {0.4, 0, 1, 1}, {0, 0, 0.2, 1}, {0.4, 0, 0.2, 1}, {0.25, 0.1, 0.25, 1}};  // the class compiler's
  for (u32 k = 0; k < IW_COUNT(curves); k++) {
    Screen s({.animate = true});
    route(s);
    s.mount(Fader);
    g_ease.set(k);
    s.act();
    Element* el = by_id(s, "fader");
    g_on.set(true);
    s.act();
    EXPECT_EQ(el->style->opacity, 0.0f);  // the start
    f64 at = 0;
    const f64 xs[] = {0.1, 0.25, 0.5, 0.75, 0.9};
    for (f64 x : xs) {
      s.advance(x * 1000 - at);
      at = x * 1000;
      const Curve& c = curves[k];
      EXPECT_NEAR(el->style->opacity, bezier_ref(c.x1, c.y1, c.x2, c.y2, x), 1e-3);
    }
    s.advance(1000);
    EXPECT_EQ(el->style->opacity, 1.0f);
    EXPECT(!el->computed_style());
  }
}

// Going back mid-way shortens the reversal by how far the transition got (CSS reversing shortening);
// another target starts from the current value with the full duration.
static StateHandle<u32> g_tone;

Node* Tones() {
  g_tone = use_state(0u);
  static const Str kTone[] = {"0", "1", "2"};
  return div("p-4", div("h-10 w-10 bg-red-500 transition-colors duration-[300ms] ease-linear "
                              "data-[tone=1]:bg-blue-500 data-[tone=2]:bg-green-500")
                           ->data("tone", kTone[g_tone.get()])
                           ->test_id("tone"));
}

TEST(ui_anim_retargeting_and_reversal) {
  Screen s({.animate = true});
  route(s);
  s.mount(Tones);
  Element* el = by_id(s, "tone");
  Color red = el->style->background;
  g_tone.set(1);
  s.act();
  Color blue = computed_style(el)->background;
  s.advance(100);  // a third of the way
  Color third = el->style->background;
  EXPECT(near_color(third, mix_oklab(red, blue, 1.0f / 3)));
  g_tone.set(0);  // back: the reversal takes as long as the way out took (100 ms)
  s.act();
  EXPECT(el->style->background == third);  // from the current value
  s.advance(50);
  EXPECT(near_color(el->style->background, mix_oklab(third, red, 0.5f), 3));
  s.advance(50);
  EXPECT(near_color(el->style->background, red, 1));
  s.advance(1);  // (100 ms up to float rounding)
  EXPECT(el->style->background == red);
  EXPECT(!el->computed_style());
  // To another value: from the current one, the full 300 ms.
  g_tone.set(1);
  s.act();
  s.advance(150);
  Color half = el->style->background;
  EXPECT(near_color(half, mix_oklab(red, blue, 0.5f)));
  g_tone.set(2);
  s.act();
  Color green = computed_style(el)->background;
  EXPECT(el->style->background == half);
  s.advance(150);
  EXPECT(near_color(el->style->background, mix_oklab(half, green, 0.5f), 3));
  s.advance(149);
  EXPECT(el->computed_style() != nullptr);  // still running: 300 ms from the retarget
  s.advance(1);
  EXPECT(el->style->background == green);
  EXPECT(!el->computed_style());
}

// A focus ring grows out of its transparent placeholder under shadow-xs (browsers pair the class compiler's
// full lists): the shadow-xs layer does not move.
Node* RingButton() {
  return div("p-6", el(Tag::Button, "h-9 px-4 rounded-md border shadow-xs outline-none transition-[color,box-shadow] "
                                          "duration-100 ease-linear focus-visible:ring-[4px] focus-visible:ring-red-500",
                             "Ring"));
}

TEST(ui_anim_shadow_layers_pair_like_browsers) {
  Screen s({.animate = true});
  route(s);
  s.mount(RingButton);
  Element* b = s.get_by_role(testing::Role::Button, "Ring");
  REQUIRE(b->style->shadows && b->style->shadows->count == 1);
  Shadow xs = b->style->shadows->layers[0];
  s.tab();
  REQUIRE(s.doc.focus == b);
  const ShadowList* target = computed_style(b)->shadows;
  REQUIRE(target && target->count == 2);
  EXPECT_EQ(target->layers[0].source, ShadowFromRing);
  Color ring = target->layers[0].color;
  s.advance(50);
  const ShadowList* l = b->style->shadows;
  REQUIRE(l && l->count == 2);
  // Ring first (CSS order), half grown and half faded in; the shadow-xs layer as it was.
  EXPECT_NEAR(l->layers[0].spread, 2, 0.01);
  EXPECT(near_color(l->layers[0].color, with_alpha(ring, 0.5f), 3));
  EXPECT(l->layers[1].x == xs.x && l->layers[1].y == xs.y && l->layers[1].blur == xs.blur && l->layers[1].color == xs.color);
  s.advance(50);
  EXPECT(b->style->shadows == target);
  EXPECT(!b->computed_style());
  // And back out when the focus goes.
  s.blur();
  s.advance(50);
  REQUIRE(b->style->shadows && b->style->shadows->count == 2);
  EXPECT_NEAR(b->style->shadows->layers[0].spread, 2, 0.01);
  s.advance(50);
  EXPECT(b->style->shadows && b->style->shadows->count == 1);
}

// the compiler's translate as a transition (a switch thumb), and a size listed by transition-all: the
// width lays the element out every frame, its sibling follows.
static StateHandle<bool> g_wide;

Node* Thumb() {
  g_wide = use_state(false);
  Str on = g_wide.get() ? Str("true") : Str("false");
  return div("flex items-start gap-2 p-4",
                div("size-4 rounded-full bg-black transition-transform duration-100 ease-linear data-[on=true]:translate-x-4")
                    ->data("on", on)
                    ->test_id("thumb"),
                div("h-4 w-10 bg-black transition-all duration-100 ease-linear data-[on=true]:w-20")->data("on", on)->test_id("bar"),
                div("size-4 bg-black")->test_id("after"));
}

TEST(ui_anim_transform_and_size_transitions) {
  Screen s({.animate = true});
  route(s);
  s.mount(Thumb);
  Element* thumb = by_id(s, "thumb");
  Element* bar = by_id(s, "bar");
  Element* after = by_id(s, "after");
  f32 after_x = after->rect.x0;
  g_wide.set(true);
  s.act();
  s.advance(50);
  EXPECT(thumb->style->has_transform);
  EXPECT_NEAR(thumb->style->transform.translate_x.px, 8, 0.01);
  EXPECT_NEAR(s.box(thumb).x0, 16 + 8, 0.01);  // p-4, half of translate-x-4
  EXPECT_NEAR(bar->rect.w(), 60, 0.01);         // w-10 to w-20, halfway
  EXPECT_NEAR(after->rect.x0, after_x + 20, 0.01);
  EXPECT(s.rt.stats.anim.relaid == 1);  // only the bar lays out
  s.advance(50);
  EXPECT_NEAR(bar->rect.w(), 80, 0.01);
  EXPECT(!thumb->computed_style() && !bar->computed_style());
  EXPECT_NEAR(s.box(thumb).x0, 16 + 16, 0.01);
}

// Text and icons that take a transitioning color by inheritance or currentColor follow it.
static StateHandle<bool> g_hot;

Node* Ghost() {
  g_hot = use_state(false);
  return div("p-4", el(Tag::Button, "inline-flex items-center gap-2 text-black transition-colors duration-100 ease-linear "
                                          "data-[hot=true]:text-red-500",
                             icon("size-4", icons::Mail), "Mail")
                           ->data("hot", g_hot.get() ? Str("true") : Str("false")));
}

TEST(ui_anim_inherited_colors_follow) {
  Screen s({.animate = true});
  route(s);
  s.mount(Ghost);
  Element* b = s.get_by_role(testing::Role::Button, "Mail");
  Element* icon = b->first;
  Element* label = icon->next;
  REQUIRE(icon->tag == Tag::Icon && label->tag == Tag::Text);
  g_hot.set(true);
  s.act();
  s.advance(50);
  Color mid = b->style->text.color;
  EXPECT(!(mid == computed_style(b)->text.color) && !(mid == rgb(0x000000)));
  EXPECT(label->style->text.color == mid);  // the text node
  EXPECT(icon->style->text.color == mid && icon->style->text.stroke == mid);  // currentColor
  s.advance(50);
  EXPECT(!b->computed_style() && !label->computed_style() && !icon->computed_style());
  EXPECT(label->style->text.color == b->style->text.color);
}

// ---------------------------------------------------------------------------------------------
// Keyframe animations

static StateHandle<bool> g_spin_shown;

Node* Spinner() {
  g_spin_shown = use_state(true);
  return div("p-4", div(g_spin_shown.get() ? Str("") : Str("hidden"), icon("size-4 animate-spin", icons::Loader2)->test_id("spin")));
}

TEST(ui_anim_spin_runs_forever_until_hidden) {
  Screen s({.animate = true});
  route(s);
  s.mount(Spinner);
  Element* icon = by_id(s, "spin");
  EXPECT(icon->computed_style() && icon->style->has_transform);
  EXPECT_EQ(icon->style->transform.rotate, 0.0f);
  s.advance(250);  // 1 s per turn, linear
  EXPECT_NEAR(icon->style->transform.rotate, 90, 0.01);
  s.advance(1000);
  EXPECT_NEAR(icon->style->transform.rotate, 90, 0.01);  // the second turn
  EXPECT(s.rt.wake_at() != 0);
  // Each frame repaints the icon only.
  EXPECT(s.rt.stats.paint.damage_rects >= 1 && s.rt.stats.paint.damage_rects <= 2);
  EXPECT(s.rt.stats.paint.damage_px <= 32 * 32);
  // Hidden (display: none above it): the animation stops, nothing asks for frames.
  g_spin_shown.set(false);
  s.act();
  EXPECT(!icon->computed_style());
  EXPECT_EQ(s.rt.wake_at(), 0);
  // Shown again: it starts over.
  g_spin_shown.set(true);
  s.act();
  EXPECT(icon->computed_style() && icon->style->transform.rotate == 0.0f);
  s.advance(500);
  EXPECT_NEAR(icon->style->transform.rotate, 180, 0.01);
}

static StateHandle<bool> g_open;

// Linear timing makes the separate travel and reveal intervals directly observable.
Node* Pop() {
  g_open = use_state(true);
  return div("p-8", g_open.get() ? div("h-20 w-40 bg-black animate-in fade-in zoom-in-50 slide-in-from-top-4 duration-200 ease-linear")
                                          ->test_id("pop")
                                    : nullptr);
}

TEST(ui_anim_enter_keyframes) {
  Screen s({.animate = true});
  route(s);
  s.mount(Pop);
  Element* el = by_id(s, "pop");
  EXPECT_EQ(el->style->opacity, 0.0f);
  EXPECT_EQ(el->style->transform.scale_x, 0.5f);
  EXPECT_NEAR(el->style->transform.translate_y.px, -16, 0.01);
  s.advance(100);
  EXPECT_NEAR(el->style->opacity, 0.5, 0.001);
  EXPECT_NEAR(el->style->transform.scale_x, 0.75, 0.001);
  EXPECT_NEAR(el->style->transform.translate_y.px, -6, 0.01);
  // Hit testing and boxes follow the animated transform.
  Rect b = s.box(el);
  EXPECT_NEAR(b.x0 + b.x1, 2 * (32 + 80), 0.5);  // scaled around its center
  s.advance(60);
  EXPECT_NEAR(el->style->transform.translate_y.px, 0, 0.01);
  EXPECT_NEAR(el->style->opacity, 0.8, 0.001);
  s.advance(40);
  EXPECT(!el->computed_style());
  EXPECT_EQ(el->style->opacity, 1.0f);
  EXPECT(!el->style->has_transform);
}

// ---------------------------------------------------------------------------------------------
// Presence

static u32 g_exits = 0;

struct PanelProps {
  bool open = false;
  bool animated = true;
};

Node* Panel(const PanelProps& p) {
  PresenceState pr = use_presence(p.open, [] { g_exits++; });
  if (!pr.mounted) return nullptr;
  return div(p.animated ? Str("h-20 w-40 bg-black data-[state=open]:animate-in data-[state=closed]:animate-out fade-in-0 "
                                 "fade-out-0 zoom-in-95 zoom-out-95")
                           : Str("h-20 w-40 bg-black"))
      ->data("state", pr.open ? Str("open") : Str("closed"))
      ->ref(pr.ref)
      ->test_id("panel");
}

static StateHandle<bool> g_panel;
static bool g_panel_animated = true;

Node* PanelHost() {
  g_panel = use_state(false);
  return div("p-8", component(Panel, PanelProps{.open = g_panel.get(), .animated = g_panel_animated}));
}

TEST(ui_anim_presence_keeps_the_exit_mounted) {
  Screen s({.animate = true});
  route(s);
  g_panel_animated = true;
  g_exits = 0;
  s.mount(PanelHost);
  EXPECT(!s.query_by_test_id("panel"));
  g_panel.set(true);
  s.act();
  Element* el = by_id(s, "panel");
  REQUIRE(el);
  EXPECT_EQ(find_attr(el, "data-state")->value, "open");
  EXPECT_EQ(el->style->opacity, 0.0f);  // animate-in from fade-in-0
  s.advance(179);
  EXPECT(anim_running(el));
  s.advance(1);
  EXPECT(!el->computed_style());
  // Closing: still mounted, data-state=closed, animating out.
  g_panel.set(false);
  s.act();
  REQUIRE(s.query_by_test_id("panel") == el);
  EXPECT_EQ(find_attr(el, "data-state")->value, "closed");
  EXPECT(anim_running(el));
  s.advance(30);
  EXPECT_EQ(el->style->opacity, 1.0f);  // still readable through the first quarter of departure
  EXPECT(el->style->transform.scale_x < 1);
  s.advance(89);
  REQUIRE(s.query_by_test_id("panel") == el);
  EXPECT(el->style->opacity > 0 && el->style->opacity < 1);
  EXPECT_EQ(g_exits, 0);
  s.advance(1);  // at 120 ms: unmounted in that frame, before paint
  EXPECT(!s.query_by_test_id("panel"));
  EXPECT_EQ(g_exits, 1);
  EXPECT_EQ(s.rt.wake_at(), 0);
}

TEST(ui_anim_presence_reopened_mid_exit) {
  Screen s({.animate = true});
  route(s);
  g_panel_animated = true;
  g_exits = 0;
  s.mount(PanelHost);
  g_panel.set(true);
  s.act();
  s.advance(200);
  Element* el = by_id(s, "panel");
  g_panel.set(false);
  s.act();
  s.advance(100);
  g_panel.set(true);  // back before the exit ended
  s.act();
  REQUIRE(s.query_by_test_id("panel") == el);
  EXPECT_EQ(find_attr(el, "data-state")->value, "open");
  s.advance(300);  // the exit's end would have come and gone: it stays
  EXPECT(s.query_by_test_id("panel") == el);
  EXPECT_EQ(g_exits, 0);
  EXPECT(!el->computed_style() && el->style->opacity == 1.0f);
  // Without animations the content goes at once.
  g_panel_animated = false;
  g_panel.set(false);
  s.act();
  EXPECT(!s.query_by_test_id("panel"));
  EXPECT_EQ(g_exits, 1);
}

static StateHandle<bool> g_wrapped;

Node* Wrapped() {
  g_wrapped = use_state(true);
  return div("p-8", Presence({.present = g_wrapped.get()},
                                div("h-10 w-10 bg-black transition-opacity duration-100 data-[state=closed]:opacity-0")->test_id("box")));
}

// The Presence component: data-state and the ref on its child, an exit by transition.
TEST(ui_anim_presence_component_waits_for_transitions) {
  Screen s({.animate = true});
  route(s);
  s.mount(Wrapped);
  Element* el = by_id(s, "box");
  EXPECT_EQ(find_attr(el, "data-state")->value, "open");
  g_wrapped.set(false);
  s.act();
  REQUIRE(s.query_by_test_id("box") == el);
  EXPECT_EQ(find_attr(el, "data-state")->value, "closed");
  s.advance(50);
  EXPECT(s.query_by_test_id("box") == el && el->style->opacity < 1);
  s.advance(50);
  EXPECT(!s.query_by_test_id("box"));
}

// ---------------------------------------------------------------------------------------------
// Accordion heights

static StateHandle<bool> g_acc;

struct HeightItemProps {
  bool open = false;
};

Node* HeightItem(const HeightItemProps& p) {
  PresenceState pr = use_presence(p.open);
  return div("w-60",
                div("h-10")->test_id("trigger"),
                pr.mounted ? div("overflow-hidden text-sm data-[state=closed]:animate-accordion-up "
                                    "data-[state=open]:animate-accordion-down",
                                    div("pt-0 pb-4", div("h-[100px]")))
                                 ->data("state", pr.open ? Str("open") : Str("closed"))
                                 ->ref(pr.ref)
                                 ->test_id("content")
                           : nullptr,
                div("h-10")->test_id("below"));
}

Node* AccordionHost() {
  g_acc = use_state(false);
  return component(HeightItem, HeightItemProps{.open = g_acc.get()});
}

TEST(ui_anim_accordion_height_from_its_content) {
  Screen s({.animate = true});
  route(s);
  s.mount(AccordionHost);
  Element* below = by_id(s, "below");
  EXPECT_EQ(below->rect.y0, 40);
  g_acc.set(true);
  s.act();
  Element* content = by_id(s, "content");
  REQUIRE(content);
  EXPECT_EQ(content->rect.h(), 0);  // accordion-down starts at 0
  EXPECT_EQ(anim_content_height(content), 116);  // 100 px and pb-4, measured from the laid out children
  s.advance(100);
  f32 q = (f32)bezier_ref(0.20, 0.50, 0.30, 1, 0.5);
  EXPECT_NEAR(content->rect.h(), 116 * q, 0.05);
  EXPECT_NEAR(below->rect.y0, 40 + 116 * q, 0.05);  // what follows moves with it
  s.advance(100);
  EXPECT(!content->computed_style());
  EXPECT_EQ(content->rect.h(), 116);  // height auto again
  // Closing: from the content's height to 0, then unmounted.
  g_acc.set(false);
  s.act();
  EXPECT_EQ(content->rect.h(), 116);
  s.advance(75);
  f32 closing = (f32)bezier_ref(0.32, 0, 0.76, 0.64, 0.5);
  EXPECT_NEAR(content->rect.h(), 116 * (1 - closing), 0.05);
  s.advance(75);
  EXPECT(!s.query_by_test_id("content"));
  EXPECT_EQ(below->rect.y0, 40);
}

TEST(ui_anim_accordion_height_stays_within_content) {
  Screen s({.animate = true});
  route(s);
  s.mount([]() {
    return div("animate-accordion-down duration-300 ease-[cubic-bezier(0.5,2,0.5,2)]",
                  div("h-20"))->test_id("fold");
  });
  Element* fold = by_id(s, "fold");
  REQUIRE(fold);
  s.advance(150);  // the timing curve is above 1 here, but the box must not push its siblings past its full height
  EXPECT_NEAR(fold->rect.h(), 80, 0.01);
  EXPECT(anim_running(fold));
  s.advance(150);
  EXPECT(!anim_running(fold));
}

// ---------------------------------------------------------------------------------------------
// Reduced motion

Node* Motion() {
  g_on = use_state(false);
  return div("p-4", div("h-10 w-10 bg-red-500 transition-colors duration-200 data-[on=true]:bg-blue-500")
                           ->data("on", g_on.get() ? Str("true") : Str("false"))
                           ->test_id("swatch"),
                div("h-10 w-10 bg-black motion-safe:bg-red-500 motion-reduce:bg-green-500")->test_id("media"),
                icon("size-4 animate-spin", icons::Loader2)->test_id("spin"));
}

TEST(ui_anim_reduced_motion) {
  Screen s({.animate = true});
  route(s);
  s.rt.options.media.reduced_motion = true;
  s.mount(Motion);
  Element* swatch = by_id(s, "swatch");
  EXPECT(near_color(by_id(s, "media")->style->background, rgb(0x41963f), 3));  // motion-reduce: green-500
  g_on.set(true);
  s.act();
  EXPECT(!swatch->computed_style());  // the transition jumped to its end
  // Infinite animations keep running (they show that something is in progress).
  Element* spin = by_id(s, "spin");
  s.advance(250);
  EXPECT_NEAR(spin->style->transform.rotate, 90, 0.01);
  // Exits end at once.
  g_panel_animated = true;
  g_exits = 0;
  Screen p({.animate = true});
  route(p);
  p.rt.options.media.reduced_motion = true;
  p.mount(PanelHost);
  g_panel.set(true);
  p.act();
  Element* el = by_id(p, "panel");
  EXPECT(!el->computed_style() && el->style->opacity == 1.0f);
  g_panel.set(false);
  p.act();
  EXPECT(!p.query_by_test_id("panel"));
  EXPECT_EQ(g_exits, 1);
  // Switching the preference restyles the media rules.
  s.rt.options.media.reduced_motion = false;
  g_on.set(false);
  s.act();
  EXPECT(near_color(by_id(s, "media")->style->background, rgb(0xc9555a), 3));  // motion-safe: red-500
}

// ---------------------------------------------------------------------------------------------
// Infinite animations off screen

Node* ScrolledSpinner() {
  // (Sizes differ: the spinners have bodies of their own, see ui_anim_identical_animations_share_a_body.)
  return div("",
                div("h-40 overflow-auto",
                       div("p-4", icon("size-6 animate-spin", icons::Loader2)->test_id("spin")),
                       div("h-[2000px]"))
                    ->test_id("scroller"),
                div("h-[2000px]"), icon("size-5 animate-spin", icons::Loader2)->test_id("below"));
}

// A spinner scrolled out of its scroll container, and one below the viewport, ask for no frames;
// their time keeps running, and scrolled back into view the first one moves on from where its time
// is.
TEST(ui_anim_offscreen_infinite_animations_sleep) {
  Screen s({.viewport = {400, 300}, .animate = true});
  route(s);
  s.mount(ScrolledSpinner);
  Element* spin = by_id(s, "spin");
  Element* below = by_id(s, "below");
  Element* scroller = by_id(s, "scroller");
  u64 t0 = s.clock;
  s.advance(100);
  EXPECT_NEAR(spin->style->transform.rotate, 36, 0.01);
  EXPECT(s.rt.wake_at() != 0);
  EXPECT_EQ(s.rt.stats.anim.animations, 2);
  EXPECT_EQ(s.rt.stats.anim.offscreen, 1);  // the one below the viewport
  EXPECT(!below->style->has_transform || below->style->transform.rotate == 0.0f);
  s.wheel(scroller, {0, -20});  // far down: the spinner leaves the scrollport
  REQUIRE(scroller->scroll().y > 100);
  s.advance(1000);  // a frame or two notice; the overlay scrollbar fades out meanwhile
  EXPECT_EQ(s.rt.anim_wake_at(), 0);
  EXPECT_EQ(s.rt.stats.anim.offscreen, 2);
  u64 frame = s.rt.stats.frame;
  u32 requested = s.frames_requested;
  s.advance(1000);
  EXPECT_EQ(s.rt.stats.frame, frame);
  EXPECT_EQ(s.frames_requested, requested);
  s.wheel(scroller, {0, 20});  // back into view: the frame that shows it asks for the next one
  REQUIRE(scroller->scroll().y == 0);
  EXPECT(s.rt.anim_wake_at() != 0);
  s.advance(1000.0 / 60);
  f64 ms = (f64)(s.clock - t0) * 1e-6;
  EXPECT_NEAR(spin->style->transform.rotate, fmod(ms * 0.36, 360.0), 0.05);
  EXPECT_EQ(s.rt.stats.anim.offscreen, 1);
  EXPECT(s.rt.anim_wake_at() != 0);
}

TEST(ui_anim_frame_shares_one_deadline_walk) {
  Screen s({.pixels = true, .animate = true});
  route(s);
  s.mount(Swatch);
  g_on.set(true);
  s.act();
  u64 walks = iw_test_anim_deadline_walks;
  s.rt.frame(s.canvas);
  EXPECT(s.rt.content_wake_at() != 0 && s.rt.wants_visibility());
  EXPECT(s.rt.animating() && s.rt.wake_at() != 0);
  s.rt.set_visible(false);
  EXPECT(!s.rt.animating() && !s.rt.anim_wake_at() && s.rt.anim_active());
  s.rt.set_visible(true);
  EXPECT(s.rt.animating());
  EXPECT_EQ(iw_test_anim_deadline_walks - walks, 1u);

  anim_finish(&s.doc, by_id(s, "swatch"));
  EXPECT(!s.rt.anim_active() && !s.rt.wake_at());
}

TEST(ui_anim_frame_without_deadline_consumer_skips_walk) {
  Screen s({.animate = true});
  route(s);
  s.mount(ScrolledSpinner);
  REQUIRE(s.rt.anim_active());
  u64 walks = iw_test_anim_deadline_walks;
  s.rt.on_frame_start = [&] { EXPECT(s.rt.anim_active()); };  // same snapshot, before the tick
  s.rt.frame(nullptr);
  EXPECT_EQ(iw_test_anim_deadline_walks - walks, 0u);
  EXPECT(s.rt.anim_active());
  EXPECT_EQ(iw_test_anim_deadline_walks - walks, 1u);
}

TEST(ui_anim_standalone_scroll_paint_updates_deadline) {
  Screen s({.viewport = {400, 300}, .animate = true});
  route(s);
  s.mount(+[]() {
    return div("h-40 overflow-auto", txt("animate-spin", "busy"), div("h-[2000px]"))->test_id("scroller");
  });
  Element* scroller = by_id(s, "scroller");
  REQUIRE(s.rt.anim_wake_at() != 0);
  u32 ink_reads = 0;
  s.rt.paint_ctx.text_ink = [&](const Element* el) {
    ++ink_reads;
    (void)s.rt.anim_wake_at();  // before the updater publishes this text's new bounds
    return s.rt.text_ink(el);
  };
  auto check = [&](f32 offset, bool visible) {
    REQUIRE(scroll_to(scroller, {0, offset}));
    paint_invalidate(&s.doc);  // publish fresh descendant bounds, without an animation tick
    ink_reads = 0;
    paint(&s.doc, &s.rt.dl, s.rt.paint_ctx);
    if (visible) EXPECT(ink_reads != 0);
    EXPECT_EQ(anim_next_change(&s.doc) != 0, visible);
    EXPECT_EQ(s.rt.anim_wake_at() != 0, visible);
  };
  check(500, false);
  check(0, true);
  check(500, false);
}

// A window that does not show (minimized, covered: Runtime::visible) runs no animation frames
// while anim_active() keeps its host following the occlusion; the clock runs on, and shown again
// the spinner moves on from where its time is.
TEST(ui_anim_hidden_window_sleeps) {
  Screen s({.viewport = {400, 300}, .animate = true});
  route(s);
  s.mount(ScrolledSpinner);
  Element* spin = by_id(s, "spin");
  u64 t0 = s.clock;
  s.advance(100);
  EXPECT(s.rt.anim_wake_at() != 0 && s.rt.anim_active());
  s.rt.visible = false;
  EXPECT_EQ(s.rt.anim_wake_at(), 0);
  EXPECT_EQ(s.rt.wake_at(), 0);
  EXPECT(!s.rt.animating());
  EXPECT(s.rt.anim_active());
  u64 frame = s.rt.stats.frame;
  u32 requested = s.frames_requested;
  s.advance(1000);
  EXPECT_EQ(s.rt.stats.frame, frame);
  EXPECT_EQ(s.frames_requested, requested);
  s.rt.visible = true;
  EXPECT(s.rt.anim_wake_at() != 0);
  s.advance(1000.0 / 60);
  f64 ms = (f64)(s.clock - t0) * 1e-6;
  EXPECT_NEAR(spin->style->transform.rotate, fmod(ms * 0.36, 360.0), 0.05);
}

// Spinners under a fully transparent ancestor and a visibility hidden one (a loader in a toast
// behind another) do not show: no frames until the ancestors show them again.
static StateHandle<bool> g_veiled;
Node* VeiledSpinners() {
  g_veiled = use_state(true);
  bool v = g_veiled.get();
  return div("", div(v ? Str("opacity-0") : Str("opacity-100"),
                           div("p-1", icon("size-6 animate-spin", icons::Loader2)->test_id("spin"))),
                div(v ? Str("invisible") : Str("visible"), icon("size-5 animate-spin", icons::Loader2)));
}

TEST(ui_anim_infinite_animations_under_hidden_ancestors_sleep) {
  Screen s({.viewport = {400, 300}, .animate = true});
  route(s);
  s.mount(VeiledSpinners);
  u64 t0 = s.clock;
  s.advance(100);
  EXPECT_EQ(s.rt.stats.anim.animations, 2);
  EXPECT_EQ(s.rt.stats.anim.offscreen, 2);
  EXPECT_EQ(s.rt.anim_wake_at(), 0);
  EXPECT_EQ(s.rt.wake_at(), 0);
  u64 frame = s.rt.stats.frame;
  u32 requested = s.frames_requested;
  s.advance(2000);
  EXPECT_EQ(s.rt.stats.frame, frame);
  EXPECT_EQ(s.frames_requested, requested);
  g_veiled.set(false);
  s.act();
  EXPECT(s.rt.anim_wake_at() != 0);
  s.advance(1000.0 / 60);
  EXPECT_EQ(s.rt.stats.anim.offscreen, 0);
  EXPECT(s.rt.stats.frame > frame + 1);
  f64 ms = (f64)(s.clock - t0) * 1e-6;
  EXPECT_NEAR(by_id(s, "spin")->style->transform.rotate, fmod(ms * 0.36, 360.0), 0.05);
}

// A transition that does not show (scrolled out of view) asks for no frames until it ends: its
// completion stays due, and shown again midway it is where its time is.
static StateHandle<bool> g_faded;
Node* ScrolledFade() {
  g_faded = use_state(false);
  return div("h-40 overflow-auto",
                div(g_faded.get() ? Str("h-10 opacity-50 transition-opacity duration-300 ease-linear")
                                     : Str("h-10 opacity-100 transition-opacity duration-300 ease-linear"))
                    ->test_id("fade"),
                div("h-[2000px]"))
      ->test_id("scroller");
}

TEST(ui_anim_offscreen_transitions_skip_their_frames) {
  Screen s({.viewport = {400, 300}, .animate = true});
  route(s);
  s.mount(ScrolledFade);
  Element* fade = by_id(s, "fade");
  Element* scroller = by_id(s, "scroller");
  s.wheel(scroller, {0, -20});
  REQUIRE(scroller->scroll().y > 100);
  s.advance(1500);  // the overlay scrollbar fades out
  REQUIRE(!s.rt.pending() && s.rt.wake_at() == 0);
  g_faded.set(true);
  s.act();
  u64 start = s.clock;
  EXPECT_EQ(s.rt.stats.anim.transitions, 1);
  u64 frame = s.rt.stats.frame;
  u64 end = s.rt.anim_wake_at();
  EXPECT(end >= start + 290000000ull);  // its end, not the next frame
  s.advance(150);
  EXPECT(s.rt.stats.frame <= frame + 1);  // only the one Screen::advance runs at its target time
  EXPECT_EQ(s.rt.anim_wake_at(), end);
  s.wheel(scroller, {0, 20});  // back in view at 150 ms: half way
  REQUIRE(scroller->scroll().y == 0);
  f32 half = 1 - 0.5f * (f32)((f64)(s.clock - start) * 1e-6 / 300);
  EXPECT_NEAR(fade->style->opacity, half, 0.03);
  s.advance(400);
  EXPECT_NEAR(fade->style->opacity, 0.5, 0.001);
  EXPECT_EQ(s.rt.stats.anim.transitions, 0);
  // Out of view for the whole transition: one frame starts it, one ends it.
  s.wheel(scroller, {0, -20});
  s.advance(1500);
  g_faded.set(false);
  s.act();
  frame = s.rt.stats.frame;
  s.advance(1000);
  EXPECT(s.rt.stats.frame <= frame + 1);
  EXPECT_NEAR(fade->style->opacity, 1, 0.001);
  EXPECT_EQ(s.rt.stats.anim.transitions, 0);
}
// ---------------------------------------------------------------------------------------------
// Control: skipping transitions (theme switches), finishing animations

TEST(ui_anim_skip_transitions_snaps_one_frame) {
  Screen s({.animate = true});
  route(s);
  s.mount(Swatch);
  Element* el = by_id(s, "swatch");
  Color red = el->style->background;
  g_on.set(true);
  s.act();
  s.advance(100);
  REQUIRE(el->computed_style() != nullptr);
  anim_skip_transitions(&s.doc);
  g_on.set(false);  // back to red at once: the running transition stops too
  s.act();
  EXPECT(!el->computed_style());
  EXPECT(el->style->background == red);
  EXPECT_EQ(s.rt.wake_at(), 0);
  g_on.set(true);  // the next change transitions again
  s.act();
  EXPECT(el->computed_style() != nullptr && el->style->background == red);
}

// A layout effect ends a height animation (what Collapsible does for content that mounts open):
// the frame lays the element out again before paint, which shows it at its end state.
Node* Finished() {
  Ref<Element*> ref = use_ref<Element*>(nullptr);
  Document* doc = document();
  use_layout_effect([ref, doc] { anim_finish(doc, ref.get()); });
  return div("p-4", div("overflow-hidden animate-collapsible-down", div("h-[50px]"))->ref(ref)->test_id("fin"));
}

TEST(ui_anim_finish_ends_in_the_same_frame) {
  Screen s({.animate = true});
  route(s);
  s.mount(Finished);
  Element* el = by_id(s, "fin");
  EXPECT(!el->computed_style());
  EXPECT_EQ(el->rect.h(), 50);
  EXPECT_EQ(s.rt.wake_at(), 0);
  EXPECT_EQ(s.rt.stats.frame, 1);
  EXPECT_EQ(s.rt.stats.passes, 2);  // the effect dirtied the layout: one more round before paint
}

// A subtree displayed again has nothing to transition from, even where its styles changed while it
// was hidden or change in the same frame.
static StateHandle<u32> g_vis;

Node* Reshown() {
  g_vis = use_state(0u);
  u32 v = g_vis.get();  // 0: shown red, 1: hidden blue, 2: shown red
  return div("p-4", div(v == 1 ? Str("hidden") : Str("block"),
                              div("h-10 w-10 bg-red-500 transition-colors duration-200 data-[tone=b]:bg-blue-500")
                                  ->data("tone", v == 1 ? Str("b") : Str("r"))
                                  ->test_id("inner")));
}

TEST(ui_anim_shown_subtree_does_not_transition) {
  Screen s({.animate = true});
  route(s);
  s.mount(Reshown);
  Element* el = by_id(s, "inner");
  Color red = el->style->background;
  g_vis.set(1);
  s.act();
  EXPECT(!el->computed_style());  // hidden: nothing runs
  g_vis.set(2);  // shown again, red again in the same frame
  s.act();
  EXPECT(!el->computed_style());
  EXPECT(el->style->background == red);
  EXPECT_EQ(s.rt.wake_at(), 0);
}

// Presence content hidden (display: none) during its exit: the cancelled exit still unmounts it,
// from the next frame (the listener runs at a tick).
static StateHandle<bool> g_cut;

Node* CutHost() {
  g_panel = use_state(true);
  g_cut = use_state(false);
  return div(g_cut.get() ? Str("hidden") : Str("p-8"), component(Panel, PanelProps{.open = g_panel.get()}));
}

TEST(ui_anim_presence_exit_cancelled_by_display_none) {
  Screen s({.animate = true});
  route(s);
  g_exits = 0;
  s.mount(CutHost);
  s.advance(200);
  g_panel.set(false);
  s.act();
  s.advance(50);
  REQUIRE(s.query_by_test_id("panel") != nullptr);
  g_cut.set(true);
  s.act();
  EXPECT(s.rt.wake_at() != 0);  // the queued listener needs a frame
  s.advance(1000.0 / 60);
  EXPECT(!s.query_by_test_id("panel"));
  EXPECT_EQ(g_exits, 1);
  EXPECT_EQ(s.rt.wake_at(), 0);
}

// ---------------------------------------------------------------------------------------------
// inkwell ui Accordion and Collapsible (ui/components/accordion.h)

Node* Faq() {
  auto item = [&](Str value, Str title, Str a, Str b) {
    return components::AccordionItem({.value = value},
                                     components::AccordionTrigger({}, title),
                                     components::AccordionContent({.classes = "flex flex-col gap-4 text-balance"},
                                                                  el(Tag::P, "", a), el(Tag::P, "", b)));
  };
  return div(
      "w-[420px] p-4",
      components::Accordion({.collapsible = true, .default_value = "item-1", .classes = "w-full"},
          item("item-1", "Product Information",
               "Our flagship product combines cutting-edge technology with sleek design. Built with premium materials, it "
               "offers unparalleled performance and reliability.",
               "Key features include advanced processing capabilities, and an intuitive user interface designed for both "
               "beginners and experts."),
          item("item-2", "Shipping Details",
               "We offer worldwide shipping through trusted courier partners. Standard delivery takes 3-5 business days, "
               "while express shipping ensures delivery within 1-2 business days.",
               "All orders are carefully packaged and fully insured. Track your shipment in real-time through our "
               "dedicated tracking portal."),
          item("item-3", "Return Policy",
               "We stand behind our products with a comprehensive 30-day return policy. If you're not completely "
               "satisfied, simply return the item in its original condition.",
               "Our hassle-free return process includes free return shipping and full refunds processed within 48 hours "
               "of receiving the returned item.")));
}

TEST(ui_anim_accordion_opens_and_closes_items) {
  Screen s({.animate = true});
  route(s);
  s.mount(Faq);
  // Open at mount: shown open at once, with the default size variables.
  Element* first = s.get_by_role(testing::Role::Region, "Product Information");
  REQUIRE(first);
  EXPECT(!first->computed_style());
  f32 h1 = anim_content_height(first);
  EXPECT(h1 > 60);  // two wrapped paragraphs and pb-4
  EXPECT_NEAR(first->rect.h(), h1, 0.01);
  EXPECT_EQ(find_attr(first, "--ui-accordion-content-height")->value, px_text(h1).str());
  EXPECT_EQ(s.query_all_by_role(testing::Role::Region).len, 1);
  EXPECT_EQ(s.rt.wake_at(), 0);
  Element* trigger1 = s.get_by_role(testing::Role::Button, "Product Information");
  Element* trigger2 = s.get_by_role(testing::Role::Button, "Shipping Details");
  Element* trigger3 = s.get_by_role(testing::Role::Button, "Return Policy");
  EXPECT_EQ(find_attr(trigger1, "aria-expanded")->value, "true");
  f32 y3 = trigger3->parent->parent->rect.y0;  // the third item
  // Another item: the first closes (accordion-up) while the second opens (accordion-down).
  s.click(trigger2);
  Element* second = s.get_by_role(testing::Role::Region, "Shipping Details");
  REQUIRE(second);
  EXPECT_EQ(find_attr(first, "data-state")->value, "closed");
  EXPECT_EQ(find_attr(trigger2, "aria-expanded")->value, "true");
  EXPECT_NEAR(first->rect.h(), h1, 0.01);  // both at their start
  EXPECT_EQ(second->rect.h(), 0);
  f32 h2 = anim_content_height(second);
  EXPECT(h2 > 60);
  s.advance(100);
  f32 opening = (f32)bezier_ref(0.20, 0.50, 0.30, 1, 0.5);
  f32 closing = (f32)bezier_ref(0.32, 0, 0.76, 0.64, 2.0 / 3.0);
  EXPECT_NEAR(first->rect.h(), h1 * (1 - closing), 0.05);
  EXPECT_NEAR(second->rect.h(), h2 * opening, 0.05);
  EXPECT_NEAR(trigger3->parent->parent->rect.y0, y3 - h1 * closing + h2 * opening, 0.1);
  Element* chevron = trigger2->last;  // rotating to 180 degrees (transition-transform duration-200)
  REQUIRE(chevron->tag == Tag::Icon);
  EXPECT(chevron->style->transform.rotate > 0 && chevron->style->transform.rotate < 180);
  s.advance(100);
  EXPECT(!s.query_by_role(testing::Role::Region, "Product Information"));  // unmounted once closed
  EXPECT(!second->computed_style());
  EXPECT_NEAR(second->rect.h(), h2, 0.01);
  EXPECT_EQ(chevron->style->transform.rotate, 180.0f);
  EXPECT_EQ(find_attr(second, "--ui-accordion-content-height")->value, px_text(h2).str());
  // The content has settled. The trigger and its descendants can have a final transition tick.
  s.advance(1000.0 / 60);
  EXPECT_EQ(s.rt.wake_at(), 0);
  // collapsible: the open item closes too.
  s.click(trigger2);
  s.advance(200);
  EXPECT_EQ(s.query_all_by_role(testing::Role::Region).len, 0);
  EXPECT_NEAR(trigger3->parent->parent->rect.y0, y3 - h1, 0.1);
  // Arrow keys move the focus between the triggers.
  s.focus(trigger1);
  s.key(platform::Key::Down);
  EXPECT(s.doc.focus == trigger2);
  s.key(platform::Key::End);
  EXPECT(s.doc.focus == trigger3);
  s.key(platform::Key::Down);
  EXPECT(s.doc.focus == trigger1);
}

TEST(ui_anim_accordion_controlled_inplace_update_and_unmount_in_callback) {
  // Controlled Accordion backed by StateHandle<String>: both in-place mutation (deterministic
  // context-comparison freeze if context does not copy open) and set(String) (ASan heap UAF).
  for (u32 mode = 0; mode < 2; ++mode) {
    Screen s;
    route(s);
    s.mount(
        +[](const u32& m) -> Node* {
          StateHandle<String> open = use_state_with([] { return String("item-1"); });
          return components::Accordion({.collapsible = true,
                                        .value = open.get().str(),
                                        .on_value_change =
                                            [open, m](Str v) {
                                              if (m == 0)
                                                open.update([v](String& cur) {
                                                  cur.clear();
                                                  cur.append(v);
                                                });
                                              else open.set(String(v));
                                            }},
                                       components::AccordionItem({.value = "item-1"},
                                                                 components::AccordionTrigger({}, "First"),
                                                                 components::AccordionContent({}, "Body one")),
                                       components::AccordionItem({.value = "item-2"},
                                                                 components::AccordionTrigger({}, "Second"),
                                                                 components::AccordionContent({}, "Body two")));
        },
        mode);
    Element* first = s.get_by_role(testing::Role::Button, "First");
    Element* second = s.get_by_role(testing::Role::Button, "Second");
    EXPECT_EQ(find_attr(first, "aria-expanded")->value, "true");
    EXPECT_EQ(find_attr(second, "aria-expanded")->value, "false");
    s.click(second);
    EXPECT_EQ(find_attr(first, "aria-expanded")->value, "false");
    EXPECT_EQ(find_attr(second, "aria-expanded")->value, "true");
    EXPECT(s.query_by_role(testing::Role::Region, "Second") != nullptr);
    EXPECT(!s.query_by_role(testing::Role::Region, "First"));
  }

  // Synchronous unmount inside Accordion on_value_change (uncontrolled and controlled) and Collapsible on_open_change.
  for (u32 controlled = 0; controlled < 2; ++controlled) {
    struct Probe {
      Screen* screen;
      usize seen = 0;
      String value;
      bool controlled = false;
    } probe{nullptr, 0, {}, controlled != 0};
    Screen s;
    route(s);
    probe.screen = &s;
    s.mount(
        +[](Probe* const& p) -> Node* {
          Str second_val = fmt("item-%u", p->controlled ? 2u : 3u);
          return components::Accordion({.collapsible = true,
                                        .default_value = "item-1",
                                        .value = p->controlled ? overlay::Controlled<Str>(Str("item-1")) : overlay::Controlled<Str>(),
                                        .on_value_change =
                                            [p, marker = usize(313)](Str v) {
                                              p->screen->ui.unmount();
                                              p->seen = marker;
                                              p->value = String(v);
                                            }},
                                       components::AccordionItem({.value = "item-1"},
                                                                 components::AccordionTrigger({}, "First"),
                                                                 components::AccordionContent({}, "Body one")),
                                       components::AccordionItem({.value = second_val},
                                                                 components::AccordionTrigger({}, "Second"),
                                                                 components::AccordionContent({}, "Body two")));
        },
        &probe);
    s.click(s.get_by_role(testing::Role::Button, "Second"));
    EXPECT_EQ(probe.seen, 313u);
    EXPECT_EQ(probe.value.str(), controlled ? Str("item-2") : Str("item-3"));
    EXPECT(!s.query_by_role(testing::Role::Button, "Second"));
  }
  {
    struct Probe {
      Screen* screen;
      usize seen = 0;
      bool open = false;
    } probe{nullptr};
    Screen s;
    route(s);
    probe.screen = &s;
    s.mount(
        +[](Probe* const& p) -> Node* {
          return components::Collapsible({.on_open_change =
                   [p, marker = usize(317)](bool v) {
                     p->screen->ui.unmount();
                     p->seen = marker;
                     p->open = v;
                   }},
              components::CollapsibleTrigger({}, el(Tag::Button, "", "Toggle")),
              components::CollapsibleContent({}, "Inside"));
        },
        &probe);
    s.click(s.get_by_role(testing::Role::Button, "Toggle"));
    EXPECT_EQ(probe.seen, 317u);
    EXPECT(probe.open);
    EXPECT(!s.query_by_role(testing::Role::Button, "Toggle"));
  }
}

Node* Repos() {
  return div(
      "w-[350px] p-4",
      components::Collapsible({.classes = "flex flex-col gap-2"},
          div("flex items-center justify-between gap-4 px-4", el(Tag::H4, "text-sm font-semibold", "Starred"),
                 components::CollapsibleTrigger({},
                     components::Button({.variant = components::ButtonVariant::Ghost, .size = components::ButtonSize::Icon},
                                        icon("", icons::ChevronsUpDown))
                         ->aria("label", "Toggle"))),
          div("rounded-md border px-4 py-2 font-mono text-sm", "@ui/primitives"),
          components::CollapsibleContent({.classes = "flex flex-col gap-2 overflow-hidden "
                                                     "data-[state=closed]:animate-collapsible-up "
                                                     "data-[state=open]:animate-collapsible-down"},
                                         div("rounded-md border px-4 py-2 font-mono text-sm", "@ui/colors"),
                                         div("rounded-md border px-4 py-2 font-mono text-sm", "@stitches/react"))));
}

TEST(ui_anim_collapsible_height_variable) {
  Screen s({.animate = true});
  route(s);
  s.mount(Repos);
  EXPECT(!s.query_by_text("@ui/colors"));
  Element* toggle = s.get_by_role(testing::Role::Button, "Toggle");
  s.click(toggle);
  EXPECT_EQ(find_attr(toggle, "aria-expanded")->value, "true");
  Element* content = s.get_by_text("@ui/colors")->parent;
  EXPECT_EQ(find_attr(content, "data-slot")->value, "collapsible-content");
  EXPECT_EQ(content->rect.h(), 0);
  f32 h = anim_content_height(content);
  EXPECT(h > 40);
  EXPECT_EQ(find_attr(content, "--ui-collapsible-content-height")->value, px_text(h).str());
  s.advance(200);
  EXPECT_NEAR(content->rect.h(), h, 0.01);
  s.click(toggle);
  s.advance(100);
  EXPECT(content->rect.h() > 0 && content->rect.h() < h);
  s.advance(100);
  EXPECT(!s.query_by_text("@ui/colors"));
}

// A collapsible given `open` follows the parent: the trigger asks through on_open_change, and the
// content stays as the parent keeps it.
static u32 g_open_asks = 0;
static bool g_open_to = true;
static StateHandle<bool> g_open_kept;

Node* KeptOpen() {
  StateHandle<bool> kept = use_state(true);
  g_open_kept = kept;
  return div("w-[350px] p-4", components::Collapsible({.open = kept.get(),
                                      .on_open_change =
                                          [](bool to) {
                                            g_open_asks++;
                                            g_open_to = to;
                                          }},
                                     components::CollapsibleTrigger({}, components::Button({.variant = components::ButtonVariant::Ghost}, "Kept")),
                                     components::CollapsibleContent({}, div("px-4 py-2", "@ui/kept"))));
}

TEST(ui_anim_collapsible_open_follows_the_parent) {
  Screen s;
  route(s);
  g_open_asks = 0;
  s.mount(KeptOpen);
  Element* toggle = s.get_by_role(testing::Role::Button, "Kept");
  REQUIRE(toggle);
  EXPECT(s.query_by_text("@ui/kept"));
  EXPECT_EQ(find_attr(toggle, "aria-expanded")->value, "true");
  s.click(toggle);
  EXPECT(g_open_asks == 1 && !g_open_to);
  EXPECT(s.query_by_text("@ui/kept"));
  EXPECT_EQ(find_attr(toggle, "aria-expanded")->value, "true");
  // The parent closes it: the content goes.
  g_open_kept.set(false);
  s.act();
  EXPECT(!s.query_by_text("@ui/kept"));
  EXPECT_EQ(find_attr(toggle, "aria-expanded")->value, "false");
}

// Keyboard focus moves immediately, including when animations are enabled.
Node* TwoButtons() {
  return div("flex items-center gap-4 bg-white p-8", components::Button({.size = components::ButtonSize::Xs}, "First"),
                components::Button({.size = components::ButtonSize::Sm}, "Second"));
}

TEST(ui_anim_focus_ring_pixels) {
  Screen s({.viewport = {400, 120}, .pixels = true, .animate = true});
  route(s);
  s.mount(TwoButtons);
  Element* a = s.get_by_role(testing::Role::Button, "First");
  Element* b = s.get_by_role(testing::Role::Button, "Second");
  auto left_of = [&](Element* el) {
    Rect r = s.box(el);
    return s.pixel((i32)floorf(r.x0) - 1, (i32)((r.y0 + r.y1) * 0.5f));
  };
  EXPECT(near_color(left_of(a), rgb(0xffffff), 1));
  s.tab();
  REQUIRE(s.doc.focus == a);
  EXPECT(near_color(left_of(a), rgb(0x3b82f6), 3));
  s.tab();
  REQUIRE(s.doc.focus == b);
  EXPECT(near_color(left_of(b), rgb(0x3b82f6), 3));
  EXPECT(near_color(left_of(a), rgb(0xffffff), 1));
}

// ---------------------------------------------------------------------------------------------
// Review regressions

// Exit-only animations (no enter animation): keyframes, a transition listed only while closed, and
// a delayed transition reopened during its delay. Reopening cancels the exit: nothing reports, the
// content stays, and the next close animates out again and reports once.
constexpr Str kExitOnly[] = {
    "h-10 w-10 bg-black data-[state=closed]:animate-out data-[state=closed]:fade-out-0 duration-300",
    "h-10 w-10 bg-black data-[state=closed]:transition-opacity data-[state=closed]:opacity-0",
    "h-10 w-10 bg-black transition-opacity delay-300 duration-300 data-[state=closed]:opacity-0",
};
constexpr f64 kExitOnlyMs[] = {300, 150, 600};  // the exit's length
constexpr f64 kReopenMs[] = {150, 75, 150};     // when it reopens (the third: during its delay)

struct ExitOnlyProps {
  bool open = false;
  u32 variant = 0;
};

Node* ExitOnlyPanel(const ExitOnlyProps& p) {
  PresenceState pr = use_presence(p.open, [] { g_exits++; });
  if (!pr.mounted) return nullptr;
  return div(kExitOnly[p.variant])->data("state", pr.open ? Str("open") : Str("closed"))->ref(pr.ref)->test_id("panel");
}

static StateHandle<bool> g_exit_open;
static u32 g_exit_variant = 0;

Node* ExitOnlyHost() {
  g_exit_open = use_state(true);
  return div("p-8", component(ExitOnlyPanel, ExitOnlyProps{.open = g_exit_open.get(), .variant = g_exit_variant}));
}

TEST(ui_anim_presence_reopen_cancels_an_exit_without_enter) {
  for (u32 v = 0; v < IW_COUNT(kExitOnly); v++) {
    Screen s({.animate = true});
    route(s);
    g_exit_variant = v;
    g_exits = 0;
    s.mount(ExitOnlyHost);
    Element* el = by_id(s, "panel");
    g_exit_open.set(false);
    s.act();
    REQUIRE(s.query_by_test_id("panel") == el && anim_running(el));
    s.advance(kReopenMs[v]);
    g_exit_open.set(true);  // back before the exit ended
    s.act();
    s.advance(100);
    EXPECTF(s.query_by_test_id("panel") == el && g_exits == 0, "variant %u: reopened content gone or reported (%u exits)", v,
            g_exits);
    g_exit_open.set(false);  // closing again animates out again, then reports once
    s.act();
    EXPECTF(s.query_by_test_id("panel") == el, "variant %u: the second close did not animate", v);
    s.advance(kExitOnlyMs[v] + 50);
    EXPECTF(!s.query_by_test_id("panel") && g_exits == 1, "variant %u: %u exits after the second close", v, g_exits);
  }
}

// Infinite animations that never paint ask for no frames: a spinner shown inside a display: none
// ancestor (an aside hidden below md), one inside sr-only content. The aside shown (a wider
// window) starts it.
static StateHandle<bool> g_sync;

Node* HiddenSync() {
  g_sync = use_state(false);
  return div("flex",
                el(Tag::Aside, "hidden md:flex",
                      div(g_sync.get() ? Str("flex") : Str("hidden"), icon("size-4 animate-spin", icons::Loader2)->test_id("sync"))),
                el(Tag::Span, "sr-only", icon("size-4 animate-spin", icons::Loader2)), div("h-10 w-10 bg-black"));
}

TEST(ui_anim_no_frames_for_infinite_animations_that_never_paint) {
  Screen s({.viewport = {600, 400}, .animate = true});
  route(s);
  s.mount(HiddenSync);
  s.advance(100);
  EXPECT_EQ(s.rt.anim_wake_at(), 0);  // the sr-only spinner
  g_sync.set(true);  // shown inside the hidden aside
  s.act();
  EXPECT_EQ(s.rt.anim_wake_at(), 0);
  u64 frame = s.rt.stats.frame;
  s.advance(1000);
  EXPECT_EQ(s.rt.stats.frame, frame);
  s.resize({1000, 400});  // md: the aside shows, its spinner turns
  EXPECT(s.rt.anim_wake_at() != 0);
  s.advance(250);
  EXPECT_NEAR(by_id(s, "sync")->style->transform.rotate, 90, 1);
}

// A burst of transitions (a card's 300 lines following its color) ends while a spinner keeps
// animating: the records go back to the heap instead of staying pooled.
static StateHandle<bool> g_card_on;

Node* BigCard() {
  g_card_on = use_state(false);
  return div("p-4", icon("size-4 animate-spin", icons::Loader2),
                div("transition-colors duration-200 text-black data-[on=true]:text-red-500",
                       repeat(300, [&](u32 i) { return el(Tag::P, "", "Line")->key(i); }))
                    ->data("on", g_card_on.get() ? Str("true") : Str("false")));
}

TEST(ui_anim_pool_shrinks_while_other_animations_run) {
  Screen s({.viewport = {800, 9000}, .animate = true});
  route(s);
  s.mount(BigCard);
  s.advance(100);
  u64 base = s.rt.stats.anim.bytes;
  g_card_on.set(true);
  s.act();
  EXPECT(s.rt.stats.anim.elements > 300);
  u64 peak = s.rt.stats.anim.bytes;
  s.advance(300);
  EXPECT_EQ(s.rt.stats.anim.elements, 1);  // the spinner
  u64 after = s.rt.stats.anim.bytes;
  EXPECTF(after < base + 64 * 1024, "%llu bytes held after the burst (%llu before it, %llu at its peak)",
          (unsigned long long)after, (unsigned long long)base, (unsigned long long)peak);
  if (test::verbose())
    printf("  anim: a burst of 600 followers held %llu bytes at its peak (%llu per follower), %llu after it\n",
           (unsigned long long)peak, (unsigned long long)((peak - base) / 600), (unsigned long long)after);
}

// Keyframes that hold a value ask for no frames while they hold it: caret-blink holds 30% + 30% of
// its 1.25 s cycle, ping its last 25%.
Node* CaretBlink() { return div("p-4", div("h-5 w-px bg-black animate-caret-blink")->test_id("caret")); }
Node* PingDot() {
  return div("p-4", el(Tag::Span, "relative flex size-3",
                             el(Tag::Span, "absolute inline-flex h-full w-full animate-ping rounded-full bg-sky-400"),
                             el(Tag::Span, "relative inline-flex size-3 rounded-full bg-sky-500")));
}
Node* PingReverse() {
  return div("p-4", el(Tag::Span, "relative flex size-3",
                             el(Tag::Span, "absolute inline-flex h-full w-full animate-ping direction-reverse rounded-full bg-sky-400")
                                 ->test_id("ping")));
}

u64 frames_per_cycle(Node* (*fn)(), f64 cycle_ms) {
  Screen s({.animate = true});
  route(s);
  s.mount(fn);
  s.advance(cycle_ms);
  u64 f0 = s.rt.stats.frame;
  s.advance(4 * cycle_ms);
  return (s.rt.stats.frame - f0) / 4;
}

TEST(ui_anim_constant_keyframe_stretches_sleep) {
  u64 caret = frames_per_cycle(CaretBlink, 1250);  // 75 frames per cycle at 60 Hz
  EXPECTF(caret <= 34, "caret-blink: %llu frames per 1.25 s cycle", (unsigned long long)caret);
  u64 ping = frames_per_cycle(PingDot, 1000);  // 60 frames per cycle
  EXPECTF(ping <= 48, "ping: %llu frames per 1 s cycle", (unsigned long long)ping);
  u64 reverse = frames_per_cycle(PingReverse, 1000);  // the hold comes first in each cycle
  EXPECTF(reverse <= 48, "ping reversed: %llu frames per 1 s cycle", (unsigned long long)reverse);
  // The values during the stretches.
  Screen s({.animate = true});
  route(s);
  s.mount(CaretBlink);
  Element* caret_el = by_id(s, "caret");
  s.advance(1250 * 0.35);
  EXPECT_EQ(caret_el->style->opacity, 0.0f);
  s.advance(1250 * 0.5);  // 85%
  EXPECT_EQ(caret_el->style->opacity, 1.0f);
  s.advance(1250 * 0.25);  // 10% of the next cycle: fading out
  EXPECT(caret_el->style->opacity > 0 && caret_el->style->opacity < 1);
  // Reversed, ping starts its cycle with the hold (scale 2, transparent) and then shrinks in.
  Screen r({.animate = true});
  route(r);
  r.mount(PingReverse);
  Element* ping_el = by_id(r, "ping");
  r.advance(100);
  EXPECT(ping_el->style->opacity == 0.0f && ping_el->style->transform.scale_x == 2.0f);
  r.advance(500);
  EXPECT(ping_el->style->opacity > 0 && ping_el->style->transform.scale_x < 2.0f);
}

TEST(ui_anim_preset_fade_hold_wakes_then_completes_once) {
  Screen s({.animate = true});
  route(s);
  s.mount([]() {
    return div("size-8 bg-black animate-out fade-out-0 ease-linear duration-1000")->test_id("fade");
  });
  Element* el = by_id(s, "fade");
  u32 calls = 0;
  REQUIRE(anim_on_idle(&s.doc, el, [&calls] { ++calls; }));
  const u64 start = s.clock;
  EXPECT_EQ(s.rt.wake_at(), start + 250'000'000);
  s.advance(250);
  EXPECT_EQ(el->style->opacity, 1.0f);
  EXPECT_EQ(s.rt.wake_at(), s.clock + kAnimFrameNs);
  s.advance(375);
  EXPECT_NEAR(el->style->opacity, 0.5, 0.001);
  s.advance(374);
  EXPECT_EQ(calls, 0);
  s.advance(1);
  EXPECT_EQ(calls, 1);
  EXPECT_EQ(s.rt.wake_at(), 0);
  s.advance(1000);
  EXPECT_EQ(calls, 1);
}

TEST(ui_anim_preset_travel_hold_follows_iteration_direction) {
  Screen s({.animate = true});
  route(s);
  s.mount([]() {
    return div("size-8 bg-black animate-[enter_1s_linear_2_alternate] slide-in-from-top-4")->test_id("slide");
  });
  Element* el = by_id(s, "slide");
  const u64 start = s.clock;
  s.advance(800);
  EXPECT_NEAR(el->style->transform.translate_y.px, 0, 0.001);
  EXPECT_EQ(s.rt.wake_at(), start + 1'000'000'000);
  s.advance(200);  // reverse iteration starts at the resting pose
  EXPECT_EQ(s.rt.wake_at(), start + 1'200'000'000);
  s.advance(600);
  EXPECT_NEAR(el->style->transform.translate_y.px, -8, 0.001);
}

TEST(ui_anim_preset_hold_does_not_skip_other_motion) {
  Screen s({.animate = true});
  route(s);
  s.mount([]() {
    return div("size-8 bg-black animate-out fade-out-0 zoom-out-50 ease-linear duration-1000")->test_id("zoom");
  });
  EXPECT_EQ(s.rt.wake_at(), s.clock + kAnimFrameNs);
  s.advance(125);
  Element* el = by_id(s, "zoom");
  EXPECT_EQ(el->style->opacity, 1.0f);
  EXPECT_NEAR(el->style->transform.scale_x, 0.9375, 0.001);

  Screen curved({.animate = true});
  route(curved);
  curved.mount([]() {
    return div("size-8 bg-black animate-out fade-out-0 ease-[cubic-bezier(0,1,0,1)] duration-1000")->test_id("curve");
  });
  EXPECT(curved.rt.wake_at() < curved.clock + 100'000'000);
  curved.advance(100);  // the eased clock has already passed one quarter
  EXPECT(by_id(curved, "curve")->style->opacity < 0.5f);
}

TEST(ui_anim_preset_matching_endpoints_sleep_until_completion) {
  Screen s({.animate = true});
  route(s);
  s.mount([]() {
    return div("size-8 bg-black opacity-50 animate-[exit_1s_ease_3_alternate] fade-out-50")->test_id("still");
  });
  Element* el = by_id(s, "still");
  EXPECT_EQ(el->style->opacity, 0.5f);
  EXPECT_EQ(s.rt.wake_at(), s.clock + 3'000'000'000);
  s.advance(3000);
  EXPECT(!anim_running(el));
  EXPECT_EQ(s.rt.wake_at(), 0);
}

TEST(ui_anim_preset_default_exit_deadline) {
  Screen s({.animate = true});
  route(s);
  s.mount([]() {
    return div("size-8 bg-black animate-out fade-out-0 duration-1000")->test_id("fade");
  });
  Element* el = by_id(s, "fade");
  u32 calls = 0;
  REQUIRE(anim_on_idle(&s.doc, el, [&calls] { ++calls; }));
  // The default exit curve reaches 25% eased progress at 43.67418% of the duration.
  EXPECT_NEAR((f64)(s.rt.wake_at() - s.clock), 436'741'802, 100);
  s.advance(436);
  EXPECT_EQ(el->style->opacity, 1.0f);
  s.advance(64);
  EXPECT(el->style->opacity < 1 && el->style->opacity > 0);
  s.advance(499);
  EXPECT_EQ(calls, 0);
  s.advance(1);
  EXPECT_EQ(calls, 1);
  EXPECT_EQ(s.rt.wake_at(), 0);
  s.advance(1000);
  EXPECT_EQ(calls, 1);
}

TEST(ui_anim_preset_default_entrance_reversed_deadline) {
  Screen s({.animate = true});
  route(s);
  s.mount([]() {
    return div("size-8 bg-black animate-in slide-in-from-top-4 duration-1000 direction-reverse")->test_id("slide");
  });
  Element* el = by_id(s, "slide");
  // Reversing reflects the entrance's travel boundary around the end of the iteration.
  EXPECT_NEAR((f64)(s.rt.wake_at() - s.clock), 562'830'530, 100);
  s.advance(560);
  EXPECT_EQ(el->style->transform.translate_y.px, 0.0f);
  s.advance(100);
  EXPECT(el->style->transform.translate_y.px < 0);
}

// A listener whose call is already queued (the element's transition was cancelled by a style
// change) is dropped when its element is destroyed before the next tick: here by a layout effect
// of the same frame, as presence content unmounting.
static StateHandle<u32> g_fade_phase;
static u32 g_idle_calls = 0;
static bool g_fade_remove = false;

Node* Fading() {
  g_fade_phase = use_state(0u);
  StateHandle<u32> ph = g_fade_phase;
  u32 phase = ph.get();  // 0: shown, 1: fading out, 2: back (cancels the fade), 3: removed
  use_layout_effect(
      [ph, phase] {
        if (phase == 2 && g_fade_remove) ph.set(3);
      },
      phase);
  return div("p-4", phase < 3 ? div(phase == 1 ? Str("h-10 w-10 bg-black opacity-0 transition-opacity duration-300")
                                                     : Str("h-10 w-10 bg-black"))
                                       ->test_id("fading")
                                 : nullptr);
}

TEST(ui_anim_queued_listener_dropped_with_its_element) {
  Screen s({.animate = true});
  route(s);
  g_fade_remove = true;
  s.mount(Fading);
  Element* el = by_id(s, "fading");
  g_fade_phase.set(1);
  s.act();
  REQUIRE(anim_running(el));
  g_idle_calls = 0;
  EXPECT(anim_on_idle(&s.doc, el, [] { g_idle_calls++; }));
  s.advance(50);
  g_fade_phase.set(2);  // cancels the transition (the call is queued), then removes the element
  s.act();
  EXPECT(!s.query_by_test_id("fading"));
  s.advance(100);
  EXPECT_EQ(g_idle_calls, 0);
  // Kept, the queued call runs at the next tick.
  g_fade_remove = false;
  g_fade_phase.set(0);
  s.act();
  Element* again = by_id(s, "fading");
  g_fade_phase.set(1);
  s.act();
  EXPECT(anim_on_idle(&s.doc, again, [] { g_idle_calls++; }));
  g_fade_phase.set(2);
  s.act();
  EXPECT_EQ(g_idle_calls, 0);
  s.advance(20);
  EXPECT_EQ(g_idle_calls, 1);
}

// A child created while its parent's color transitions inherits the animated color (CSS inherits
// computed values, which are the animated ones), and follows it to the end.
static StateHandle<bool> g_glow;
static StateHandle<u32> g_items;

Node* GrowingList() {
  g_glow = use_state(false);
  g_items = use_state(1u);
  return div("p-4", div("transition-colors duration-500 ease-linear text-black data-[glow=true]:text-white",
                              repeat(g_items.get(), [&](u32 i) { return el(Tag::P, "", "Item")->key(i); }))
                           ->data("glow", g_glow.get() ? Str("true") : Str("false"))
                           ->test_id("list"));
}

TEST(ui_anim_new_children_inherit_the_animated_color) {
  Screen s({.animate = true});
  route(s);
  s.mount(GrowingList);
  Element* list = by_id(s, "list");
  g_glow.set(true);
  s.act();
  s.advance(250);
  Color mid = list->style->text.color;
  REQUIRE(!(mid == rgb(0xffffff)) && !(mid == rgb(0x000000)));
  g_items.set(2);  // a new item halfway
  s.act();
  Element* item = list->last;
  REQUIRE(item && item->first);
  EXPECT(item->style->text.color == mid);
  EXPECT(item->first->style->text.color == mid);  // its text
  s.advance(250);
  EXPECT(item->style->text.color == rgb(0xffffff) && item->first->style->text.color == rgb(0xffffff));
  EXPECT(!item->computed_style() && !list->computed_style());
}

// ---------------------------------------------------------------------------------------------
// Shared animated styles

static StateHandle<u32> g_rows_on;     // bit i: row i is on
static StateHandle<u32> g_rows_count;  // rows mounted
static const Str kRowIds[] = {"row0", "row1", "row2", "row3", "row4", "row5", "row6", "row7"};

Node* SharedRows() {
  g_rows_on = use_state(0u);
  g_rows_count = use_state(8u);
  u32 on = g_rows_on.get();
  return div("flex flex-col gap-1 p-2", repeat(g_rows_count.get(), [&](u32 i) {
    return div("h-4 w-20 bg-white transition-colors duration-200 ease-linear data-[on=true]:bg-black")
        ->data("on", on & (1u << i) ? Str("true") : Str("false"))
        ->test_id(kRowIds[i])
        ->key(i);
  }));
}

// Rows that change together animate identically: one animated style for all of them. A row that
// turns back takes a copy and reverses on its own, a row that goes leaves the others running, and
// when they end nothing is held.
TEST(ui_anim_identical_animations_share_a_body) {
  Screen s({.animate = true});
  route(s);
  s.mount(SharedRows);
  Element* rows[8];
  for (u32 i = 0; i < 8; i++) rows[i] = by_id(s, kRowIds[i]);
  Color white = rows[0]->style->background;
  g_rows_on.set(0xFF);
  s.act();
  EXPECT_EQ(s.rt.stats.anim.elements, 8);
  EXPECT_EQ(s.rt.stats.anim.bodies, 1);
  for (u32 i = 1; i < 8; i++) EXPECT(rows[i]->style == rows[0]->style);
  s.advance(100);
  Color mid = rows[0]->style->background;
  EXPECT(mid.r > 40 && mid.r < 215 && mid.r == mid.g);  // on the way (Oklab: about 99)
  g_rows_on.set(0xFF & ~(1u << 3));  // row 3 turns back halfway
  s.act();
  EXPECT_EQ(s.rt.stats.anim.bodies, 2);
  EXPECT(rows[3]->style != rows[0]->style && rows[0]->style == rows[7]->style);
  EXPECT(rows[3]->style->background == mid);  // from where it is
  g_rows_count.set(6);  // rows 6 and 7 go mid-flight
  s.act();
  EXPECT_EQ(s.rt.stats.anim.elements, 6);
  s.advance(50);
  Color back = rows[3]->style->background, on = rows[0]->style->background;
  EXPECT(back.r > mid.r && on.r < mid.r);  // row 3 lightens again, the others darken on
  for (u32 i = 1; i < 6; i++)
    if (i != 3) EXPECT(rows[i]->style == rows[0]->style);
  s.advance(60);  // the reversal took half the time (CSS shortens it), the rest end on time
  EXPECT_EQ(s.rt.stats.anim.elements, 0);
  EXPECT_EQ(s.rt.stats.anim.bodies, 0);
  EXPECT(rows[3]->style->background == white && rows[0]->style->background == rgb(0x000000));
  for (u32 i = 0; i < 6; i++) EXPECT(!rows[i]->computed_style());
}

Node* TwinSpinners() {
  return div("", icon("size-6 animate-spin", icons::Loader2)->test_id("spin-a"), div("h-[2000px]"),
                icon("size-6 animate-spin", icons::Loader2)->test_id("spin-b"));
}

// Two spinners started together share their animated style; the one below the viewport is not
// marked (nothing repaints it) and asks for no frames.
TEST(ui_anim_shared_spinner_off_screen_is_not_marked) {
  Screen s({.viewport = {400, 300}, .animate = true});
  route(s);
  s.mount(TwinSpinners);
  s.advance(100);
  EXPECT_EQ(s.rt.stats.anim.elements, 2);
  EXPECT_EQ(s.rt.stats.anim.bodies, 1);
  EXPECT_EQ(s.rt.stats.anim.offscreen, 1);
  EXPECT_EQ(s.rt.stats.anim.written, 1);
  EXPECT_NEAR(by_id(s, "spin-a")->style->transform.rotate, 36, 0.01);
}

static u32 g_twin_exits = 0;
static StateHandle<bool> g_twin_a, g_twin_b;

struct TwinProps {
  bool open = false;
  Str id;
};

Node* Twin(const TwinProps& p) {
  PresenceState pr = use_presence(p.open, [] { g_twin_exits++; });
  if (!pr.mounted) return nullptr;
  return div("h-10 w-10 bg-black data-[state=closed]:animate-out fade-out-0 duration-200")
      ->data("state", pr.open ? Str("open") : Str("closed"))
      ->ref(pr.ref)
      ->test_id(p.id);
}

Node* Twins() {
  g_twin_a = use_state(true);
  g_twin_b = use_state(true);
  return div("p-4", component(Twin, TwinProps{.open = g_twin_a.get(), .id = "twin-a"}),
                component(Twin, TwinProps{.open = g_twin_b.get(), .id = "twin-b"}));
}

// Presence exits of identical content share a body but wait each for itself: one reopened mid-exit
// stays (its own body), the other unmounts when its exit ends.
TEST(ui_anim_presence_exits_share_a_body) {
  Screen s({.animate = true});
  route(s);
  g_twin_exits = 0;
  s.mount(Twins);
  Element* a = by_id(s, "twin-a");
  Element* b = by_id(s, "twin-b");
  g_twin_a.set(false);
  g_twin_b.set(false);
  s.act();
  EXPECT_EQ(s.rt.stats.anim.bodies, 1);
  EXPECT(a->style == b->style && anim_running(a) && anim_running(b));
  s.advance(100);
  EXPECT(b->style->opacity > 0 && b->style->opacity < 1);
  g_twin_a.set(true);  // a comes back
  s.act();
  EXPECT(a->style != b->style);
  s.advance(100);  // b's exit ends: b unmounts, a stays
  EXPECT(!s.query_by_test_id("twin-b"));
  EXPECT(s.query_by_test_id("twin-a") == a);
  EXPECT_EQ(g_twin_exits, 1);
  EXPECT_EQ(a->style->opacity, 1.0f);
  EXPECT_EQ(s.rt.wake_at(), 0);
}

// ---------------------------------------------------------------------------------------------
// Benchmarks

static StateHandle<bool> g_many;

Node* ManyTransitions() {
  g_many = use_state(false);
  Str on = g_many.get() ? Str("true") : Str("false");
  return div("flex flex-wrap gap-1 p-2", repeat(1000, [&](u32 i) {
    return div("size-5 rounded-sm bg-red-500 transition-[color,background-color,transform] duration-1000 ease-linear "
                  "data-[on=true]:translate-x-1 data-[on=true]:bg-blue-500")
        ->data("on", on)
        ->key(i);
  }));
}

TEST(ui_anim_bench_1000_transitions) {
  Screen s({.viewport = {1280, 900}, .animate = true});
  s.rt.options.stage_times = true;
  route(s);
  s.mount(ManyTransitions);
  g_many.set(true);
  u64 a0 = heap_alloc_count();
  s.act();  // the style change: 1000 elements start two transitions each
  f64 start_ms = s.rt.stats.total_ms, start_style_ms = s.rt.stats.style_ms;
  EXPECT_EQ(s.rt.stats.anim.elements, 1000);
  EXPECT_EQ(s.rt.stats.anim.transitions, 2000);
  u64 bytes = s.rt.stats.anim.bytes;
  u64 start_allocs = heap_alloc_count() - a0;
  EXPECT(start_allocs < 300);  // records in blocks, one shared body: not one allocation per element
  EXPECT(bytes < 256 * 1024);
  s.advance(1000.0 / 60);  // (the first frame grows the paint arrays to a thousand damage rects)
  // Frames in the middle: every element moves and changes color.
  f64 total = 0, anim = 0, paint = 0;
  u32 frames = 0;
  u64 a1 = heap_alloc_count();
  for (u32 i = 0; i < 30; i++) {
    s.advance(1000.0 / 60);
    total += s.rt.stats.total_ms;
    anim += s.rt.stats.anim_ms;
    paint += s.rt.stats.paint_ms;
    frames++;
    EXPECT(s.rt.stats.style.visited == 0 && s.rt.stats.layout.runs == 0);
  }
  u64 frame_allocs = heap_alloc_count() - a1;
  EXPECT_EQ(s.rt.stats.anim.written, 1000);
  EXPECT_EQ(frame_allocs, 0);  // steady state: no heap allocation per frame
  s.advance(1000);
  EXPECT_EQ(s.rt.stats.anim.elements, 0);
  // Done: the pool keeps a few records, the rest went back to the heap.
  u64 after = s.rt.stats.anim.bytes;
  EXPECT(after < 64 * 1024);
  if (test::verbose())
    printf("  anim bench: 1000 elements x 2 transitions (color, transform): start frame %.3f ms (style %.3f, %llu allocs),\n"
           "    per frame %.3f ms (animations %.3f, paint %.3f), %llu bytes held (%.0f per animated element), %llu after\n",
           start_ms, start_style_ms, (unsigned long long)start_allocs, total / frames, anim / frames, paint / frames,
           (unsigned long long)bytes, (f64)bytes / 1000, (unsigned long long)after);
}

// The 1000 elements turn back halfway: every transition retargets (reverses) in one style pass.
TEST(ui_anim_bench_1000_retargets) {
  Screen s({.viewport = {1280, 900}, .animate = true});
  route(s);
  s.mount(ManyTransitions);
  u64 retarget_allocs = 0;
  f64 retarget_ms = 1e9;
  for (u32 round = 0; round < 3; round++) {
    g_many.set(true);
    s.act();
    s.advance(500);
    g_many.set(false);
    u64 a0 = heap_alloc_count();
    s.act();
    if (round) retarget_allocs = max(retarget_allocs, heap_alloc_count() - a0);  // (round 0 warms up)
    retarget_ms = min(retarget_ms, s.rt.stats.style_ms);
    EXPECT_EQ(s.rt.stats.anim.transitions, 2000);
    s.advance(1000);
    EXPECT_EQ(s.rt.stats.anim.elements, 0);
  }
  EXPECT(retarget_allocs < 50);
  if (test::verbose())
    printf("  anim bench: 1000 elements x 2 transitions turned back halfway: style pass %.3f ms, %llu allocs\n", retarget_ms,
           (unsigned long long)retarget_allocs);
}

// A theme switch over 2000 elements that list color transitions: nothing animates (the runtime
// snaps the frame's changes), so the animations add next to nothing to the style pass.
Node* ThemedRows() {
  return div("flex flex-col p-2 bg-background", repeat(2000, [&](u32 i) {
    return div("h-6 border-b px-2 text-sm text-foreground transition-colors hover:bg-accent bg-card", fmt("Row %u", i))
        ->key(i);
  }));
}

TEST(ui_anim_bench_theme_switch) {
  Screen s({.viewport = {800, 600}, .animate = true});
  route(s);
  s.mount(ThemedRows);
  f64 best = 1e9;
  u64 allocs = 0;
  for (u32 round = 0; round < 4; round++) {
    s.rt.theme.set_mode(round % 2 ? ThemeMode::Light : ThemeMode::Dark);
    u64 a0 = heap_alloc_count();
    s.act();
    if (round > 1) allocs = max(allocs, heap_alloc_count() - a0);
    best = min(best, s.rt.stats.style_ms);
    EXPECT_EQ(s.rt.stats.anim.elements, 0);
  }
  if (test::verbose())
    printf("  anim bench: theme switch over 2000 rows with transition-colors: style pass %.3f ms, %llu allocs\n", best,
           (unsigned long long)allocs);
}

Node* BusySpinner() {
  return div("flex flex-col gap-1 p-2", icon("size-6 animate-spin", icons::Loader2)->test_id("spin"),
                repeat(2000, [&](u32 i) {
                  return div("flex h-6 items-center gap-2 border-b px-2 text-sm", fmt("Row %u", i), icon("size-4", icons::Check))
                      ->key(i);
                }));
}

TEST(ui_anim_bench_spinner_on_a_busy_screen) {
  Screen s({.viewport = {1280, 900}, .pixels = true, .animate = true});
  s.rt.options.stage_times = true;
  route(s);
  s.mount(BusySpinner);
  s.advance(100);
  f64 total = 0, paint = 0, anim = 0;
  u64 damage = 0;
  u32 quads = 0, frames = 0, visited = 0;
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 60; i++) {
    s.advance(1000.0 / 60);
    total += s.rt.stats.total_ms;
    paint += s.rt.stats.paint_ms;
    anim += s.rt.stats.anim_ms;
    damage = max(damage, s.rt.stats.paint.damage_px);
    quads = max(quads, s.rt.stats.paint.quads);
    visited = max(visited, s.rt.stats.paint.visited);
    frames++;
  }
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  // Only the spinner repaints: its rotated box (24 px: 34 px across at 45 degrees, with the
  // antialiased fringe), which touches the first row's top edge.
  EXPECT(damage <= 40 * 40);
  EXPECT(quads <= 8);
  EXPECT(visited < 20);
  if (test::verbose())
    printf("  anim bench: a spinner over 2000 rows: %.3f ms per frame (animations %.4f, paint %.3f), damage <= %llu px, "
           "<= %u quads, <= %u elements visited\n",
           total / frames, anim / frames, paint / frames, (unsigned long long)damage, quads, visited);
}

// A filter hides 2000 nested rows, then clears: 2000 subtrees displayed again in one style pass.
// What the animations add to that pass stays linear in the rows shown.
static StateHandle<bool> g_filtered;

Node* FilteredRows() {
  g_filtered = use_state(false);
  bool f = g_filtered.get();
  return div("flex flex-col p-2", repeat(2000, [&](u32 i) {
    return div("pl-px",
                  div("pl-px", div("pl-px", div(f ? Str("hidden") : Str("flex h-6 items-center gap-2 px-2 text-sm"),
                                                         fmt("Row %u", i)))))
        ->key(i);
  }));
}

TEST(ui_anim_bench_2000_rows_shown_again) {
  Screen s({.viewport = {800, 600}, .animate = true});
  s.rt.options.stage_times = true;
  route(s);
  s.mount(FilteredRows);
  f64 hide = 1e9, show = 1e9;
  for (u32 round = 0; round < 3; round++) {
    g_filtered.set(true);
    s.act();
    hide = min(hide, s.rt.stats.style_ms);
    u64 probes = iw_test_shown_slots;
    g_filtered.set(false);
    s.act();
    probes = iw_test_shown_slots - probes;
    EXPECTF(probes >= 1999 && probes <= 2000 * 32, "examined %llu shown-set slots", (unsigned long long)probes);
    if (test::verbose()) printf("  shown-set slots examined: %llu\n", (unsigned long long)probes);
    show = min(show, s.rt.stats.style_ms);
  }
  if (test::verbose())
    printf("  anim bench: 2000 nested rows shown again: style pass %.3f ms (hiding them: %.3f ms)\n", show, hide);
}

TEST(ui_anim_extreme_durations_and_nonfinite_times) {
  Document doc;
  Element el;
  el.rect = {0, 0, 100, 40};
  doc.root = &el;
  doc.frame = 1;
  doc.viewport = {400, 300};

  const f32 kNan = __builtin_nanf("");
  const f32 kInf = __builtin_huge_valf();

  // 1. Huge finite iterations * duration_ms and huge delay_ms (positive and negative).
  Style base;
  base.background = rgb(0xFF0000);
  Style kf_huge = base;
  kf_huge.animation.name = AnimationName::Spin;
  kf_huge.animation.iterations = 10000;
  kf_huge.animation.duration_ms = 1e15f;
  kf_huge.animation.delay_ms = 1e20f;
  el.computed_style_ref() = &kf_huge;
  anim_tick(&doc, 1000000ull, false);
  anim_style_changed(&doc, &el, &base);
  anim_tick(&doc, 2000000ull, false);
  u64 wake = anim_next_change(&doc);
  EXPECT(wake == 0 || wake >= 2000000ull);

  // Huge negative delay_ms and non-finite keyframe duration/delay.
  Style kf_neg = kf_huge;
  kf_neg.animation.delay_ms = -1e20f;
  el.computed_style_ref() = &kf_neg;
  anim_style_changed(&doc, &el, &kf_huge);
  anim_tick(&doc, 3000000ull, false);

  Style kf_nan = base;
  kf_nan.animation.name = AnimationName::Pulse;
  kf_nan.animation.iterations = 2;
  kf_nan.animation.duration_ms = kNan;
  kf_nan.animation.delay_ms = kInf;
  el.computed_style_ref() = &kf_nan;
  anim_style_changed(&doc, &el, &kf_neg);
  anim_tick(&doc, 4000000ull, false);
  EXPECT(anim_next_change(&doc) <= (u64)INT64_MAX);

  // 2. Huge / non-finite transition_ms & transition_delay_ms on color and box-shadow near INT64_MAX.
  Shadow s0;
  s0.blur = 2;
  s0.color = rgba(0x00000040);
  Shadow s1;
  s1.blur = 12;
  s1.color = rgba(0x0000FFB4);
  ShadowList sl0 = {&s0, 1};
  ShadowList sl1 = {&s1, 1};

  Style tr_cur[2] = {base, base};
  tr_cur[0].shadows = &sl0;
  tr_cur[0].transition_props = TransitionBackground | TransitionShadow;
  u32 cur_slot = 0;
  el.computed_style_ref() = &tr_cur[cur_slot];
  anim_style_changed(&doc, &el, &kf_nan);

  const f32 bad_ms[] = {1e20f, -1e20f, kNan, kInf, -kInf};
  u64 near_max = (u64)INT64_MAX - 1000000ull;
  for (u32 i = 0; i < IW_COUNT(bad_ms); i++) {
    u32 next_slot = 1 - cur_slot;
    tr_cur[next_slot] = tr_cur[cur_slot];
    tr_cur[next_slot].background = i % 2 ? rgb(0x00FF00) : rgb(0x0000FF);
    tr_cur[next_slot].shadows = i % 2 ? &sl0 : &sl1;
    tr_cur[next_slot].transition_ms = bad_ms[i];
    tr_cur[next_slot].transition_delay_ms = bad_ms[(i + 1) % IW_COUNT(bad_ms)];
    anim_tick(&doc, near_max + i * 100ull, false);
    el.computed_style_ref() = &tr_cur[next_slot];
    anim_style_changed(&doc, &el, &tr_cur[cur_slot]);
    cur_slot = next_slot;
    anim_tick(&doc, near_max + i * 100ull + 50ull, false);
    u64 d = anim_next_change(&doc);
    EXPECT(d == 0 || d >= near_max);
  }

  // 3. Scrollbar fade duration with non-finite and huge values.
  ScrollbarPainted sp;
  sp.has_parts = true;
  PaintCache pc;
  pc.scrolled = &sp;
  el.paint_cache = &pc;
  for (u32 i = 0; i < IW_COUNT(bad_ms); i++) {
    anim_scrollbar_target(&doc, &el, 0, i % 2 ? ScrollbarHovered : ScrollbarActive, bad_ms[i], false);
    anim_tick(&doc, near_max + 2000ull + i * 100ull, false);
  }
  el.paint_cache = nullptr;

  anim_release(&doc, &el);
  anim_shutdown(&doc);
}

}  // namespace iw::ui::test_anim
