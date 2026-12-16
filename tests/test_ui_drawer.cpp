// Regression tests for DrawerContent (ui/components/detail/drawer.h):
// narrowed-drawer side hits, pinned grip/close on scroll, mid-drag external close while exiting,
// drag-dismiss live offset preservation across exit animation (and reset on reopen/refusal),
// diagonal-first touch on the grip not falling through to touch-pan scrolling, and keeping Tab /
// Shift+Tab inside the focus scope after clicking non-focusable body content.
#include "test.h"
#include "ui/components/components.h"
#include "ui/components/detail/drawer.h"
#include "ui/testing.h"

namespace iw::ui::test_drawer {

using namespace components;
using platform::Key;
using testing::Role;
using testing::Screen;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static Str attr_of(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str("(none)");
}

static V2 center_of(Rect r) { return {(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2}; }

static bool within(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

static Element* find_by_slot(Element* el, Str slot) {
  if (!el) return nullptr;
  if (const Attr* a = find_attr(el, "data-slot"); a && a->value == slot) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* f = find_by_slot(c, slot)) return f;
  return nullptr;
}

static V2 live_translate_of(const Element* el) { return el && el->cold ? el->cold->live_translate : V2{}; }

static Node* make_rows(u32 count) {
  return div("flex flex-col", repeat(count, [&](u32 i) {
    return div("h-8 shrink-0", fmt("Row %u", i))->test_id(fmt("row-%u", i));
  }));
}

TEST(ui_drawer_narrow_backdrop_and_non_modal_side_clicks) {
  // Modal narrowed drawer: clicking beside the centered panel hits the backdrop and dismisses.
  {
    Screen s;
    route(s);
    s.mount([]() -> Node* {
      return Dialog({.default_open = true},
                    component(components::detail::DrawerContent, DialogContentProps{.classes = "max-w-md mx-auto h-[200px]"},
                         DialogTitle({}, "Narrow Modal")));
    });
    Element* panel = s.get_by_role(Role::Dialog, "Narrow Modal");
    Rect pb = s.box(panel);
    REQUIRE(pb.x0 > 100.f);
    V2 beside = {20.f, pb.y0 + 20.f};
    s.pointer_down(beside);
    s.pointer_up(beside);
    EXPECT(!s.query_by_role(Role::Dialog));
  }

  // Non-modal narrowed drawer: clicking a page control beside the panel reaches it and dismisses.
  {
    Screen s;
    route(s);
    static u32 side_clicks = 0;
    side_clicks = 0;
    s.mount([]() {
      return div("relative h-screen w-screen",
                    el(Tag::Button, "fixed bottom-4 left-4 h-12 w-32", "Side action")->test_id("side-action")->on_click([] {
                      ++side_clicks;
                    }),
                    Dialog({.default_open = true, .modal = false},
                           component(components::detail::DrawerContent, DialogContentProps{.classes = "max-w-md mx-auto h-[200px]"},
                                DialogTitle({}, "Narrow NonModal"))));
    });
    Element* panel = s.get_by_role(Role::Dialog, "Narrow NonModal");
    Element* side = s.get_by_test_id("side-action");
    Rect pb = s.box(panel);
    Rect sb = s.box(side);
    REQUIRE(sb.x1 < pb.x0);
    REQUIRE(sb.y0 >= pb.y0);
    V2 pt = center_of(sb);
    s.pointer_down(pt);
    s.pointer_up(pt);
    EXPECT_EQ(side_clicks, 1u);
    EXPECT(!s.query_by_role(Role::Dialog));
  }

  // Exiting drawer must still let clicks pass through to page controls behind it.
  {
    Screen s({.animate = true});
    route(s);
    static StateHandle<bool> ext_open;
    static u32 under_clicks = 0;
    under_clicks = 0;
    s.mount([]() {
      ext_open = use_state(true);
      return div("relative h-screen w-screen",
                    el(Tag::Button, "fixed bottom-4 left-1/2 -translate-x-1/2 h-12 w-32", "Underneath")
                        ->test_id("underneath")
                        ->on_click([] { ++under_clicks; }),
                    Dialog({.open = ext_open.get(), .on_open_change = [](bool v) { ext_open.set(v); }},
                           component(components::detail::DrawerContent,
                                DialogContentProps{.classes = "h-[200px] data-[state=closed]:animate-out "
                                                              "data-[state=closed]:fade-out-0 data-[state=closed]:duration-300"},
                                DialogTitle({}, "Exiting"))));
    });
    Element* under = s.get_by_test_id("underneath");
    ext_open.set(false);
    s.act();
    Element* exiting = find_by_slot(s.doc.root, "drawer-content");
    REQUIRE(exiting != nullptr);
    REQUIRE_EQ(attr_of(exiting, "data-state"), "closed");
    V2 pt = center_of(s.box(under));
    s.pointer_down(pt);
    s.pointer_up(pt);
    EXPECT_EQ(under_clicks, 1u);
  }
}

TEST(ui_drawer_scroll_pins_grip_and_close_button) {
  // Explicit height drawer: wheel scrolling moves rows while keeping grip and X pinned and clickable.
  {
    Screen s;
    route(s);
    s.mount([]() -> Node* {
      return Dialog({.default_open = true},
                    component(components::detail::DrawerContent, DialogContentProps{.classes = "h-[200px]"},
                         DialogTitle({}, "Scrollable"), make_rows(25)));
    });
    Element* panel = s.get_by_role(Role::Dialog, "Scrollable");
    Element* grip = find_by_slot(panel, "drawer-grip");
    Element* close_btn = find_by_slot(panel, "drawer-close");
    Element* first_row = s.get_by_test_id("row-0");
    REQUIRE(panel && grip && close_btn && first_row);
    Rect grip_before = s.box(grip);
    Rect close_before = s.box(close_btn);
    Rect row_before = s.box(first_row);

    s.wheel(panel, {0, -6});

    EXPECT(s.box(first_row).y0 < row_before.y0 - 40.f);
    EXPECT_NEAR(s.box(grip).y0, grip_before.y0, 0.5f);
    EXPECT_NEAR(s.box(close_btn).y0, close_before.y0, 0.5f);
    EXPECT(within(grip, hit_test(&s.doc, center_of(grip_before)).el));
    EXPECT(within(close_btn, hit_test(&s.doc, center_of(close_before)).el));

    V2 close_pt = center_of(close_before);
    s.pointer_down(close_pt);
    s.pointer_up(close_pt);
    EXPECT(!s.query_by_role(Role::Dialog));
  }

  // Auto-height drawer exceeding max-h-[90vh]: clamps height, scrolls body, pins grip and X.
  {
    Screen s;
    route(s);
    s.mount([]() -> Node* {
      return Dialog({.default_open = true},
                    component(components::detail::DrawerContent, DialogContentProps{}, DialogTitle({}, "Tall Auto"),
                         make_rows(40)));
    });
    Element* panel = s.get_by_role(Role::Dialog, "Tall Auto");
    Element* grip = find_by_slot(panel, "drawer-grip");
    Element* close_btn = find_by_slot(panel, "drawer-close");
    Element* first_row = s.get_by_test_id("row-0");
    REQUIRE(panel && grip && close_btn && first_row);
    EXPECT(s.box(panel).h() <= 768.f * 0.9f + 0.5f);
    Rect grip_before = s.box(grip);
    Rect close_before = s.box(close_btn);
    Rect row_before = s.box(first_row);

    s.wheel(panel, {0, -6});

    EXPECT(s.box(first_row).y0 < row_before.y0 - 40.f);
    EXPECT_NEAR(s.box(grip).y0, grip_before.y0, 0.5f);
    EXPECT_NEAR(s.box(close_btn).y0, close_before.y0, 0.5f);
  }

  // Clicking non-focusable drawer text focuses the scroll body for keyboard scrolling (PageDown)
  // without altering use_focus_scope's initial focus on open.
  {
    Screen s;
    route(s);
    s.mount([]() -> Node* {
      return Dialog({.default_open = true},
                    component(components::detail::DrawerContent, DialogContentProps{.classes = "h-[200px]"},
                         DialogTitle({}, "KeyboardScroll"), make_rows(25)));
    });
    Element* panel = s.get_by_role(Role::Dialog, "KeyboardScroll");
    Element* grip = find_by_slot(panel, "drawer-grip");
    Element* close_btn = find_by_slot(panel, "drawer-close");
    Element* first_row = s.get_by_test_id("row-0");
    REQUIRE(panel && grip && close_btn && first_row);
    EXPECT(s.doc.focus == close_btn);
    Rect grip_before = s.box(grip);
    Rect close_before = s.box(close_btn);
    Rect row_before = s.box(first_row);

    s.click(first_row);
    s.key(Key::PageDown);

    EXPECT(s.box(first_row).y0 < row_before.y0 - 40.f);
    EXPECT_NEAR(s.box(grip).y0, grip_before.y0, 0.5f);
    EXPECT_NEAR(s.box(close_btn).y0, close_before.y0, 0.5f);
  }

  // Without a close button or tabbable children, initial focus stays on the dialog panel rather
  // than the scroll body, while clicking a row still enables PageDown keyboard scrolling.
  {
    Screen s;
    route(s);
    s.mount([]() -> Node* {
      return Dialog({.default_open = true},
                    component(components::detail::DrawerContent, DialogContentProps{.classes = "h-[200px]", .show_close_button = false},
                         DialogTitle({}, "KeyboardScrollNoClose"), make_rows(25)));
    });
    Element* panel = s.get_by_role(Role::Dialog, "KeyboardScrollNoClose");
    Element* first_row = s.get_by_test_id("row-0");
    REQUIRE(panel && first_row);
    EXPECT(s.doc.focus == panel);
    Rect row_before = s.box(first_row);

    s.click(first_row);
    s.key(Key::PageDown);

    EXPECT(s.box(first_row).y0 < row_before.y0 - 40.f);
  }
}

TEST(ui_drawer_external_close_mid_drag_cancels_gesture) {
  // Closing externally while actively dragging an animated drawer cancels the gesture and frees Escape.
  {
    Screen s({.animate = true});
    route(s);
    static StateHandle<bool> ext_open;
    static u32 doc_escapes = 0;
    doc_escapes = 0;
    s.mount([]() {
      ext_open = use_state(true);
      return div(
          "p-4",
          Dialog({.open = ext_open.get(), .on_open_change = [](bool v) { ext_open.set(v); }},
                 component(components::detail::DrawerContent,
                      DialogContentProps{.classes = "h-[200px] data-[state=closed]:animate-out "
                                                    "data-[state=closed]:slide-out-to-bottom data-[state=closed]:duration-300"},
                      DialogTitle({}, "MidDrag"))));
    });
    u32 esc_listener = add_document_listener(&s.doc, EventType::KeyDown, [](Event& e) {
      if (e.key == Key::Escape) ++doc_escapes;
    });
    Element* panel = s.get_by_role(Role::Dialog, "MidDrag");
    Element* grip = find_by_slot(panel, "drawer-grip");
    REQUIRE(panel && grip && panel->parent);
    Element* motion = panel->parent;
    V2 start = center_of(s.box(grip));

    s.pointer_down(start);
    s.pointer_move({start.x, start.y + 40.f});
    EXPECT_NEAR(live_translate_of(motion).y, 40.f, 0.1f);

    ext_open.set(false);
    s.act();

    Element* exiting = find_by_slot(s.doc.root, "drawer-content");
    REQUIRE(exiting == panel);
    EXPECT_EQ(attr_of(exiting, "data-state"), "closed");
    EXPECT(s.doc.modal == nullptr);
    EXPECT(is_inert(&s.doc, exiting));

    f32 translate_on_close = live_translate_of(motion).y;
    s.pointer_move({start.x, start.y + 90.f});
    EXPECT_NEAR(live_translate_of(motion).y, translate_on_close, 0.1f);

    s.key(Key::Escape);
    EXPECT_EQ(doc_escapes, 1u);

    s.pointer_up({start.x, start.y + 90.f});
    s.advance(400);
    EXPECT(find_by_slot(s.doc.root, "drawer-content") == nullptr);
    remove_document_listener(&s.doc, esc_listener);
  }

  // Closing externally while armed (before threshold) disarms so later motion cannot start a drag.
  {
    Screen s({.animate = true});
    route(s);
    static StateHandle<bool> ext_open;
    static u32 doc_escapes = 0;
    doc_escapes = 0;
    s.mount([]() {
      ext_open = use_state(true);
      return div(
          "p-4",
          Dialog({.open = ext_open.get(), .on_open_change = [](bool v) { ext_open.set(v); }},
                 component(components::detail::DrawerContent,
                      DialogContentProps{.classes = "h-[200px] data-[state=closed]:animate-out "
                                                    "data-[state=closed]:slide-out-to-bottom data-[state=closed]:duration-300"},
                      DialogTitle({}, "ArmedClose"))));
    });
    u32 esc_listener = add_document_listener(&s.doc, EventType::KeyDown, [](Event& e) {
      if (e.key == Key::Escape) ++doc_escapes;
    });
    Element* panel = s.get_by_role(Role::Dialog, "ArmedClose");
    Element* grip = find_by_slot(panel, "drawer-grip");
    REQUIRE(panel && grip && panel->parent);
    Element* motion = panel->parent;
    V2 start = center_of(s.box(grip));

    s.pointer_down(start);
    s.pointer_move({start.x, start.y + 2.f});  // below threshold: Armed
    ext_open.set(false);
    s.act();

    s.pointer_move({start.x, start.y + 60.f});
    EXPECT_NEAR(live_translate_of(motion).y, 0.f, 0.1f);
    s.key(Key::Escape);
    EXPECT_EQ(doc_escapes, 1u);
    s.pointer_up({start.x, start.y + 60.f});
    s.advance(400);
    EXPECT(find_by_slot(s.doc.root, "drawer-content") == nullptr);
    remove_document_listener(&s.doc, esc_listener);
  }
}

TEST(ui_drawer_drag_dismiss_keeps_offset_for_exit_animation_and_resets_on_reopen) {
  // Uncontrolled drag-dismiss keeps the dragged offset into the exit animation instead of snapping back.
  {
    Screen s({.animate = true});
    route(s);
    s.mount([]() -> Node* {
      return Dialog({.default_open = true},
                    component(components::detail::DrawerContent,
                         DialogContentProps{.classes = "h-[200px] data-[state=closed]:animate-out "
                                                       "data-[state=closed]:slide-out-to-bottom data-[state=closed]:duration-300"},
                         DialogTitle({}, "ExitOffset")));
    });
    Element* panel = s.get_by_role(Role::Dialog, "ExitOffset");
    Element* grip = find_by_slot(panel, "drawer-grip");
    REQUIRE(panel && grip && panel->parent);
    Element* motion = panel->parent;
    f32 y_open = s.box(panel).y0;
    V2 start = center_of(s.box(grip));

    s.pointer_down(start);
    s.pointer_move({start.x, start.y + 120.f});
    EXPECT_NEAR(live_translate_of(motion).y, 120.f, 0.1f);
    EXPECT_NEAR(s.box(panel).y0, y_open + 120.f, 0.5f);

    s.pointer_up({start.x, start.y + 120.f});

    Element* exiting = find_by_slot(s.doc.root, "drawer-content");
    REQUIRE(exiting == panel);
    EXPECT_EQ(attr_of(exiting, "data-state"), "closed");
    EXPECT_NEAR(live_translate_of(motion).y, 120.f, 0.1f);
    EXPECT(s.box(panel).y0 >= y_open + 119.f);

    s.advance(400);
    EXPECT(find_by_slot(s.doc.root, "drawer-content") == nullptr);
  }

  // Reopening mid-exit resets the preserved drag offset cleanly to y = 0.
  {
    Screen s({.animate = true});
    route(s);
    static StateHandle<bool> ext_open;
    s.mount([]() -> Node* {
      ext_open = use_state(true);
      return Dialog({.open = ext_open.get(), .on_open_change = [](bool v) { ext_open.set(v); }},
                    component(components::detail::DrawerContent,
                         DialogContentProps{.classes = "h-[200px] data-[state=closed]:animate-out "
                                                       "data-[state=closed]:slide-out-to-bottom data-[state=closed]:duration-300"},
                         DialogTitle({}, "ReopenExit")));
    });
    Element* panel = s.get_by_role(Role::Dialog, "ReopenExit");
    Element* grip = find_by_slot(panel, "drawer-grip");
    REQUIRE(panel && grip && panel->parent);
    Element* motion = panel->parent;
    f32 y_open = s.box(panel).y0;
    V2 start = center_of(s.box(grip));

    s.pointer_down(start);
    s.pointer_move({start.x, start.y + 120.f});
    s.pointer_up({start.x, start.y + 120.f});

    REQUIRE(find_by_slot(s.doc.root, "drawer-content") == panel);
    EXPECT_NEAR(live_translate_of(motion).y, 120.f, 0.1f);

    ext_open.set(true);
    s.act();
    EXPECT_EQ(attr_of(panel, "data-state"), "open");
    EXPECT_NEAR(live_translate_of(motion).y, 0.f, 0.1f);
    EXPECT_NEAR(s.box(panel).y0, y_open, 0.5f);
  }

  // Controlled refusal even when MouseMove and MouseUp arrive before a drag render resets offset.
  {
    Screen s;
    route(s);
    static u32 closes = 0;
    closes = 0;
    s.mount([]() -> Node* {
      return Dialog({.open = true,
                     .on_open_change =
                         [](bool v) {
                           if (!v) ++closes;
                         }},
                    component(components::detail::DrawerContent, DialogContentProps{.classes = "h-[200px]"},
                         DialogTitle({}, "SameFrameRefusal")));
    });
    Element* panel = s.get_by_role(Role::Dialog, "SameFrameRefusal");
    Element* grip = find_by_slot(panel, "drawer-grip");
    REQUIRE(panel && grip && panel->parent);
    Element* motion = panel->parent;
    V2 start = center_of(s.box(grip));
    V2 end = {start.x, start.y + 120.f};

    s.pointer_down(start);
    s.rt.input({.kind = platform::EventKind::MouseMove, .pos = end, .time = s.clock});
    s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = end, .time = s.clock});
    s.act();

    EXPECT_EQ(closes, 1u);
    EXPECT(s.query_by_role(Role::Dialog) == panel);
    EXPECT_NEAR(live_translate_of(motion).y, 0.f, 0.1f);
    EXPECT(within(grip, hit_test(&s.doc, start).el));

    // A new press on drawer-grip (DragPhase::Armed) arriving before the refusal frame renders
    // must still reset live_translate rather than stranding the offset after release.
    s.pointer_down(start);
    s.rt.input({.kind = platform::EventKind::MouseMove, .pos = end, .time = s.clock});
    s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = end, .time = s.clock});
    REQUIRE(within(grip, hit_test(&s.doc, end).el));
    s.rt.input({.kind = platform::EventKind::MouseDown,
                .button = platform::MouseButton::Left,
                .clicks = 1,
                .pos = end,
                .time = s.clock});
    s.act();
    s.pointer_up(end);

    EXPECT_EQ(closes, 2u);
    EXPECT(s.query_by_role(Role::Dialog) == panel);
    EXPECT_NEAR(live_translate_of(motion).y, 0.f, 0.1f);
    EXPECT(within(grip, hit_test(&s.doc, start).el));
  }
}

TEST(ui_drawer_grip_diagonal_touch_does_not_scroll_content) {
  // Standard scrollable drawer: diagonal-first touch on drawer-grip must not fall through to touch-pan.
  {
    Screen s;
    route(s);
    s.mount([]() -> Node* {
      return Dialog({.default_open = true},
                    component(components::detail::DrawerContent, DialogContentProps{.classes = "h-[200px]"},
                         DialogTitle({}, "TouchGrip"), make_rows(25)));
    });
    Element* panel = s.get_by_role(Role::Dialog, "TouchGrip");
    Element* grip = find_by_slot(panel, "drawer-grip");
    Element* first_row = s.get_by_test_id("row-0");
    REQUIRE(panel && grip && first_row);
    EXPECT(grip->style && grip->style->touch_action == TouchAction::None);
    Rect row_before = s.box(first_row);
    V2 start = center_of(s.box(grip));

    s.touch_down(1, start);
    s.touch_move(1, {start.x + 5.f, start.y - 2.f});
    s.touch_move(1, {start.x + 5.f, start.y - 20.f});
    s.touch_move(1, {start.x + 5.f, start.y - 80.f});
    s.touch_up(1, {start.x + 5.f, start.y - 80.f});

    EXPECT_NEAR(panel->scroll().y, 0.f, 0.1f);
    EXPECT_NEAR(s.box(first_row).y0, row_before.y0, 0.5f);
  }

  // Even if caller explicitly puts overflow-y-auto on DrawerContent at a height where panel itself
  // overflows, touch-none on grip prevents panning.
  {
    Screen s;
    route(s);
    s.mount([]() -> Node* {
      return Dialog({.default_open = true},
                    component(components::detail::DrawerContent, DialogContentProps{.classes = "h-[48px] overflow-y-auto"},
                         DialogTitle({}, "TouchGripOverflow"), make_rows(25)));
    });
    Element* panel = s.get_by_role(Role::Dialog, "TouchGripOverflow");
    Element* grip = find_by_slot(panel, "drawer-grip");
    REQUIRE(panel && grip);
    REQUIRE(scroll_max(panel).y > 0.f);
    Rect grip_before = s.box(grip);
    V2 start = center_of(grip_before);

    s.touch_down(1, start);
    s.touch_move(1, {start.x + 5.f, start.y - 2.f});
    s.touch_move(1, {start.x + 5.f, start.y - 20.f});
    s.touch_move(1, {start.x + 5.f, start.y - 80.f});
    s.touch_up(1, {start.x + 5.f, start.y - 80.f});

    EXPECT_NEAR(panel->scroll().y, 0.f, 0.1f);
    EXPECT_NEAR(s.box(grip).y0, grip_before.y0, 0.5f);
  }
}

TEST(ui_drawer_body_focus_tab_stays_in_scope) {
  // Non-modal drawer with a close button: clicking non-focusable body content focuses the scroll
  // body (tab_index == -2), and Shift+Tab wraps to the close button instead of escaping to Page
  // and dismissing the drawer.
  {
    Screen s;
    route(s);
    s.mount([]() {
      return div("relative h-screen w-screen", el(Tag::Button, "fixed top-4 left-4 h-10 w-24", "Page"),
                    Dialog({.default_open = true, .modal = false},
                           component(components::detail::DrawerContent, DialogContentProps{.classes = "h-[200px]"},
                                DialogTitle({}, "NonModalBodyShiftTab"), make_rows(10))));
    });
    Element* panel = s.get_by_role(Role::Dialog, "NonModalBodyShiftTab");
    Element* close_btn = find_by_slot(panel, "drawer-close");
    Element* first_row = s.get_by_test_id("row-0");
    REQUIRE(panel && close_btn && first_row && first_row->parent && first_row->parent->parent);
    Element* body = first_row->parent->parent;
    REQUIRE(body->parent == panel && body->tab_index == -2);

    s.click(first_row);
    REQUIRE(s.doc.focus == body);

    s.tab(true);
    EXPECT(s.query_by_role(Role::Dialog) == panel);
    EXPECT(s.doc.focus == close_btn);

    if (s.query_by_role(Role::Dialog) == panel) {
      s.click(first_row);
      REQUIRE(s.doc.focus == body);
      s.tab();
      EXPECT(s.query_by_role(Role::Dialog) == panel);
      EXPECT(s.doc.focus == close_btn);
    }
  }

  // Non-modal drawer without a close button or tabbable children: after clicking non-focusable
  // body content, both Tab and Shift+Tab keep focus on the body without dismissing the drawer.
  for (u32 dir = 0; dir < 2; ++dir) {
    bool back = dir != 0;
    Screen s;
    route(s);
    s.mount([]() {
      return div(
          "relative h-screen w-screen", el(Tag::Button, "fixed top-4 left-4 h-10 w-24", "Page"),
          Dialog({.default_open = true, .modal = false},
                 component(components::detail::DrawerContent, DialogContentProps{.classes = "h-[200px]", .show_close_button = false},
                      DialogTitle({}, "NonModalNoTabbables"), make_rows(10))));
    });
    Element* panel = s.get_by_role(Role::Dialog, "NonModalNoTabbables");
    Element* first_row = s.get_by_test_id("row-0");
    REQUIRE(panel && first_row && first_row->parent && first_row->parent->parent);
    Element* body = first_row->parent->parent;
    REQUIRE(body->parent == panel && body->tab_index == -2);

    s.click(first_row);
    REQUIRE(s.doc.focus == body);

    s.tab(back);
    EXPECT(s.query_by_role(Role::Dialog) == panel);
    EXPECT(s.doc.focus == body);
  }

  // Modal drawer with a later visible Toaster portal: clicking non-focusable body content and
  // pressing Shift+Tab moves focus to drawer-close without bouncing to the toast or firing
  // on_interact_outside.
  {
    Screen s;
    route(s);
    static u32 interact_outside = 0;
    static u32 toast_focuses = 0;
    interact_outside = 0;
    toast_focuses = 0;
    s.mount([]() {
      return div(
          "relative h-screen w-screen",
          Dialog({.default_open = true, .modal = true},
                 component(components::detail::DrawerContent,
                      DialogContentProps{.classes = "h-[200px]", .on_interact_outside = [](Event&) { ++interact_outside; }},
                      DialogTitle({}, "ModalWithToaster"), make_rows(10))),
          Toaster({.position = ToastPosition::TopRight}));
    });
    toast("Background notice", {.test_id = "drawer-toast"});
    s.act();
    Element* panel = s.get_by_role(Role::Dialog, "ModalWithToaster");
    Element* close_btn = find_by_slot(panel, "drawer-close");
    Element* first_row = s.get_by_test_id("row-0");
    Element* toast_el = s.get_by_test_id("drawer-toast");
    REQUIRE(panel && close_btn && first_row && first_row->parent && first_row->parent->parent && toast_el);
    Element* body = first_row->parent->parent;
    REQUIRE(body->parent == panel && body->tab_index == -2);
    REQUIRE(!is_inert(&s.doc, toast_el) && toast_el->tab_index == 0);
    u32 focus_listener = add_document_listener(
        &s.doc, EventType::FocusIn,
        [toast_el](Event& e) {
          if (within(toast_el, e.target)) ++toast_focuses;
        },
        true);

    s.click(first_row);
    REQUIRE(s.doc.focus == body);

    s.tab(true);
    EXPECT(s.query_by_role(Role::Dialog) == panel);
    EXPECT(s.doc.focus == close_btn);
    EXPECT_EQ(toast_focuses, 0u);
    EXPECT_EQ(interact_outside, 0u);

    remove_document_listener(&s.doc, focus_listener);
    toast_dismiss();
    s.act();
    s.advance(500);
  }

  // Nested tab_index(-1) elements between and after tabbable children keep Tab / Shift+Tab inside
  // the focus scope in document order and wrap cleanly at the trailing edge.
  {
    Screen s;
    route(s);
    s.mount([]() {
      return div(
          "relative h-screen w-screen", el(Tag::Button, "fixed top-4 left-4 h-10 w-24", "Page"),
          Dialog({.default_open = true, .modal = false},
                 component(components::detail::DrawerContent, DialogContentProps{.classes = "h-[200px]", .show_close_button = false},
                      DialogTitle({}, "NestedNegTabIndex"), el(Tag::Button, "h-8 w-24", "First"),
                      div("h-8", "Mid")->tab_index(-1)->test_id("neg-mid"), el(Tag::Button, "h-8 w-24", "Second"),
                      div("h-8", "After")->tab_index(-1)->test_id("neg-after"))));
    });
    Element* panel = s.get_by_role(Role::Dialog, "NestedNegTabIndex");
    Element* first_btn = s.get_by_role(Role::Button, "First");
    Element* second_btn = s.get_by_role(Role::Button, "Second");
    Element* mid = s.get_by_test_id("neg-mid");
    Element* after = s.get_by_test_id("neg-after");
    REQUIRE(panel && first_btn && second_btn && mid && after);

    s.click(mid);
    REQUIRE(s.doc.focus == mid);
    s.tab();
    EXPECT(s.query_by_role(Role::Dialog) == panel);
    EXPECT(s.doc.focus == second_btn);

    s.click(mid);
    REQUIRE(s.doc.focus == mid);
    s.tab(true);
    EXPECT(s.query_by_role(Role::Dialog) == panel);
    EXPECT(s.doc.focus == first_btn);

    s.click(after);
    REQUIRE(s.doc.focus == after);
    s.tab();
    EXPECT(s.query_by_role(Role::Dialog) == panel);
    EXPECT(s.doc.focus == first_btn);

    if (s.query_by_role(Role::Dialog) == panel) {
      s.click(after);
      REQUIRE(s.doc.focus == after);
      s.tab(true);
      EXPECT(s.query_by_role(Role::Dialog) == panel);
      EXPECT(s.doc.focus == second_btn);
    }
  }
}

}  // namespace iw::ui::test_drawer
