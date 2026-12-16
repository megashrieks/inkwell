// ui events: DOM dispatch, hover, press and click, focus and tab order, keys, wheel scrolling,
// scrollbar dragging, cursors.
#include "test.h"
#include "ui/events.h"
#include "ui/events_internal.h"  // the press a focus callback starts (white-box)
#include "ui/paint.h"
#include "ui/scroll_motion_internal.h"
#include "ui/scroll_snap_internal.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::test_events {

TEST(ui_scroll_snap_target_bounds) {
  const f32 stops[] = {-100, 40, 200};
  Slice<const f32> axis{stops, IW_COUNT(stops)};
  EXPECT((scroll_detail::snap_target({12, 88}, {100, 100}, axis, axis) == V2{0, 100}));
  EXPECT((scroll_detail::snap_target({-10, 160}, {90, 100}, {}, {}) == V2{0, 100}));
  EXPECT((scroll_detail::snap_target({80, 31.5f}, {0, 100}, axis, {}) == V2{0, 31.5f}));
}

TEST(ui_scroll_snap_target_ties_and_independent_axes) {
  const f32 xs[] = {50, 20, 20};
  const f32 ys[] = {20, 50};
  Slice<const f32> x{xs, IW_COUNT(xs)}, y{ys, IW_COUNT(ys)};
  EXPECT((scroll_detail::snap_target({35, 35}, {80, 80}, x, y) == V2{20, 20}));
  EXPECT((scroll_detail::snap_target({35.25f, 20}, {80, 80}, x, y) == V2{50, 20}));
  EXPECT((scroll_detail::snap_target({17, 61}, {80, 80}, {}, y) == V2{17, 50}));
  EXPECT((scroll_detail::snap_target({3, 17}, {80, 80}, x, {}) == V2{20, 17}));
}

TEST(ui_scroll_snap_toward_the_move) {
  const f32 xs[] = {600, 0, 300, 900, 1200};
  Slice<const f32> x{xs, IW_COUNT(xs)};
  EXPECT_EQ(scroll_detail::snap_toward(0, 40, 900, x), 300.f);     // the next stop, however short the move
  EXPECT_EQ(scroll_detail::snap_toward(0, 739.5f, 900, x), 600.f);  // past several: the nearest to the end
  EXPECT_EQ(scroll_detail::snap_toward(300, 299.8f, 900, x), 0.f);  // backwards
  EXPECT_EQ(scroll_detail::snap_toward(300.3f, 340, 900, x), 600.f);  // half a px past a stop counts as on it
  EXPECT_EQ(scroll_detail::snap_toward(900, 1000, 900, x), 900.f);  // none that way (1200 clamps to 900): the nearest
  EXPECT_EQ(scroll_detail::snap_toward(170, 170, 900, x), 300.f);   // no move: the nearest
  EXPECT_EQ(scroll_detail::snap_toward(20, 75, 900, {}), 75.f);     // no stops: free
}

struct Rec {
  EventType type;
  Element* target;
  Element* current;
  Element* related;
  bool capture;
  u8 clicks;
  platform::MouseButton button;
  V2 delta;
  platform::Key key;
  char text[8];
};

struct Log {
  Rec r[512];
  u32 n = 0;
  void add(const Event& e, bool capture) {
    if (n == IW_COUNT(r)) return;
    Rec& x = r[n++];
    x = {e.type, e.target, e.current, e.related, capture, e.clicks, e.button, e.delta, e.key, {}};
    if (e.text.len()) memcpy(x.text, e.text.ptr, min<usize>(e.text.len(), 7));
  }
  u32 count(EventType t) const {
    u32 k = 0;
    for (u32 i = 0; i < n; i++) k += r[i].type == t && !r[i].capture && r[i].current == r[i].target;
    return k;
  }
  // The i-th event of type t at its target (bubbling pass).
  const Rec* at_target(EventType t, u32 i = 0) const {
    for (u32 k = 0; k < n; k++) {
      if (r[k].type != t || r[k].capture || r[k].current != r[k].target) continue;
      if (i-- == 0) return &r[k];
    }
    return nullptr;
  }
  void clear() { n = 0; }
};

constexpr u32 kAllHandlers = 2 * (u32)EventType::Count;

// A test document whose elements record every event (capture and bubbling) into one log.
struct Doc {
  Element* els;
  Style* styles;
  Handler* hs;
  u32 n = 0, cap;
  Document doc;
  Log* log;

  explicit Doc(u32 capacity = 32, V2 viewport = {300, 200}) : cap(capacity) {
    els = (Element*)heap_alloc(sizeof(Element) * cap);
    styles = (Style*)heap_alloc(sizeof(Style) * cap);
    hs = (Handler*)heap_alloc(sizeof(Handler) * cap * kAllHandlers);
    log = heap_new<Log>();
    doc.viewport = viewport;
  }
  ~Doc() {
    paint_shutdown(&doc);
    events_shutdown(&doc);
    for (u32 i = 0; i < n; i++) els[i].~Element();
    heap_free(els);
    heap_free(styles);
    heap_free(hs);
    heap_delete(log);
  }
  Doc(const Doc&) = delete;
  Doc& operator=(const Doc&) = delete;

  Element* add(Element* parent, Rect r, const Style& s = {}, Tag tag = Tag::Div) {
    IW_CHECK(n < cap);
    Style* st = IW_NEW(&styles[n]) Style(s);
    Element* el = IW_NEW(&els[n]) Element();
    Handler* h = hs + n * kAllHandlers;
    Log* lg = log;
    for (u32 t = 0; t < (u32)EventType::Count; t++) {
      for (u32 c = 0; c < 2; c++) {
        bool capture = c == 1;
        IW_NEW(&h[t * 2 + c]) Handler{(EventType)t, capture, [lg, capture](Event& e) { lg->add(e, capture); }};
      }
    }
    el->set_handlers(Slice<const Handler>(h, kAllHandlers));
    n++;
    el->style = st;
    el->rect = r;
    el->tag = tag;
    if (parent) append_child(parent, el);
    else doc.root = el;
    return el;
  }
  Style& style(Element* el) { return *const_cast<Style*>(el->style); }

  EventResult send(platform::Event e) { return events_handle(&doc, e); }
  EventResult move(f32 x, f32 y) { return send({.kind = platform::EventKind::MouseMove, .pos = {x, y}}); }
  EventResult down(f32 x, f32 y, platform::MouseButton b = platform::MouseButton::Left, u8 clicks = 1) {
    return send({.kind = platform::EventKind::MouseDown, .button = b, .clicks = clicks, .pos = {x, y}});
  }
  EventResult up(f32 x, f32 y, platform::MouseButton b = platform::MouseButton::Left) {
    return send({.kind = platform::EventKind::MouseUp, .button = b, .pos = {x, y}});
  }
  EventResult click(f32 x, f32 y) {
    down(x, y);
    return up(x, y);
  }
  EventResult key(platform::Key k, u8 mods = 0, bool down_ = true) {
    return send({.kind = down_ ? platform::EventKind::KeyDown : platform::EventKind::KeyUp, .mods = mods, .key = k});
  }
  EventResult press(platform::Key k, u8 mods = 0) {
    key(k, mods, true);
    return key(k, mods, false);
  }
  EventResult wheel(f32 x, f32 y, V2 notches, u8 mods = 0, bool precise = false) {
    return send({.kind = platform::EventKind::Wheel, .mods = mods, .precise = precise, .pos = {x, y}, .wheel = notches});
  }
};

// Handlers that act on events, for one element.
struct Actions {
  Handler h[4];
  u32 n = 0;
  void on(EventType t, bool capture, Fn<void(Event&)> fn) { h[n++] = {t, capture, fn}; }
  void attach(Element* el) { el->set_handlers(Slice<const Handler>(h, n)); }
};

TEST(ui_events_warmed_hit_follows_hand_built_inert_ancestor) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* lower = d.add(root, {10, 10, 90, 90});
  Element* group = d.add(root, {10, 10, 90, 90});
  Element* upper = d.add(group, {0, 0, 80, 80});
  d.doc.frame = 1;
  gpu::DrawList dl;
  paint(&d.doc, &dl, {});
  auto target = [&]() -> Element* {
    d.log->clear();
    d.move(20, 20);
    const Rec* event = d.log->at_target(EventType::PointerMove);
    return event ? event->target : nullptr;
  };
  REQUIRE(target() == upper);
  auto walks = iw_test_hit_walks;
  REQUIRE(target() == upper);
  REQUIRE_EQ(iw_test_hit_walks, walks);
  group->state |= StateInert;
  mark_dirty(group, DirtyStyle);
  EXPECT(target() == lower);
  EXPECT_EQ(iw_test_hit_walks, walks + 1);
  group->state &= ~StateInert;
  mark_dirty(group, DirtyStyle);
  EXPECT(target() == upper);
  EXPECT_EQ(iw_test_hit_walks, walks + 2);
}

TEST(ui_events_exact_pointer_miss_and_burst) {
  Doc d(41, {1280, 800});
  Element* root = d.add(nullptr, {0, 0, 1280, 800});
  Element* rows[40];
  for (u32 i = 0; i < 40; ++i)
    rows[i] = d.add(root, {0, (f32)i * 20, 1280, (f32)(i + 1) * 20});
  d.doc.frame = 1;
  gpu::DrawList dl;
  paint(&d.doc, &dl, {});
  auto move = [&](V2 p) {
    d.log->clear();
    d.move(p.x, p.y);
    EXPECT(d.doc.hover == rows[(u32)p.y / 20]);
  };
  V2 a{640, 90}, b{640, 110};
  for (u32 i = 0; i < 6; ++i) move(i & 1 ? b : a);
  auto walks = iw_test_hit_walks;
  auto checks = iw_test_hit_checks, stores = iw_test_hit_stores;
  const f32 xs[] = {24, 50, 600, 1250};
  for (u32 i = 0; i < 64; ++i) move({xs[i & 3], 60 + (f32)(i / 4) * 45.5f});
  EXPECT_EQ(iw_test_hit_walks - walks, 64u);
  EXPECT_EQ(iw_test_hit_checks - checks, 0u);
  EXPECT_EQ(iw_test_hit_stores - stores, 0u);
  walks = iw_test_hit_walks;
  for (u32 i = 0; i < 64; ++i) move(i & 1 ? b : a);
  EXPECT_EQ(iw_test_hit_walks - walks, 0u);
  EXPECT_EQ(iw_test_hit_checks - checks, 64u);
  EXPECT_EQ(iw_test_hit_stores - stores, 0u);
}

TEST(ui_events_dispatch_capture_then_bubble) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* a = d.add(root, {0, 0, 100, 100});
  Element* b = d.add(a, {0, 0, 50, 50});
  Event e;
  e.type = EventType::Click;
  e.target = b;
  EXPECT(dispatch(&d.doc, e));
  REQUIRE_EQ(d.log->n, 6);
  const Element* want[] = {root, a, b, b, a, root};
  for (u32 i = 0; i < 6; i++) {
    EXPECTF(d.log->r[i].current == want[i], "step %u", i);
    EXPECT(d.log->r[i].target == b);
    EXPECT_EQ(d.log->r[i].capture, i < 3);
  }
  EXPECT(e.current == nullptr);

  // Focus does not bubble: the capture pass, then the target only.
  d.log->clear();
  Event f;
  f.type = EventType::Focus;
  f.target = b;
  dispatch(&d.doc, f);
  REQUIRE_EQ(d.log->n, 4);
  EXPECT(d.log->r[3].current == b && !d.log->r[3].capture);
  EXPECT(!event_bubbles(EventType::PointerEnter) && !event_bubbles(EventType::Scroll) && event_bubbles(EventType::Wheel));
}

TEST(ui_events_stop_propagation_and_prevent_default) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* a = d.add(root, {0, 0, 100, 100});
  Element* b = d.add(a, {0, 0, 50, 50});
  Log& log = *d.log;
  Log* lg = &log;
  Actions stop;
  stop.on(EventType::Click, true, [lg](Event& e) {
    lg->add(e, true);
    e.stop_propagation();
  });
  stop.on(EventType::Click, true, [lg](Event& e) { lg->add(e, true); });  // same element: still runs
  stop.attach(a);
  Event e;
  e.type = EventType::Click;
  e.target = b;
  dispatch(&d.doc, e);
  REQUIRE_EQ(log.n, 3);  // root (capture), a twice; never b
  EXPECT(log.r[1].current == a && log.r[2].current == a);
  EXPECT(e.stopped && !e.prevented);

  // Stopping in the target's capture handler skips its bubbling handlers.
  Actions at_target;
  at_target.on(EventType::KeyDown, true, [](Event& ev) {
    ev.stop_propagation();
    ev.prevent_default();
  });
  at_target.on(EventType::KeyDown, false, [lg](Event& ev) { lg->add(ev, false); });
  at_target.attach(b);
  log.clear();
  Event k;
  k.type = EventType::KeyDown;
  k.target = b;
  dispatch(&d.doc, k);
  EXPECT(k.prevented && k.stopped);
  for (u32 i = 0; i < log.n; i++) EXPECT(log.r[i].current != b || log.r[i].capture);
}

// Document listeners sit one node above the root: capture ones first, bubbling ones last, and they
// hear presses and releases over no element.
TEST(ui_events_document_listeners) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 100});
  Element* a = d.add(root, {0, 0, 100, 100}, {}, Tag::Button);
  Log& log = *d.log;
  Log* lg = &log;
  u32 bubble = add_document_listener(&d.doc, EventType::Click, [lg](Event& e) { lg->add(e, false); });
  u32 capture = add_document_listener(&d.doc, EventType::Click, [lg](Event& e) { lg->add(e, true); }, true);
  u32 other = add_document_listener(&d.doc, EventType::KeyDown, [lg](Event& e) { lg->add(e, false); });
  EXPECT(bubble && capture && other && bubble != capture && capture != other);
  Event e;
  e.type = EventType::Click;
  e.target = a;
  EXPECT(dispatch(&d.doc, e));
  REQUIRE_EQ(log.n, 6);
  const Element* want[] = {nullptr, root, a, a, root, nullptr};
  for (u32 i = 0; i < 6; i++) {
    EXPECTF(log.r[i].current == want[i], "step %u", i);
    EXPECTF(log.r[i].capture == (i < 3), "step %u", i);
    EXPECT(log.r[i].target == a);
  }
  // Types that do not bubble reach the capture listeners only.
  u32 focus_capture = add_document_listener(&d.doc, EventType::Focus, [lg](Event& ev) { lg->add(ev, true); }, true);
  u32 focus_bubble = add_document_listener(&d.doc, EventType::Focus, [lg](Event& ev) { lg->add(ev, false); });
  log.clear();
  Event f;
  f.type = EventType::Focus;
  f.target = a;
  dispatch(&d.doc, f);
  REQUIRE_EQ(log.n, 4);  // the listener, root and a capturing, a at the target
  EXPECT(log.r[0].current == nullptr && log.r[0].capture);
  EXPECT(log.r[3].current == a && !log.r[3].capture);
  remove_document_listener(&d.doc, focus_capture);
  remove_document_listener(&d.doc, focus_bubble);

  // Stopping in a capture listener skips the elements and the bubbling listeners, not the other
  // capture listeners (the same node).
  u32 stopper = add_document_listener(&d.doc, EventType::Click, [](Event& ev) { ev.stop_propagation(); }, true);
  u32 second = add_document_listener(&d.doc, EventType::Click, [lg](Event& ev) { lg->add(ev, true); }, true);
  log.clear();
  Event s;
  s.type = EventType::Click;
  s.target = a;
  dispatch(&d.doc, s);
  EXPECT(s.stopped);
  REQUIRE_EQ(log.n, 2);  // the first capture listener (registered before the stopper) and the second
  EXPECT(log.r[0].current == nullptr && log.r[1].current == nullptr);
  remove_document_listener(&d.doc, stopper);
  remove_document_listener(&d.doc, second);
  remove_document_listener(&d.doc, capture);
  remove_document_listener(&d.doc, bubble);
  remove_document_listener(&d.doc, other);
  remove_document_listener(&d.doc, other);  // twice: nothing
  log.clear();
  Event again;
  again.type = EventType::Click;
  again.target = a;
  dispatch(&d.doc, again);
  EXPECT_EQ(log.n, 4);  // the elements only
  for (u32 i = 0; i < log.n; i++) EXPECT(log.r[i].current != nullptr);

  // Presses over no element reach the listeners with a null target; a prevented one keeps the focus.
  static Event g_heard[4];
  static u32 g_heard_n = 0;
  g_heard_n = 0;
  auto hear = [](Event& ev) {
    if (g_heard_n < 4) g_heard[g_heard_n++] = ev;
  };
  u32 down = add_document_listener(&d.doc, EventType::PointerDown, hear, true);
  u32 up = add_document_listener(&d.doc, EventType::PointerUp, hear);
  d.click(20, 20);
  EXPECT(d.doc.focus == a);
  g_heard_n = 0;
  // Below the viewport: nothing is hit (inside it, the root covers what no box does, as CSS's root
  // covers the canvas).
  d.down(150, 250, platform::MouseButton::X1);
  d.up(150, 260, platform::MouseButton::X1);
  REQUIRE_EQ(g_heard_n, 2);
  EXPECT(g_heard[0].type == EventType::PointerDown && g_heard[0].target == nullptr);
  EXPECT(g_heard[0].button == platform::MouseButton::X1 && g_heard[0].pos == (V2{150, 250}));
  EXPECT(g_heard[1].type == EventType::PointerUp && g_heard[1].target == nullptr && g_heard[1].pos == (V2{150, 260}));
  EXPECT(d.doc.focus == nullptr);  // pressing nothing blurs
  d.click(20, 20);
  u32 keep = add_document_listener(&d.doc, EventType::PointerDown, [](Event& ev) { ev.prevent_default(); });
  d.down(150, 250);
  d.up(150, 250);
  EXPECT(d.doc.focus == a);  // prevented: the focus stays
  remove_document_listener(&d.doc, keep);

  // Listeners may add and remove listeners: the set an event reaches is fixed when it starts.
  static u32 g_self_id = 0, g_added_id = 0, g_self_calls = 0, g_added_calls = 0;
  static Document* g_doc = nullptr;
  g_doc = &d.doc;
  g_self_calls = g_added_calls = 0;
  g_self_id = add_document_listener(&d.doc, EventType::KeyDown, [](Event&) {
    g_self_calls++;
    remove_document_listener(g_doc, g_self_id);
    g_added_id = add_document_listener(g_doc, EventType::KeyDown, [](Event&) { g_added_calls++; });
  });
  d.key(platform::Key::A);
  EXPECT_EQ(g_self_calls, 1);
  EXPECT_EQ(g_added_calls, 0);
  d.key(platform::Key::A);
  EXPECT_EQ(g_self_calls, 1);
  EXPECT_EQ(g_added_calls, 1);
  remove_document_listener(&d.doc, g_added_id);
  remove_document_listener(&d.doc, down);
  remove_document_listener(&d.doc, up);
}

// A key a capture handler held back, delivered later: dispatch_bubbling runs the bubbling pass only
// (the capture handlers and listeners heard it live), key_default does what events_handle does
// after a KeyDown no handler prevented. Tab moves the focus on, Shift+F10 opens the focused
// element's context menu; a prevented key and Tab's KeyUp do nothing.
TEST(ui_events_dispatch_bubbling_and_key_default) {
  using platform::Key;
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* parent = d.add(root, {0, 0, 100, 100});
  Element* target = d.add(parent, {0, 0, 50, 50});
  Element* b1 = d.add(root, {100, 0, 150, 50}, {}, Tag::Button);
  Element* b2 = d.add(root, {150, 0, 200, 50}, {}, Tag::Button);
  Log& log = *d.log;
  Log* lg = &log;
  u32 capture = add_document_listener(&d.doc, EventType::KeyDown, [lg](Event& e) { lg->add(e, true); }, true);
  u32 bubble = add_document_listener(&d.doc, EventType::KeyDown, [lg](Event& e) { lg->add(e, false); });
  Event e;
  e.type = EventType::KeyDown;
  e.target = target;
  e.key = Key::S;
  EXPECT(dispatch_bubbling(&d.doc, e));
  REQUIRE_EQ(log.n, 4);
  const Element* want[] = {target, parent, root, nullptr};
  for (u32 i = 0; i < 4; i++) {
    EXPECTF(log.r[i].current == want[i] && !log.r[i].capture, "step %u", i);
    EXPECT(log.r[i].target == target);
  }
  // Focus does not bubble: the target only.
  log.clear();
  Event f;
  f.type = EventType::Focus;
  f.target = target;
  EXPECT(dispatch_bubbling(&d.doc, f));
  REQUIRE_EQ(log.n, 1);
  EXPECT(log.r[0].current == target && !log.r[0].capture);
  remove_document_listener(&d.doc, capture);
  remove_document_listener(&d.doc, bubble);

  focus(&d.doc, b1, true);
  Event tab;
  tab.type = EventType::KeyDown;
  tab.target = b1;
  tab.key = Key::Tab;
  tab.prevented = true;
  key_default(&d.doc, tab);
  EXPECT(d.doc.focus == b1);
  tab.prevented = false;
  tab.type = EventType::KeyUp;
  key_default(&d.doc, tab);
  EXPECT(d.doc.focus == b1);
  tab.type = EventType::KeyDown;
  key_default(&d.doc, tab);
  EXPECT(d.doc.focus == b2);
  log.clear();
  Event menu;
  menu.type = EventType::KeyDown;
  menu.target = b2;
  menu.key = Key::F10;
  menu.mods = platform::ModShift;
  key_default(&d.doc, menu);
  REQUIRE_EQ(log.count(EventType::ContextMenu), 1);
  EXPECT(log.at_target(EventType::ContextMenu)->target == b2);
}

// A focused button's Space held back with its release, both delivered later: key_default presses
// the button on the KeyDown, and on the KeyUp ends the press and clicks it. A prevented KeyUp ends
// the press without a click. Nothing stays active either way.
TEST(ui_events_key_default_releases_space) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* btn = d.add(root, {0, 0, 60, 30}, {}, Tag::Button);
  focus(&d.doc, btn, true);
  d.log->clear();
  Event down;
  down.type = EventType::KeyDown;
  down.target = btn;
  down.key = platform::Key::Space;
  Event up = down;
  up.type = EventType::KeyUp;
  key_default(&d.doc, down);
  EXPECT(d.doc.active == btn);
  key_default(&d.doc, up);
  EXPECT_EQ(d.log->count(EventType::Click), 1);
  EXPECT(!d.doc.active && !(btn->state & StateActive));
  key_default(&d.doc, down);
  up.prevented = true;
  key_default(&d.doc, up);
  EXPECT_EQ(d.log->count(EventType::Click), 1);
  EXPECT(!d.doc.active && !(btn->state & StateActive));
}

TEST(ui_events_hover_enter_leave) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* a = d.add(root, {0, 0, 100, 100});
  Element* a1 = d.add(a, {10, 10, 50, 50});
  Element* b = d.add(root, {150, 0, 250, 100});
  a1->style_track.deps = StateHover;  // a1's rules test hover (hover:...), a's do not
  d.move(20, 20);
  EXPECT(d.doc.hover == a1);
  EXPECT((root->state & StateHover) && (a->state & StateHover) && (a1->state & StateHover));
  EXPECT(!(b->state & StateHover));
  EXPECT(a1->dirty & DirtyStyle);
  EXPECT(!(a->dirty & DirtyStyle));  // its hover changed, but no style tests it: no restyle
  // Entering: outermost first.
  REQUIRE_EQ(d.log->count(EventType::PointerEnter), 3);
  EXPECT(d.log->at_target(EventType::PointerEnter, 0)->target == root);
  EXPECT(d.log->at_target(EventType::PointerEnter, 1)->target == a);
  EXPECT(d.log->at_target(EventType::PointerEnter, 2)->target == a1);
  EXPECT(d.log->at_target(EventType::PointerMove)->target == a1);

  // To a sibling subtree: leaving innermost first, the common ancestor keeps its hover.
  d.log->clear();
  d.move(200, 50);
  EXPECT(d.doc.hover == b);
  REQUIRE_EQ(d.log->count(EventType::PointerLeave), 2);
  EXPECT(d.log->at_target(EventType::PointerLeave, 0)->target == a1);
  EXPECT(d.log->at_target(EventType::PointerLeave, 1)->target == a);
  EXPECT(d.log->at_target(EventType::PointerLeave, 0)->related == b);
  REQUIRE_EQ(d.log->count(EventType::PointerEnter), 1);
  EXPECT(d.log->at_target(EventType::PointerEnter)->target == b);
  EXPECT(d.log->at_target(EventType::PointerEnter)->related == a1);
  EXPECT(!(a->state & StateHover) && !(a1->state & StateHover) && (root->state & StateHover));
  // Enter and leave do not bubble.
  for (u32 i = 0; i < d.log->n; i++)
    if (d.log->r[i].type == EventType::PointerEnter && !d.log->r[i].capture) EXPECT(d.log->r[i].current == b);

  // Same element: no hover events.
  d.log->clear();
  d.move(210, 60);
  EXPECT_EQ(d.log->count(EventType::PointerEnter) + d.log->count(EventType::PointerLeave), 0);

  // Leaving the window.
  d.log->clear();
  d.send({.kind = platform::EventKind::MouseLeave});
  EXPECT(d.doc.hover == nullptr);
  EXPECT_EQ(d.log->count(EventType::PointerLeave), 2);
  EXPECT(!(root->state & StateHover));
}

TEST(ui_events_press_capture_and_click) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* a = d.add(root, {0, 0, 100, 100});
  Element* a1 = d.add(a, {10, 10, 50, 50});
  Element* b = d.add(root, {150, 0, 250, 100});
  d.doc.frame = 1;
  gpu::DrawList dl;
  paint(&d.doc, &dl, {});
  d.down(20, 20);
  REQUIRE(d.log->at_target(EventType::PointerDown));
  EXPECT(d.log->at_target(EventType::PointerDown)->target == a1);
  EXPECT(d.doc.active == a1);
  EXPECT((a1->state & StateActive) && (a->state & StateActive) && (root->state & StateActive));
  // Captured: moves and the release go to the pressed element; hover follows the pointer.
  d.log->clear();
  d.move(200, 50);
  EXPECT(d.log->at_target(EventType::PointerMove)->target == a1);
  EXPECT(d.doc.hover == b);
  d.up(200, 50);
  EXPECT(d.log->at_target(EventType::PointerUp)->target == a1);
  // Down and up on different elements: the click goes to their common ancestor.
  REQUIRE_EQ(d.log->count(EventType::Click), 1);
  EXPECT(d.log->at_target(EventType::Click)->target == root);
  EXPECT(d.doc.active == nullptr && !(a1->state & StateActive) && !(root->state & StateActive));

  d.log->clear();
  d.down(20, 20);
  auto walks = iw_test_hit_walks;
  d.up(21, 21);
  EXPECT_EQ(iw_test_hit_walks, walks + 1);
  REQUIRE_EQ(d.log->count(EventType::Click), 1);
  EXPECT(d.log->at_target(EventType::Click)->target == a1);
  EXPECT_EQ(d.log->at_target(EventType::Click)->clicks, 1);
  // Down on a child, up on its parent: the parent clicks.
  d.log->clear();
  d.down(20, 20);
  d.up(80, 80);
  EXPECT(d.log->at_target(EventType::Click)->target == a);
  // Double click: the platform counts the clicks.
  d.log->clear();
  d.click(20, 20);
  d.down(20, 20, platform::MouseButton::Left, 2);
  d.up(20, 20);
  EXPECT_EQ(d.log->count(EventType::Click), 2);
  EXPECT_EQ(d.log->at_target(EventType::Click, 1)->clicks, 2);
  REQUIRE_EQ(d.log->count(EventType::DoubleClick), 1);
  EXPECT(d.log->at_target(EventType::DoubleClick)->target == a1);
  // Secondary button: a context menu, no click.
  d.log->clear();
  d.down(200, 50, platform::MouseButton::Right);
#if IW_OS_WINDOWS
  EXPECT_EQ(d.log->count(EventType::ContextMenu), 0);  // Windows opens context menus on release
#else
  EXPECT_EQ(d.log->count(EventType::ContextMenu), 1);
#endif
  d.up(200, 50, platform::MouseButton::Right);
  REQUIRE_EQ(d.log->count(EventType::ContextMenu), 1);
  EXPECT(d.log->at_target(EventType::ContextMenu)->target == b);
  EXPECT_EQ(d.log->count(EventType::Click), 0);
  EXPECT(d.doc.active == nullptr);  // only the primary button activates
}

// The Menu key and Shift+F10 open the focused element's context menu (unless its KeyDown was
// prevented), at the middle of its box; without a focus, the root's, at the pointer.
TEST(ui_events_keyboard_context_menu) {
  using platform::Key;
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* btn = d.add(root, {100, 40, 160, 80}, {}, Tag::Button);
  u32 menus = 0, block = 0;
  V2 at{};
  platform::MouseButton button = platform::MouseButton::Left;
  Actions act;
  act.on(EventType::ContextMenu, false, [&menus, &at, &button](Event& e) {
    menus++;
    at = e.pos;
    button = e.button;
    e.prevent_default();
  });
  act.on(EventType::KeyDown, false, [&block](Event& e) {
    if (block) e.prevent_default();
  });
  act.attach(btn);
  focus(&d.doc, btn, true);
  EventResult r = d.key(Key::Menu);
  EXPECT_EQ(menus, 1u);
  EXPECT(r.prevented);
  EXPECT(button == platform::MouseButton::None);
  Rect b = element_box(btn, &d.doc).border;
  EXPECT_EQ(at.x, (b.x0 + b.x1) / 2);
  EXPECT_EQ(at.y, (b.y0 + b.y1) / 2);
  d.key(Key::F10, platform::ModShift);
  EXPECT_EQ(menus, 2u);
  d.key(Key::F10);
  d.key(Key::F10, u8(platform::ModShift | platform::ModCtrl));
  d.key(Key::Menu, 0, false);  // the release
  EXPECT_EQ(menus, 2u);
  block = 1;
  d.key(Key::Menu);
  EXPECT_EQ(menus, 2u);
  // A press on nothing focusable blurs: the root gets it, at the pointer.
  d.click(20, 30);
  REQUIRE(d.doc.focus == nullptr);
  d.log->clear();
  d.key(Key::Menu);
  REQUIRE_EQ(d.log->count(EventType::ContextMenu), 1);
  EXPECT(d.log->at_target(EventType::ContextMenu)->target == root);
  EXPECT_EQ(menus, 2u);
}

TEST(ui_events_keyboard_context_menu_intersects_viewport) {
  Doc d(4, {800, 600});
  Element* root = d.add(nullptr, {0, 0, 800, 600});
  Element* button = d.add(root, {-300, 30, 100, 70}, {}, Tag::Button);
  V2 at{};
  Actions handler;
  handler.on(EventType::ContextMenu, false, [&at](Event& e) { at = e.pos; });
  handler.attach(button);
  focus(&d.doc, button, true);
  d.key(platform::Key::F10, platform::ModShift);
  EXPECT_EQ(at.x, 50);
  EXPECT_EQ(at.y, 50);
}

// consume_press during the press stops its click; the likely misuse, calling it from the Click it
// should have stopped, does nothing and is reported (logged once in debug builds).
TEST(ui_events_consume_press_and_its_misuse) {
  Doc d;
  Element* a = d.add(d.add(nullptr, {0, 0, 300, 200}), {0, 0, 100, 100});
  Document* doc = &d.doc;
  u32 clicks = 0;
  Actions act;
  act.on(EventType::PointerUp, false, [doc](Event&) { consume_press(doc); });
  act.on(EventType::Click, false, [&clicks](Event&) { clicks++; });
  act.attach(a);
  u32 stray = detail::g_stray_consume_press;
  d.click(20, 20);
  EXPECT_EQ(clicks, 0u);
  EXPECT_EQ(detail::g_stray_consume_press, stray);  // during the press: no report

  Actions late;
  late.on(EventType::Click, false, [doc, &clicks](Event&) {
    clicks++;
    consume_press(doc);  // too late: this click is under way
  });
  late.attach(a);
  d.click(20, 20);
  EXPECT_EQ(clicks, 1u);
  EXPECT_EQ(detail::g_stray_consume_press, stray + 1);
  consume_press(doc);  // no press at all
  EXPECT_EQ(detail::g_stray_consume_press, stray + 2);
  d.click(20, 20);  // the next press clicks again
  EXPECT_EQ(clicks, 2u);
}

TEST(ui_events_explicit_pointer_capture) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* a = d.add(root, {0, 0, 100, 100});
  Element* b = d.add(root, {150, 0, 250, 100});
  set_pointer_capture(&d.doc, a);
  d.move(200, 50);
  EXPECT(d.log->at_target(EventType::PointerMove)->target == a);
  EXPECT(d.doc.hover == b);
  release_pointer_capture(&d.doc);
  d.log->clear();
  d.move(210, 50);
  EXPECT(d.log->at_target(EventType::PointerMove)->target == b);
}

TEST(ui_events_pointer_down_handler_releases_the_capture) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* a = d.add(root, {0, 0, 100, 100});
  Element* b = d.add(root, {150, 0, 250, 100});
  u32 l = add_document_listener(&d.doc, EventType::PointerDown, [doc = &d.doc](Event&) { release_pointer_capture(doc); });
  d.down(50, 50);
  d.log->clear();
  d.move(200, 50);
  EXPECT(d.log->at_target(EventType::PointerMove)->target == b);
  d.up(200, 50);
  EXPECT(d.log->at_target(EventType::PointerUp)->target == b);
  remove_document_listener(&d.doc, l);
  // Without the release, the pressed element keeps both.
  d.down(50, 50);
  d.log->clear();
  d.move(200, 50);
  EXPECT(d.log->at_target(EventType::PointerMove)->target == a);
  d.up(200, 50);
  EXPECT(d.log->at_target(EventType::PointerUp)->target == a);
}
TEST(ui_events_disabled_blocks_pointer_events) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* below = d.add(root, {0, 0, 100, 100}, {}, Tag::Button);
  Element* btn = d.add(root, {0, 0, 100, 100}, {}, Tag::Button);
  btn->state |= StateDisabled;
  Element* icon = d.add(btn, {10, 10, 30, 30}, {}, Tag::Icon);
  Element* input = d.add(root, {150, 0, 250, 50}, {}, Tag::Input);
  d.click(160, 10);
  EXPECT(d.doc.focus == input);
  d.log->clear();
  d.move(20, 20);
  d.click(20, 20);
  EXPECT(d.doc.hover == icon);  // hover state still applies (CSS :hover on disabled controls)
  EXPECT(icon->state & StateHover);
  for (u32 i = 0; i < d.log->n; i++) {
    EventType t = d.log->r[i].type;
    bool pointer = t == EventType::PointerDown || t == EventType::PointerUp || t == EventType::Click ||
                   t == EventType::PointerMove || t == EventType::PointerEnter;
    EXPECTF(!pointer || (d.log->r[i].target != icon && d.log->r[i].target != btn && d.log->r[i].target != below),
            "event %u type %d reached a disabled or covered element", i, (int)t);
  }
  EXPECT_EQ(d.log->count(EventType::Click), 0);
  EXPECT(!(btn->state & StateActive));
  EXPECT(d.doc.focus == nullptr);  // the press still moved the focus away
}

// The inert attribute (StateInert): unlike disabled, the subtree lets pointer events through to
// what paints below it; it takes no focus (a focused element inside loses it) and no tab stops.
TEST(ui_events_inert_subtrees_let_events_through) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* below = d.add(root, {0, 0, 100, 100}, {}, Tag::Button);
  Element* layer = d.add(root, {0, 0, 100, 100});  // paints above `below`
  Element* inner = d.add(layer, {0, 0, 100, 100}, {}, Tag::Button);
  Element* after = d.add(root, {150, 0, 250, 50}, {}, Tag::Button);
  focus(&d.doc, inner, true);
  layer->state |= StateInert;
  EventResult r = events_update(&d.doc);
  EXPECT(r.handled);
  EXPECT(d.doc.focus == nullptr);
  d.log->clear();
  d.click(20, 20);
  EXPECT(d.doc.focus == below);
  REQUIRE(d.log->at_target(EventType::Click));
  EXPECT(d.log->at_target(EventType::Click)->target == below);
  EXPECT_EQ(d.log->count(EventType::Click), 1);
  focus(&d.doc, inner, true);  // refused
  EXPECT(d.doc.focus == below);
  EXPECT(focus_next(&d.doc, false) == after);
  EXPECT(focus_next(&d.doc, false) == below);
}

TEST(ui_events_focus_on_press) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* group = d.add(root, {0, 0, 140, 100});
  Element* btn = d.add(group, {0, 0, 60, 30}, {}, Tag::Button);
  Element* label = d.add(btn, {5, 5, 50, 25}, {}, Tag::Text);
  Element* input = d.add(group, {70, 0, 130, 30}, {}, Tag::Input);
  d.click(10, 10);  // on the button's text: its nearest focusable ancestor takes focus
  EXPECT(d.doc.focus == btn);
  EXPECT((btn->state & StateFocus) && !(btn->state & StateFocusVisible));
  EXPECT((btn->state & StateFocusWithin) && (group->state & StateFocusWithin) && (root->state & StateFocusWithin));
  EXPECT(!(label->state & StateFocusWithin));
  REQUIRE(d.log->at_target(EventType::Focus) && d.log->at_target(EventType::FocusIn));
  EXPECT(d.log->at_target(EventType::Focus)->target == btn);

  d.log->clear();
  d.click(80, 10);
  EXPECT(d.doc.focus == input);
  EXPECT((input->state & StateFocusVisible));  // text inputs always show their focus
  EXPECT(!(btn->state & StateFocus) && !(btn->state & StateFocusWithin));
  EXPECT(group->state & StateFocusWithin);
  // Order: blur, focusout on the old element, then focus, focusin on the new one.
  u32 order[4] = {};
  u32 k = 0;
  for (u32 i = 0; i < d.log->n && k < 4; i++) {
    const Rec& r = d.log->r[i];
    if (r.capture || r.current != r.target) continue;
    if (r.type == EventType::Blur || r.type == EventType::FocusOut || r.type == EventType::Focus ||
        r.type == EventType::FocusIn)
      order[k++] = (u32)r.type;
  }
  EXPECT_EQ(order[0], (u32)EventType::Blur);
  EXPECT_EQ(order[1], (u32)EventType::FocusOut);
  EXPECT_EQ(order[2], (u32)EventType::Focus);
  EXPECT_EQ(order[3], (u32)EventType::FocusIn);
  EXPECT(d.log->at_target(EventType::Blur)->related == input);
  EXPECT(d.log->at_target(EventType::Focus)->related == btn);
  // FocusOut bubbles (the group hears it), Blur does not.
  bool group_heard_out = false, group_heard_blur = false;
  for (u32 i = 0; i < d.log->n; i++) {
    const Rec& r = d.log->r[i];
    if (r.current != group || r.capture) continue;
    group_heard_out |= r.type == EventType::FocusOut;
    group_heard_blur |= r.type == EventType::Blur;
  }
  EXPECT(group_heard_out && !group_heard_blur);

  // A press on nothing focusable blurs.
  d.click(200, 150);
  EXPECT(d.doc.focus == nullptr);
  EXPECT(!(root->state & StateFocusWithin) && !(input->state & StateFocus));

  // prevent_default on the press keeps the focus where it is.
  focus(&d.doc, input, false);
  Actions keep;
  keep.on(EventType::PointerDown, false, [](Event& e) { e.prevent_default(); });
  keep.attach(btn);
  d.click(10, 10);
  EXPECT(d.doc.focus == input);
  // Programmatic focus with visible = true (after keyboard use), and blur.
  focus(&d.doc, btn, true);
  EXPECT((btn->state & StateFocusVisible) && d.doc.focus_visible);
  blur(&d.doc, input);  // not focused: nothing happens
  EXPECT(d.doc.focus == btn);
  blur(&d.doc);
  EXPECT(d.doc.focus == nullptr && !(btn->state & StateFocus));
  focus(&d.doc, group, false);  // not focusable
  EXPECT(d.doc.focus == nullptr);
}

TEST(ui_events_tab_order) {
  Doc d(32);
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* b1 = d.add(root, {0, 0, 10, 10}, {}, Tag::Button);
  Element* div = d.add(root, {0, 0, 10, 10});
  div->tab_index = 0;
  Element* off = d.add(root, {0, 0, 10, 10}, {}, Tag::Button);
  off->state |= StateDisabled;
  Element* b3 = d.add(root, {0, 0, 10, 10}, {}, Tag::Button);
  b3->tab_index = 2;
  Style hidden = {};
  hidden.visibility = Visibility::Hidden;
  d.add(root, {0, 0, 10, 10}, hidden, Tag::Button);
  Style none = {};
  none.layout.display = Display::None;
  Element* gone = d.add(root, {0, 0, 10, 10}, none);
  d.add(gone, {0, 0, 10, 10}, {}, Tag::Button);
  Element* b6 = d.add(root, {0, 0, 10, 10}, {}, Tag::Button);
  b6->tab_index = 1;
  Element* input = d.add(root, {0, 0, 10, 10}, {}, Tag::Input);
  Element* script_only = d.add(root, {0, 0, 10, 10});
  script_only->focusable = true;  // focusable from code and presses, not from Tab
  Element* roving = d.add(root, {0, 0, 10, 10}, {}, Tag::Button);
  roving->tab_index = -2;  // HTML tabindex="-1" on a button
  Element* link = d.add(root, {0, 0, 10, 10}, {}, Tag::A);
  const Attr href[] = {{"href", "#"}};
  link->set_attrs(Slice<const Attr>(href, 1));

  const Element* want[] = {b6, b3, b1, div, input, link};
  for (u32 lap = 0; lap < 2; lap++)
    for (const Element* w : want) {
      d.press(platform::Key::Tab);
      EXPECT(d.doc.focus == w);
    }
  EXPECT((link->state & StateFocusVisible) && d.doc.focus_visible);  // keyboard focus shows
  EXPECT(last_input_keyboard(&d.doc));
  d.click(250, 150);
  EXPECT(!last_input_keyboard(&d.doc));
  focus(&d.doc, link, true);
  d.press(platform::Key::Tab, platform::ModShift);
  EXPECT(d.doc.focus == input);
  d.press(platform::Key::Tab, platform::ModShift);
  EXPECT(d.doc.focus == div);
  // Backward through the positive indices and around the end.
  const Element* back[] = {b1, b3, b6, link, input};
  for (const Element* w : back) {
    d.press(platform::Key::Tab, platform::ModShift);
    EXPECT(d.doc.focus == w);
  }
  EXPECT(is_focusable(script_only) && !is_tabbable(script_only));
  EXPECT(is_focusable(roving) && !is_tabbable(roving));
  EXPECT(!is_focusable(off));
  // The focused element sees the key first and can keep it.
  Actions trap;
  trap.on(EventType::KeyDown, false, [](Event& e) {
    if (e.key == platform::Key::Tab) e.prevent_default();
  });
  trap.attach(div);
  focus(&d.doc, div, true);
  d.press(platform::Key::Tab);
  EXPECT(d.doc.focus == div);
}

TEST(ui_events_keys_text_and_activation) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* btn = d.add(root, {0, 0, 60, 30}, {}, Tag::Button);
  d.press(platform::Key::A);
  REQUIRE(d.log->at_target(EventType::KeyDown));
  EXPECT(d.log->at_target(EventType::KeyDown)->target == root);  // nothing focused: the root
  EXPECT(d.log->at_target(EventType::KeyUp)->key == platform::Key::A);
  focus(&d.doc, btn, true);
  d.log->clear();
  d.send({.kind = platform::EventKind::Text, .codepoint = 0xE9});
  const Rec* t = d.log->at_target(EventType::Text);
  REQUIRE(t);
  EXPECT(t->target == btn);
  EXPECT_EQ(Str(t->text, strlen(t->text)), "\xC3\xA9");
  // Enter clicks a focused button; Space activates it while held and clicks on release.
  d.log->clear();
  d.press(platform::Key::Enter);
  EXPECT_EQ(d.log->count(EventType::Click), 1);
  d.log->clear();
  d.key(platform::Key::Space);
  EXPECT(btn->state & StateActive);
  EXPECT_EQ(d.log->count(EventType::Click), 0);
  d.key(platform::Key::Space, 0, false);
  EXPECT(!(btn->state & StateActive));
  EXPECT_EQ(d.log->count(EventType::Click), 1);
}

TEST(ui_events_window_focus) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* btn = d.add(root, {0, 0, 60, 30}, {}, Tag::Button);
  focus(&d.doc, btn, true);
  d.log->clear();
  d.send({.kind = platform::EventKind::FocusOut});
  EXPECT(d.doc.focus == btn);  // remembered
  EXPECT(!(btn->state & StateFocus) && !(root->state & StateFocusWithin));
  EXPECT_EQ(d.log->count(EventType::Blur), 1);
  d.send({.kind = platform::EventKind::FocusIn});
  EXPECT((btn->state & StateFocus) && (btn->state & StateFocusVisible) && (root->state & StateFocusWithin));
  EXPECT_EQ(d.log->count(EventType::Focus), 1);
}

Style scroller(f32 sh, Overflow y = Overflow::Auto) {
  Style s = {};
  s.layout.overflow_x = Overflow::Hidden;
  s.layout.overflow_y = y;
  (void)sh;
  return s;
}

TEST(ui_events_wheel_scrolls_nearest_container) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* outer = d.add(root, {0, 0, 200, 100}, scroller(0));
  outer->set_scroll_size({200, 400});
  Element* inner = d.add(outer, {0, 0, 200, 50}, scroller(0));
  inner->set_scroll_size({200, 120});
  Element* leaf = d.add(inner, {0, 0, 200, 120});
  V2 notch = wheel_delta({.kind = platform::EventKind::Wheel, .wheel = {0, -1}});
  EXPECT(notch.y > 0 && notch.x == 0);  // wheel toward the user scrolls down
  d.wheel(20, 20, {0, -0.5f});
  EXPECT_NEAR(inner->scroll().y, min(70.0f, notch.y * 0.5f), 1e-3);
  EXPECT_NEAR(outer->scroll().y, 0, 0);
  REQUIRE(d.log->at_target(EventType::Wheel));
  EXPECT(d.log->at_target(EventType::Wheel)->target == leaf);
  REQUIRE_EQ(d.log->count(EventType::Scroll), 1);
  EXPECT(d.log->at_target(EventType::Scroll)->target == inner);
  for (u32 i = 0; i < d.log->n; i++)  // scroll events do not bubble
    if (d.log->r[i].type == EventType::Scroll && !d.log->r[i].capture) EXPECT(d.log->r[i].current == inner);
  EXPECT(inner->dirty & DirtyPaint);
  // Clamped at the end, then the outer container takes over.
  for (u32 i = 0; i < 5; i++) d.wheel(20, 20, {0, -1});
  EXPECT_NEAR(inner->scroll().y, 70, 1e-3);
  EXPECT(outer->scroll().y > 0);
  EXPECT(outer->scroll().y <= 300);
  for (u32 i = 0; i < 10; i++) d.wheel(20, 20, {0, -1});
  EXPECT_NEAR(outer->scroll().y, 300, 1e-3);
  // Up again: the inner one first (the pointer is over it again after the outer scrolled back).
  outer->set_scroll({});
  d.wheel(20, 20, {0, 1});
  EXPECT(inner->scroll().y < 70);
  // A handler can keep the wheel for itself.
  Actions keep;
  keep.on(EventType::Wheel, false, [](Event& e) { e.prevent_default(); });
  keep.attach(leaf);
  f32 before = inner->scroll().y;
  d.wheel(20, 20, {0, -1});
  EXPECT_NEAR(inner->scroll().y, before, 0);
}

TEST(ui_events_wheel_axes_and_hidden_overflow) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Style both = {};
  both.layout.overflow_x = both.layout.overflow_y = Overflow::Auto;
  Element* outer = d.add(root, {0, 0, 200, 100}, both);
  outer->set_scroll_size({600, 400});
  Element* hidden = d.add(outer, {0, 0, 200, 50}, scroller(0, Overflow::Hidden));
  hidden->set_scroll_size({200, 500});
  d.add(hidden, {0, 0, 200, 500});
  d.wheel(20, 20, {0, -1});
  EXPECT_NEAR(hidden->scroll().y, 0, 0);  // overflow: hidden is not user scrollable
  EXPECT(outer->scroll().y > 0);
  d.wheel(20, 20, {1, 0});  // tilt right
  EXPECT(outer->scroll().x > 0);
#if !IW_OS_MACOS
  outer->set_scroll({});
  d.wheel(20, 20, {0, -1}, platform::ModShift);  // Shift turns the wheel horizontal
  EXPECT(outer->scroll().x > 0 && outer->scroll().y == 0);
  V2 fine = wheel_delta({.kind = platform::EventKind::Wheel, .precise = true, .wheel = {0, -0.25f}});
  EXPECT_NEAR(fine.y, 25, 1e-4);  // 100 px per notch, fractions from touchpads
#else
  V2 fine = wheel_delta({.kind = platform::EventKind::Wheel, .precise = true, .wheel = {0, -0.25f}});
  EXPECT_NEAR(fine.y, 2.5, 1e-4);  // points
#endif
}

TEST(ui_events_scrollbar_drag) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* s = d.add(root, {0, 0, 100, 50}, scroller(0));
  s->set_scroll_size({100, 200});  // max 150; track 0..50, thumb 18 px, travel 30 px
  d.add(s, {0, 0, 100, 200});
  d.move(95, 5);
  EventResult r = d.down(95, 5);  // on the thumb (it starts at y 1)
  EXPECT(r.cursor == platform::Cursor::Arrow);
  EXPECT_EQ(d.log->count(EventType::PointerDown), 0);  // the scrollbar is not an element
  d.move(95, 20);
  EXPECT_NEAR(s->scroll().y, 75, 1e-3);  // thumb start 16: halfway
  d.move(95, 200);
  EXPECT_NEAR(s->scroll().y, 150, 1e-3);
  d.up(95, 200);
  d.move(95, 25);
  EXPECT_NEAR(s->scroll().y, 150, 1e-3);  // released
  // Each track press pages once. Moving before release does not drag the thumb.
  s->set_scroll({});
  d.down(95, 40);
  EXPECT_NEAR(s->scroll().y, 50, 0);
  d.move(95, 190);
  EXPECT_NEAR(s->scroll().y, 50, 0);
  d.up(95, 40);
  EXPECT_EQ(d.log->count(EventType::PointerUp), 0);
  d.click(95, 2);
  EXPECT_NEAR(s->scroll().y, 0, 0);
  EXPECT(s->paint_cache == nullptr || s->paint_cache->scrollbar_drag == 0);
}

// Scrollbar input on a snapped container (no runtime: it settles at once). A thumb drag follows
// the pointer, its release settles on the nearest stop; a track press pages to the next stop its
// way; a marker jump lands on the stop nearest its target.
TEST(ui_scroll_snap_scrollbar_drag_track_and_marker) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* s = d.add(root, {0, 0, 100, 50}, scroller(0));
  s->set_scroll_size({100, 200});  // max 150; track 0..50, thumb 18 px, travel 30 px
  d.add(s, {0, 0, 100, 200});
  const f32 stops[] = {0, 40, 80, 120, 150};
  scroll_snap(&d.doc, s, {.y = {stops, IW_COUNT(stops)}});
  d.move(95, 5);
  d.down(95, 5);
  d.move(95, 20);
  EXPECT_NEAR(s->scroll().y, 75, 1e-3);  // free while dragging
  d.up(95, 20);
  EXPECT_EQ(s->scroll().y, 80.f);
  // A track press below the thumb pages 50 px from 80: the next stop that way nearest 130 is 120.
  s->set_scroll({});
  d.down(95, 40);
  EXPECT_EQ(s->scroll().y, 40.f);
  d.up(95, 40);
  d.down(95, 45);
  EXPECT_EQ(s->scroll().y, 80.f);
  d.up(95, 45);
  d.click(95, 2);
  EXPECT_EQ(s->scroll().y, 40.f);
  // A cancelled drag settles too.
  d.down(95, 15);
  d.move(95, 30);
  REQUIRE(fabsf(s->scroll().y - 115) <= 1e-3);
  d.send({.kind = platform::EventKind::FocusOut});  // the window lost the press
  EXPECT_EQ(s->scroll().y, 120.f);
  // The Jump marker at 135 would put 110 at the port's top: 120 is the stop nearest.
  ScrollbarMarker m[] = {{.offset = 130, .length = 10, .color = rgb(0xE5484D)}};  // band y 32.5..35
  scrollbar_markers(&d.doc, s, 1, {m, 1}, ScrollbarMarkerPress::Jump);
  s->set_scroll({});
  d.move(95, 34);
  d.down(95, 34);
  EXPECT_EQ(s->scroll().y, 120.f);
  d.up(95, 34);
}

TEST(ui_scroll_snap_stop_fling_secondary_slot_destroys_inner) {
  Doc d(16, {400, 400});
  Element* root = d.add(nullptr, {0, 0, 400, 400});
  d.add(root, {0, 0, 50, 50});  // primary touch anchor
  Element* outer = d.add(root, {50, 0, 350, 300}, scroller(0));
  outer->set_scroll_size({300, 900});
  Style inner_style = scroller(0);
  inner_style.layout.overflow_x = Overflow::Auto;
  Element* inner = heap_new<Element>();
  inner->style = &inner_style;
  inner->rect = {50, 0, 250, 200};
  inner->tag = Tag::Div;
  inner->set_scroll_size({800, 500});
  inner->set_scroll({0, 300});
  append_child(outer, inner);
  const f32 outer_stops[] = {0, 200, 400};
  const f32 inner_stops[] = {0, 200, 400, 600};
  scroll_snap(&d.doc, outer, {.y = {outer_stops, IW_COUNT(outer_stops)}});
  scroll_snap(&d.doc, inner, {.x = {inner_stops, IW_COUNT(inner_stops)}});

  auto touch = [](platform::EventKind kind, u32 id, V2 pos, u64 time) {
    platform::Event e{.kind = kind, .pos = pos, .time = time};
    if (kind == platform::EventKind::MouseDown || kind == platform::EventKind::MouseUp) e.button = platform::MouseButton::Left;
    if (kind == platform::EventKind::MouseDown) e.clicks = 1;
    e.pointer = {.id = id, .type = platform::PointerType::Touch, .pressure = 0.5f};
    return e;
  };

  u64 t0 = 100'000'000;
  d.send(touch(platform::EventKind::MouseDown, 1, {25, 25}, t0));
  EventState& es = *d.doc.event_state;
  es.motion = {inner, nullptr, {0, 300}, {}, t0, {500, 2000}, {1, 0}, {0, 1}, 3, 2, 1, {200, 0}};
  scroll_detail::tick_motion(&d.doc, t0 + 48'000'000, false);
  REQUIRE(outer->scroll().y > 20 && outer->scroll().y < 180);

  bool destroyed = false;
  add_document_listener(
      &d.doc, EventType::Scroll,
      [&](Event& e) {
        if (e.target != outer || !inner) return;
        Element* doomed = inner;
        inner = nullptr;
        destroyed = true;
        events_release(&d.doc, doomed);
        events_destroyed(&d.doc, doomed);
        remove_child(doomed);
        heap_delete(doomed);
      },
      true);

  // Secondary touch catches the diagonal fling: outer's synchronous settle destroys inner.
  d.send(touch(platform::EventKind::MouseDown, 2, {100, 100}, t0 + 64'000'000));
  REQUIRE(destroyed);
  events_detail::TouchSlot* slot = nullptr;
  for (events_detail::TouchSlot& c : es.contacts)
    if (c.info.id == 2) slot = &c;
  REQUIRE(slot != nullptr);
  EXPECT(slot->stopped_snap == nullptr);
  d.send(touch(platform::EventKind::MouseUp, 2, {100, 100}, t0 + 80'000'000));
  d.send(touch(platform::EventKind::MouseUp, 1, {25, 25}, t0 + 96'000'000));
  if (inner) {
    remove_child(inner);
    heap_delete(inner);
  }
}

TEST(ui_scroll_snap_stop_fling_secondary_slot_closes_doc) {
  auto touch = [](platform::EventKind kind, u32 id, V2 pos, u64 time) {
    platform::Event e{.kind = kind, .pos = pos, .time = time};
    if (kind == platform::EventKind::MouseDown || kind == platform::EventKind::MouseUp) e.button = platform::MouseButton::Left;
    if (kind == platform::EventKind::MouseDown) e.clicks = 1;
    e.pointer = {.id = id, .type = platform::PointerType::Touch, .pressure = 0.5f};
    return e;
  };
  const f32 outer_stops[] = {0, 200, 400};
  const f32 inner_stops[] = {0, 200, 400, 600};
  // Case 1: secondary touch (slot_down) closes doc from outer's Scroll listener.
  {
    Doc d(16, {400, 400});
    Element* root = d.add(nullptr, {0, 0, 400, 400});
    d.add(root, {0, 0, 50, 50});
    Element* outer = d.add(root, {50, 0, 350, 300}, scroller(0));
    outer->set_scroll_size({300, 900});
    Style inner_style = scroller(0);
    inner_style.layout.overflow_x = Overflow::Auto;
    Element* inner = d.add(outer, {50, 0, 250, 200}, inner_style);
    inner->set_scroll_size({800, 500});
    inner->set_scroll({0, 300});
    scroll_snap(&d.doc, outer, {.y = {outer_stops, IW_COUNT(outer_stops)}});
    scroll_snap(&d.doc, inner, {.x = {inner_stops, IW_COUNT(inner_stops)}});
    u64 t0 = 100'000'000;
    d.send(touch(platform::EventKind::MouseDown, 1, {25, 25}, t0));
    d.doc.event_state->motion = {inner, nullptr, {0, 300}, {}, t0, {500, 2000}, {1, 0}, {0, 1}, 3, 2, 1, {200, 0}};
    scroll_detail::tick_motion(&d.doc, t0 + 48'000'000, false);
    REQUIRE(outer->scroll().y > 20 && outer->scroll().y < 180);
    bool closed = false;
    add_document_listener(
        &d.doc, EventType::Scroll,
        [&](Event& e) {
          if (e.target != outer || closed) return;
          closed = true;
          events_shutdown(&d.doc);
        },
        true);
    d.send(touch(platform::EventKind::MouseDown, 2, {100, 100}, t0 + 64'000'000));
    EXPECT(closed);
    EXPECT(d.doc.event_state == nullptr);
  }
  // Case 2: primary touch (pointer_down) closes doc from outer's Scroll listener.
  {
    Doc d(16, {400, 400});
    Element* root = d.add(nullptr, {0, 0, 400, 400});
    Element* outer = d.add(root, {50, 0, 350, 300}, scroller(0));
    outer->set_scroll_size({300, 900});
    Style inner_style = scroller(0);
    inner_style.layout.overflow_x = Overflow::Auto;
    Element* inner = d.add(outer, {50, 0, 250, 200}, inner_style);
    inner->set_scroll_size({800, 500});
    inner->set_scroll({0, 300});
    scroll_snap(&d.doc, outer, {.y = {outer_stops, IW_COUNT(outer_stops)}});
    scroll_snap(&d.doc, inner, {.x = {inner_stops, IW_COUNT(inner_stops)}});
    u64 t0 = 100'000'000;
    d.doc.event_state->motion = {inner, nullptr, {0, 300}, {}, t0, {500, 2000}, {1, 0}, {0, 1}, 3, 2, 1, {200, 0}};
    scroll_detail::tick_motion(&d.doc, t0 + 48'000'000, false);
    REQUIRE(outer->scroll().y > 20 && outer->scroll().y < 180);
    bool closed = false;
    add_document_listener(
        &d.doc, EventType::Scroll,
        [&](Event& e) {
          if (e.target != outer || closed) return;
          closed = true;
          events_shutdown(&d.doc);
        },
        true);
    d.send(touch(platform::EventKind::MouseDown, 1, {100, 100}, t0 + 64'000'000));
    EXPECT(closed);
    EXPECT(d.doc.event_state == nullptr);
  }
}

TEST(ui_scrollbar_reserved_track_hit) {
  ScrollbarStyle bars;
  bars.gutter = ScrollbarGutter::Stable;
  Doc d;
  Style style = scroller(0);
  style.scrollbar = &bars;
  Element* root = d.add(nullptr, {0, 0, 200, 200});
  Element* sc = d.add(root, {0, 0, 100, 100}, style);
  sc->gutters = GutterRight;
  sc->set_scroll_size({90, 200});
  Element* child = d.add(sc, {0, 0, 90, 200});
  HitResult client = hit_test(&d.doc, {85, 20});
  EXPECT(client.el == child && !client.scrollbar);
  EXPECT(hit_test(&d.doc, {95, 20}).scrollbar == sc);
  d.down(95, 20);
  d.move(95, 150);
  EXPECT_EQ(sc->scroll().y, 100.f);
  d.up(95, 150);
}

TEST(ui_scrollbar_interaction_horizontal_page_and_short_track) {
  ScrollbarStyle bars{};
  bars.show = ScrollbarShow::Auto;
  Doc d;
  Style style{};
  style.layout.overflow_x = Overflow::Auto;
  style.scrollbar = &bars;
  Element* el = d.add(nullptr, {0, 0, 100, 50}, style);
  el->set_scroll_size({500, 50});
  d.click(90, 45);
  EXPECT_EQ(el->scroll().x, 100.f);
  d.click(3, 45);
  EXPECT_EQ(el->scroll().x, 0.f);
  el->set_scroll({75, 0});
  bars.min_thumb = 150;  // no travel: pressing or moving must not change the offset
  d.down(25, 45);
  d.move(35, 45);
  EXPECT_EQ(el->scroll().x, 75.f);
  d.up(35, 45);
}

// A press on a Jump marker's band (#13) scrolls the band's range to the middle of the scrollport
// once: no thumb drag, no element events, and the next press is ordinary again.
TEST(ui_scrollbar_marker_press_jumps_once) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* s = d.add(root, {0, 0, 100, 50}, scroller(0));
  s->set_scroll_size({100, 200});  // track y 0..50 for 200 px of content, thumb 18 px from y 1
  d.add(s, {0, 0, 100, 200});
  ScrollbarMarker m[] = {{.offset = 150, .length = 10, .color = rgb(0xE5484D)}};  // band y 37..40
  scrollbar_markers(&d.doc, s, 1, {m, 1}, ScrollbarMarkerPress::Jump);
  d.move(95, 38);
  d.log->clear();
  d.down(95, 38);
  EXPECT_NEAR(s->scroll().y, 130, 1e-3);  // 155, the band's middle, at the port's middle
  EXPECT(!s->paint_cache || s->paint_cache->scrollbar_drag == 0);
  d.move(95, 10);
  EXPECT_NEAR(s->scroll().y, 130, 1e-3);  // not dragging
  d.up(95, 10);
  EXPECT_EQ(d.log->count(EventType::PointerDown), 0u);
  EXPECT_EQ(d.log->count(EventType::PointerUp), 0u);
  EXPECT_EQ(d.log->count(EventType::Click), 0u);
  // Now the thumb (y 27..45) covers the band: the press drags it.
  d.down(95, 38);
  d.move(95, 48);
  EXPECT_NEAR(s->scroll().y, 150, 1e-3);
  d.up(95, 48);
  // Another button held across the jump: its release ends the press as usual.
  s->set_scroll({});
  d.down(95, 38);
  d.down(95, 38, platform::MouseButton::Right);
  d.up(95, 38);
  d.up(95, 38, platform::MouseButton::Right);
  EXPECT_NEAR(s->scroll().y, 130, 1e-3);
  d.log->clear();
  d.click(20, 20);
  EXPECT_EQ(d.log->count(EventType::Click), 1u);
  // The Track policy (the default): an ordinary track press, which pages without grabbing the thumb.
  scrollbar_markers(&d.doc, s, 1, {m, 1});
  s->set_scroll({});
  d.move(95, 38);
  d.down(95, 38);
  EXPECT_NEAR(s->scroll().y, 50, 1e-3);  // one scrollport toward the press
  d.move(95, 20);
  EXPECT_NEAR(s->scroll().y, 50, 1e-3);  // not dragging
  d.up(95, 20);
}

// Overlapping bands: the later marker takes the press; a transparent one takes none.
TEST(ui_scrollbar_marker_press_overlap) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* s = d.add(root, {0, 0, 100, 50}, scroller(0));
  s->set_scroll_size({100, 200});
  d.add(s, {0, 0, 100, 200});
  const ScrollbarMarker wide = {.offset = 100, .length = 60, .color = rgb(0xE5484D)};  // band y 25..40
  const ScrollbarMarker thin = {.offset = 140, .length = 10, .color = rgb(0x3E63DD)};  // band y 35..38
  auto press = [&](ScrollbarMarker a, ScrollbarMarker b, f32 y) {
    ScrollbarMarker m[] = {a, b};
    scrollbar_markers(&d.doc, s, 1, {m, 2}, ScrollbarMarkerPress::Jump);
    s->set_scroll({});
    d.move(95, y);
    d.down(95, y);
    d.up(95, y);
    return s->scroll().y;
  };
  EXPECT_NEAR(press(wide, thin, 36), 120, 1e-3);
  EXPECT_NEAR(press(wide, thin, 30), 105, 1e-3);
  EXPECT_NEAR(press(thin, wide, 36), 105, 1e-3);
  ScrollbarMarker clear = thin;
  clear.color = {};
  EXPECT_NEAR(press(wide, clear, 36), 105, 1e-3);
}

// Markers are per axis: a horizontal rail's marker jumps along x; vertical markers on a scroller
// without a vertical rail, and horizontal ones on a vertical rail, do nothing.
TEST(ui_scrollbar_marker_press_per_axis) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Style xs = {};
  xs.layout.overflow_x = Overflow::Auto;
  xs.layout.overflow_y = Overflow::Hidden;
  Element* h = d.add(root, {0, 0, 100, 50}, xs);
  h->set_scroll_size({400, 50});  // track x 0..100, y 40..50
  d.add(h, {0, 0, 400, 50});
  Element* v = d.add(root, {150, 0, 250, 50}, scroller(0));
  v->set_scroll_size({100, 200});
  d.add(v, {0, 0, 100, 200});
  ScrollbarMarker m[] = {{.offset = 300, .length = 20, .color = rgb(0xE5484D)}};  // band x 75..80
  scrollbar_markers(&d.doc, h, 0, {m, 1}, ScrollbarMarkerPress::Jump);
  scrollbar_markers(&d.doc, h, 1, {m, 1}, ScrollbarMarkerPress::Jump);
  d.move(77, 45);
  d.down(77, 45);
  d.up(77, 45);
  EXPECT((h->scroll() == V2{260, 0}));
  ScrollbarMarker all[] = {{.offset = 0, .length = 200, .color = rgb(0xE5484D)}};
  scrollbar_markers(&d.doc, v, 0, {all, 1}, ScrollbarMarkerPress::Jump);
  d.move(245, 30);
  d.down(245, 30);
  EXPECT_NEAR(v->scroll().y, 50, 1e-3);  // an ordinary track press: one page
  d.up(245, 30);
  EXPECT((v->scroll() == V2{0, 50}));
}

TEST(ui_events_cursor) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Style pointer = {};
  pointer.cursor = CursorKind::Pointer;
  Element* btn = d.add(root, {0, 0, 100, 50}, {}, Tag::Button);
  d.add(btn, {10, 10, 60, 30}, {}, Tag::Text);
  d.add(root, {0, 60, 100, 80}, {}, Tag::Text);
  d.add(root, {0, 90, 100, 110}, pointer);
  Style resize = {};
  resize.cursor = CursorKind::ColResize;
  d.add(root, {150, 0, 200, 50}, resize);
  EXPECT(d.move(20, 20).cursor == platform::Cursor::Arrow);  // text inside a button
  EXPECT(d.move(20, 70).cursor == platform::Cursor::Arrow);
  EXPECT(d.move(20, 100).cursor == platform::Cursor::Hand);
  EXPECT(d.move(160, 20).cursor == platform::Cursor::ResizeH);
  // While pressed, the pressed element's cursor stays.
  d.down(160, 20);
  EXPECT(d.move(20, 100).cursor == platform::Cursor::ResizeH);
  d.up(20, 100);
  EXPECT(platform_cursor(CursorKind::None) == platform::Cursor::Hidden);
  EXPECT(platform_cursor(CursorKind::NotAllowed) == platform::Cursor::NotAllowed);
}

TEST(ui_events_cursor_static_selection) {
  using platform::Cursor;
  testing::Screen s;
  s.mount([]() {
    return div("flex flex-col", div("", "plain"),
                  div("flex flex-col select-text", div("select-auto", "inherited"),
                         div("select-none", txt("select-all", "excluded")),
                         div("cursor-pointer", "link")),
                  div("select-all", "whole"), txt("cursor-text select-none", "explicit"),
                  div("flex flex-col", div("", "draft"),
                         el(Tag::Span, "", "locked")->attr("contenteditable", "false"),
                         div("cursor-pointer", "action"))->attr("contenteditable", "true"));
  });
  auto check = [&](Str label, Cursor expected) {
    Element* el = s.get_by_text(label);
    REQUIRE(el);
    if (el->tag != Tag::Text) el = el->first;
    REQUIRE(el && el->tag == Tag::Text && el->text == label);
    Rect box = s.box(el);
    V2 pos = {box.x0 + 1, (box.y0 + box.y1) * 0.5f};
    REQUIRE(hit_test(&s.doc, pos).el == el);
    s.pointer_move(pos);
    EXPECTF(s.rt.cursor == expected, "%.*s: got cursor %d", (int)label.len(), label.ptr, (int)s.rt.cursor);
  };
  check("plain", Cursor::Arrow);
  check("inherited", Cursor::IBeam);
  check("excluded", Cursor::Arrow);
  check("link", Cursor::Hand);
  check("whole", Cursor::IBeam);
  check("explicit", Cursor::IBeam);
  check("draft", Cursor::IBeam);
  check("locked", Cursor::Arrow);
  check("action", Cursor::Hand);
}

TEST(ui_scrollbar_fix_focus_and_clip) {
  Doc d;
  ScrollbarStyle bars;
  bars.gutter = ScrollbarGutter::Stable;
  Style s = scroller(0);
  s.scrollbar = &bars;
  Element* root = d.add(nullptr, {0,0,200,200});
  Element* sc = d.add(root, {0,0,100,100}, s);
  sc->gutters = GutterBottom | GutterRight;
  sc->set_scroll_size({200,200});
  Element* target = d.add(sc, {0,95,5,100});
  EXPECT_EQ(element_box(target).clip.y1, 90.f);
  EXPECT(scroll_into_view(target));
  EXPECT_EQ(sc->scroll().y, 10.f);
}

TEST(ui_events_scroll_into_view) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* outer = d.add(root, {0, 0, 200, 100}, scroller(0));
  outer->set_scroll_size({200, 400});
  Element* inner = d.add(outer, {0, 150, 200, 250}, scroller(0));
  inner->set_scroll_size({200, 300});
  Element* target = d.add(inner, {0, 200, 200, 220});
  EXPECT(scroll_into_view(target));
  // Inner: the target's bottom (200 + 20) meets the inner port's bottom (100): scroll 120.
  EXPECT_NEAR(inner->scroll().y, 120, 1e-3);
  // Outer: the target now spans 150 + 80 .. 250 in content: bottom at 250 - 100 = 150.
  EXPECT_NEAR(outer->scroll().y, 150, 1e-3);
  Rect b = element_box(target).border;
  EXPECT(b.y0 >= 0 && b.y1 <= 100);
  // Already visible: nothing moves.
  EXPECT(!scroll_into_view(target));
}

// Content moving under a resting pointer updates hover once the app calls events_update.
TEST(ui_events_update_after_layout) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* a = d.add(root, {0, 0, 100, 100});
  Style pointer = {};
  pointer.cursor = CursorKind::Pointer;
  Element* b = d.add(root, {150, 0, 250, 100}, pointer);
  d.move(50, 50);
  EXPECT(d.doc.hover == a);
  a->rect = {0, 120, 100, 200};  // layout moved a away and b under the pointer
  b->rect = {0, 0, 100, 100};
  mark_dirty(a, DirtyPaint);
  mark_dirty(b, DirtyPaint);
  gpu::DrawList dl;
  paint(&d.doc, &dl, {});
  d.log->clear();
  EventResult r = events_update(&d.doc);
  EXPECT(r.handled);
  EXPECT(d.doc.hover == b);
  EXPECT(r.cursor == platform::Cursor::Hand);
  EXPECT(d.log->at_target(EventType::PointerLeave) && d.log->at_target(EventType::PointerLeave)->target == a);
  EXPECT(d.log->at_target(EventType::PointerEnter) && d.log->at_target(EventType::PointerEnter)->target == b);
  EXPECT(!events_update(&d.doc).handled);  // nothing changed since
}
// A Blur handler that moves the focus elsewhere: focus-within follows the final focus only.
TEST(ui_events_focus_moved_by_blur_handler) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* ga = d.add(root, {0, 0, 50, 50});
  Element* a = d.add(ga, {0, 0, 40, 40}, {}, Tag::Button);
  Element* gb = d.add(root, {100, 0, 150, 50});
  Element* b = d.add(gb, {0, 0, 40, 40}, {}, Tag::Button);
  Element* gc = d.add(root, {200, 0, 250, 50});
  Element* c = d.add(gc, {0, 0, 40, 40}, {}, Tag::Button);
  focus(&d.doc, a, false);
  Actions redirect;
  Document* doc = &d.doc;
  redirect.on(EventType::Blur, false, [doc, c](Event&) { focus(doc, c, false); });
  redirect.attach(a);
  focus(&d.doc, b, false);
  EXPECT(d.doc.focus == c);
  EXPECT((c->state & StateFocus) && (c->state & StateFocusWithin) && (gc->state & StateFocusWithin));
  EXPECT(root->state & StateFocusWithin);
  EXPECT(!(b->state & StateFocus) && !(b->state & StateFocusWithin) && !(gb->state & StateFocusWithin));
  EXPECT(!(a->state & StateFocusWithin) && !(ga->state & StateFocusWithin));
  blur(&d.doc);
  EXPECT(!(c->state & StateFocusWithin) && !(gc->state & StateFocusWithin) && !(root->state & StateFocusWithin));
}

// Elements that got PointerEnter or PointerDown get their PointerLeave and PointerUp even after
// becoming disabled meanwhile; disabled elements still get no Enter, Down or Click.
TEST(ui_events_leave_and_up_pair_with_enter_and_down) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* btn = d.add(root, {0, 0, 100, 50}, {}, Tag::Button);
  d.add(root, {150, 0, 250, 50});
  d.move(20, 20);
  REQUIRE(d.log->at_target(EventType::PointerEnter, 1));
  EXPECT(d.log->at_target(EventType::PointerEnter, 1)->target == btn);
  btn->state |= StateDisabled;  // a Save button that disables itself while its tooltip shows
  d.log->clear();
  d.move(200, 20);
  REQUIRE(d.log->at_target(EventType::PointerLeave));
  EXPECT(d.log->at_target(EventType::PointerLeave)->target == btn);
  // Pressed, disabled while held (a stepper at its maximum), released: the release arrives.
  btn->state &= ~(u32)StateDisabled;
  d.move(20, 20);
  d.down(20, 20);
  btn->state |= StateDisabled;
  d.log->clear();
  d.move(25, 20);
  EXPECT(d.log->at_target(EventType::PointerMove) && d.log->at_target(EventType::PointerMove)->target == btn);
  d.up(25, 20);
  REQUIRE(d.log->at_target(EventType::PointerUp));
  EXPECT(d.log->at_target(EventType::PointerUp)->target == btn);
  EXPECT_EQ(d.log->count(EventType::Click), 0);
  // Entered while disabled: no Enter, so no Leave either.
  d.move(200, 20);
  d.log->clear();
  d.move(20, 20);
  d.move(200, 20);
  for (u32 i = 0; i < d.log->n; i++) EXPECT(d.log->r[i].target != btn);
}

// The focused element hidden or disabled loses focus without events (the browsers' focus fixup):
// typing goes to the root, not to an input in a closed popover.
TEST(ui_events_focus_fixup) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* popover = d.add(root, {0, 0, 100, 100});
  Element* input = d.add(popover, {0, 0, 80, 30}, {}, Tag::Input);
  Element* btn = d.add(root, {150, 0, 250, 50}, {}, Tag::Button);
  focus(&d.doc, input, false);
  d.style(popover).layout.display = Display::None;  // data-[state=closed]:hidden
  d.log->clear();
  EventResult r = events_update(&d.doc);
  EXPECT(r.handled);
  EXPECT(d.doc.focus == nullptr);
  EXPECT(!(input->state & (StateFocus | StateFocusVisible | StateFocusWithin)));
  EXPECT(!(popover->state & StateFocusWithin) && !(root->state & StateFocusWithin));
  EXPECT_EQ(d.log->count(EventType::Blur), 0);
  // Without events_update, keys and text fix the focus up before routing.
  focus(&d.doc, btn, true);
  btn->state |= StateDisabled;
  d.log->clear();
  d.send({.kind = platform::EventKind::Text, .codepoint = 'x'});
  REQUIRE(d.log->at_target(EventType::Text));
  EXPECT(d.log->at_target(EventType::Text)->target == root);
  EXPECT(d.doc.focus == nullptr && !(btn->state & StateFocus));
}

// Tab from an element outside the tab order continues from its place in the tree.
TEST(ui_events_tab_from_outside_the_order) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* b1 = d.add(root, {0, 0, 20, 20}, {}, Tag::Button);
  Element* dialog = d.add(root, {30, 0, 130, 50});
  dialog->focusable = true;  // a dialog container: focusable, not tabbable
  Element* d1 = d.add(dialog, {0, 0, 20, 20}, {}, Tag::Button);
  Element* d2 = d.add(dialog, {30, 0, 50, 20}, {}, Tag::Button);
  Element* para = d.add(root, {0, 100, 200, 120}, {}, Tag::Text);
  Element* b2 = d.add(root, {0, 150, 20, 170}, {}, Tag::Button);
  focus(&d.doc, dialog, false);
  d.press(platform::Key::Tab);
  EXPECT(d.doc.focus == d1);  // its first tabbable descendant, not the document's first
  focus(&d.doc, dialog, false);
  d.press(platform::Key::Tab, platform::ModShift);
  EXPECT(d.doc.focus == b1);
  // A focused button disabled under the keyboard: Tab goes on after it.
  focus(&d.doc, d1, true);
  d1->state |= StateDisabled;
  d.press(platform::Key::Tab);
  EXPECT(d.doc.focus == d2);
  // A press on text that cannot take focus: Tab continues after the text.
  d.click(100, 110);
  EXPECT(d.doc.focus == nullptr);
  d.press(platform::Key::Tab);
  EXPECT(d.doc.focus == b2);
  d.click(100, 110);
  d.press(platform::Key::Tab, platform::ModShift);
  EXPECT(d.doc.focus == d2);
  (void)para;
}
TEST(ui_events_release_drops_references) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* a = d.add(root, {0, 0, 100, 100});
  Element* btn = d.add(a, {10, 10, 50, 50}, {}, Tag::Button);
  d.move(20, 20);
  d.down(20, 20);
  EXPECT(d.doc.focus == btn && d.doc.active == btn && d.doc.hover == btn);
  events_release(&d.doc, a);
  paint_release(&d.doc, a);
  remove_child(a);
  EXPECT(d.doc.hover == root);
  EXPECT(d.doc.focus == nullptr && d.doc.active == nullptr);
  EXPECT(!(root->state & StateFocusWithin) && !(root->state & StateActive));
  d.log->clear();
  d.up(20, 20);  // the press target is gone: no click
  EXPECT_EQ(d.log->count(EventType::Click), 0);
  d.move(30, 30);
  EXPECT(d.doc.hover == root);
}

// The focus callback of a released subtree closes the document: nothing reads the freed event
// state after it (ASan). One that starts a new press keeps it: only the press whose capture went
// with the subtree ends.
static Element* g_release_root;

TEST(ui_events_release_focus_callback_closes_or_presses) {
  for (u32 mode = 0; mode < 2; mode++) {
    Doc d;
    Element* root = g_release_root = d.add(nullptr, {0, 0, 300, 200});
    Element* a = d.add(root, {0, 0, 100, 100});
    d.add(a, {10, 10, 50, 50}, {}, Tag::Button);
    d.move(20, 20);
    d.down(20, 20);
    REQUIRE(d.doc.focus && d.doc.event_state && d.doc.event_state->primary.live);
    u32 old = d.doc.event_state->primary.live;
    if (mode == 0) d.doc.focus_changed = [](Document* doc, Element*) { events_shutdown(doc); };
    else
      d.doc.focus_changed = [](Document* doc, Element*) {
        Event down{.type = EventType::PointerDown, .target = g_release_root, .button = platform::MouseButton::Left};
        dispatch(doc, down);
      };
    events_release(&d.doc, a);
    d.doc.focus_changed = nullptr;
    if (mode == 0) EXPECT(!d.doc.event_state);
    else {
      REQUIRE(d.doc.event_state);
      EXPECT(d.doc.event_state->primary.live && d.doc.event_state->primary.live != old);
    }
    paint_release(&d.doc, a);
    remove_child(a);
    d.up(20, 20);
  }
}

static platform::Event touch(platform::EventKind kind, u32 id, V2 pos) {
  platform::Event e = {.kind = kind, .button = platform::MouseButton::Left, .clicks = 1, .pos = pos};
  e.pointer = {.id = id, .type = platform::PointerType::Touch, .pressure = 0.5f};
  return e;
}

// A touch press on a Jump marker (#13) jumps once: the contact moving past the pan slop does not
// pan the content back, and its release ends the marker press (no pan left to fling).
TEST(ui_scrollbar_marker_touch_press_does_not_pan) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* s = d.add(root, {0, 0, 100, 50}, scroller(0));
  s->set_scroll_size({100, 200});
  d.add(s, {0, 0, 100, 200});
  ScrollbarMarker m[] = {{.offset = 150, .length = 10, .color = rgb(0xE5484D)}};  // band y 37..40
  scrollbar_markers(&d.doc, s, 1, {m, 1}, ScrollbarMarkerPress::Jump);
  d.move(95, 38);  // the rail shows on hover
  using platform::EventKind;
  d.send(touch(EventKind::MouseDown, 1, {95, 38}));
  EXPECT_NEAR(s->scroll().y, 130, 1e-3);
  REQUIRE(d.doc.event_state);
  EXPECT(d.doc.event_state->marker_press);
  d.send(touch(EventKind::MouseMove, 1, {95, 10}));
  EXPECT_NEAR(s->scroll().y, 130, 1e-3);
  EXPECT(d.doc.event_state->pan == events_detail::Pan::Off);
  d.send(touch(EventKind::MouseUp, 1, {95, 10}));
  EXPECT_NEAR(s->scroll().y, 130, 1e-3);
  EXPECT(!d.doc.event_state->marker_press);
  EXPECT(d.doc.event_state->pan == events_detail::Pan::Off && !d.doc.event_state->pan_el);
}

// A second contact's PointerDown handler removes the element it pressed: the result does not
// report the removed element.
TEST(ui_events_secondary_press_target_removed_by_its_handler) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  d.add(root, {0, 0, 100, 100});
  Element* b = d.add(root, {150, 0, 250, 100});
  Actions act;
  act.on(EventType::PointerDown, false, [&d, b](Event&) {
    EventRoute::forget(&d.doc, b);  // as an unmount does
    events_release(&d.doc, b);
    paint_release(&d.doc, b);
    remove_child(b);
  });
  act.attach(b);
  using platform::EventKind;
  d.send(touch(EventKind::MouseDown, 1, {50, 50}));
  EventResult r = d.send(touch(EventKind::MouseDown, 2, {200, 50}));
  EXPECT(r.target == nullptr);
  d.send(touch(EventKind::MouseUp, 2, {200, 50}));
  d.send(touch(EventKind::MouseUp, 1, {50, 50}));
}

// The window loses focus during a press whose PointerCancel handler removes the focused element:
// the removed element gets no Blur.
TEST(ui_events_window_blur_after_cancel_removed_the_focus) {
  Doc d;
  Element* root = d.add(nullptr, {0, 0, 300, 200});
  Element* btn = d.add(root, {10, 10, 60, 60}, {}, Tag::Button);
  u32 blurs = 0;
  Actions act;
  act.on(EventType::PointerCancel, false, [&d, btn](Event&) {
    EventRoute::forget(&d.doc, btn);
    events_release(&d.doc, btn);
    paint_release(&d.doc, btn);
    remove_child(btn);
  });
  act.on(EventType::Blur, false, [&blurs](Event&) { blurs++; });
  act.on(EventType::FocusOut, false, [&blurs](Event&) { blurs++; });
  act.attach(btn);
  d.down(20, 20);
  REQUIRE(d.doc.focus == btn);
  d.send({.kind = platform::EventKind::FocusOut});
  EXPECT(d.doc.focus == nullptr);
  EXPECT_EQ(blurs, 0);
  EXPECT(!(btn->state & StateFocus));
}

// ---------------------------------------------------------------------------------------------
// Benchmarks (numbers print with -v)

bool verbose() { return test_paint::verbose(); }

TEST(ui_events_bench_dispatch) {
  // A 32 deep path with a handler for the event on every element.
  constexpr u32 kDepth = 32;
  Element els[kDepth];
  Handler hs[kDepth];
  u32 calls = 0;
  u32* cp = &calls;
  for (u32 i = 0; i < kDepth; i++) {
    hs[i] = {EventType::Click, false, [cp](Event&) { (*cp)++; }};
    els[i].set_handlers(Slice<const Handler>(&hs[i], 1));
    if (i) append_child(&els[i - 1], &els[i]);
  }
  Document doc;
  doc.root = &els[0];
  f64 ns = test_paint::best_ns(5, 40000, [&](u32) {
    Event e;
    e.type = EventType::Click;
    e.target = &els[kDepth - 1];
    dispatch(&doc, e);
  });
  EXPECT_EQ(calls, 5 * 40000 * kDepth);
  if (verbose()) printf("  dispatch: %.1f ns per event through %u elements (%.2f ns per element)\n", ns, kDepth, ns / kDepth);
}

TEST(ui_events_bench_pointer_move_10k) {
  test_paint::Grid g;
  g.d.paint();
  Rng rng;
  f64 ns = test_paint::best_ns(5, 4000, [&](u32) {
    events_handle(&g.d.doc, {.kind = platform::EventKind::MouseMove, .pos = {rng.range(0, 2000), rng.range(0, 2000)}});
  });
  EXPECT(g.d.doc.hover != nullptr);
  events_shutdown(&g.d.doc);
  if (verbose()) printf("  pointer move 10k: %.3f us per event (hit test, hover update, dispatch)\n", ns * 1e-3);
}

}  // namespace iw::ui::test_events
