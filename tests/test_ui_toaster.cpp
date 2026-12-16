// Toaster (ui/components/toaster.h) on the real pipeline with the fake clock: the collapsed stack and
// its expansion on hover, the close timer (pausing while expanded or hidden), swipe to dismiss, the
// buttons, dismissing and updating by id, and what an idle Toaster costs.
#include "test.h"
#include "ui/components/toaster.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::style_test { f64 contrast_ratio(Color text, Color surface); }

namespace iw::ui::test_toaster {

using namespace components;
using testing::Role;
using testing::Screen;
using testing::ScreenOptions;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static ToasterProps g_props;

// A button before the Toaster: where Tab goes after the stack.
Node* App() { return div("p-4", el(Tag::Button, "", "Outside"), Toaster(g_props)); }

struct Log {
  u32 dismissed = 0, auto_closed = 0, actions = 0, cancels = 0;
  u32 last = 0;
  bool prevent = false;
};
static Log g_log;

static ToastOptions opts(Str test_id, Str description = {}) {
  return {.description = description,
          .test_id = test_id,
          .on_dismiss = [](u32 id) { g_log.dismissed++, g_log.last = id; },
          .on_auto_close = [](u32 id) { g_log.auto_closed++, g_log.last = id; }};
}

static void start(Screen& s, ToasterProps p = {}) {
  g_log = {};
  g_props = p;
  route(s);
  s.mount(App);
}

static Str attr(Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str();
}

TEST(ui_toaster_collapsed_stack) {
  Screen s;
  start(s);
  EXPECT(!s.query_by_test_id("a"));
  toast("Alpha", opts("a", "First"));
  toast("Beta", opts("b"));
  toast("Gamma", opts("c"));
  toast("Delta", opts("d"));
  s.act();
  EXPECT(s.unknown_classes().empty());
  Element *a = s.get_by_test_id("a"), *c = s.get_by_test_id("c"), *d = s.get_by_test_id("d");
  EXPECT(attr(d, "data-front") == "true");
  EXPECT(attr(d, "data-mounted") == "true");
  EXPECT(attr(c, "data-index") == "1");
  EXPECT(attr(a, "data-visible") == "false");  // the fourth: hidden
  EXPECT(attr(d, "data-expanded") == "false");
  Rect fd = s.box(d), fc = s.box(c);
  EXPECT_NEAR(fd.x1, 1024 - 24, 0.5);  // bottom-right, 24 px in
  EXPECT_NEAR(fd.y1, 768 - 24, 0.5);
  EXPECT_NEAR(fd.w(), 356, 0.5);
  // The one behind: as tall as the front one, 14 px up, 95 % wide.
  EXPECT_NEAR(fc.h(), fd.h() * 0.95f, 0.5);
  EXPECT_NEAR(fc.w(), 356 * 0.95f, 0.5);
  EXPECT_NEAR((fc.y0 + fc.y1) / 2, (fd.y0 + fd.y1) / 2 - 14, 0.5);
  EXPECT(s.get_by_text("Delta"));
  EXPECT(s.get_by_text("First"));
  toast_dismiss();
  s.act();
  s.advance(500);
  EXPECT(!s.query_by_test_id("a"));
  EXPECT_EQ(g_log.dismissed, 4);
}

TEST(ui_toaster_expands_on_hover) {
  Screen s;
  start(s);
  toast("Alpha", opts("a", "A description that is long enough to wrap onto a second line of the toast"));
  toast("Beta", opts("b"));
  s.act();
  Element *a = s.get_by_test_id("a"), *b = s.get_by_test_id("b");
  s.hover(b);
  EXPECT(attr(b, "data-expanded") == "true");
  Rect ra = s.box(a), rb = s.box(b);
  EXPECT_NEAR(ra.y1, rb.y0 - 14, 0.5);  // the older one stands above with the gap
  EXPECT(ra.h() > rb.h() + 10);          // at its own height
  EXPECT_NEAR(ra.w(), 356, 0.5);
  // Across the gap the stack stays expanded (the bridge above b keeps the hover).
  s.pointer_move({(rb.x0 + rb.x1) / 2, rb.y0 - 7});
  EXPECT(attr(b, "data-expanded") == "true");
  s.unhover();
  EXPECT(attr(b, "data-expanded") == "false");
  // Alt+T expands, Escape in the list collapses.
  s.key(platform::Key::T, platform::ModAlt);
  EXPECT(attr(b, "data-expanded") == "true");
  s.key(platform::Key::Escape);
  EXPECT(attr(b, "data-expanded") == "false");
  toast_dismiss();
  s.act();
  s.advance(300);
}

TEST(ui_toaster_timer_pauses) {
  Screen s;
  start(s);
  u32 id = toast("Alpha", opts("a"));
  s.act();
  s.advance(3000);
  EXPECT(s.query_by_test_id("a"));
  s.hover(s.get_by_test_id("a"));  // expanded: paused with 1000 ms left
  s.advance(5000);
  EXPECT(s.query_by_test_id("a"));
  s.unhover();
  s.rt.set_visible(false);  // the window does not show: still paused
  s.act();
  s.advance(5000);
  EXPECT(s.query_by_test_id("a"));
  s.rt.set_visible(true);
  s.act();
  s.advance(900);
  EXPECT(attr(s.get_by_test_id("a"), "data-removed") == "false");
  s.advance(150);
  EXPECT_EQ(g_log.auto_closed, 1);
  EXPECT_EQ(g_log.last, id);
  EXPECT_EQ(g_log.dismissed, 0);
  EXPECT(!s.query_by_test_id("a"));  // no exit animation here: gone at once
  // Gone: nothing asks for frames.
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.rt.content_wake_at(), 0);
}

TEST(ui_toaster_loading_then_success) {
  Screen s;
  start(s);
  u32 id = toast_loading("Loading...", opts("p"));
  s.act();
  EXPECT(attr(s.get_by_test_id("p"), "data-type") == "loading");
  s.advance(10000);  // no timer
  EXPECT(s.query_by_test_id("p"));
  toast_success("Event has been created", {.id = id, .test_id = "p"});
  s.act();
  EXPECT(attr(s.get_by_test_id("p"), "data-type") == "success");
  EXPECT(s.get_by_text("Event has been created"));
  EXPECT(!s.query_by_text("Loading..."));
  s.advance(4300);
  EXPECT(!s.query_by_test_id("p"));
}

TEST(ui_toaster_promise_settles_inline_once) {
  Screen s;
  start(s);
  ToastOptions o = opts("save", "Local copy");
  o.duration = 250;
  o.id = toast("Previous", o);
  s.act();
  s.advance(200);
  toast_promise("Saving", [](ToastCompletion done) {
    char title[] = "Saved";
    done.success(cstr(title));
    title[0] = 'X';
    done.error("Too late");
  }, o);
  s.act();
  EXPECT(attr(s.get_by_test_id("save"), "data-type") == "success");
  EXPECT(s.get_by_text("Saved"));
  EXPECT(s.get_by_text("Local copy"));
  s.advance(100);  // the previous toast's deadline must not dismiss its replacement
  EXPECT(s.query_by_test_id("save"));
  s.advance(200);
  EXPECT(!s.query_by_test_id("save"));
  EXPECT_EQ(g_log.auto_closed, 1);
}

TEST(ui_toaster_auto_close_can_replace_expiring_id) {
  Screen s;
  start(s);
  Fn<void()> finish;
  ToastOptions first = opts("first");
  first.duration = 100;
  first.on_auto_close = [&finish](u32 id) {
    ++g_log.auto_closed;
    g_log.last = id;
    ToastOptions replacement = opts("replacement");
    replacement.id = id;
    replacement.duration = kToastForever;
    toast_promise("Uploading", [&](ToastCompletion token) {
      finish = [token] { token.success("Uploaded"); };
    }, replacement);
  };
  u32 id = toast_promise("Saving", [](ToastCompletion token) { token.success("Saved"); }, first);
  s.act();
  s.advance(150);
  EXPECT_EQ(g_log.auto_closed, 1);
  EXPECT_EQ(g_log.last, id);
  REQUIRE(finish);
  REQUIRE(s.query_by_test_id("replacement"));
  EXPECT(attr(s.get_by_test_id("replacement"), "data-type") == "loading");
  finish();
  s.act();
  EXPECT(attr(s.get_by_test_id("replacement"), "data-type") == "success");
  EXPECT(s.get_by_text("Uploaded"));
  EXPECT_EQ(g_log.dismissed, 0);
}

TEST(ui_toaster_auto_close_can_unmount_owner) {
  Screen s;
  start(s);
  ToastOptions first = opts("first");
  first.duration = 100;
  first.on_auto_close = [&s](u32 id) {
    ++g_log.auto_closed;
    g_log.last = id;
    s.ui.unmount();
  };
  u32 id = toast("Saved", first);
  s.act();
  s.clock += 150'000'000;
  s.ui.run_timers();
  EXPECT_EQ(g_log.auto_closed, 1);
  EXPECT_EQ(g_log.last, id);
  EXPECT(!s.doc.root);
}

TEST(ui_toaster_loader_and_result_crossfade) {
  Screen s(ScreenOptions{.animate = true});
  start(s);
  u32 id = toast_loading("Loading", opts("p"));
  s.act();
  s.advance(500);
  toast_success("Ready", {.id = id, .test_id = "p"});
  s.act();
  Element* icon = s.get_by_test_id("p")->first;
  while (icon && !find_attr(icon, "data-icon")) icon = icon->next;
  REQUIRE(icon && icon->first && icon->first->first && icon->first->last);
  Element *loader = icon->first->first, *result = icon->first->last;
  s.advance(100);
  EXPECT(loader->style->opacity > 0 && loader->style->opacity < 1);
  EXPECT(result->style->opacity > 0 && result->style->opacity < 1);
  s.advance(150);
  EXPECT_NEAR(loader->style->opacity, 0, 0.001);
  EXPECT_NEAR(result->style->opacity, 1, 0.001);
  EXPECT_EQ(s.rt.anim_wake_at(), 0);
}

TEST(ui_toaster_promise_dismiss_and_id_reuse) {
  Screen s;
  start(s);
  Fn<void()> late;
  u32 id = toast_promise("Old", [&](ToastCompletion done) {
    late = [done] { done.success("Stale"); };
  }, opts("old"));
  toast_dismiss(id);
  late();  // dismiss was requested but no frame has run yet
  s.act();
  late();
  s.act();
  EXPECT(!s.query_by_test_id("old"));
  ToastOptions o = opts("new");
  o.id = id;
  Fn<void()> finish;
  toast_promise("New", [&](ToastCompletion done) { finish = [done] { done.error("Failed"); }; }, o);
  late();
  s.act();
  EXPECT(attr(s.get_by_test_id("new"), "data-type") == "loading");
  finish();
  s.act();
  EXPECT(attr(s.get_by_test_id("new"), "data-type") == "error");
  EXPECT(s.get_by_text("Failed"));
}

TEST(ui_toaster_collapsed_exit_uses_separate_clocks) {
  Screen s(ScreenOptions{.animate = true});
  start(s);
  u32 id = toast("Older", opts("older"));
  toast("Front", opts("front"));
  s.act();
  s.advance(550);
  toast_dismiss(id);
  s.act();
  s.advance(225);
  Element* older = s.query_by_test_id("older");
  REQUIRE(older != nullptr);
  EXPECT_NEAR(older->style->opacity, 0, 0.001);
  f32 y = s.box(older).y0;
  s.advance(125);
  EXPECT(s.box(older).y0 > y);
  s.advance(175);
  EXPECT(!s.query_by_test_id("older"));
}

TEST(ui_toaster_swipe) {
  Screen s(ScreenOptions{.animate = true});  // the exits play: the flung toast stays until theirs ends
  start(s);
  u32 id = toast("Alpha", opts("a"));
  s.act();
  s.advance(500);  // entered
  Element* a = s.get_by_test_id("a");
  // Short and slow: springs back.
  s.drag(a, {0, 20}, 10, 1000);
  EXPECT(attr(a, "data-removed") == "false");
  EXPECT(attr(a, "data-swiping") == "false");
  // Up (away from the edge) resists, slow: stays.
  s.drag(a, {0, -80}, 10, 2000);
  EXPECT(attr(a, "data-removed") == "false");
  // Down past 45 px: out.
  s.drag(a, {0, 60}, 10, 1000);
  EXPECT(attr(a, "data-swipe-out") == "true");
  EXPECT(attr(a, "data-swipe-direction") == "down");
  EXPECT_EQ(g_log.dismissed, 1);
  EXPECT_EQ(g_log.last, id);
  s.advance(250);
  EXPECT(!s.query_by_test_id("a"));
  // A quick flick right: out by its speed.
  toast("Beta", opts("b"));
  s.act();
  s.advance(500);
  s.drag(s.get_by_test_id("b"), {30, 0}, 3, 48);
  EXPECT(attr(s.get_by_test_id("b"), "data-swipe-direction") == "right");
  s.advance(250);
  EXPECT(!s.query_by_test_id("b"));
}

TEST(ui_toaster_rich_colors_follow_theme) {
  constexpr bool modes[] = {false, true};
  constexpr Str types[] = {"success", "info", "warning", "error"};
  for (bool rich : modes) {
    Screen s;
    start(s, {.expand = true, .rich_colors = rich, .visible_toasts = 5});
    toast("Default", opts("plain"));
    toast_success("Success", opts("success"));
    toast_info("Info", opts("info"));
    toast_warning("Warning", opts("warning"));
    toast_error("Error", opts("error"));
    Color light[4] = {};
    for (bool dark : modes) {
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.act();
      const Style& neutral = *s.get_by_test_id("plain")->style;
      u32 i = 0;
      for (Str id : types) {
        const Style& typed = *s.get_by_test_id(id)->style;
        EXPECT((typed.background != neutral.background) == rich);
        EXPECT((typed.border_color[0] != neutral.border_color[0]) == rich);
        EXPECT((typed.text.color != neutral.text.color) == rich);
        if (!dark) light[i] = typed.background;
        else EXPECT(typed.background != light[i]);
        ++i;
      }
    }
  }
}

TEST(ui_toaster_typed_icons_are_two_tone_filled) {
  struct Case { Str id; Color light_accent; Color dark_accent; };
  static constexpr Case kCases[] = {
      {"success", rgb(0x047857), rgb(0x10B981)},
      {"info", rgb(0x1D4ED8), rgb(0x60A5FA)},
      {"warning", rgb(0xB45309), rgb(0xF59E0B)},
      {"error", rgb(0xEF4444), rgb(0xF87171)},
  };
  for (u32 ri = 0; ri < 2; ++ri) {
    bool rich = ri != 0;
    Screen s;
    start(s, {.expand = true, .rich_colors = rich, .visible_toasts = 6});
    toast_success("Success", opts("success"));
    toast_info("Info", opts("info"));
    toast_warning("Warning", opts("warning"));
    toast_error("Error", opts("error"));
    toast_loading("Loading", opts("loading"));
    for (u32 di = 0; di < 2; ++di) {
      bool dark = di != 0;
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.act();
      for (const Case& tc : kCases) {
        Element* t = s.get_by_test_id(tc.id);
        REQUIRE(t);
        Element* slot = t->first;
        while (slot && !find_attr(slot, "data-icon")) slot = slot->next;
        REQUIRE(slot && slot->first);
        const Style& st = *slot->first->style;
        Color expected_fill = rich ? t->style->text.color : (dark ? tc.dark_accent : tc.light_accent);
        EXPECT_EQ(st.text.color, t->style->background);
        EXPECT_EQ(st.text.fill, expected_fill);
        f64 need = (!dark && tc.id == "error") ? 3.3 : 4.5;
        EXPECT(style_test::contrast_ratio(st.text.fill, t->style->background) >= need);
      }
      Element* ld = s.get_by_test_id("loading");
      REQUIRE(ld);
      Element* lslot = ld->first;
      while (lslot && !find_attr(lslot, "data-icon")) lslot = lslot->next;
      REQUIRE(lslot && lslot->first && lslot->first->first && lslot->first->first->first);
      EXPECT_EQ(lslot->first->first->first->style->text.fill.a, 0u);
    }
  }
}

TEST(ui_toaster_moving_hit_area_covers_origin) {
  Screen s(ScreenOptions{.animate = true});
  start(s);
  u32 id = toast("Moving", opts("moving"));
  s.act();
  s.advance(500);
  Element* a = s.get_by_test_id("moving");
  Rect b = s.box(a);
  V2 origin{b.x0 + 12, b.y0 + 10};
  s.pointer_move(origin);
  s.pointer_down(origin);
  s.pointer_move({origin.x + 30, origin.y});
  EXPECT(s.box(a).x0 > origin.x);
  EXPECT(components::detail::contains(a, hit_test(&s.doc, origin).el));
  s.advance(500);
  s.pointer_up({origin.x + 30, origin.y});
  s.advance(500);
  toast_dismiss(id);
  s.act();
  s.advance(180);
  EXPECT(s.box(a).y0 > origin.y);
  EXPECT(components::detail::contains(a, hit_test(&s.doc, origin).el));
}

TEST(ui_toaster_buttons) {
  Screen s;
  start(s, {.close_button = true});
  ToastOptions o = opts("a");
  o.action = {.label = "Undo", .on_click = [](Event& e) {
                g_log.actions++;
                if (g_log.prevent) e.prevent_default();
              }};
  o.cancel = {.label = "Cancel", .on_click = [](Event&) { g_log.cancels++; }};
  toast("Alpha", o);
  s.act();
  g_log.prevent = true;
  s.click(s.get_by_text("Undo"));
  EXPECT_EQ(g_log.actions, 1);
  EXPECT(attr(s.get_by_test_id("a"), "data-removed") == "false");  // prevented
  g_log.prevent = false;
  s.click(s.get_by_text("Undo"));
  EXPECT_EQ(g_log.actions, 2);
  EXPECT(!s.query_by_test_id("a"));  // closed (no exit animation here: gone at once)
  EXPECT_EQ(g_log.dismissed, 0);
  toast("Beta", o);
  s.act();
  s.click(s.get_by_text("Cancel"));
  EXPECT_EQ(g_log.cancels, 1);
  EXPECT(!s.query_by_test_id("a"));
  toast("Gamma", o);
  s.act();
  s.click(s.get_by_label_text("Close toast"));
  EXPECT_EQ(g_log.dismissed, 1);
  EXPECT(!s.query_by_test_id("a"));
}

ISOLATED_TEST(ui_toaster_idle_costs) {
  // Prime process-wide caches without warming the measured Screen's first toast.
  {
    Screen primer;
    start(primer);
    toast("Alpha", opts("a", "Description"));
    primer.act();
    primer.advance(5000);
  }
  Screen s;
  start(s);
  s.advance(1000);
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.rt.content_wake_at(), 0);
  u64 a0 = heap_alloc_count();
  toast("Alpha", opts("a", "Description"));
  s.act();
  u64 per_toast = heap_alloc_count() - a0;
  printf("  toaster allocations: first toast %llu\n", (unsigned long long)per_toast);
  EXPECT(per_toast <= 52);
  EXPECT(s.query_by_test_id("a"));
  s.advance(5000);
  a0 = heap_alloc_count();
  toast("Beta", opts("b", "Description"));
  s.act();
  const u64 warm = heap_alloc_count() - a0;
  printf("  toaster allocations: a toast once warm %llu\n", (unsigned long long)warm);
  EXPECT(warm <= 12);
  s.advance(5000);
  EXPECT(!s.query_by_test_id("b"));
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.rt.content_wake_at(), 0);
}

TEST(ui_toaster_enter_and_exit_animate) {
  Screen s(ScreenOptions{.animate = true});
  start(s);
  toast("Alpha", opts("a"));
  s.act();
  Element* a = s.get_by_test_id("a");
  f32 y0 = s.box(a).y1;  // starts a full height below its place
  s.advance(100);
  f32 y1 = s.box(a).y1;
  s.advance(400);
  f32 y2 = s.box(a).y1;
  EXPECT(y0 > y1 + 5);
  EXPECT(y1 > y2 + 1);
  EXPECT_NEAR(y2, 768 - 24, 0.5);
  EXPECT(!s.rt.pending());  // settled: only the close timer remains
  toast_dismiss();
  s.act();
  s.advance(100);
  EXPECT(s.box(a).y1 > y2 + 5);  // sinking out
  s.advance(200);
  EXPECT(s.query_by_test_id("a"));  // the 400 ms exit still plays
  EXPECT(s.box(a).y1 > y2 + 20);
  s.advance(120);
  EXPECT(!s.query_by_test_id("a"));  // gone when it ended
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.rt.content_wake_at(), 0);
}

// Minimized (or covered) with no frame in between: the deadline does not pass while hidden.
TEST(ui_toaster_hidden_before_a_frame_keeps_the_time_left) {
  Screen s;
  start(s);
  toast("Alpha", opts("a"));
  s.act();
  s.advance(3000);
  s.rt.set_visible(false);
  s.clock += 5000ull * 1000000;  // hidden 5 s, no frame runs
  s.rt.set_visible(true);
  s.act();  // the overdue timer runs before the render: it finds 1000 ms left
  EXPECT(s.query_by_test_id("a"));
  EXPECT_EQ(g_log.auto_closed, 0);
  s.advance(900);
  EXPECT(s.query_by_test_id("a"));
  s.advance(150);
  EXPECT(!s.query_by_test_id("a"));
  EXPECT_EQ(g_log.auto_closed, 1);
}

// window_shown_time skips the hidden time; the likely misuse, another clock (milliseconds) than the
// runtime's, goes back before the last hide and is reported (logged once in debug builds).
TEST(ui_window_shown_time_and_a_mixed_clock) {
  Screen s;
  start(s);
  Document* doc = &s.doc;
  u64 t0 = s.rt.now();
  u32 misuses = ui::detail::g_window_clock_misuses;
  window_set_visible(doc, false, t0 + 1000);
  window_set_visible(doc, true, t0 + 4000);
  EXPECT_EQ(window_shown_time(doc, t0 + 5000), t0 + 2000);
  EXPECT_EQ(ui::detail::g_window_clock_misuses, misuses);
  window_set_visible(doc, false, t0 + 6000);
  u64 ms = (t0 + 7000) / 1000000;  // a millisecond clock
  window_shown_time(doc, ms);
  EXPECT_EQ(ui::detail::g_window_clock_misuses, misuses + 1);
  window_set_visible(doc, true, t0 + 7000);
  EXPECT_EQ(window_shown_time(doc, t0 + 8000), t0 + 4000);
}

// A press in the stack released outside it: the stack collapses and the timers run again.
TEST(ui_toaster_press_released_outside_collapses) {
  Screen s;
  start(s);
  toast("Alpha", opts("a"));
  toast("Beta", opts("b"));
  s.act();
  Element* b = s.get_by_test_id("b");
  Rect rb = s.box(b);
  V2 c{(rb.x0 + rb.x1) / 2, (rb.y0 + rb.y1) / 2};
  s.pointer_move(c);
  s.pointer_down(c);
  EXPECT(attr(b, "data-expanded") == "true");
  s.pointer_move({100, 100});  // up and left: resists, no fling
  s.pointer_up({100, 100});
  EXPECT(attr(b, "data-removed") == "false");
  EXPECT(attr(b, "data-expanded") == "false");
  s.advance(4100);
  EXPECT_EQ(g_log.auto_closed, 2);
  EXPECT(!s.query_by_test_id("b"));
}

// Keyboard focus in the stack pauses the timers; tabbing out collapses what Alt+T expanded.
TEST(ui_toaster_keyboard_focus_pauses_and_tabbing_out_collapses) {
  Screen s;
  start(s);
  ToastOptions o = opts("a");
  o.action = {.label = "Undo"};
  toast("Alpha", o);
  s.act();
  Element* outside = s.get_by_role(Role::Button, "Outside");
  s.advance(1000);
  s.tab();
  EXPECT(s.doc.focus == outside);
  s.tab();
  EXPECT(s.doc.focus == s.get_by_test_id("a"));
  s.advance(5000);  // focused: paused with 3000 ms left
  EXPECT(s.query_by_test_id("a"));
  s.tab();  // Undo
  s.tab();  // out of the stack
  EXPECT(s.doc.focus == outside);
  s.advance(2900);
  EXPECT(s.query_by_test_id("a"));
  s.advance(200);
  EXPECT(!s.query_by_test_id("a"));
  toast("Beta", opts("b"));
  toast("Gamma", opts("c"));
  s.act();
  s.key(platform::Key::T, platform::ModAlt);
  EXPECT(attr(s.get_by_test_id("c"), "data-expanded") == "true");
  for (u32 i = 0; i < 4 && s.doc.focus != outside; i++) s.tab();
  EXPECT(s.doc.focus == outside);
  EXPECT(attr(s.get_by_test_id("c"), "data-expanded") == "false");
  toast_dismiss();
  s.act();
}

// The toasts past visible_toasts (opacity 0, no pointer) take no Tab stops and are out of the
// accessibility tree: Enter cannot reach an invisible action.
TEST(ui_toaster_hidden_toasts_take_no_tab_stops) {
  Screen s;
  start(s);
  ToastOptions o = opts("a");
  o.action = {.label = "Open A"};
  toast("Alpha", o);
  toast("Beta", opts("b"));
  toast("Gamma", opts("c"));
  toast("Delta", opts("d"));
  s.act();
  Element* a = s.get_by_test_id("a");
  EXPECT(attr(a, "data-visible") == "false");
  EXPECT(!s.query_by_role(Role::Button, "Open A"));
  for (u32 i = 0; i < 8; i++) {
    s.tab();
    EXPECT(!components::detail::contains(a, s.doc.focus));
  }
  toast_dismiss();
  s.act();
}

// A toast flung out and posted again with its id during the exit: the new one shows (it is a new
// toast, not the leaving one's state).
TEST(ui_toaster_repost_during_swipe_exit_shows) {
  Screen s(ScreenOptions{.animate = true});
  start(s);
  u32 id = toast("Alpha", opts("a"));
  s.act();
  s.advance(500);
  s.drag(s.get_by_test_id("a"), {0, 60}, 10, 1000);
  EXPECT(attr(s.get_by_test_id("a"), "data-swipe-out") == "true");
  s.advance(50);
  ToastOptions o = opts("a2");
  o.id = id;
  toast("Again", o);
  s.act();
  Element* n = s.get_by_test_id("a2");
  EXPECT(attr(n, "data-swipe-out") == "false");
  EXPECT(attr(n, "data-removed") == "false");
  s.advance(500);
  EXPECT(s.query_by_test_id("a2"));
  EXPECT_NEAR(s.box(n).y1, 768 - 24, 0.5);  // in its place
  EXPECT_NEAR(s.box(n).x1, 1024 - 24, 0.5);
  toast_dismiss();
  s.act();
  s.advance(500);
}

// A loading toast behind a persistent one: its content is transparent, so its spinner runs no
// frames (the stack is idle); they resume when the front toast goes and the loader shows.
TEST(ui_toaster_hidden_loader_runs_no_frames) {
  Screen s(ScreenOptions{.animate = true});
  start(s);
  toast_loading("Loading...", opts("p"));
  ToastOptions o = opts("f");
  o.duration = kToastForever;
  u32 front = toast("Pinned", o);
  s.act();
  s.advance(1000);
  EXPECT_EQ(s.rt.stats.anim.offscreen, 1);
  EXPECT_EQ(s.rt.wake_at(), 0);
  EXPECT(!s.rt.pending());
  u64 frame = s.rt.stats.frame;
  u32 requested = s.frames_requested;
  s.advance(60000);
  EXPECT_EQ(s.rt.stats.frame, frame);
  EXPECT_EQ(s.frames_requested, requested);
  toast_dismiss(front);
  s.act();
  s.advance(1000);
  EXPECT_EQ(s.rt.stats.anim.offscreen, 0);
  EXPECT(s.rt.anim_wake_at() != 0);  // the loader spins in front
  EXPECT(s.rt.stats.frame > frame + 30);
  toast_dismiss();
  s.act();
  s.advance(500);
}

// An empty Toaster does not register a window visibility watcher (avoiding OS occlusion hooks on
// idle apps). Showing toasts enables watching, dismissing them removes it, and repeated
// 0 -> 1 -> 0 -> 1 cycles reuse existing hook slots with no growth or hook diagnostics.
TEST(ui_toaster_watches_window_visibility_only_while_toasts_exist) {
  static StateHandle<i32> g_after;
  static u32 g_diags;
  g_diags = 0;
#if IW_DEBUG
  struct LogGuard {
    decltype(iw_test_log_observer) prev = iw_test_log_observer;
    ~LogGuard() { iw_test_log_observer = prev; }
  } guard;
  iw_test_log_observer = [](const char*) { g_diags++; };
#endif
  {
    Screen s;
    route(s);
    s.mount(+[]() {
      Node* t = Toaster({});
      g_after = use_state(42);
      return div("p-4", t, txt("", fmt("after:%d", g_after.get())));
    });
    EXPECT(!window_visibility_watched(&s.doc));
    EXPECT_EQ(g_after.get(), 42);
    g_after.set(99);
    s.act();
    EXPECT_EQ(g_after.get(), 99);

    // Cycle 1: 0 -> 1 -> 0.
    toast("Alpha", opts("a"));
    s.act();
    EXPECT(s.query_by_test_id("a"));
    EXPECT(window_visibility_watched(&s.doc));
    EXPECT_EQ(g_after.get(), 99);
    u32 hooks_with_toast = s.ui.memory().hooks;

    toast_dismiss();
    s.act();
    s.advance(500);
    EXPECT(!s.query_by_test_id("a"));
    EXPECT(!window_visibility_watched(&s.doc));
    EXPECT_EQ(g_after.get(), 99);
    u32 hooks_after_dismiss = s.ui.memory().hooks;

    // Cycle 2: 0 -> 1 -> 0 reuses hook slots with no growth.
    toast("Beta", opts("b"));
    s.act();
    EXPECT(s.query_by_test_id("b"));
    EXPECT(window_visibility_watched(&s.doc));
    EXPECT_EQ(s.ui.memory().hooks, hooks_with_toast);
    EXPECT_EQ(g_after.get(), 99);

    toast_dismiss();
    s.act();
    s.advance(500);
    EXPECT(!s.query_by_test_id("b"));
    EXPECT(!window_visibility_watched(&s.doc));
    EXPECT_EQ(s.ui.memory().hooks, hooks_after_dismiss);
    EXPECT_EQ(g_after.get(), 99);

    // Cycle 3: 0 -> 1 -> 0 confirms hook stability across further transitions.
    toast("Gamma", opts("c"));
    s.act();
    EXPECT(s.query_by_test_id("c"));
    EXPECT(window_visibility_watched(&s.doc));
    EXPECT_EQ(s.ui.memory().hooks, hooks_with_toast);
    EXPECT_EQ(g_after.get(), 99);

    toast_dismiss();
    s.act();
    s.advance(500);
    EXPECT(!s.query_by_test_id("c"));
    EXPECT(!window_visibility_watched(&s.doc));
    EXPECT_EQ(s.ui.memory().hooks, hooks_after_dismiss);
    EXPECT_EQ(g_after.get(), 99);
  }
  EXPECT_EQ(g_diags, 0u);
}

// Deeply stacked toasts never emit a negative CSS scale (--s) past index 20.
TEST(ui_toaster_deep_stack_clamps_scale_non_negative) {
  Screen s;
  start(s);
  char ids[25][8];
  usize id_lens[25];
  for (u32 i = 0; i < 25; i++) {
    id_lens[i] = (usize)snprintf(ids[i], sizeof ids[i], "t%u", i);
    ToastOptions o = opts(Str(ids[i], id_lens[i]));
    o.duration = kToastForever;
    toast("Note", o);
  }
  s.act();
  for (u32 i = 0; i < 25; i++) {
    Element* el = s.get_by_test_id(Str(ids[i], id_lens[i]));
    REQUIRE(el);
    Str scale = attr(el, "--s");
    REQUIRE(scale.len() > 0);
    EXPECTF(scale[0] != '-', "toast %u (index %.*s) has negative --s=%.*s", i, (int)attr(el, "data-index").len(),
            attr(el, "data-index").ptr, (int)scale.len(), scale.ptr);
  }
  EXPECT_EQ(attr(s.get_by_test_id("t0"), "--s"), Str("0"));
  toast_dismiss();
  s.act();
  s.advance(500);
}

}  // namespace iw::ui::test_toaster