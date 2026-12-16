// Gestures (ui/gesture.h) on the real pipeline with the fake clock: the start threshold, pointer
// capture, axis locking, release velocity, cancellation (Escape, the window losing focus), the
// swallowed click, a fling that snaps with a transition, allocations, touch and pen pointers (a
// drag per contact, pressure, nested claims, touch panning), and the physics helpers.
#include "../apps/gallery/gesture_demo.h"
#include "test.h"
#include "ui/components/carousel.h"
#include "ui/components/menu.h"
#include "ui/components/slider.h"
#include "ui/events_internal.h"  // the press counter (a seeded wrap)
#include "ui/gesture.h"
#include "ui/scroll_motion_internal.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::test_gesture {

using testing::Screen;
using testing::Role;
using testing::ScreenOptions;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

struct Log {
  u32 starts = 0, moves = 0, ends = 0, clicks = 0;
  DragInfo start, move, end;
};
static Log g_log;
static DragAxis g_axis = DragAxis::Both;
static f32 g_threshold = 3;

Node* DragBox() {
  Drag d = use_drag({.axis = g_axis,
                         .threshold = g_threshold,
                         .on_start = [](const DragInfo& i) { g_log.starts++, g_log.start = i; },
                         .on_move = [](const DragInfo& i) { g_log.moves++, g_log.move = i; },
                         .on_end = [](const DragInfo& i) { g_log.ends++, g_log.end = i; }});
  Node* area = div("h-20 w-40", div("size-4")->test_id("child"))->test_id("area")->on_click([] { g_log.clicks++; });
  return div("p-10", d.bind(area)->data("dragging", d.dragging ? Str("true") : Str("false")));
}

static void reset(DragAxis axis = DragAxis::Both, f32 threshold = 3) {
  g_log = {};
  g_axis = axis;
  g_threshold = threshold;
}

static V2 center(Screen& s, Str id) {
  Rect r = s.box(s.get_by_test_id(id));
  return {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
}

static bool dragging_attr(Screen& s) {
  const Attr* a = find_attr(s.get_by_test_id("area"), "data-dragging");
  return a && a->value == "true";
}

TEST(ui_gesture_threshold_then_drag) {
  reset();
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 2, c.y});
  EXPECT_EQ(g_log.starts, 0);  // below the threshold: still a press
  EXPECT(!dragging_attr(s));
  s.pointer_move({c.x + 5, c.y + 1});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.moves, 1);  // the movement that crossed the threshold
  EXPECT_NEAR(g_log.start.offset.x, 0, 1e-4);
  EXPECT_NEAR(g_log.move.offset.x, 5, 1e-4);
  EXPECT_NEAR(g_log.move.offset.y, 1, 1e-4);
  EXPECT(dragging_attr(s));
  s.pointer_move({c.x + 9, c.y + 1});
  EXPECT_EQ(g_log.moves, 2);
  EXPECT_NEAR(g_log.move.delta.x, 4, 1e-4);
  s.pointer_up({c.x + 9, c.y + 1});
  EXPECT_EQ(g_log.ends, 1);
  EXPECT(!g_log.end.cancelled);
  EXPECT_NEAR(g_log.end.offset.x, 9, 1e-4);
  EXPECT(!dragging_attr(s));
  EXPECT_EQ(g_log.clicks, 0);  // the release after a drag does not click
  // A press without movement stays a click.
  s.click(s.get_by_test_id("area"));
  EXPECT_EQ(g_log.clicks, 1);
  EXPECT_EQ(g_log.starts, 1);
  // Movement under the threshold is a click too.
  s.pointer_down(c);
  s.pointer_up({c.x + 2, c.y});
  EXPECT_EQ(g_log.clicks, 2);
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.ends, 1);
}

TEST(ui_gesture_capture_outside_and_from_child) {
  reset();
  Screen s;
  route(s);
  s.mount(DragBox);
  Rect box = s.box(s.get_by_test_id("area"));
  V2 c = center(s, "child");  // pressed on the child: the drag belongs to the bound area
  s.pointer_down(c);
  s.pointer_move({c.x + 300, c.y + 200});  // far outside the area
  EXPECT_EQ(g_log.starts, 1);
  EXPECT(g_log.start.el == s.get_by_test_id("area"));
  EXPECT_NEAR(g_log.start.box.x0, box.x0, 1e-3);
  EXPECT_NEAR(g_log.start.box.x1, box.x1, 1e-3);
  s.pointer_move({c.x + 500, c.y + 300});
  EXPECT_NEAR(g_log.move.offset.x, 500, 1e-3);
  EXPECT_NEAR(g_log.move.offset.y, 300, 1e-3);
  s.pointer_up({c.x + 500, c.y + 300});
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_NEAR(g_log.end.pos.x, c.x + 500, 1e-3);
}

TEST(ui_gesture_capture_transfer_coalesces_move_until_start_returns) {
  reset();
  Screen s;
  route(s);
  s.mount([]() {
    Drag drag = use_drag({
        .on_start = [](const DragInfo&) {
          EXPECT_EQ(g_log.moves, 0);
          ++g_log.starts;
        },
        .on_move = [](const DragInfo& i) {
          EXPECT_EQ(g_log.starts, 1);
          EXPECT_EQ(g_log.ends, 0);
          ++g_log.moves;
          g_log.move = i;
        },
        .on_end = [](const DragInfo& i) {
          EXPECT_EQ(g_log.moves, 1);
          EXPECT(!i.cancelled);
          ++g_log.ends;
        }});
    Node* child = div("size-10")->test_id("child")->on(EventType::PointerCancel, [doc = document()](Event& e) {
      events_handle(doc, {.kind = platform::EventKind::MouseMove, .pos = {e.pos.x + 7, e.pos.y}});
    });
    return drag.bind(div("w-40 h-20", child));
  });
  V2 c = center(s, "child");
  s.pointer_down(c);
  s.pointer_move({c.x + 5, c.y});  // capture transfer dispatches another move at +12
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.moves, 1);
  EXPECT_EQ(g_log.move.offset.x, 12);
  EXPECT_EQ(g_log.move.delta.x, 12);
  s.pointer_up({c.x + 12, c.y});
  EXPECT_EQ(g_log.ends, 1);
}

TEST(ui_gesture_start_coalesces_moves_back_to_press_position) {
  reset();
  Screen s;
  route(s);
  s.mount([]() {
    Drag drag = use_drag({
        .on_start = [doc = document()](const DragInfo& i) {
          events_handle(doc, {.kind = platform::EventKind::MouseMove, .pos = {i.start.x + 14, i.start.y}});
          events_handle(doc, {.kind = platform::EventKind::MouseMove, .pos = i.start});
          EXPECT_EQ(g_log.moves, 0);
        },
        .on_move = [](const DragInfo& i) { ++g_log.moves; g_log.move = i; }});
    return drag.bind(div("w-40 h-20")->test_id("area"));
  });
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 5, c.y});
  EXPECT_EQ(g_log.moves, 1);
  EXPECT_EQ(g_log.move.offset.x, 0);
  s.pointer_up(c);
}

template <platform::EventKind Terminal>
static void check_start_cancel_sample() {
  reset();
  Screen s;
  route(s);
  s.mount([]() {
    Drag drag = use_drag({
        .on_start = [doc = document()](const DragInfo& i) {
          ++g_log.starts;
          V2 pos = {i.start.x + 12, i.start.y};
          events_handle(doc, {.kind = platform::EventKind::MouseMove, .pos = pos});
          if constexpr (Terminal == platform::EventKind::KeyDown)
            events_handle(doc, {.kind = Terminal, .key = platform::Key::Escape});
          else
            events_handle(doc, {.kind = Terminal, .pos = pos});
        },
        .on_move = [](const DragInfo&) { ++g_log.moves; },
        .on_end = [](const DragInfo& i) { ++g_log.ends; g_log.end = i; }});
    return drag.bind(div("w-40 h-20"));
  });
  s.pointer_down({100, 25});
  s.pointer_move({105, 25});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT(g_log.end.cancelled);
  EXPECT_EQ(g_log.end.pos.x, 112);
  EXPECT_EQ(g_log.end.offset.x, 12);
  EXPECT_EQ(g_log.end.delta.x, 12);
  s.pointer_up({112, 25});
  EXPECT_EQ(g_log.moves, 0);
  EXPECT_EQ(g_log.ends, 1);
}

TEST(ui_gesture_start_cancel_sample_escape) {
  check_start_cancel_sample<platform::EventKind::KeyDown>();
}

TEST(ui_gesture_start_cancel_sample_pointer) {
  check_start_cancel_sample<platform::EventKind::MouseCancel>();
}

TEST(ui_gesture_child_cancel_before_threshold_disarms_area) {
  reset();
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 child = center(s, "child");
  s.pointer_down(child);
  s.rt.input({.kind = platform::EventKind::MouseCancel, .pos = child});
  s.act();
  s.pointer_move(center(s, "area"));
  EXPECT_EQ(g_log.starts, 0);
  EXPECT_EQ(g_log.ends, 0);
  EXPECT(!dragging_attr(s));
}

TEST(ui_gesture_local_axis_rotated_scaled_threshold) {
  reset(DragAxis::X, 5);
  Screen s;
  s.mount(+[]() {
    return div("p-24", div("size-40 rotate-90 scale-200", DragBox()));
  });
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x, c.y + 8});  // only four local pixels
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_move({c.x, c.y + 12});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.move.pos.y - g_log.move.start.y, 12);
  s.pointer_up({c.x, c.y + 12});
  EXPECT_EQ(g_log.ends, 1);
}

TEST(ui_gesture_local_axis_skew_nested_ownership) {
  reset(DragAxis::X);
  static u32 outer_starts;
  outer_starts = 0;
  Screen s;
  s.mount(+[]() {
    Drag outer = use_drag({.axis = DragAxis::Y, .on_start = [](const DragInfo&) { ++outer_starts; }});
    return outer.bind(div("p-24", div("w-40 skew-y-[60deg]", DragBox())));
  });
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 10, c.y + 17});  // inner local X and outer Y both qualify
  s.pointer_move({c.x + 10, c.y + 40});
  s.pointer_up({c.x + 10, c.y + 40});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT(!g_log.end.cancelled);
  EXPECT_EQ(outer_starts, 0);
  s.pointer_down(c);
  s.pointer_move({c.x, c.y + 15});  // local Y: inner yields this press
  s.pointer_up({c.x, c.y + 15});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(outer_starts, 1);
}

TEST(ui_gesture_local_axis_singular_press_declined) {
  reset(DragAxis::X, 0);
  Screen s;
  s.mount(+[]() { return div("scale-x-0", DragBox()); });
  // Hit testing normally excludes collapsed elements. Exercise an explicitly targeted press.
  Event down{};
  down.type = EventType::PointerDown;
  down.target = s.get_by_test_id("area");
  down.button = platform::MouseButton::Left;
  dispatch(&s.doc, down);
  EXPECT_EQ(g_log.starts, 0);
}

template<bool FromAccept>
static void check_displaced_down() {
  reset();
  static u32 transfers, accepts, releases;
  transfers = accepts = releases = 0;
  Screen s;
  s.mount(+[]() {
    Drag parent = use_drag({
        .threshold = 5,
        .accept = [doc = document()](const Event& e) {
          ++accepts;
          if constexpr (FromAccept) {
            if (!transfers) {
              ++transfers;
              set_pointer_capture(doc, e.current->next);
            }
          }
          return true;
        },
        .on_start = [](const DragInfo& d) { ++g_log.starts; g_log.start = d; }});
    Node* child = div("size-10");
    if constexpr (!FromAccept) {
      Drag immediate = use_drag({.threshold = 0, .on_start = [doc = document()](const DragInfo& d) {
        ++transfers;
        set_pointer_capture(doc, d.el->parent->next);
      }});
      child = immediate.bind(child);
    }
    return div("flex", parent.bind(div("w-40 h-10", child)),
                  div("size-10")->on_pointer_up([] { ++releases; }));
  });
  s.pointer_down({20, 20});
  s.pointer_up({180, 20});
  EXPECT_EQ(transfers, 1);
  EXPECT_EQ(releases, 1);
  EXPECT_EQ(accepts, FromAccept ? 1 : 0);
  // Deliver the next down directly: no intervening hover move over the parent.
  s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .pos = {100, 20}});
  s.act();
  s.pointer_move({101, 20});
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_move({105, 20});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.start.start.x, 100);
  s.pointer_up({105, 20});
}

TEST(ui_gesture_displaced_down_after_child_claim) { check_displaced_down<false>(); }
TEST(ui_gesture_displaced_down_during_accept) { check_displaced_down<true>(); }

TEST(ui_gesture_press_identity_resumed_move) {
  reset(DragAxis::X, 5);
  Screen s;
  s.mount(+[]() {
    Drag drag = use_drag({.threshold = 5, .on_start = [](const DragInfo& d) {
      ++g_log.starts; g_log.start = d;
    }});
    return drag.bind(div("w-40 h-20"))->on(EventType::PointerMove, [doc = document()](Event& e) {
      if (e.pos.x != 26) return;
      events_handle(doc, {.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = e.pos});
      events_handle(doc, {.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .pos = {100, 20}});
    }, true);
  });
  s.pointer_down({20, 20});
  s.pointer_move({26, 20});
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_move({101, 20});
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_move({105, 20});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.start.start.x, 100);
  s.pointer_up({105, 20});
}

TEST(ui_gesture_press_identity_foreign_capture_and_hover) {
  reset(DragAxis::X, 5);
  Screen s;
  s.mount(+[]() {
    Drag drag = use_drag({.axis = DragAxis::X, .threshold = 5,
      .accept = [](const Event&) { ++g_log.clicks; return true; },
      .on_start = [](const DragInfo& d) { ++g_log.starts; g_log.start = d; }});
    return div("flex", drag.bind(div("w-40 h-10", div("size-10"))), div("size-10"));
  });
  s.pointer_down({180, 20}, platform::MouseButton::Right);
  s.pointer_down({20, 20});
  s.pointer_up({20, 20});
  s.pointer_up({180, 20}, platform::MouseButton::Right);
  s.pointer_move({100, 20});
  EXPECT_EQ(g_log.clicks, 0);  // the primary release route never included this candidate
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_down({100, 20});
  s.pointer_move({101, 20});
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_move({105, 20});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.start.start.x, 100);
  s.pointer_up({105, 20});
}

TEST(ui_gesture_press_identity_targeted_dispatch) {
  const bool modes[] = {false, true};
  for (bool listeners : modes) {
    reset(DragAxis::X, 0);
    Screen s;
    s.mount(DragBox);
    auto listener = add_document_listener(&s.doc, EventType::PointerDown, [](Event&) { ++g_log.clicks; });
    auto* target = s.get_by_test_id("area");
    Event down{.type = EventType::PointerDown, .target = target, .button = platform::MouseButton::Left};
    Event up{.type = EventType::PointerUp, .target = target, .button = platform::MouseButton::Left};
    up.stop_propagation();  // retirement does not require the targeted event to reach the binding
    dispatch(listeners ? &s.doc : nullptr, down);
    dispatch(listeners ? &s.doc : nullptr, up);
    EXPECT_EQ(g_log.starts, 1);
    EXPECT_EQ(g_log.ends, 1);
    EXPECT_EQ(g_log.clicks, listeners ? 1 : 0);
    remove_document_listener(&s.doc, listener);
  }
}

TEST(ui_gesture_lifecycle_release_inside_native_enter) {
  reset();
  static u32 enters;
  enters = 0;
  Screen s;
  s.mount(+[]() {
    Drag drag = use_drag({.threshold = 5, .on_start = [](const DragInfo&) { ++g_log.starts; }});
    return drag.bind(div("w-40 h-10"))->on_pointer_enter([doc = document()](Event& e) {
      if (e.pos.x != 20) return;
      ++enters;
      events_handle(doc, {.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = e.pos});
    });
  });
  s.pointer_move({200, 20});
  s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .pos = {20, 20}});
  s.act();
  REQUIRE_EQ(enters, 1);
  s.pointer_move({26, 20});
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_down({100, 20});
  s.pointer_move({105, 20});
  EXPECT_EQ(g_log.starts, 1);
  s.pointer_up({105, 20});
}

TEST(ui_gesture_lifecycle_stopped_release_retires_owner) {
  reset(DragAxis::X, 0);
  Screen s;
  s.mount(DragBox);
  u32 stops = 0;
  auto listener = add_document_listener(&s.doc, EventType::PointerUp, [&stops](Event& e) {
    if (!stops++) e.stop_propagation();
  }, true);
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_up({c.x + 7, c.y});
  REQUIRE_EQ(stops, 1);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT(!g_log.end.cancelled);
  EXPECT_EQ(g_log.end.offset.x, 7);
  EXPECT(!dragging_attr(s));
  s.pointer_down(c);
  s.pointer_up(c);
  EXPECT_EQ(g_log.starts, 2);
  EXPECT_EQ(g_log.ends, 2);
  EXPECT_EQ(g_log.clicks, 0);
  remove_document_listener(&s.doc, listener);
}

TEST(ui_gesture_lifecycle_end_can_press_a_different_binding) {
  reset();
  Screen s;
  s.mount(+[]() {
    Drag first = use_drag({.threshold = 0, .on_end = [doc = document()](const DragInfo&) {
      events_handle(doc, {.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .pos = {60, 20}});
    }});
    Drag next = use_drag({.threshold = 5, .on_start = [](const DragInfo& d) { ++g_log.starts; g_log.start = d; },
                              .on_end = [](const DragInfo&) { ++g_log.ends; }});
    return div("flex", first.bind(div("size-10")), next.bind(div("size-10")));
  });
  s.pointer_down({20, 20});
  s.pointer_up({20, 20});
  s.pointer_move({61, 20});
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_move({90, 20});  // outside both bindings, still captured by the second
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.start.start.x, 60);
  s.pointer_up({90, 20});
  EXPECT_EQ(g_log.ends, 1);
}

TEST(ui_gesture_targeted_cancel_releases_owned_capture) {
  const bool modes[] = {false, true};
  for (bool with_document : modes) {
    reset();
    Screen s;
    s.mount(+[]() {
      Drag a = use_drag({.threshold = 0, .on_end = [](const DragInfo& d) {
        EXPECT(d.cancelled);
        ++g_log.ends;
      }});
      Drag b = use_drag({.threshold = 0, .on_start = [](const DragInfo& d) {
        ++g_log.starts;
        g_log.start = d;
      }});
      return div("flex", a.bind(div("size-10")->test_id("a")), b.bind(div("size-10")));
    });
    Document* listeners = with_document ? &s.doc : nullptr;
    Element* a = s.get_by_test_id("a");
    Event down{.type = EventType::PointerDown, .target = a, .pos = {20, 20}, .button = platform::MouseButton::Left};
    dispatch(listeners, down);
    Event cancel{.type = EventType::PointerCancel, .target = a};
    dispatch(listeners, cancel);
    REQUIRE_EQ(g_log.ends, 1);
    s.pointer_down({60, 20});
    EXPECT_EQ(g_log.starts, 1);
    EXPECT_EQ(g_log.start.start.x, 60);
    s.pointer_up({60, 20});
  }
}

TEST(ui_gesture_native_replacement_releases_only_owned_capture) {
  const bool modes[] = {false, true};
  for (bool transfer : modes) {
    reset();
    Screen s;
    static bool redirect;
    redirect = transfer;
    s.mount(+[]() {
      Drag a = use_drag({.threshold = 0, .on_end = [doc = document()](const DragInfo& d) {
        EXPECT(d.cancelled);
        ++g_log.ends;
        if (redirect) set_pointer_capture(doc, d.el->next->next);
      }});
      Drag b = use_drag({.threshold = 0, .on_start = [](const DragInfo& d) {
        ++g_log.starts;
        g_log.start = d;
      }});
      return div("flex", a.bind(div("size-10")), b.bind(div("size-10")),
                    div("size-10")->on_pointer_up([] { ++g_log.clicks; }));
    });
    s.pointer_down({20, 20});
    s.pointer_down({60, 20});  // replaces A without an intervening release
    REQUIRE_EQ(g_log.ends, 1);
    EXPECT_EQ(g_log.starts, transfer ? 0 : 1);
    if (!transfer) EXPECT_EQ(g_log.start.start.x, 60);
    s.pointer_up({60, 20});
    EXPECT_EQ(g_log.clicks, transfer ? 1 : 0);  // the third binding retained deliberate capture
  }
}

enum class AfterEscape { Replace, TargetedCancel, TargetedUp };
enum class CaptureAtEnd { Owned, Transferred, RightHeld, RightReleasedBeforeNextPress };

static void check_escape_capture(AfterEscape after, bool with_document = true, CaptureAtEnd capture = CaptureAtEnd::Owned) {
  reset();
  Screen s;
  s.mount(+[]() {
    Drag a = use_drag({.threshold = 0, .on_end = [](const DragInfo& d) {
      EXPECT(d.cancelled);
      ++g_log.ends;
    }});
    Drag b = use_drag({.threshold = 0, .on_start = [](const DragInfo& d) {
      ++g_log.starts;
      g_log.start = d;
    }});
    return div("flex", a.bind(div("size-10")->test_id("a")->on_pointer_up([](Event& e) {
                    if (e.button == platform::MouseButton::Right) ++g_log.clicks;
                  })),
                  b.bind(div("size-10")->on(EventType::PointerMove, [](Event&) { ++g_log.moves; })),
                  div("size-10")->test_id("other")->on_pointer_up([] { ++g_log.clicks; }));
  });
  s.pointer_down({20, 20});
  s.key(platform::Key::Escape);
  REQUIRE_EQ(g_log.ends, 1);
  bool transfer = capture == CaptureAtEnd::Transferred;
  bool release_first = capture == CaptureAtEnd::RightReleasedBeforeNextPress;
  bool held = capture == CaptureAtEnd::RightHeld || release_first;
  bool retained = transfer || held;
  if (transfer) set_pointer_capture(&s.doc, s.get_by_test_id("other"));
  if (held) s.pointer_down({20, 20}, platform::MouseButton::Right);
  if (after != AfterEscape::Replace) {
    bool up = after == AfterEscape::TargetedUp;
    Event terminal{.type = up ? EventType::PointerUp : EventType::PointerCancel, .target = s.get_by_test_id("a"),
                   .button = up ? platform::MouseButton::Left : platform::MouseButton::None};
    dispatch(with_document ? &s.doc : nullptr, terminal);
    s.pointer_move({60, 20});  // test the capture route before another down can change it
    EXPECT_EQ(g_log.moves, retained ? 0 : 1);
  }
  if (release_first) {
    s.pointer_up({60, 20}, platform::MouseButton::Right);
    EXPECT_EQ(g_log.clicks, 1);
  }
  s.pointer_down({60, 20});  // no native left up since Escape
  bool b_starts = !retained || release_first;
  EXPECT_EQ(g_log.starts, b_starts ? 1 : 0);
  if (b_starts) EXPECT_EQ(g_log.start.start.x, 60);
  s.pointer_up({60, 20});
  if (held && !release_first) s.pointer_up({60, 20}, platform::MouseButton::Right);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_EQ(g_log.clicks, retained ? 1 : 0);
}

TEST(ui_gesture_escape_capture_native_replacement) { check_escape_capture(AfterEscape::Replace); }
TEST(ui_gesture_escape_capture_targeted_cancel) {
  check_escape_capture(AfterEscape::TargetedCancel, false);
  check_escape_capture(AfterEscape::TargetedCancel, true);
  check_escape_capture(AfterEscape::TargetedCancel, true, CaptureAtEnd::Transferred);
}
TEST(ui_gesture_escape_capture_targeted_up) {
  check_escape_capture(AfterEscape::TargetedUp, false);
  check_escape_capture(AfterEscape::TargetedUp, true);
  check_escape_capture(AfterEscape::TargetedUp, true, CaptureAtEnd::Transferred);
  check_escape_capture(AfterEscape::TargetedUp, true, CaptureAtEnd::RightHeld);
}
TEST(ui_gesture_escape_capture_last_button_up) {
  check_escape_capture(AfterEscape::TargetedUp, true, CaptureAtEnd::RightReleasedBeforeNextPress);
  check_escape_capture(AfterEscape::TargetedUp, false, CaptureAtEnd::RightReleasedBeforeNextPress);
}

TEST(ui_gesture_secondary_down_keeps_primary_click_consumed) {
  reset();
  Screen s;
  s.mount(+[]() {
    Drag drag = use_drag({.threshold = 5, .on_end = [](const DragInfo& d) {
      EXPECT(!d.cancelled);
      ++g_log.ends;
    }});
    return div("flex", drag.bind(div("size-10")->on_click([] { ++g_log.clicks; })),
                  el(Tag::Button, "size-10")->disabled());
  });
  s.pointer_down({20, 20});
  s.pointer_move({26, 20});
  s.pointer_down({60, 20}, platform::MouseButton::Right);
  s.pointer_up({20, 20});
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_EQ(g_log.clicks, 0);
  s.pointer_up({60, 20}, platform::MouseButton::Right);
  s.pointer_down({20, 20});
  s.pointer_up({20, 20});
  EXPECT_EQ(g_log.clicks, 1);  // the next primary press is unconsumed
}

TEST(ui_gesture_axis_lock) {
  reset(DragAxis::X);
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 c = center(s, "area");
  // Mostly vertical first: a horizontal drag lets the press go.
  s.pointer_down(c);
  s.pointer_move({c.x + 1, c.y + 8});
  s.pointer_move({c.x + 40, c.y + 8});
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_up({c.x + 40, c.y + 8});
  EXPECT_EQ(g_log.ends, 0);
  // The axis locks displacement, not the sampled window-space velocity.
  s.drag_at(c, {60, 20});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_NEAR(g_log.end.offset.x, 60, 1e-3);
  EXPECT_EQ(g_log.end.offset.y, 0);
  EXPECT_NEAR(g_log.end.velocity.y, g_log.end.velocity.x / 3, 0.1);
  EXPECT(g_log.end.velocity.x > 0);
}

TEST(ui_gesture_release_velocity) {
  reset();
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 c = center(s, "area");
  s.drag_at(c, {200, 0}, 10, 100);  // 20 px every 10 ms: 2000 px/s
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_NEAR(g_log.end.velocity.x, 2000, 1);
  EXPECT_NEAR(g_log.end.velocity.y, 0, 1e-3);
  // Slowing down: the last 100 ms count.
  s.pointer_down(c);
  for (u32 i = 1; i <= 10; i++) {
    s.advance(10);
    s.pointer_move({c.x + 20.f * (f32)i, c.y});
  }
  for (u32 i = 1; i <= 10; i++) {
    s.advance(20);
    s.pointer_move({c.x + 200 + 5.f * (f32)i, c.y});
  }
  s.pointer_up({c.x + 250, c.y});
  EXPECT_EQ(g_log.ends, 2);
  EXPECT_NEAR(g_log.end.velocity.x, 250, 1);
  // A pointer that rested before letting go has no velocity.
  s.pointer_down(c);
  s.pointer_move({c.x + 50, c.y});
  s.advance(5);
  s.pointer_move({c.x + 100, c.y});
  EXPECT(g_log.move.velocity.x > 1000);
  s.advance(150);
  s.pointer_up({c.x + 100, c.y});
  EXPECT_EQ(g_log.ends, 3);
  EXPECT_EQ(g_log.end.velocity.x, 0);
}

TEST(ui_gesture_escape_window_blur_and_capture_loss_cancel) {
  reset();
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 30, c.y});
  EXPECT_EQ(g_log.starts, 1);
  s.key(platform::Key::Escape);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT(g_log.end.cancelled);
  EXPECT_EQ(g_log.end.velocity.x, 0);
  EXPECT(!dragging_attr(s));
  u32 moves = g_log.moves;
  s.pointer_move({c.x + 60, c.y});
  EXPECT_EQ(g_log.moves, moves);  // over until the next press
  s.pointer_up({c.x + 60, c.y});
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_EQ(g_log.clicks, 0);
  // The window loses focus mid-drag: PointerCancel.
  s.pointer_down(c);
  s.pointer_move({c.x + 30, c.y});
  EXPECT_EQ(g_log.starts, 2);
  platform::Event out = {.kind = platform::EventKind::FocusOut};
  out.time = s.clock;
  s.rt.input(out);
  s.act();
  EXPECT_EQ(g_log.ends, 2);
  EXPECT(g_log.end.cancelled);
  EXPECT(!dragging_attr(s));
  platform::Event in = {.kind = platform::EventKind::FocusIn};
  in.time = s.clock;
  s.rt.input(in);
  s.act();
  // Another window takes the mouse capture mid-drag (MouseCancel): cancelled, no click; a press
  // that did not drag clicks nothing either.
  s.pointer_down(c);
  s.pointer_move({c.x + 50, c.y});
  platform::Event lost = {.kind = platform::EventKind::MouseCancel, .pos = {c.x + 50, c.y}};
  lost.time = s.clock;
  s.rt.input(lost);
  s.act();
  EXPECT_EQ(g_log.ends, 3);
  EXPECT(g_log.end.cancelled);
  EXPECT(!dragging_attr(s));
  s.pointer_down(c);
  s.rt.input(lost);
  s.act();
  s.pointer_up(c);
  EXPECT_EQ(g_log.clicks, 0);
  EXPECT_EQ(g_log.ends, 3);
  // Escape without a drag reaches the page as usual; a new drag works.
  s.drag_at(c, {40, 0});
  EXPECT_EQ(g_log.starts, 4);
  EXPECT_EQ(g_log.ends, 4);
  EXPECT(!g_log.end.cancelled);
}

TEST(ui_gesture_zero_threshold_starts_at_press) {
  reset(DragAxis::Both, 0);
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 c = center(s, "area");
  s.pointer_down(c);
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_NEAR(g_log.start.pos.x, c.x, 1e-4);
  s.pointer_up(c);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_EQ(g_log.clicks, 0);
}

TEST(ui_gesture_drag_allocates_nothing_and_idles) {
  reset();
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 10, c.y});  // starts (a render for data-dragging, the Escape listener)
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 100; i++) {
    s.clock += 4'000'000;
    s.pointer_move({c.x + 10 + (f32)i, c.y + (f32)(i % 7)});
  }
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  EXPECT_EQ(g_log.moves, 100);  // the first loop move repeats the position: no call
  s.pointer_up({c.x + 109, c.y});
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.rt.content_wake_at(), 0);  // nothing asks for frames after the drag
}

static StateHandle<bool> g_shown;

Node* Toggled() {
  g_shown = use_state(true);
  return div("p-1", g_shown.get() ? component(DragBox) : nullptr);
}

TEST(ui_gesture_unmount_mid_drag) {
  reset();
  Screen s;
  route(s);
  s.mount(Toggled);
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 30, c.y});
  EXPECT_EQ(g_log.starts, 1);
  g_shown.set(false);
  u32 dead = detail::g_dead_handle_uses;
  s.act();
  EXPECT_EQ(g_log.ends, 1);  // cancelled as the bound element went
  EXPECT(g_log.end.cancelled);
  EXPECT_EQ(detail::g_dead_handle_uses, dead);
  // The Escape listener left with the component (the drag state's destructor): ASan checks.
  s.pointer_move({c.x + 60, c.y});
  s.key(platform::Key::Escape);
  s.pointer_up({c.x + 60, c.y});
  EXPECT_EQ(g_log.ends, 1);
}

TEST(ui_gesture_host_can_replace_pending_drag_with_another_view) {
  reset();
  Screen s;
  route(s);
  s.mount(Toggled);
  V2 c = center(s, "area");
  s.pointer_down(c);
  bool switched = false;
  auto normal = s.ui.options.request_frame;
  s.ui.options.request_frame = [&] {
    if (switched) return;
    switched = true;
    g_shown.set(false);
    s.ui.render();
  };
  s.pointer_move({c.x + 20, c.y});
  s.ui.options.request_frame = normal;
  EXPECT(switched);
  EXPECT(!s.query_by_test_id("area"));
  EXPECT_EQ(g_log.starts, 0);
  EXPECT_EQ(g_log.moves, 0);
  EXPECT_EQ(g_log.ends, 0);
  s.pointer_up(c);
  g_shown.set(true);
  s.act();
  s.drag_at(c, {30, 0});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.ends, 1);
}

// The bound element goes mid-drag while the component owning the gesture stays: the drag ends
// cancelled (the document capture went with the element), and a press on the element when it is
// back starts a new drag.
static StateHandle<bool> g_bound;

Node* BoundToggled() {
  g_bound = use_state(true);
  Drag d = use_drag({.on_start = [](const DragInfo& i) { g_log.starts++, g_log.start = i; },
                         .on_end = [](const DragInfo& i) { g_log.ends++, g_log.end = i; }});
  return div("p-10 h-40", g_bound.get() ? d.bind(div("h-20 w-40")->test_id("area")) : nullptr,
                txt("", d.dragging ? Str("dragging") : Str("idle"))->test_id("state"));
}

TEST(ui_gesture_bound_element_removed_mid_drag_cancels) {
  reset();
  Screen s;
  route(s);
  s.mount(BoundToggled);
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 30, c.y});
  EXPECT_EQ(g_log.starts, 1);
  g_bound.set(false);
  s.act();
  EXPECT_EQ(g_log.ends, 1);
  EXPECT(g_log.end.cancelled);
  s.pointer_up({c.x + 30, c.y});
  EXPECT_EQ(g_log.ends, 1);
  EXPECT(s.get_by_text("idle"));
  g_bound.set(true);
  s.act();
  s.drag_at(c, {40, 0});
  EXPECT_EQ(g_log.starts, 2);
  EXPECT_EQ(g_log.ends, 2);
  EXPECT(!g_log.end.cancelled);
}

TEST(ui_gesture_transfer_then_remove_handle_keeps_replacement_capture) {
  reset();
  Screen s;
  route(s);
  s.mount([]() {
    g_bound = use_state(true);
    auto drag = use_drag({
        .on_start = [u = &current_ui()](const DragInfo& i) {
          ++g_log.starts;
          set_pointer_capture(u->document(), i.el->next);
          g_bound.set(false);
          u->render();
          EXPECT(!i.el);
        },
        .on_move = [](const DragInfo&) { ++g_log.moves; },
        .on_end = [](const DragInfo& i) { ++g_log.ends; EXPECT(i.cancelled); }});
    return div("flex", g_bound.get() ? drag.bind(div("size-10")->test_id("area")) : nullptr,
                  div("size-10")->on_pointer_up([] { ++g_log.clicks; }));
  });
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 5, c.y});
  EXPECT(!s.query_by_test_id("area"));
  s.key(platform::Key::Escape);
  s.pointer_up({c.x + 80, c.y});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_EQ(g_log.moves, 0);
  EXPECT_EQ(g_log.clicks, 1);  // the replacement received the release outside its box
}

TEST(ui_gesture_release_frame_removes_only_handle_and_balances_end) {
  reset();
  Screen s;
  route(s);
  s.mount(BoundToggled);
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 8, c.y});
  REQUIRE_EQ(g_log.starts, 1);
  bool removed = false;
  auto normal = s.ui.options.request_frame;
  s.ui.options.request_frame = [&] {
    if (removed) return;
    removed = true;
    g_bound.set(false);
    s.ui.render();
  };
  s.pointer_up({c.x + 8, c.y});
  s.ui.options.request_frame = normal;
  EXPECT(removed && !s.query_by_test_id("area"));
  EXPECT(s.get_by_text("idle"));
  s.key(platform::Key::Escape);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT(!g_log.end.cancelled);
}

// A drag handle inside a clickable row, released over a sibling of the handle: the release lands
// on the row (the common ancestor of the press and the release), which must not click.
static u32 g_row_clicks, g_row_double_clicks;

Node* HandleRow() {
  Drag d = use_drag({.on_start = [](const DragInfo&) { g_log.starts++; }, .on_end = [](const DragInfo&) { g_log.ends++; }});
  return div("p-10",
                div("flex h-10 w-80", d.bind(div("size-10")->test_id("handle")), div("h-10 w-40")->test_id("sibling"))
                    ->on_click([] { g_row_clicks++; })
                    ->on(EventType::DoubleClick, [](Event&) { g_row_double_clicks++; })
                    ->test_id("row"));
}

TEST(ui_gesture_drag_release_over_sibling_does_not_click_the_row) {
  reset();
  g_row_clicks = g_row_double_clicks = 0;
  Screen s;
  route(s);
  s.mount(HandleRow);
  V2 h = center(s, "handle"), o = center(s, "sibling");
  s.pointer_down(h);
  s.pointer_move({h.x + 10, h.y});
  s.pointer_move(o);
  s.pointer_up(o);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_EQ(g_row_clicks, 0);
  // A double press whose second press drags: no DoubleClick either.
  s.click(s.get_by_test_id("sibling"));
  EXPECT_EQ(g_row_clicks, 1);
  platform::Event down = {.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 2, .pos = h};
  down.time = s.clock;
  s.rt.input(down);
  s.act();
  s.pointer_move({h.x + 10, h.y});
  s.pointer_move(o);
  s.pointer_up(o);
  EXPECT_EQ(g_log.ends, 2);
  EXPECT_EQ(g_row_clicks, 1);
  EXPECT_EQ(g_row_double_clicks, 0);
  // A press on the handle that does not move clicks the row as usual.
  s.click(s.get_by_test_id("handle"));
  EXPECT_EQ(g_row_clicks, 2);
}

// A single axis drag compares both axes before it starts: a first move over the threshold on both,
// mostly across, is not its drag.
TEST(ui_gesture_axis_compared_before_claiming) {
  reset(DragAxis::X);
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 c = center(s, "area");
  s.pointer_down(c);
  s.pointer_move({c.x + 4, c.y + 40});
  s.pointer_move({c.x + 60, c.y + 40});
  EXPECT_EQ(g_log.starts, 0);
  s.pointer_up({c.x + 60, c.y + 40});
  // Mostly along: claimed.
  s.pointer_down(c);
  s.pointer_move({c.x + 40, c.y + 4});
  EXPECT_EQ(g_log.starts, 1);
  s.pointer_up({c.x + 40, c.y + 4});
  EXPECT_EQ(g_log.ends, 1);
}

// A strip of three 200 px pages: dragging moves it with the pointer, a release snaps to the page
// the fling lands nearest to, with a transition whose duration matches the release speed.
static StateHandle<f32> g_x;
static StateHandle<f64> g_glide;

Node* Pager() {
  StateHandle<f32> x = g_x = use_state(0.f);
  StateHandle<f64> glide = g_glide = use_state(300.0);
  StateHandle<f32> base = use_state(0.f);
  Drag d = use_drag({.axis = DragAxis::X,
                         .on_start = [x, base](const DragInfo&) { base.set(x.get()); },
                         .on_move = [x, base](const DragInfo& i) {
                           x.set(rubber_band(base.get() + i.offset.x, -400, 0, 200));
                         },
                         .on_end = [x, base, glide](const DragInfo& i) {
                           static const f32 pages[] = {0, -200, -400};
                           f32 from = x.get();
                           f32 to = i.cancelled ? base.get()
                                                : pages[snap_index(from + fling_distance(i.velocity.x, kDecelerationFast),
                                                                   pages, 3)];
                           glide.set(glide_ms(to - from, i.velocity.x));
                           x.set(to);
                         }});
  Node* strip = div(d.dragging ? Str("flex w-[600px] translate-x-(--x)")
                                  : Str("flex w-[600px] translate-x-(--x) transition-transform duration-(--glide) "
                                        "ease-[cubic-bezier(0.32,0.72,0,1)]"),
                       div("h-20 w-[200px] shrink-0"), div("h-20 w-[200px] shrink-0"),
                       div("h-20 w-[200px] shrink-0"))
                    ->var("--x", fmt("%gpx", (f64)x.get()))
                    ->var("--glide", fmt("%gms", glide.get()))
                    ->test_id("strip");
  return div("w-[200px] overflow-hidden", d.bind(strip));
}

TEST(ui_gesture_fling_snaps_with_a_transition) {
  Screen s({.viewport = {800, 400}, .animate = true});
  route(s);
  s.mount(Pager);
  Element* strip = s.get_by_test_id("strip");
  f32 x0 = s.box(strip).x0;
  V2 c = {100, 40};
  // A slow drag of 60 px: snaps back to the first page.
  s.drag_at(c, {-60, 0}, 6, 600);
  EXPECT_NEAR(s.box(strip).x0, x0 - 60, 0.5f);  // released where the pointer was
  EXPECT_NEAR(g_x.get(), 0, 1e-4);
  s.advance(1000);
  EXPECT_NEAR(s.box(strip).x0, x0, 0.01f);
  EXPECT_EQ(s.rt.anim_wake_at(), 0);
  // A quick flick of 60 px: momentum carries it to the next page.
  s.drag_at(c, {-60, 0}, 3, 30);
  EXPECT_NEAR(g_x.get(), -200, 1e-4);
  f64 ms = g_glide.get();
  EXPECT(ms >= 150 && ms <= 600);
  s.advance(ms / 2);
  f32 mid = s.box(strip).x0 - x0;
  EXPECT(mid < -60 && mid > -200);
  s.advance(ms);
  EXPECT_NEAR(s.box(strip).x0, x0 - 200, 0.01f);
  EXPECT_EQ(s.rt.anim_wake_at(), 0);  // settled: no more frames
  // Past the last page the strip resists.
  s.drag_at(c, {-150, 0}, 10, 1000);
  s.advance(1000);
  s.pointer_down(c);
  s.pointer_move({c.x - 100, c.y});
  f32 over = -(s.box(strip).x0 - x0) - 400;
  EXPECT(over > 0 && over < 50);
  s.key(platform::Key::Escape);  // cancelled: back where it started
  s.pointer_up({c.x - 100, c.y});
  EXPECT_NEAR(g_x.get(), -400, 1e-4);
}

TEST(ui_gesture_physics) {
  EXPECT_NEAR(fling_distance(1000), 499, 0.1f);
  EXPECT_NEAR(fling_distance(-1000, kDecelerationFast), -99, 0.1f);
  EXPECT_EQ(fling_distance(0), 0);
  const f32 pts[] = {0, 100, 250};
  EXPECT_EQ(snap_index(-40, pts, 3), 0);
  EXPECT_EQ(snap_index(60, pts, 3), 1);
  EXPECT_EQ(snap_index(180, pts, 3), 2);
  EXPECT_EQ(snap_index(1e6f, pts, 3), 2);
  EXPECT_EQ(rubber_band(50, 0, 100, 400), 50);
  EXPECT_NEAR(rubber_band(200, 0, 100, 400), 100 + (1 - 1 / (100 * 0.55f / 400 + 1)) * 400, 1e-3f);
  EXPECT_NEAR(rubber_band(-100, 0, 100, 400), -(1 - 1 / (100 * 0.55f / 400 + 1)) * 400, 1e-3f);
  EXPECT(rubber_band(1e6f, 0, 100, 400) < 500);  // never past the view's size
  EXPECT_EQ(rubber_band(-5, 0, 100, 0), 0);
  EXPECT_NEAR(glide_ms(225, 1000), 506.25, 0.01);  // slope 2.25: 225 px at 1000 px/s
  EXPECT_EQ(glide_ms(1000, 100), 600);
  EXPECT_EQ(glide_ms(10, 5000), 150);
  EXPECT_EQ(glide_ms(100, 0), 150);
}

// ---------------------------------------------------------------------------------------------
// Touch and pen: a drag per contact, pen data, nested claims, cancellation, panning

struct PairLog {
  u32 starts = 0, moves = 0, ends = 0;
  DragInfo start, move, end;
};
static PairLog g_pair[2];

template<u32 I> Node* PairBox() {
  Drag d = use_drag({.on_start = [](const DragInfo& i) { g_pair[I].starts++, g_pair[I].start = i; },
                         .on_move = [](const DragInfo& i) { g_pair[I].moves++, g_pair[I].move = i; },
                         .on_end = [](const DragInfo& i) { g_pair[I].ends++, g_pair[I].end = i; }});
  return d.bind(div("h-20 w-40")->test_id(I ? "box1" : "box0"));
}

static Node* TwoBoxes() { return div("flex gap-10 p-10", component(PairBox<0>), component(PairBox<1>)); }

TEST(ui_gesture_touch_two_fingers_drag_two_boxes) {
  g_pair[0] = g_pair[1] = {};
  Screen s;
  route(s);
  s.mount(TwoBoxes);
  V2 a = center(s, "box0"), b = center(s, "box1");
  s.touch_down(1, a);
  s.touch_down(2, b);  // the second finger while the first is down
  s.touch_move(1, {a.x + 20, a.y});
  s.touch_move(2, {b.x, b.y + 15});
  EXPECT_EQ(g_pair[0].starts, 1);
  EXPECT_EQ(g_pair[1].starts, 1);
  EXPECT_NEAR(g_pair[0].move.offset.x, 20, 1e-4);
  EXPECT_NEAR(g_pair[0].move.offset.y, 0, 1e-4);
  EXPECT_NEAR(g_pair[1].move.offset.x, 0, 1e-4);
  EXPECT_NEAR(g_pair[1].move.offset.y, 15, 1e-4);
  EXPECT_EQ(g_pair[0].move.pointer.id, 1);
  EXPECT_EQ(g_pair[1].move.pointer.id, 2);
  EXPECT(g_pair[1].move.pointer.type == platform::PointerType::Touch);
  // The second contact's moves cost nothing on the heap either.
  u64 a0 = heap_alloc_count();
  for (u32 i = 1; i <= 50; i++) {
    s.clock += 4'000'000;
    s.touch_move(2, {b.x, b.y + 15 + (f32)i});
  }
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  EXPECT_NEAR(g_pair[1].move.offset.y, 65, 1e-4);
  // The first finger lifts: only its drag ends; the second goes on, then lifts.
  s.touch_up(1, {a.x + 20, a.y});
  EXPECT_EQ(g_pair[0].ends, 1);
  EXPECT(!g_pair[0].end.cancelled);
  EXPECT_EQ(g_pair[1].ends, 0);
  u32 moves = g_pair[1].moves;
  s.touch_move(2, {b.x + 5, b.y + 70});
  EXPECT_EQ(g_pair[1].moves, moves + 1);
  s.touch_up(2, {b.x + 5, b.y + 70});
  EXPECT_EQ(g_pair[1].ends, 1);
  EXPECT(!g_pair[1].end.cancelled);
  EXPECT_EQ(g_pair[0].moves + g_pair[0].starts, 2);  // finger 2 never reached the first box
  // Both lifted: a mouse drag works as before.
  s.drag(s.get_by_test_id("box0"), {30, 0});
  EXPECT_EQ(g_pair[0].starts, 2);
  EXPECT(g_pair[0].end.pointer.type == platform::PointerType::Mouse);
}

TEST(ui_gesture_touch_second_finger_on_a_dragged_box_does_not_steal_it) {
  reset();
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 c = center(s, "area");
  s.touch_down(1, c);
  s.touch_down(2, {c.x + 20, c.y});  // armed by finger 1: finger 2 does not take it
  s.touch_move(2, {c.x + 60, c.y});
  EXPECT_EQ(g_log.starts, 0);
  s.touch_move(1, {c.x + 10, c.y});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.start.pointer.id, 1);
  s.touch_move(2, {c.x + 90, c.y});  // dragging by finger 1: finger 2 moves nothing
  EXPECT_NEAR(g_log.move.offset.x, 10, 1e-4);
  s.touch_up(2, {c.x + 90, c.y});
  EXPECT_EQ(g_log.ends, 0);
  s.touch_move(1, {c.x + 25, c.y});
  EXPECT_NEAR(g_log.move.offset.x, 25, 1e-4);
  s.touch_up(1, {c.x + 25, c.y});
  EXPECT_EQ(g_log.ends, 1);
  EXPECT(!g_log.end.cancelled);
  EXPECT_EQ(g_log.clicks, 0);
}

TEST(ui_gesture_pen_pressure_tilt_and_eraser) {
  reset();
  Screen s;
  route(s);
  s.mount(DragBox);
  V2 c = center(s, "area");
  using platform::EventKind;
  platform::PointerInfo pen{.id = 7, .type = platform::PointerType::Pen, .pressure = 0.3f, .tilt = {10, -5}};
  s.pointer_input(EventKind::MouseDown, c, pen);
  pen.pressure = 0.8f;
  pen.pen = platform::PenEraser;
  s.pointer_input(EventKind::MouseMove, {c.x + 12, c.y}, pen);
  EXPECT_EQ(g_log.starts, 1);
  EXPECT(g_log.start.pointer.type == platform::PointerType::Pen);
  EXPECT_NEAR(g_log.start.pointer.pressure, 0.8f, 1e-6);  // as of the move that started it
  EXPECT_EQ(g_log.move.pointer.id, 7);
  EXPECT_NEAR(g_log.move.pointer.pressure, 0.8f, 1e-6);
  EXPECT_NEAR(g_log.move.pointer.tilt.x, 10, 1e-6);
  EXPECT_NEAR(g_log.move.pointer.tilt.y, -5, 1e-6);
  EXPECT(g_log.move.pointer.pen & platform::PenEraser);
  pen.pressure = 0;
  s.pointer_input(EventKind::MouseUp, {c.x + 12, c.y}, pen);
  EXPECT_EQ(g_log.ends, 1);
  EXPECT_NEAR(g_log.end.pointer.pressure, 0, 1e-6);
  EXPECT_EQ(g_log.clicks, 0);
}

TEST(ui_gesture_touch_cancel_mouse_press_and_window_blur_cancel) {
  g_pair[0] = g_pair[1] = {};
  Screen s;
  route(s);
  s.mount(TwoBoxes);
  V2 a = center(s, "box0"), b = center(s, "box1");
  // The system takes a contact (a palm, an edge swipe): its drag ends cancelled.
  s.touch_down(1, a);
  s.touch_down(2, b);
  s.touch_move(1, {a.x + 20, a.y});
  s.touch_move(2, {b.x + 20, b.y});
  s.touch_cancel(2, {b.x + 20, b.y});
  EXPECT_EQ(g_pair[1].ends, 1);
  EXPECT(g_pair[1].end.cancelled);
  EXPECT_EQ(g_pair[0].ends, 0);
  // A mouse press during a touch press cancels it and starts its own.
  s.pointer_down(a);
  EXPECT_EQ(g_pair[0].ends, 1);
  EXPECT(g_pair[0].end.cancelled);
  s.touch_move(1, {a.x + 40, a.y});  // the cancelled contact moves nothing
  EXPECT_EQ(g_pair[0].starts, 1);
  s.pointer_move({a.x + 10, a.y});
  EXPECT_EQ(g_pair[0].starts, 2);
  s.pointer_up({a.x + 10, a.y});
  s.touch_up(1, {a.x + 40, a.y});
  EXPECT_EQ(g_pair[0].ends, 2);
  EXPECT(!g_pair[0].end.cancelled);
  // The window loses focus: every contact's drag is cancelled.
  s.touch_down(3, a);
  s.touch_down(4, b);
  s.touch_move(3, {a.x + 20, a.y});
  s.touch_move(4, {b.x + 20, b.y});
  EXPECT_EQ(g_pair[0].starts, 3);
  EXPECT_EQ(g_pair[1].starts, 2);
  platform::Event out = {.kind = platform::EventKind::FocusOut};
  out.time = s.clock;
  s.rt.input(out);
  s.act();
  EXPECT_EQ(g_pair[0].ends, 3);
  EXPECT(g_pair[0].end.cancelled);
  EXPECT_EQ(g_pair[1].ends, 2);
  EXPECT(g_pair[1].end.cancelled);
  s.touch_up(3, {a.x + 20, a.y});
  s.touch_up(4, {b.x + 20, b.y});
  EXPECT_EQ(g_pair[0].ends + g_pair[1].ends, 5);
}

static StateHandle<bool> g_second_shown;

static Node* SecondToggled() {
  g_second_shown = use_state(true);
  return div("flex gap-10 p-10", component(PairBox<0>), g_second_shown.get() ? component(PairBox<1>) : nullptr);
}

TEST(ui_gesture_touch_capture_loss_cancels_the_contact_drag) {
  g_pair[0] = g_pair[1] = {};
  Screen s;
  route(s);
  s.mount(SecondToggled);
  V2 a = center(s, "box0"), b = center(s, "box1");
  s.touch_down(1, a);
  s.touch_down(2, b);
  s.touch_move(2, {b.x + 20, b.y});
  EXPECT_EQ(g_pair[1].starts, 1);
  g_second_shown.set(false);  // the second contact's captured element goes
  s.act();
  EXPECT_EQ(g_pair[1].ends, 1);
  EXPECT(g_pair[1].end.cancelled);
  s.touch_move(2, {b.x + 40, b.y});
  s.touch_up(2, {b.x + 40, b.y});
  EXPECT_EQ(g_pair[1].ends, 1);
  s.touch_move(1, {a.x + 20, a.y});  // the first contact is unaffected
  EXPECT_EQ(g_pair[0].starts, 1);
  s.touch_up(1, {a.x + 20, a.y});
  EXPECT_EQ(g_pair[0].ends, 1);
  EXPECT(!g_pair[0].end.cancelled);
}

static f32 g_level;

static Node* SliderInCarousel() {
  return components::Carousel({.count = 2}, [&](u32 i) -> Node* {
    if (i) return div("h-20");
    return div("flex flex-col gap-4 p-4",
                  components::Slider({.default_value = 50, .label = "Level", .on_value_change = [](f32 v) { g_level = v; }}),
                  div("h-20")->test_id("below"));
  });
}

// The innermost drag that claims first takes the contact: the slider (threshold 0) claims on
// touch down, so the carousel around it never moves; a touch beside the slider swipes the carousel.
TEST(ui_gesture_touch_slider_inside_carousel_claims) {
  g_level = -1;
  Screen s({.viewport = {300, 300}});
  route(s);
  s.mount(SliderInCarousel);
  Element* slider = s.get_by_role(Role::Slider, "Level");
  REQUIRE(slider && slider->first);
  Rect rail = s.box(slider->first);
  V2 p = {rail.x0 + rail.w() / 2, (rail.y0 + rail.y1) / 2};
  s.touch_down(1, p);
  for (u32 i = 1; i <= 6; i++) {
    s.clock += 16'000'000;
    s.touch_move(1, {p.x - 10.f * (f32)i, p.y});
  }
  s.touch_up(1, {p.x - 60, p.y});
  EXPECT(g_level >= 0 && g_level < 50);
  EXPECT(s.query_by_text("Slide 1 of 2"));
  V2 q = center(s, "below");
  s.touch_down(1, q);
  for (u32 i = 1; i <= 10; i++) {
    s.clock += 16'000'000;
    s.touch_move(1, {q.x - 20.f * (f32)i, q.y});
  }
  s.touch_up(1, {q.x - 200, q.y});
  EXPECT(s.query_by_text("Slide 2 of 2"));
}

// Touch panning: a contact that moves 8 px along an axis a scroll container can scroll, with its
// press unclaimed, scrolls it and the press gets PointerCancel; touch-none keeps the press.
static StateHandle<bool> g_touch_none;
static u32 g_list_clicks, g_list_cancels;

static Node* TouchList() {
  g_touch_none = use_state(false);
  Node* row = div("h-10")
                  ->test_id("row")
                  ->on_click([] { g_list_clicks++; })
                  ->on(EventType::PointerCancel, [](Event&) { g_list_cancels++; });
  return div(g_touch_none.get() ? Str("h-[100px] w-40 overflow-y-auto touch-none") : Str("h-[100px] w-40 overflow-y-auto"),
                div("h-[400px]", row))
      ->test_id("list");
}

TEST(ui_gesture_touch_pans_a_scroll_container) {
  g_list_clicks = g_list_cancels = 0;
  Screen s;
  route(s);
  s.mount(TouchList);
  Element* list = s.get_by_test_id("list");
  Element* row = s.get_by_test_id("row");
  V2 c = center(s, "row");
  // A tap clicks and leaves no hover behind.
  s.touch_down(1, c);
  s.touch_up(1, c);
  EXPECT_EQ(g_list_clicks, 1);
  EXPECT(!(row->state & StateHover));
  // Sideways on a vertical list: no pan, the press goes on.
  s.touch_down(1, c);
  s.touch_move(1, {c.x + 20, c.y});
  EXPECT_NEAR(list->scroll().y, 0, 0);
  EXPECT_EQ(g_list_cancels, 0);
  s.touch_up(1, {c.x + 20, c.y});
  // Up: within the slop nothing scrolls; past it the list follows the finger.
  s.touch_down(1, c);
  s.touch_move(1, {c.x, c.y - 4});
  EXPECT_NEAR(list->scroll().y, 0, 0);
  s.touch_move(1, {c.x, c.y - 12});
  EXPECT_EQ(g_list_cancels, 1);
  s.touch_move(1, {c.x, c.y - 42});
  EXPECT_NEAR(list->scroll().y, 30, 1e-3);
  s.touch_move(1, {c.x, c.y - 22});
  EXPECT_NEAR(list->scroll().y, 10, 1e-3);
  u32 clicks = g_list_clicks;
  s.touch_up(1, {c.x, c.y - 22});
  EXPECT_EQ(g_list_clicks, clicks);
  // The mouse does not pan.
  list->set_scroll({});
  s.pointer_down(c);
  s.pointer_move({c.x, c.y - 40});
  s.pointer_up({c.x, c.y - 40});
  EXPECT_NEAR(list->scroll().y, 0, 0);
  // touch-none: the press keeps the contact.
  g_touch_none.set(true);
  s.act();
  u32 cancels = g_list_cancels;
  s.touch_down(1, c);
  s.touch_move(1, {c.x, c.y - 12});
  s.touch_move(1, {c.x, c.y - 40});
  s.touch_up(1, {c.x, c.y - 40});
  EXPECT_NEAR(list->scroll().y, 0, 0);
  EXPECT_EQ(g_list_cancels, cancels);
}

static Node* NestedPanLists() {
  return div("h-[200px] w-40 overflow-y-auto",
                div("h-[100px] overflow-y-auto", div("h-[180px]"))->test_id("inner"),
                div("h-[500px]"))->test_id("outer");
}

TEST(ui_gesture_touch_pan_chains_only_the_unconsumed_distance) {
  Screen s;
  route(s);
  s.mount(NestedPanLists);
  Element* inner = s.get_by_test_id("inner");
  Element* outer = s.get_by_test_id("outer");
  V2 p = center(s, "inner");
  inner->set_scroll({0, scroll_max(inner).y - 10});
  s.touch_down(1, p);
  s.touch_move(1, {p.x, p.y - 12});
  s.touch_move(1, {p.x, p.y - 42});
  EXPECT_NEAR(inner->scroll().y, scroll_max(inner).y, 1e-3);
  EXPECT_NEAR(outer->scroll().y, 20, 1e-3);
  s.touch_move(1, {p.x, p.y - 32});
  EXPECT_NEAR(inner->scroll().y, scroll_max(inner).y - 10, 1e-3);
  EXPECT_NEAR(outer->scroll().y, 20, 1e-3);
  s.touch_up(1, {p.x, p.y - 32});
}

// Chaining from a list at its edge: a 200 px list inside a 600 px page scrolled so the list is at
// the top of the view. Pulling down 300 px from the list's top edge leaves the list at 0 and
// scrolls the page back 300 px.
static Node* PageWithList() {
  return div("h-[600px] w-60 overflow-y-auto", div("h-[400px]"),
                div("h-[200px] overflow-y-auto", div("h-[800px]"))->test_id("list"), div("h-[1400px]"))
      ->test_id("page");
}

TEST(ui_gesture_touch_pan_at_the_list_edge_scrolls_the_page) {
  Screen s;
  route(s);
  s.mount(PageWithList);
  Element* page = s.get_by_test_id("page");
  Element* list = s.get_by_test_id("list");
  page->set_scroll({0, 400});
  s.act();
  V2 p = center(s, "list");
  s.touch_down(1, p);
  s.touch_move(1, {p.x, p.y + 12});
  for (u32 i = 1; i <= 10; i++) s.touch_move(1, {p.x, p.y + 12 + 30.f * (f32)i});
  EXPECT_NEAR(list->scroll().y, 0, 0);
  EXPECT_NEAR(page->scroll().y, 100, 1e-3);
  s.touch_up(1, {p.x, p.y + 312});
  // From the middle of the list: the list takes what it can, the page the rest.
  list->set_scroll({0, 100});
  page->set_scroll({0, 400});
  s.act();
  s.touch_down(1, p);
  s.touch_move(1, {p.x, p.y + 12});
  s.touch_move(1, {p.x, p.y + 312});
  EXPECT_NEAR(list->scroll().y, 0, 0);
  EXPECT_NEAR(page->scroll().y, 200, 1e-3);
  s.touch_up(1, {p.x, p.y + 312});
}

// Momentum: a pan released with speed glides on, slowing down exponentially, on the frame clock.
static u32 g_fling_clicks;

static Node* FlingList() {
  return div("h-[400px] w-40 overflow-y-auto", div("h-[5000px]")->on_click([] { g_fling_clicks++; }))
      ->test_id("list");
}

// A flick of contact 1 from p: 7 moves of `by` px, one every 8 ms (by = -16: 2000 px/s upward).
// The first one starts the pan, the 6 others scroll. Returns where the contact ends.
static V2 flick(Screen& s, V2 p, f32 by = -16) {
  s.touch_down(1, p);
  for (u32 i = 1; i <= 7; i++) {
    s.clock += 8'000'000;
    s.touch_move(1, {p.x, p.y + by * (f32)i});
  }
  return {p.x, p.y + by * 7};
}

static bool gliding(Screen& s) {
  u64 end = 0;
  return scroll_detail::motion_target(&s.doc, &end) != nullptr;
}

TEST(ui_gesture_touch_fling_glides_and_rests) {
  Screen s({.animate = true});
  route(s);
  s.mount(FlingList);
  Element* list = s.get_by_test_id("list");
  V2 p = center(s, "list");
  V2 q = flick(s, p);
  EXPECT_NEAR(list->scroll().y, 96, 1e-3);
  s.touch_up(1, q);
  EXPECT(gliding(s));
  s.advance(100);
  f32 y = list->scroll().y;
  EXPECT(y > 96 + 150);  // 2000 px/s: about 172 px in the first 100 ms
  s.advance(900);
  EXPECT(gliding(s));  // still slowing down after 1 s
  EXPECT(list->scroll().y > y);
  // At rest 1.5 s after the release, 643.5 px further: 2000 px/s * 325 ms * (1 - 20 / 2000).
  s.advance(1000);
  EXPECT(!gliding(s));
  EXPECT_NEAR(list->scroll().y, 96 + 643.5f, 1);
  y = list->scroll().y;
  s.advance(1000);
  EXPECT_EQ(list->scroll().y, y);
  EXPECT_EQ(s.rt.anim_wake_at(), 0u);
}

TEST(ui_gesture_touch_fling_stops_on_a_new_press) {
  g_fling_clicks = 0;
  Screen s({.animate = true});
  route(s);
  s.mount(FlingList);
  Element* list = s.get_by_test_id("list");
  V2 p = center(s, "list");
  s.touch_up(1, flick(s, p));
  s.advance(100);
  f32 y = list->scroll().y;
  REQUIRE(y > 96);
  // The tap stops the glide where it is and clicks nothing.
  s.touch_down(1, p);
  EXPECT(!gliding(s));
  s.advance(500);
  EXPECT_EQ(list->scroll().y, y);
  s.touch_up(1, p);
  EXPECT_EQ(g_fling_clicks, 0u);
  s.advance(500);
  EXPECT_EQ(list->scroll().y, y);
  // The next tap clicks.
  s.touch_down(1, p);
  s.touch_up(1, p);
  EXPECT_EQ(g_fling_clicks, 1u);
  // Another contact's press stops it too.
  s.touch_up(1, flick(s, p));
  s.advance(50);
  REQUIRE(gliding(s));
  s.touch_down(2, p);
  EXPECT(!gliding(s));
  s.touch_up(2, p);
}

TEST(ui_gesture_touch_fling_needs_a_moving_release) {
  Screen s({.animate = true});
  route(s);
  s.mount(FlingList);
  Element* list = s.get_by_test_id("list");
  V2 p = center(s, "list");
  // A last stationary sample 16 ms after the movement (a digitizer resending the contact) keeps the
  // velocity of the movement.
  V2 q = flick(s, p);
  s.clock += 16'000'000;
  s.touch_move(1, q);
  s.touch_up(1, q);
  EXPECT(gliding(s));
  s.advance(3000);
  EXPECT_NEAR(list->scroll().y, 96 + 643.5f, 1);
  // Resting 80 ms before lifting: no glide.
  list->set_scroll({});
  s.act();
  q = flick(s, p);
  s.clock += 80'000'000;
  s.touch_move(1, q);
  s.touch_up(1, q);
  EXPECT(!gliding(s));
  s.advance(500);
  EXPECT_NEAR(list->scroll().y, 96, 1e-3);
  // Slow: 0.5 px every 8 ms (62.5 px/s) is no fling.
  list->set_scroll({});
  s.act();
  s.touch_down(1, p);
  s.touch_move(1, {p.x, p.y - 12});
  for (u32 i = 1; i <= 10; i++) {
    s.clock += 8'000'000;
    s.touch_move(1, {p.x, p.y - 12 - 0.5f * (f32)i});
  }
  s.touch_up(1, {p.x, p.y - 17});
  EXPECT(!gliding(s));
  EXPECT_NEAR(list->scroll().y, 5, 1e-3);
}

TEST(ui_gesture_touch_fling_reduced_motion_and_mouse) {
  Screen s({.animate = true});
  route(s);
  s.mount(FlingList);
  Element* list = s.get_by_test_id("list");
  V2 p = center(s, "list");
  // Reduced motion: the content stops where the finger left it.
  s.rt.options.media.reduced_motion = true;
  s.touch_up(1, flick(s, p));
  EXPECT(!gliding(s));
  s.advance(500);
  EXPECT_NEAR(list->scroll().y, 96, 1e-3);
  s.rt.options.media.reduced_motion = false;
  // A fast mouse drag neither pans nor glides.
  list->set_scroll({});
  s.act();
  s.pointer_down(p);
  for (u32 i = 1; i <= 7; i++) {
    s.clock += 8'000'000;
    s.pointer_move({p.x, p.y - 16.f * (f32)i});
  }
  s.pointer_up({p.x, p.y - 112});
  EXPECT(!gliding(s));
  s.advance(500);
  EXPECT_NEAR(list->scroll().y, 0, 0);
}

TEST(ui_gesture_touch_fling_frames_allocate_nothing) {
  Screen s({.animate = true});
  route(s);
  s.mount(FlingList);
  Element* list = s.get_by_test_id("list");
  s.touch_up(1, flick(s, center(s, "list")));
  s.advance(50);
  REQUIRE(gliding(s));
  f32 y = list->scroll().y;
  u64 before = heap_alloc_count();
  u64 frames = s.doc.frame;
  s.advance(500);
  EXPECT(s.doc.frame > frames + 20);
  EXPECT(list->scroll().y > y);
  EXPECT_EQ(heap_alloc_count() - before, 0u);
}

// A glide at a list's end stops there, unless the pan already moved an ancestor: then the speed
// left when the list got there carries on in the ancestor.
static Node* NestedFlingLists() {
  return div("pt-[300px]", div("h-[200px] w-40 overflow-y-auto",
                                     div("h-[100px] overflow-y-auto", div("h-[400px]"))->test_id("inner"),
                                     div("h-[2000px]"))
                                  ->test_id("outer"));
}

TEST(ui_gesture_touch_fling_chains_only_after_a_chained_pan) {
  Screen s({.animate = true});
  route(s);
  s.mount(NestedFlingLists);
  Element* inner = s.get_by_test_id("inner");
  Element* outer = s.get_by_test_id("outer");
  V2 p = center(s, "inner");
  // The pan stays in the inner list (200 to 296 of 300): the glide stops at its end.
  inner->set_scroll({0, 200});
  s.act();
  s.touch_up(1, flick(s, p));
  s.advance(3000);
  EXPECT_NEAR(inner->scroll().y, 300, 1e-3);
  EXPECT_NEAR(outer->scroll().y, 0, 0);
  // The pan reaches the end (250 to 300) and moves the outer list 10 px, comes back to 150, rests,
  // then flicks to 246: the glide takes the inner list the last 54 px, and the outer one the rest
  // of the 643.5 px.
  inner->set_scroll({0, 250});
  s.act();
  s.touch_down(1, p);
  s.touch_move(1, {p.x, p.y - 12});
  V2 at = {p.x, p.y - 12};
  for (u32 i = 1; i <= 6; i++) {
    s.clock += 50'000'000;
    s.touch_move(1, {at.x, at.y - 10.f * (f32)i});
  }
  at.y -= 60;
  REQUIRE(fabsf(inner->scroll().y - (300)) <= 1e-3);
  REQUIRE(fabsf(outer->scroll().y - (10)) <= 1e-3);
  for (u32 i = 1; i <= 10; i++) {
    s.clock += 50'000'000;
    s.touch_move(1, {at.x, at.y + 15.f * (f32)i});
  }
  at.y += 150;
  REQUIRE(fabsf(inner->scroll().y - (150)) <= 1e-3);
  s.clock += 200'000'000;
  for (u32 i = 1; i <= 6; i++) {
    s.clock += 8'000'000;
    s.touch_move(1, {at.x, at.y - 16.f * (f32)i});
  }
  at.y -= 96;
  REQUIRE(fabsf(inner->scroll().y - (246)) <= 1e-3);
  s.touch_up(1, at);
  s.advance(3000);
  EXPECT(!gliding(s));
  EXPECT_NEAR(inner->scroll().y, 300, 1e-3);
  EXPECT_NEAR(outer->scroll().y, 10 + 643.5f - 54, 1);
  // Released at the inner end after chaining: the glide goes on in the outer list at once.
  inner->set_scroll({0, 280});
  outer->set_scroll({});
  s.act();
  s.touch_up(1, flick(s, p));
  REQUIRE(fabsf(outer->scroll().y - (76)) <= 1e-3);
  s.advance(3000);
  EXPECT_NEAR(inner->scroll().y, 300, 1e-3);
  EXPECT_NEAR(outer->scroll().y, 76 + 643.5f, 1);
}

static V2 flick_id(Screen& s, u32 id, V2 p, V2 step = {0, -16}) {
  s.touch_down(id, p);
  for (u32 i = 1; i <= 7; i++) {
    s.clock += 8'000'000;
    s.touch_move(id, {p.x + step.x * (f32)i, p.y + step.y * (f32)i});
  }
  return {p.x + step.x * 7, p.y + step.y * 7};
}

static Node* HoldAndFlingList() {
  return div("flex gap-4", el(Tag::Button, "h-10 w-20", "Hold")->test_id("hold"),
                div("h-[400px] w-40 overflow-y-auto", div("h-[5000px]"))->test_id("list"));
}

TEST(ui_gesture_touch_secondary_cancel_and_blur_do_not_fling) {
  Screen s({.animate = true});
  route(s);
  s.mount(HoldAndFlingList);
  Element* list = s.get_by_test_id("list");
  V2 hold = center(s, "hold");
  V2 p = center(s, "list");
  // Cancelled secondary touch pan must not launch a fling.
  s.touch_down(1, hold);
  V2 q = flick_id(s, 2, p);
  REQUIRE(fabsf(list->scroll().y - 96) <= 1e-3);
  s.touch_cancel(2, q);
  EXPECT(!gliding(s));
  s.advance(2000);
  EXPECT_NEAR(list->scroll().y, 96, 1e-3);
  s.touch_up(1, hold);
  // Window FocusOut during an active secondary pan must not launch a fling either.
  list->set_scroll({});
  s.act();
  s.touch_down(1, hold);
  flick_id(s, 2, p);
  REQUIRE(fabsf(list->scroll().y - 96) <= 1e-3);
  s.clock += 8'000'000;
  platform::Event blur{.kind = platform::EventKind::FocusOut, .time = s.clock};
  s.rt.input(blur);
  s.act();
  EXPECT(!gliding(s));
  s.advance(2000);
  EXPECT_NEAR(list->scroll().y, 96, 1e-3);
}

static StateHandle<bool> g_show_pan_a;

static Node* ToggleablePanLists() {
  g_show_pan_a = use_state(true);
  return div("flex gap-4", el(Tag::Button, "h-10 w-20", "Hold")->test_id("hold"),
                g_show_pan_a.get() ? div("h-[400px] w-40 overflow-y-auto", div("h-[5000px]"))->test_id("list_a")
                                   : nullptr,
                div("h-[400px] w-40 overflow-y-auto", div("h-[5000px]"))->test_id("list_b"));
}

TEST(ui_gesture_touch_unmounted_pan_target_clears_pan_state) {
  Screen s({.animate = true});
  route(s);
  s.mount(ToggleablePanLists);
  Element* b = s.get_by_test_id("list_b");
  V2 pa = center(s, "list_a");
  V2 pb = center(s, "list_b");
  // Primary contact pans list_a, then list_a unmounts while contact 1 stays down.
  s.touch_down(1, pa);
  s.touch_move(1, {pa.x, pa.y - 12});
  s.touch_move(1, {pa.x, pa.y - 42});
  REQUIRE(s.doc.event_state->pan == events_detail::Pan::On);
  g_show_pan_a.set(false);
  s.act();
  EXPECT_EQ((u32)s.doc.event_state->pan, (u32)events_detail::Pan::Off);
  EXPECT(s.doc.event_state->pan_el == nullptr);
  // Contact 2 flicking list_b must still launch its fling.
  pb = center(s, "list_b");
  V2 qb = flick_id(s, 2, pb);
  REQUIRE(fabsf(b->scroll().y - 96) <= 1e-3);
  s.touch_up(2, qb);
  EXPECT(gliding(s));
  s.advance(3000);
  EXPECT_NEAR(b->scroll().y, 96 + 643.5f, 1);
  s.touch_up(1, {pa.x, pa.y - 42});
  // Symmetric: secondary contact pans list_a, list_a unmounts, slot pan state must reset.
  g_show_pan_a.set(true);
  b->set_scroll({});
  s.act();
  V2 hold = center(s, "hold");
  pa = center(s, "list_a");
  s.touch_down(1, hold);
  s.touch_down(2, pa);
  s.touch_move(2, {pa.x, pa.y - 12});
  s.touch_move(2, {pa.x, pa.y - 42});
  g_show_pan_a.set(false);
  s.act();
  for (const events_detail::TouchSlot& slot : s.doc.event_state->contacts)
    if (slot.info.id == 2) {
      EXPECT_EQ((u32)slot.pan, (u32)events_detail::Pan::Off);
      EXPECT(slot.pan_el == nullptr);
    }
  s.touch_up(1, hold);
  pb = center(s, "list_b");
  V2 qb2 = flick_id(s, 1, pb);
  REQUIRE(fabsf(b->scroll().y - 96) <= 1e-3);
  s.touch_up(1, qb2);
  EXPECT(gliding(s));
  s.advance(3000);
  EXPECT_NEAR(b->scroll().y, 96 + 643.5f, 1);
  s.touch_up(2, {pa.x, pa.y - 42});
}

static Node* RotatedNestedLists() {
  return div("p-[60px]",
                div("w-[300px] h-[300px] overflow-x-auto",
                       div("w-[2000px] h-[280px] p-[80px]",
                              div("rotate-90 w-[120px] h-[120px] overflow-y-auto", div("h-[400px]"))->test_id("inner")))
                    ->test_id("outer"));
}

TEST(ui_gesture_touch_rotated_nested_pan_and_fling_chain) {
  Screen s({.viewport = {600, 600}, .animate = true});
  route(s);
  s.mount(RotatedNestedLists);
  Element* inner = s.get_by_test_id("inner");
  Element* outer = s.get_by_test_id("outer");
  inner->set_scroll({0, 20});
  s.act();
  V2 p = center(s, "inner");
  // rotate-90 maps leftward window movement (-x) to decreasing inner.y and increasing outer.x.
  V2 q = flick_id(s, 1, p, {-16, 0});
  EXPECT_NEAR(inner->scroll().y, 0, 1e-3);
  EXPECT_NEAR(outer->scroll().x, 76, 1e-3);
  s.touch_up(1, q);
  EXPECT(gliding(s));
  s.advance(3000);
  EXPECT_NEAR(outer->scroll().x, 76 + 643.5f, 1.5f);
}

static Node* AutoSingleAxisNested() {
  return div("w-[400px] h-[400px] overflow-auto",
                div("w-[1000px] h-[2000px] p-4",
                       div("w-[200px] h-[200px] overflow-auto", div("w-[200px] h-[500px]"))->test_id("inner")))
      ->test_id("outer");
}

TEST(ui_gesture_touch_overflow_auto_single_axis_does_not_leak_chain) {
  Screen s({.viewport = {600, 600}, .animate = true});
  route(s);
  s.mount(AutoSingleAxisNested);
  Element* inner = s.get_by_test_id("inner");
  Element* outer = s.get_by_test_id("outer");
  REQUIRE(fabsf(scroll_max(inner).x) <= 1e-3);
  REQUIRE(scroll_max(inner).y >= 299);
  inner->set_scroll({0, 150});
  s.act();
  V2 p = center(s, "inner");
  // Vertical flick with slight horizontal wobble stays inside inner's vertical range (150 -> 246).
  V2 q = flick_id(s, 1, p, {-2, -16});
  EXPECT_NEAR(inner->scroll().y, 246, 1e-3);
  EXPECT_NEAR(outer->scroll().x, 0, 1e-3);
  EXPECT_NEAR(outer->scroll().y, 0, 1e-3);
  s.touch_up(1, q);
  s.advance(3000);
  EXPECT_NEAR(inner->scroll().y, 300, 1e-3);
  EXPECT_NEAR(outer->scroll().x, 0, 1e-3);
  EXPECT_NEAR(outer->scroll().y, 0, 1e-3);
}

static Node* DiagonalNestedLists() {
  return div("w-[400px] h-[300px] overflow-y-auto",
                div("w-[200px] h-[200px] overflow-auto", div("w-[800px] h-[500px]"))->test_id("inner"),
                div("h-[2000px]"))
      ->test_id("outer");
}

TEST(ui_gesture_touch_diagonal_2d_fling_chains_blocked_axis) {
  Screen s({.viewport = {600, 600}, .animate = true});
  route(s);
  s.mount(DiagonalNestedLists);
  Element* inner = s.get_by_test_id("inner");
  Element* outer = s.get_by_test_id("outer");
  inner->set_scroll({0, 260});
  s.act();
  V2 p = center(s, "inner");
  // Diagonal flick: inner.x moves +24 (free), inner.y hits 300 (+40) and chains +56 into outer.y.
  V2 q = flick_id(s, 1, p, {-4, -16});
  REQUIRE(fabsf(inner->scroll().x - 24) <= 1e-3);
  REQUIRE(fabsf(inner->scroll().y - 300) <= 1e-3);
  REQUIRE(fabsf(outer->scroll().y - 56) <= 1e-3);
  s.touch_up(1, q);
  s.advance(3000);
  EXPECT(!gliding(s));
  // |v| = hypot(500, 2000) = 2061.5528 px/s; reach = 0.325 * (1 - 20 / |v|) = 0.321847 s.
  EXPECT_NEAR(inner->scroll().x, 24 + 500 * 0.321847f, 1.5f);
  EXPECT_NEAR(inner->scroll().y, 300, 1e-3);
  EXPECT_NEAR(outer->scroll().y, 56 + 2000 * 0.321847f, 1.5f);
}

TEST(ui_gesture_touch_diagonal_2d_fling_chains_snapped_blocked_axis) {
  static const f32 kInnerStops[] = {0, 150, 300};
  // Part A: inner's blocked Y axis is snapped at stop 300 (m.glide.y == 0) while X glides freely.
  {
    Screen s({.viewport = {600, 600}, .animate = true});
    route(s);
    s.mount(DiagonalNestedLists);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    scroll_snap(&s.doc, inner, {.y = {kInnerStops, IW_COUNT(kInnerStops)}});
    inner->set_scroll({0, 260});
    s.act();
    V2 p = center(s, "inner");
    V2 q = flick_id(s, 1, p, {-4, -16});
    REQUIRE(fabsf(inner->scroll().x - 24) <= 1e-3);
    REQUIRE(fabsf(inner->scroll().y - 300) <= 1e-3);
    REQUIRE(fabsf(outer->scroll().y - 56) <= 1e-3);
    s.touch_up(1, q);
    s.advance(3000);
    EXPECT(!gliding(s));
    EXPECT_NEAR(inner->scroll().x, 24 + 500 * 0.321847f, 1.5f);
    EXPECT_NEAR(inner->scroll().y, 300, 1e-3);
    EXPECT_NEAR(outer->scroll().y, 56 + 2000 * 0.321847f, 1.5f);
  }
  // Part B: same, with inner.x hitting its limit 600 mid-fling and handing off via bridge + next.
  {
    Screen s({.viewport = {600, 600}, .animate = true});
    route(s);
    s.mount(DiagonalNestedLists);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    scroll_snap(&s.doc, inner, {.y = {kInnerStops, IW_COUNT(kInnerStops)}});
    inner->set_scroll({500, 260});
    s.act();
    V2 p = center(s, "inner");
    V2 q = flick_id(s, 1, p, {-4, -16});
    REQUIRE(fabsf(inner->scroll().x - 524) <= 1e-3);
    REQUIRE(fabsf(inner->scroll().y - 300) <= 1e-3);
    REQUIRE(fabsf(outer->scroll().y - 56) <= 1e-3);
    s.touch_up(1, q);
    s.advance(3000);
    EXPECT(!gliding(s));
    EXPECT_NEAR(inner->scroll().x, 600, 1e-3);
    EXPECT_NEAR(inner->scroll().y, 300, 1e-3);
    EXPECT_NEAR(outer->scroll().y, 56 + 2000 * 0.321847f, 1.5f);
  }
}

TEST(ui_gesture_touch_chained_fling_handoff_no_seam_stall_and_instant) {
  // Part A: handoff at the inner limit advances the outer list on the very first 16 ms frame.
  {
    Screen s({.animate = true});
    route(s);
    s.mount(NestedFlingLists);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    V2 p = center(s, "inner");
    inner->set_scroll({0, 280});
    s.act();
    s.touch_up(1, flick(s, p));
    REQUIRE(fabsf(outer->scroll().y - 76) <= 1e-3);
    s.clock += 16'000'000;
    s.rt.frame(s.canvas);
    EXPECT(outer->scroll().y > 76 + 25);
  }
  // Part B: under instant_animations, the whole chained fling settles in a single frame.
  {
    Screen s({.animate = true});
    route(s);
    s.mount(NestedFlingLists);
    Element* inner = s.get_by_test_id("inner");
    Element* outer = s.get_by_test_id("outer");
    V2 p = center(s, "inner");
    inner->set_scroll({0, 280});
    s.act();
    V2 q = flick(s, p);
    REQUIRE(fabsf(outer->scroll().y - 76) <= 1e-3);
    s.rt.options.instant_animations = true;
    s.touch_up(1, q);
    s.rt.frame(s.canvas);
    EXPECT(!gliding(s));
    EXPECT_NEAR(outer->scroll().y, 76 + 643.5f, 1);
  }
}

TEST(ui_gesture_touch_fling_extreme_and_nonfinite_velocity) {
  // Part A: huge finite velocity (2e19f, whose f32 squared length overflows to +Inf) must clamp to
  // kFlingMaxSpeed (8000 px/s) instead of zeroing the velocity.
  {
    Screen s({.animate = true});
    route(s);
    s.mount(+[]() { return div("w-[200px] h-[200px] overflow-y-auto", div("h-[10000px]"))->test_id("list"); });
    Element* list = s.get_by_test_id("list");
    V2 p = center(s, "list");
    s.touch_down(1, p);
    s.clock += 8'000'000;
    s.touch_move(1, {p.x, p.y - 12.f});
    s.clock += 105'000'000;  // push prior sample outside the 100 ms velocity window
    s.touch_move(1, {p.x, p.y - 28.f});
    REQUIRE(fabsf(list->scroll().y - 16.f) <= 1e-3);
    s.clock += 1'000'000;  // dt = 1 ms -> k = 1000 -> v.y = -2e19f
    s.touch_up(1, {p.x, -2e16f});
    REQUIRE(s.doc.event_state);
    EXPECT(gliding(s));
    EXPECT(isfinite(s.doc.event_state->motion.velocity.x) && isfinite(s.doc.event_state->motion.velocity.y));
    EXPECT_NEAR(s.doc.event_state->motion.velocity.y, 8000.f, 1.f);
    s.advance(3000);
    EXPECT(!gliding(s));
    EXPECT(isfinite(list->scroll().y) && list->scroll().y > 2000.f);
  }
  // Part B: non-finite velocity (-Inf from -1e36f / 1 ms) must never queue NaN; unsnapped stops,
  // snapped settles cleanly onto its nearest stop.
  {
    Screen s({.animate = true});
    route(s);
    s.mount(+[]() { return div("w-[200px] h-[200px] overflow-y-auto", div("h-[1000px]"))->test_id("list"); });
    Element* list = s.get_by_test_id("list");
    V2 p = center(s, "list");
    s.touch_down(1, p);
    s.clock += 8'000'000;
    s.touch_move(1, {p.x, p.y - 12.f});
    s.clock += 105'000'000;
    s.touch_move(1, {p.x, p.y - 182.f});
    REQUIRE(fabsf(list->scroll().y - 170.f) <= 1e-3);
    s.clock += 1'000'000;
    s.touch_up(1, {p.x, -1e36f});
    REQUIRE(s.doc.event_state);
    EXPECT(!gliding(s));
    EXPECT(isfinite(s.doc.event_state->motion.velocity.x) && isfinite(s.doc.event_state->motion.velocity.y));
    EXPECT(isfinite(list->scroll().y));
    EXPECT_EQ(list->scroll().y, 170.f);
  }
  {
    static const f32 kStops[] = {0, 200, 400, 600};
    Screen s({.animate = true});
    route(s);
    s.mount(+[]() { return div("w-[200px] h-[200px] overflow-y-auto", div("h-[1000px]"))->test_id("list"); });
    Element* list = s.get_by_test_id("list");
    scroll_snap(&s.doc, list, {.y = {kStops, IW_COUNT(kStops)}});
    V2 p = center(s, "list");
    s.touch_down(1, p);
    s.clock += 8'000'000;
    s.touch_move(1, {p.x, p.y - 12.f});
    s.clock += 105'000'000;
    s.touch_move(1, {p.x, p.y - 182.f});
    REQUIRE(fabsf(list->scroll().y - 170.f) <= 1e-3);
    s.clock += 1'000'000;
    s.touch_up(1, {p.x, -1e36f});
    REQUIRE(s.doc.event_state);
    EXPECT(isfinite(s.doc.event_state->motion.velocity.x) && isfinite(s.doc.event_state->motion.velocity.y));
    s.advance(1000);
    EXPECT(!gliding(s));
    EXPECT_EQ(list->scroll().y, 200.f);
  }
}

// Per-pointer capture: set_pointer_capture with a contact's id retargets that contact only.
static u32 g_cell_moves[3], g_cell_pointer;

template<u32 I> static void cell_move(Event& e) {
  g_cell_moves[I]++;
  g_cell_pointer = e.pointer.id;
}

static Node* Cells() {
  return div("flex gap-4 p-4", div("size-20")->test_id("c0")->on(EventType::PointerMove, cell_move<0>),
                div("size-20")->test_id("c1")->on(EventType::PointerMove, cell_move<1>),
                div("size-20")->test_id("c2")->on(EventType::PointerMove, cell_move<2>));
}

TEST(ui_gesture_touch_per_pointer_capture) {
  g_cell_moves[0] = g_cell_moves[1] = g_cell_moves[2] = 0;
  Screen s;
  route(s);
  s.mount(Cells);
  V2 a = center(s, "c0"), b = center(s, "c1");
  s.touch_down(1, a);
  s.touch_down(2, b);
  set_pointer_capture(&s.doc, s.get_by_test_id("c2"), 2);
  s.touch_move(2, {b.x + 1, b.y});
  EXPECT_EQ(g_cell_moves[2], 1);
  EXPECT_EQ(g_cell_pointer, 2);
  EXPECT_EQ(g_cell_moves[1], 0);
  s.touch_move(1, {a.x + 1, a.y});
  EXPECT_EQ(g_cell_moves[0], 1);
  EXPECT_EQ(g_cell_pointer, 1);
  release_pointer_capture(&s.doc, 2);
  s.touch_move(2, {b.x + 2, b.y});
  EXPECT_EQ(g_cell_moves[1], 1);
  EXPECT_EQ(g_cell_moves[2], 1);
  // A pointer that is not down: ignored, counted (logged once in debug builds).
  u32 stray = detail::g_stray_pointer_capture;
  set_pointer_capture(&s.doc, s.get_by_test_id("c2"), 99);
  EXPECT_EQ(detail::g_stray_pointer_capture, stray + 1);
  s.touch_up(2, {b.x + 2, b.y});
  s.touch_up(1, {a.x + 1, a.y});
}

// ---- Handlers that end presses, close the document or pump input (the review of #154)

static Document* g_doc;
static void (*g_on_end)(const DragInfo&);
static u32 g_downs, g_ups, g_pumps;

static platform::Event pointer_event(platform::EventKind kind, u32 id, V2 pos) {
  platform::Event e = {.kind = kind, .pos = pos};
  if (kind == platform::EventKind::MouseDown || kind == platform::EventKind::MouseUp) e.button = platform::MouseButton::Left;
  if (kind == platform::EventKind::MouseDown) e.clicks = 1;
  e.pointer = {.id = id, .type = platform::PointerType::Touch, .pressure = 0.5f};
  return e;
}

template<u32 I> Node* HookBox() {
  Drag d = use_drag({.on_start = [](const DragInfo& i) { g_pair[I].starts++, g_pair[I].start = i; },
                         .on_move = [](const DragInfo& i) { g_pair[I].moves++, g_pair[I].move = i; },
                         .on_end =
                             [](const DragInfo& i) {
                               g_pair[I].ends++, g_pair[I].end = i;
                               if (g_on_end) g_on_end(i);
                             }});
  return d.bind(div("h-20 w-40")->test_id(I ? "box1" : "box0"));
}

static Node* TwoHookBoxes() { return div("flex gap-10 p-10", component(HookBox<0>), component(HookBox<1>)); }

// A second contact's drag closes the document from on_end: the release stops there (ASan reports
// a use of the freed event state otherwise).
TEST(ui_gesture_touch_secondary_drag_end_closes_the_document) {
  g_pair[0] = g_pair[1] = {};
  Screen s;
  route(s);
  s.mount(TwoHookBoxes);
  g_doc = &s.doc;
  g_on_end = [](const DragInfo&) { events_shutdown(g_doc); };
  V2 a = center(s, "box0"), b = center(s, "box1");
  s.touch_down(1, a);
  s.touch_down(2, b);
  s.touch_move(2, {b.x + 20, b.y});
  EXPECT_EQ(g_pair[1].starts, 1);
  s.touch_up(2, {b.x + 20, b.y});
  g_on_end = nullptr;
  EXPECT_EQ(g_pair[1].ends, 1);
  s.touch_up(1, a);
}

static Node* ClosingOnMove() {
  return div("h-20 w-40")->test_id("closer")->on(EventType::PointerMove, [](Event&) { events_shutdown(g_doc); });
}

// The primary contact's PointerMove handler closes the document: the pending pan is not looked at.
TEST(ui_gesture_touch_move_handler_closes_the_document) {
  Screen s;
  route(s);
  s.mount(ClosingOnMove);
  g_doc = &s.doc;
  V2 c = center(s, "closer");
  s.touch_down(1, c);
  s.touch_move(1, {c.x + 20, c.y});
  s.touch_up(1, {c.x + 20, c.y});
}

// A capture for a pointer that is not down is ignored, even the id of the last primary contact:
// the next press (the mouse's) goes where it is.
TEST(ui_gesture_touch_capture_after_the_contact_lifted_is_ignored) {
  g_cell_moves[0] = g_cell_moves[1] = g_cell_moves[2] = 0;
  Screen s;
  route(s);
  s.mount(Cells);
  V2 a = center(s, "c0"), b = center(s, "c1");
  s.touch_down(7, a);
  s.touch_up(7, a);
  u32 stray = detail::g_stray_pointer_capture;
  set_pointer_capture(&s.doc, s.get_by_test_id("c2"), 7);
  EXPECT_EQ(detail::g_stray_pointer_capture, stray + 1);
  s.pointer_down(b);
  s.pointer_move({b.x + 1, b.y});
  EXPECT_EQ(g_cell_moves[2], 0);
  EXPECT(g_cell_moves[1] >= 1);
  s.pointer_up({b.x + 1, b.y});
}

// A down of contact 2 pumped from its own release handler starts a new press of contact 2; the
// release that ran the handler leaves that new press alone.
static Node* Repressing() {
  return div("flex gap-10 p-10", div("h-20 w-40")->test_id("anchor"),
                div("h-20 w-40")
                    ->test_id("again")
                    ->on(EventType::PointerDown, [](Event&) { g_downs++; })
                    ->on(EventType::PointerMove, [](Event& e) { g_cell_pointer = e.pointer.id, g_cell_moves[0]++; })
                    ->on(EventType::PointerUp, [](Event& e) {
                      g_ups++;
                      if (g_pumps++) return;
                      events_handle(g_doc, pointer_event(platform::EventKind::MouseDown, 2, e.pos));
                    }));
}

TEST(ui_gesture_touch_press_pumped_from_its_own_release) {
  g_downs = g_ups = g_pumps = 0;
  g_cell_moves[0] = 0;
  Screen s;
  route(s);
  s.mount(Repressing);
  g_doc = &s.doc;
  V2 a = center(s, "anchor"), b = center(s, "again");
  s.touch_down(1, a);
  s.touch_down(2, b);
  s.touch_up(2, b);
  EXPECT_EQ(g_downs, 2);
  EXPECT_EQ(g_ups, 1);
  s.touch_move(2, {b.x + 3, b.y});
  EXPECT_EQ(g_cell_moves[0], 1);
  EXPECT_EQ(g_cell_pointer, 2);
  s.touch_up(2, {b.x + 3, b.y});
  EXPECT_EQ(g_ups, 2);
  s.touch_up(1, a);
}

// Contact 1's move handler pumps a move of contact 2 onto contact 1's dragged box: contact 1's
// drag does not take it.
static bool g_pump_move;
static V2 g_pump_at;

static Node* PumpingDragBox() {
  return div("", component(DragBox))->on(EventType::PointerMove, [](Event& e) {
    if (e.pointer.id != 1 || !g_pump_move) return;
    g_pump_move = false;
    events_handle(g_doc, pointer_event(platform::EventKind::MouseMove, 2, g_pump_at));
  });
}

TEST(ui_gesture_touch_nested_move_of_another_contact) {
  reset();
  Screen s;
  route(s);
  s.mount(PumpingDragBox);
  g_doc = &s.doc;
  V2 c = center(s, "area");
  s.touch_down(1, c);
  s.touch_down(2, {c.x + 20, c.y});
  g_pump_move = true;
  g_pump_at = {c.x + 90, c.y};
  s.touch_move(1, {c.x + 10, c.y});
  EXPECT_EQ(g_log.starts, 1);
  EXPECT_EQ(g_log.move.pointer.id, 1);
  EXPECT_NEAR(g_log.move.offset.x, 10, 1e-4);
  s.touch_move(1, {c.x + 12, c.y});
  EXPECT_NEAR(g_log.move.offset.x, 12, 1e-4);
  s.touch_up(2, {c.x + 90, c.y});
  s.touch_up(1, {c.x + 12, c.y});
  EXPECT_NEAR(g_log.end.offset.x, 12, 1e-4);
}

// An outer drag armed by contact 1, whose press an inner drag claimed, can still start with
// contact 2.
static Node* NestedThresholds() {
  Drag outer = use_drag({.threshold = 40,
                             .on_start = [](const DragInfo& i) { g_pair[1].starts++, g_pair[1].start = i; },
                             .on_end = [](const DragInfo& i) { g_pair[1].ends++, g_pair[1].end = i; }});
  Drag inner = use_drag({.threshold = 4,
                             .on_start = [](const DragInfo& i) { g_pair[0].starts++, g_pair[0].start = i; },
                             .on_end = [](const DragInfo& i) { g_pair[0].ends++, g_pair[0].end = i; }});
  return outer.bind(div("h-[200px] w-[300px] p-10", inner.bind(div("size-20")->test_id("inner")))->test_id("outer"));
}

TEST(ui_gesture_touch_outer_drag_starts_with_another_contact) {
  g_pair[0] = g_pair[1] = {};
  Screen s;
  route(s);
  s.mount(NestedThresholds);
  V2 a = center(s, "inner");
  Rect o = s.box(s.get_by_test_id("outer"));
  V2 b = {o.x0 + 200, o.y0 + 150};
  s.touch_down(1, a);
  s.touch_move(1, {a.x + 10, a.y});
  EXPECT_EQ(g_pair[0].starts, 1);
  s.touch_down(2, b);
  s.touch_move(2, {b.x - 50, b.y});
  EXPECT_EQ(g_pair[1].starts, 1);
  EXPECT_EQ(g_pair[1].start.pointer.id, 2);
  s.touch_up(2, {b.x - 50, b.y});
  s.touch_up(1, {a.x + 10, a.y});
  EXPECT_EQ(g_pair[0].ends, 1);
  EXPECT_EQ(g_pair[1].ends, 1);
}

// After the primary contact lifts, a new contact does not become primary (and click) while
// another contact is still down.
static u32 g_taps;

static Node* TapAndBoxes() {
  return div("flex gap-10 p-10", div("size-20")->test_id("t0"), div("size-20")->test_id("t1"),
                el(Tag::Button, "size-20")->test_id("tap")->on_click([] { g_taps++; }));
}

TEST(ui_gesture_touch_tap_waits_for_the_other_contacts) {
  g_taps = 0;
  Screen s;
  route(s);
  s.mount(TapAndBoxes);
  V2 a = center(s, "t0"), b = center(s, "t1"), t = center(s, "tap");
  s.touch_down(1, a);
  s.touch_down(2, b);
  s.touch_up(1, a);
  s.touch_down(3, t);
  s.touch_up(3, t);
  EXPECT_EQ(g_taps, 0);
  s.touch_down(1, t);  // an id the lifted primary contact had
  s.touch_up(1, t);
  EXPECT_EQ(g_taps, 0);
  s.touch_up(2, b);
  s.touch_down(4, t);
  s.touch_up(4, t);
  EXPECT_EQ(g_taps, 1);
}

// A second contact on a menu trigger releases its own capture only: the first contact's slider
// keeps sliding.
static Node* SliderAndMenu() {
  using namespace components;
  return div("flex flex-col gap-4 p-4 w-[300px]",
                Slider({.default_value = 50, .label = "Level", .on_value_change = [](f32 v) { g_level = v; }}),
                DropdownMenu({.modal = false},
                             DropdownMenuTrigger({}, el(Tag::Button, "h-9 w-28", "Open")->test_id("trigger")),
                             DropdownMenuContent({.classes = "w-56"},
                                                 DropdownMenuItem({}, "Item"))));
}

TEST(ui_gesture_touch_menu_trigger_keeps_the_other_contacts_capture) {
  g_level = -1;
  Screen s({.viewport = {400, 400}});
  route(s);
  s.mount(SliderAndMenu);
  Element* slider = s.get_by_role(Role::Slider, "Level");
  REQUIRE(slider && slider->first);
  Rect rail = s.box(slider->first);
  V2 p = {rail.x0 + rail.w() / 2, (rail.y0 + rail.y1) / 2};
  s.touch_down(1, p);
  s.touch_move(1, {p.x - 20, p.y});
  f32 level = g_level;
  EXPECT(level >= 0 && level < 50);
  V2 q = center(s, "trigger");
  s.touch_down(2, q);
  s.touch_up(2, q);
  s.touch_move(1, {p.x - 60, p.y});
  EXPECT(g_level < level);
  s.touch_up(1, {p.x - 60, p.y});
}

// #357: a contact that lands with the lifted primary contact's id while another is down gets a
// slot, and its press is the slot's: it drags the slider like a fresh id would.
static Node* SliderAndBox() {
  return div("flex flex-col gap-4 p-4 w-[300px]",
                components::Slider({.default_value = 50, .label = "Level", .on_value_change = [](f32 v) { g_level = v; }}),
                div("h-9 w-28")->test_id("box"));
}

TEST(ui_gesture_touch_reused_primary_id_drags_from_its_slot) {
  const u32 ids[] = {1, 3};
  for (u32 id : ids) {
    g_level = -1;
    Screen s({.viewport = {400, 400}});
    route(s);
    s.mount(SliderAndBox);
    Element* slider = s.get_by_role(Role::Slider, "Level");
    REQUIRE(slider && slider->first);
    Rect rail = s.box(slider->first);
    V2 p = {rail.x0 + rail.w() / 2, (rail.y0 + rail.y1) / 2};
    V2 empty = {360, 360}, b = center(s, "box");
    s.touch_down(1, empty);
    s.touch_down(2, b);
    s.touch_up(1, empty);
    s.touch_down(id, p);  // 1: the id the lifted primary contact had
    s.touch_move(id, {p.x + 40, p.y});
    EXPECTF(g_level > 50, "id %u: level %g", id, (double)g_level);
    s.touch_up(id, {p.x + 40, p.y});
    s.touch_up(2, b);
  }
}

// #358: the second contact's press is its own (Event::press, press_active): finger 1 drags the
// slider, finger 2 taps the menu trigger, the menu opens and finger 1 keeps sliding.
TEST(ui_gesture_touch_second_contact_opens_a_menu_while_the_first_slides) {
  g_level = -1;
  Screen s({.viewport = {400, 400}});
  route(s);
  s.mount(SliderAndMenu);
  Element* slider = s.get_by_role(Role::Slider, "Level");
  REQUIRE(slider && slider->first);
  Rect rail = s.box(slider->first);
  V2 p = {rail.x0 + rail.w() / 2, (rail.y0 + rail.y1) / 2};
  s.touch_down(1, p);
  s.touch_move(1, {p.x - 20, p.y});
  f32 level = g_level;
  EXPECT(level >= 0 && level < 50);
  V2 q = center(s, "trigger");
  s.touch_down(2, q);
  EXPECT(s.query_by_role(Role::Menu));
  s.touch_up(2, q);
  EXPECT(s.query_by_role(Role::Menu));
  s.touch_move(1, {p.x - 60, p.y});
  EXPECT(g_level < level);
  s.touch_up(1, {p.x - 60, p.y});
}

// ---- The review of #358: presses of several pointers, and handlers that replace or end them

// A replacement press ends the previous press's drag, whose on_end closes the document: the press
// stops there (ASan reports a use of the freed event state otherwise).
TEST(ui_gesture_replacement_press_whose_drag_end_closes_the_document) {
  g_pair[0] = g_pair[1] = {};
  Screen s;
  route(s);
  s.mount(TwoHookBoxes);
  g_doc = &s.doc;
  V2 a = center(s, "box0"), b = center(s, "box1");
  s.pointer_down(a);
  s.pointer_move({a.x + 10, a.y});
  REQUIRE_EQ(g_pair[0].starts, 1);
  g_on_end = [](const DragInfo&) { events_shutdown(g_doc); };
  s.pointer_down(b);  // replaces the press without a release
  g_on_end = nullptr;
  EXPECT_EQ(g_pair[0].ends, 1);
  EXPECT_EQ(g_pair[1].starts, 0);
  s.pointer_up(b);
}

// Finger 1 holds the dropdown trigger, finger 2 taps an item, finger 1 slides to another item and
// lifts: that item is selected (finger 2's release is not the opening press's).
static u32 g_item_one, g_item_two;

static Node* TwoItemMenu() {
  using namespace components;
  return div("p-4", DropdownMenu({.modal = false},
                                    DropdownMenuTrigger({}, el(Tag::Button, "h-9 w-28", "Open")->test_id("trigger")),
                                    DropdownMenuContent({.classes = "w-56"},
                                                        DropdownMenuItem({.on_select = [](Event&) { g_item_one++; }}, "One"),
                                                        DropdownMenuItem({.on_select = [](Event&) { g_item_two++; }},
                                                                         "Two"))));
}

TEST(ui_gesture_touch_menu_drag_select_survives_another_contacts_tap) {
  g_item_one = g_item_two = 0;
  Screen s({.viewport = {400, 400}});
  route(s);
  s.mount(TwoItemMenu);
  V2 q = center(s, "trigger");
  s.touch_down(1, q);
  REQUIRE(s.query_by_role(Role::Menu));
  Rect r1 = s.box(s.get_by_role(Role::MenuItem, "One")), r2 = s.box(s.get_by_role(Role::MenuItem, "Two"));
  V2 one = {(r1.x0 + r1.x1) * 0.5f, (r1.y0 + r1.y1) * 0.5f}, two = {(r2.x0 + r2.x1) * 0.5f, (r2.y0 + r2.y1) * 0.5f};
  s.touch_down(2, one);
  s.touch_up(2, one);
  EXPECT_EQ(g_item_one, 0);
  REQUIRE(s.query_by_role(Role::Menu));
  s.touch_move(1, two);
  s.touch_up(1, two);
  EXPECT_EQ(g_item_two, 1);
  EXPECT_EQ(g_item_one, 0);
  EXPECT(!s.query_by_role(Role::Menu));
}

// consume_press from finger 2's move handler leaves finger 1's press alone: finger 1's button
// still clicks.
static u32 g_button_clicks;

static Node* ButtonAndConsumer() {
  return div("flex gap-10 p-10", el(Tag::Button, "size-20")->test_id("button")->on_click([] { g_button_clicks++; }),
                div("size-20")->test_id("consumer")->on(EventType::PointerMove, [](Event&) { consume_press(g_doc); }));
}

TEST(ui_gesture_touch_consume_press_of_another_contact_keeps_the_click) {
  g_button_clicks = 0;
  Screen s;
  route(s);
  s.mount(ButtonAndConsumer);
  g_doc = &s.doc;
  V2 a = center(s, "button"), c = center(s, "consumer");
  s.touch_down(1, a);
  s.touch_down(2, c);
  s.touch_move(2, {c.x + 2, c.y});
  s.touch_up(2, {c.x + 2, c.y});
  s.touch_up(1, a);
  EXPECT_EQ(g_button_clicks, 1);
}

// The captured element A goes while hovered; its PointerLeave starts a replacement press on B,
// whose drag arms: the deferred PointerCancel of A's press reaches A and leaves B's press alone.
static StateHandle<bool> g_first_hook_shown;
static void (*g_on_leave)(Event&);
static Element* g_box1;
static V2 g_box1_at;

template<u32 I> Node* LeaveHookBox() {
  return HookBox<I>()->on(EventType::PointerLeave, [](Event& e) {
    if (g_on_leave) g_on_leave(e);
  });
}

static Node* FirstHookToggled() {
  g_first_hook_shown = use_state(true);
  return div("flex gap-10 p-10", g_first_hook_shown.get() ? component(LeaveHookBox<0>) : nullptr, component(HookBox<1>));
}

TEST(ui_gesture_destroyed_capture_cancel_spares_a_replacement_press) {
  g_pair[0] = g_pair[1] = {};
  Screen s;
  route(s);
  s.mount(FirstHookToggled);
  g_doc = &s.doc;
  g_box1 = s.get_by_test_id("box1");
  V2 a = center(s, "box0");
  g_box1_at = center(s, "box1");
  s.pointer_down(a);
  s.pointer_move({a.x + 10, a.y});
  REQUIRE_EQ(g_pair[0].starts, 1);
  g_on_leave = [](Event&) {
    g_on_leave = nullptr;
    set_pointer_capture(g_doc, g_box1);
    Event down{.type = EventType::PointerDown, .target = g_box1, .pos = g_box1_at, .button = platform::MouseButton::Left};
    dispatch(g_doc, down);
  };
  g_first_hook_shown.set(false);
  s.act();
  g_on_leave = nullptr;
  EXPECT_EQ(g_pair[0].ends, 1);
  EXPECT(g_pair[0].end.cancelled);
  s.pointer_move({g_box1_at.x + 20, g_box1_at.y});
  EXPECT_EQ(g_pair[1].starts, 1);
  s.pointer_up({g_box1_at.x + 20, g_box1_at.y});
  EXPECT_EQ(g_pair[1].ends, 1);
}

// Two contacts held across an unmount and lifted meanwhile are up when the UI mounts again: a
// fresh tap is the primary pointer's and clicks.
TEST(ui_gesture_touch_contacts_lifted_while_unmounted) {
  g_taps = 0;
  Screen s;
  route(s);
  s.mount(TapAndBoxes);
  V2 a = center(s, "t0"), b = center(s, "t1");
  s.touch_down(1, a);
  s.touch_down(2, b);
  s.ui.unmount();
  s.touch_up(1, a);
  s.touch_up(2, b);
  s.mount(TapAndBoxes);
  V2 t = center(s, "tap");
  s.touch_down(3, t);
  s.touch_up(3, t);
  EXPECT_EQ(g_taps, 1);
}

// A release dispatched with the id of a contact that already lifted ends no press: not the other
// contact's drag.
TEST(ui_gesture_touch_release_of_an_expired_contact_id) {
  g_pair[0] = g_pair[1] = {};
  Screen s;
  route(s);
  s.mount(TwoHookBoxes);
  V2 a = center(s, "box0"), b = center(s, "box1");
  s.touch_down(1, a);
  s.touch_move(1, {a.x + 10, a.y});
  REQUIRE_EQ(g_pair[0].starts, 1);
  s.touch_down(2, b);
  s.touch_up(2, b);
  Event up{.type = EventType::PointerUp, .target = s.get_by_test_id("box1"), .pos = b, .button = platform::MouseButton::Left};
  up.pointer = {.id = 2, .type = platform::PointerType::Touch};
  dispatch(&s.doc, up);
  EXPECT_EQ(g_pair[0].ends, 0);
  u32 moves = g_pair[0].moves;
  s.touch_move(1, {a.x + 14, a.y});
  EXPECT_EQ(g_pair[0].moves, moves + 1);
  s.touch_up(1, {a.x + 14, a.y});
  EXPECT_EQ(g_pair[0].ends, 1);
}

// Once the press counter wraps, a new press skips the ids held presses still have: the held one
// stays active and the two never share an id.
static u32 g_press_seen[2], g_press_count;

static Node* PressRecorder() {
  auto record = [](Event& e) {
    if (g_press_count < 2) g_press_seen[g_press_count++] = e.press;
  };
  return div("flex gap-10 p-10", div("size-20")->test_id("p0")->on(EventType::PointerDown, record),
                div("size-20")->test_id("p1")->on(EventType::PointerDown, record));
}

TEST(ui_gesture_press_ids_skip_held_presses_when_the_counter_wraps) {
  g_press_count = 0;
  Screen s;
  route(s);
  s.mount(PressRecorder);
  V2 a = center(s, "p0"), b = center(s, "p1");
  s.touch_move(1, a);  // creates the event state
  s.doc.event_state->press_ids = ~0u - 1;
  s.touch_down(1, a);
  REQUIRE_EQ(g_press_count, 1);
  EXPECT_EQ(g_press_seen[0], ~0u);
  s.doc.event_state->press_ids = ~0u - 1;  // the next id would be the held press's
  s.touch_down(2, b);
  REQUIRE_EQ(g_press_count, 2);
  EXPECT(g_press_seen[1] != g_press_seen[0]);
  EXPECT(g_press_seen[1] != 0);
  EXPECT(press_active(&s.doc, g_press_seen[0]));
  EXPECT(press_active(&s.doc, g_press_seen[1]));
  s.touch_up(2, b);
  s.touch_up(1, a);
}

// Two contacts panning one list both move it, each by its own movement.
TEST(ui_gesture_touch_two_contacts_pan_one_list) {
  g_list_clicks = g_list_cancels = 0;
  Screen s;
  route(s);
  s.mount(TouchList);
  Element* list = s.get_by_test_id("list");
  V2 c = center(s, "row");
  V2 d = {c.x + 20, c.y};
  s.touch_down(1, c);
  s.touch_down(2, d);
  s.touch_move(1, {c.x, c.y - 12});
  s.touch_move(2, {d.x, d.y - 12});
  EXPECT_NEAR(list->scroll().y, 0, 0);
  s.touch_move(1, {c.x, c.y - 42});
  EXPECT_NEAR(list->scroll().y, 30, 1e-3);
  s.touch_move(2, {d.x, d.y - 13});
  EXPECT_NEAR(list->scroll().y, 31, 1e-3);
  s.touch_up(2, {d.x, d.y - 13});
  s.touch_up(1, {c.x, c.y - 42});
}

// A transformed list pans in its own space: by half the finger's movement at 2x, along its own
// vertical axis when rotated.
static Str g_list_transform;

static Node* TransformedList() {
  return div("p-[120px]", div(g_list_transform, div("h-[100px] w-40 overflow-y-auto", div("h-[400px]"))->test_id("tlist")));
}

TEST(ui_gesture_touch_pans_a_transformed_list) {
  Screen s({.viewport = {500, 500}});
  route(s);
  g_list_transform = "scale-200";
  s.mount(TransformedList);
  Element* list = s.get_by_test_id("tlist");
  V2 c = center(s, "tlist");
  s.touch_down(1, c);
  s.touch_move(1, {c.x, c.y - 12});
  s.touch_move(1, {c.x, c.y - 32});
  EXPECT_NEAR(list->scroll().y, 10, 1e-3);
  s.touch_up(1, {c.x, c.y - 32});
}

TEST(ui_gesture_touch_pans_a_rotated_list) {
  Screen s({.viewport = {500, 500}});
  route(s);
  g_list_transform = "rotate-90";
  s.mount(TransformedList);
  Element* list = s.get_by_test_id("tlist");
  V2 c = center(s, "tlist");
  s.touch_down(1, c);
  s.touch_move(1, {c.x + 12, c.y});
  s.touch_move(1, {c.x + 42, c.y});
  EXPECT_NEAR(list->scroll().y, 30, 1e-3);
  s.touch_up(1, {c.x + 42, c.y});
}

// A second pointer's release reports its own last sample: a pen lifting at pressure 0.
TEST(ui_gesture_pen_secondary_release_pressure) {
  g_pair[0] = g_pair[1] = {};
  Screen s;
  route(s);
  s.mount(TwoBoxes);
  V2 a = center(s, "box0"), b = center(s, "box1");
  using platform::EventKind;
  s.touch_down(1, a);
  platform::PointerInfo pen{.id = 7, .type = platform::PointerType::Pen, .pressure = 0.3f};
  s.pointer_input(EventKind::MouseDown, b, pen);
  pen.pressure = 0.8f;
  s.pointer_input(EventKind::MouseMove, {b.x + 12, b.y}, pen);
  EXPECT_EQ(g_pair[1].starts, 1);
  pen.pressure = 0;
  s.pointer_input(EventKind::MouseUp, {b.x + 12, b.y}, pen);
  EXPECT_EQ(g_pair[1].ends, 1);
  EXPECT_NEAR(g_pair[1].end.pointer.pressure, 0, 1e-6);
  s.touch_up(1, a);
}

// ---------------------------------------------------------------------------------------------
// The gallery's demos

TEST(ui_gesture_gallery_pager) {
  Screen s({.viewport = {1200, 800}});
  route(s);
  s.mount(gallery::GestureDemo);
  Element* pager = s.get_by_test_id("pager");
  Element* strip = s.get_by_test_id("pager-strip");
  f32 x0 = s.box(strip).x0;
  s.drag(pager, {-60, 0}, 6, 600);  // slow and short: back to the first slide
  EXPECT(s.query_by_text("Slide 1 of 5"));
  EXPECT_NEAR(s.box(strip).x0, x0, 0.01f);
  s.drag(pager, {-60, 0}, 3, 30);  // a flick: the next slide
  EXPECT(s.query_by_text("Slide 2 of 5"));
  EXPECT_NEAR(s.box(strip).x0, x0 - 320, 0.01f);
  s.drag(pager, {-250, 0}, 10, 1000);  // dragged most of the way, slowly
  EXPECT(s.query_by_text("Slide 3 of 5"));
  s.click(s.get_by_role(Role::Button, "Previous slide"));
  EXPECT(s.query_by_text("Slide 2 of 5"));
  EXPECT_NEAR(s.box(strip).x0, x0 - 320, 0.01f);
  s.drag(pager, {300, 0}, 3, 30);  // one slide per fling, however strong
  EXPECT(s.query_by_text("Slide 1 of 5"));
  s.drag(pager, {300, 0}, 3, 30);  // nothing before the first
  EXPECT(s.query_by_text("Slide 1 of 5"));
  EXPECT_NEAR(s.box(strip).x0, x0, 0.01f);
}

TEST(ui_gesture_gallery_swipe_and_split) {
  Screen s({.viewport = {1200, 800}});
  route(s);
  s.mount(gallery::GestureDemo);
  Element* card = s.get_by_test_id("swipe-card");
  f32 x0 = s.box(card).x0;
  s.drag(card, {20, 0}, 10, 500);  // short and slow: springs back
  EXPECT_NEAR(s.box(card).x0, x0, 0.01f);
  EXPECT(s.get_by_test_id("swipe-reset")->state & StateDisabled);
  s.drag(card, {-50, 0}, 5, 200);  // past 45 px: away
  EXPECT_NEAR(s.box(card).x0, x0 - 400, 0.01f);
  s.click(s.get_by_test_id("swipe-reset"));
  EXPECT_NEAR(s.box(card).x0, x0, 0.01f);
  s.drag(card, {30, 0}, 2, 20);  // short but fast: away
  EXPECT_NEAR(s.box(card).x0, x0 + 400, 0.01f);

  Element* left = s.get_by_test_id("split-left");
  Element* right = s.get_by_test_id("split-right");
  REQUIRE(left && right && left->parent);
  EXPECT_NEAR(s.box(left).x1 - s.box(left).x0, 200, 0.01f);
  s.drag(s.get_by_test_id("split-handle"), {50, 0});
  EXPECT_NEAR(s.box(left).x1 - s.box(left).x0, 250, 0.01f);
  s.drag(s.get_by_test_id("split-handle"), {500, 0});
  EXPECT_NEAR(s.box(left).x1 - s.box(left).x0, 400, 0.01f);
  EXPECT(s.box(right).x1 <= s.box(left->parent).x1 + 0.01f);
  EXPECT_EQ(left->parent->style->layout.overflow_x, Overflow::Hidden);
  EXPECT_EQ(right->style->layout.overflow_x, Overflow::Hidden);
  s.drag(s.get_by_test_id("split-handle"), {-500, 0});
  EXPECT_NEAR(s.box(left).x1 - s.box(left).x0, 80, 0.01f);
}

TEST(ui_gesture_gallery_touch_and_pen) {
  Screen s({.viewport = {1200, 800}});
  route(s);
  s.mount(gallery::GestureDemo);
  Element* ka = s.get_by_test_id("touch-knob-a");
  Element* kb = s.get_by_test_id("touch-knob-b");
  V2 a = center(s, "touch-knob-a"), b = center(s, "touch-knob-b");
  f32 ax = s.box(ka).x0, by = s.box(kb).y0;
  s.touch_down(1, a);
  s.touch_down(2, b);
  s.touch_move(1, {a.x + 30, a.y});
  s.touch_move(2, {b.x, b.y - 40});
  EXPECT_NEAR(s.box(ka).x0, ax + 30, 0.01f);
  EXPECT_NEAR(s.box(kb).y0, by - 40, 0.01f);
  s.touch_up(1, {a.x + 30, a.y});
  s.touch_up(2, {b.x, b.y - 40});
  platform::PointerInfo pen{.id = 5, .type = platform::PointerType::Pen, .pressure = 0.25f, .tilt = {30, 0}};
  V2 p = center(s, "touch-knob-a");
  s.pointer_input(platform::EventKind::MouseDown, p, pen);
  pen.pressure = 0.75f;
  s.pointer_input(platform::EventKind::MouseMove, {p.x + 5, p.y}, pen);
  EXPECT(s.query_by_text("Pen 5, pressure 0.75, tilt 30 0"));
  s.pointer_input(platform::EventKind::MouseUp, {p.x + 5, p.y}, pen);
}

TEST(ui_gesture_disabled_mid_drag_cancels) {
  reset();
  Screen s;
  route(s);
  static StateHandle<bool> off;
  static u32 doc_escapes = 0;
  doc_escapes = 0;
  s.mount([]() {
    off = use_state(false);
    Drag d = use_drag({.disabled = off.get(),
                           .on_start = [](const DragInfo& i) { g_log.starts++, g_log.start = i; },
                           .on_move = [](const DragInfo& i) { g_log.moves++, g_log.move = i; },
                           .on_end = [](const DragInfo& i) { g_log.ends++, g_log.end = i; }});
    return div("p-10",
                  d.bind(div("h-20 w-40")->test_id("area"))->data("dragging", d.dragging ? Str("true") : Str("false")));
  });
  u32 esc = add_document_listener(&s.doc, EventType::KeyDown, [](Event& e) {
    if (e.key == platform::Key::Escape) ++doc_escapes;
  });
  V2 c = center(s, "area");

  // Disable mid-drag: fires cancelled on_end, clears dragging, ignores moves, frees Escape.
  s.pointer_down(c);
  s.pointer_move({c.x + 20, c.y});
  REQUIRE_EQ(g_log.starts, 1u);
  REQUIRE(dragging_attr(s));
  u32 moves_before = g_log.moves;
  off.set(true);
  s.act();
  EXPECT_EQ(g_log.ends, 1u);
  EXPECT(g_log.end.cancelled);
  EXPECT(!dragging_attr(s));
  s.pointer_move({c.x + 60, c.y});
  EXPECT_EQ(g_log.moves, moves_before);
  s.key(platform::Key::Escape);
  EXPECT_EQ(doc_escapes, 1u);
  s.pointer_up({c.x + 60, c.y});
  EXPECT_EQ(g_log.ends, 1u);

  // Re-enable, arm below threshold, then disable: disarms cleanly so later motion never starts.
  off.set(false);
  s.act();
  s.pointer_down(c);
  s.pointer_move({c.x + 1, c.y});
  off.set(true);
  s.act();
  s.pointer_move({c.x + 50, c.y});
  EXPECT_EQ(g_log.starts, 1u);
  s.pointer_up({c.x + 50, c.y});

  // Re-enable again: a new drag works normally.
  off.set(false);
  s.act();
  s.pointer_down(c);
  s.pointer_move({c.x + 20, c.y});
  EXPECT_EQ(g_log.starts, 2u);
  s.pointer_up({c.x + 20, c.y});
  EXPECT_EQ(g_log.ends, 2u);
  EXPECT(!g_log.end.cancelled);
  remove_document_listener(&s.doc, esc);
}

TEST(ui_gesture_disabled_during_drag_begin_request_frame) {
  reset();
  Screen s;
  route(s);
  static StateHandle<bool> off;
  static u32 doc_escapes = 0;
  doc_escapes = 0;
  s.mount([]() {
    off = use_state(false);
    Drag d = use_drag({.disabled = off.get(),
                           .on_start = [](const DragInfo& i) { g_log.starts++, g_log.start = i; },
                           .on_move = [](const DragInfo& i) { g_log.moves++, g_log.move = i; },
                           .on_end = [](const DragInfo& i) { g_log.ends++, g_log.end = i; }});
    return div("p-10",
                  d.bind(div("h-20 w-40")->test_id("area"))->data("dragging", d.dragging ? Str("true") : Str("false")));
  });
  u32 esc = add_document_listener(&s.doc, EventType::KeyDown, [](Event& e) {
    if (e.key == platform::Key::Escape) ++doc_escapes;
  });
  V2 c = center(s, "area");

  s.pointer_down(c);
  bool switched = false;
  auto normal = s.ui.options.request_frame;
  s.ui.options.request_frame = [&] {
    if (switched) return;
    switched = true;
    off.set(true);
    s.ui.render();
  };
  s.pointer_move({c.x + 20, c.y});
  s.ui.options.request_frame = normal;

  EXPECT(switched);
  EXPECT_EQ(g_log.starts, 0u);
  EXPECT_EQ(g_log.moves, 0u);
  EXPECT_EQ(g_log.ends, 0u);
  EXPECT(!dragging_attr(s));
  s.key(platform::Key::Escape);
  EXPECT_EQ(doc_escapes, 1u);
  s.pointer_up({c.x + 20, c.y});
  EXPECT_EQ(g_log.ends, 0u);
  remove_document_listener(&s.doc, esc);
}

TEST(ui_gesture_disabled_before_layout_effects_cancels_release_and_passes_escape) {
  reset();
  Screen s;
  route(s);
  static StateHandle<bool> off;
  static u32 doc_escapes = 0;
  static bool esc_prevented = false;
  doc_escapes = 0;
  esc_prevented = false;
  s.mount([]() {
    off = use_state(false);
    Drag d = use_drag({.disabled = off.get(),
                           .on_start = [](const DragInfo& i) { g_log.starts++, g_log.start = i; },
                           .on_move = [](const DragInfo& i) { g_log.moves++, g_log.move = i; },
                           .on_end = [](const DragInfo& i) { g_log.ends++, g_log.end = i; }});
    return div("p-10",
                  d.bind(div("h-20 w-40")->test_id("area"))->data("dragging", d.dragging ? Str("true") : Str("false")));
  });
  u32 esc = add_document_listener(&s.doc, EventType::KeyDown, [](Event& e) {
    if (e.key == platform::Key::Escape) {
      ++doc_escapes;
      esc_prevented = e.prevented;
    }
  });
  V2 c = center(s, "area");

  // MouseUp delivered after ui.render() sets disabled = true, before flush_layout_effects().
  s.pointer_down(c);
  s.pointer_move({c.x + 20, c.y});
  REQUIRE_EQ(g_log.starts, 1u);
  off.set(true);
  s.ui.render();
  s.rt.input({.kind = platform::EventKind::MouseUp,
              .button = platform::MouseButton::Left,
              .pos = {c.x + 60, c.y},
              .time = s.clock + 10'000'000});
  EXPECT_EQ(g_log.ends, 1u);
  EXPECT(g_log.end.cancelled);
  EXPECT_NEAR(g_log.end.offset.x, 20.f, 1e-4f);
  EXPECT_NEAR(g_log.end.velocity.x, 0.f, 1e-4f);
  s.act();
  EXPECT_EQ(g_log.ends, 1u);
  EXPECT(!dragging_attr(s));

  // Key::Escape delivered after ui.render() sets disabled = true, before flush_layout_effects().
  off.set(false);
  s.act();
  s.pointer_down(c);
  s.pointer_move({c.x + 20, c.y});
  REQUIRE_EQ(g_log.starts, 2u);
  off.set(true);
  s.ui.render();
  esc_prevented = true;
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = platform::Key::Escape, .time = s.clock});
  s.rt.input({.kind = platform::EventKind::KeyUp, .key = platform::Key::Escape, .time = s.clock});
  EXPECT_EQ(g_log.ends, 2u);
  EXPECT(g_log.end.cancelled);
  EXPECT_EQ(doc_escapes, 1u);
  EXPECT(!esc_prevented);
  s.act();
  s.pointer_up({c.x + 20, c.y});
  EXPECT_EQ(g_log.ends, 2u);
  EXPECT(!dragging_attr(s));
  remove_document_listener(&s.doc, esc);
}

}  // namespace iw::ui::test_gesture
