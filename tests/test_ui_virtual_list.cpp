// Virtualized lists and tables (ui/virtual_list.h): only rows near the viewport exist, recycling and
// keys, scroll_to_index, measured heights and anchoring, splices and count changes, stick to bottom,
// the selection (the helper, pointer, keyboard, type-to-select), sticky group headers, the table
// (header, sorting, column resizing, horizontal scroll), precision at the end of a million rows,
// and benchmarks (-v prints them).
#include "test.h"
#include "text/positioned_glyph_cache.h"
#include "ui/components/message_scroller.h"
#include "ui/row_pool_internal.h"  // the blocks the rows that went left for the rows that come
#include "ui/testing.h"
#include "ui/virtual_list.h"
#include "../apps/gallery/virtual_list_demo.h"

#include <stdio.h>

namespace iw::ui {
// Failure messages (found by argument-dependent lookup from EXPECT_EQ).
inline void show(String& o, IndexRange r) { o.appendf("[%u, %u)", r.start, r.end); }
}  // namespace iw::ui

namespace iw::ui::style_test { f64 contrast_ratio(Color text, Color surface); }  // tests/test_ui_style.cpp

namespace iw::ui::test_vlist {

using testing::Role;
using testing::Screen;
using testing::ScreenOptions;
using platform::Key;
using platform::MouseButton;
using platform::EventKind;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

// ---------------------------------------------------------------------------------------------
// A list page driven by globals

struct ListConfig {
  u32 count = 1000;
  f32 row_height = 28;  // 0: variable heights (item_h)
  f32 estimate = 32;
  f32 overscan = 240;
  bool recycle = true;
  bool keyed = false;
  bool selection = false;
  bool stick = false;
  bool groups = false;  // every tenth item heads a group
  u64 version = 0;
  Str classes = "h-[400px] w-[300px]";
  u32 initial_index = 0;
  ScrollAlign initial_align = ScrollAlign::Start;
  const u32* ids = nullptr;  // item ids by index (null: the index)
  f32 grow = 0;              // added to the height of items with an id below grow_below
  u32 grow_below = 0;
  bool bench = false;  // rows of constant text length, without test ids
  bool app_state = false;  // row_state from g_marks (the app's selection)
  bool multiple = false;   // VirtualListProps::multiple (with app_state)
  bool keyboard = true;    // VirtualListProps::keyboard (false: the page's app_key takes the keys)
  f32 padding_top = 0;     // VirtualListProps::padding_top
};
static ListConfig g_cfg;
static VirtualListHandle g_list;
static StateHandle<Selection> g_sel;
static StateHandle<u32> g_tick;
static u32 g_activated = kNoIndex;
static u32 g_visible_calls = 0;
static IndexRange g_visible_seen;
static u32 g_scroll_calls = 0;
// Set: the next on_scroll unmounts this screen's UI (the app closing the view it scrolled).
static Screen* g_unmount_on_scroll = nullptr;
// The app's selection (row_state): bits by item id, the version bumped with them, rows rendered.
static u32 g_marks[1000];
static u64 g_marks_version = 0;
static u32 g_row_renders = 0;
static u32 g_state_calls = 0;  // row_state calls
static u32 g_key_calls = 0;    // key calls
static u32 g_app_keys = 0;     // KeyDowns that reached the page's app_key unprevented
static u32 g_app_texts = 0;    // Text events "b" that reached the page's app_text unprevented

// The app's keys on an ancestor of a list without keyboard: Down is the app's, the rest are left.
static void app_key(Event& e) {
  if (e.prevented) return;
  g_app_keys++;
  if (e.key == Key::Down) e.prevent_default();
}

// The app's typing on the same ancestor.
static void app_text(Event& e) {
  if (!e.prevented && e.text == "b") g_app_texts++;
}

static void on_scroll_hook() {
  g_scroll_calls++;
  if (Screen* s = g_unmount_on_scroll) {
    g_unmount_on_scroll = nullptr;
    s->ui.unmount();
  }
}

static u32 item_id(u32 i) { return g_cfg.ids ? g_cfg.ids[i] : i; }
// Variable heights: 20 to 80 px by id.
static f32 item_h(u32 id) { return 20.0f + (f32)((id * 7) % 7) * 10.0f + (f32)((id / 7) % 3) * 5.0f + (id < g_cfg.grow_below ? g_cfg.grow : 0); }

static Str row_test_id(u32 id) { return fmt("row-%u", id); }

static Node* TestRow(u32 i) {
  u32 id = item_id(i);
  g_row_renders++;
  if (g_cfg.bench) {
    if (g_cfg.row_height > 0) return div("flex h-7 items-center px-2 text-sm", fmt("Row %07u", id));
    return div("flex items-center px-2 text-sm h-(--h)", fmt("Row %07u", id))->var("--h", fmt("%gpx", (f64)item_h(id)));
  }
  bool head = g_cfg.groups && id % 10 == 0;
  Str text = head ? fmt("Group %u", id / 10) : fmt("Row %u", id);
  Node* n;
  if (g_cfg.row_height > 0) {
    n = div(head ? Str("flex h-7 items-center bg-background px-2 text-sm font-medium") : Str("flex h-7 items-center px-2 text-sm"), text);
  } else {
    n = div("flex items-center px-2 text-sm h-(--h)", text)->var("--h", fmt("%gpx", (f64)item_h(id)));
  }
  return n->test_id(row_test_id(id));
}

static Node* ListPage() {
  g_tick = use_state<u32>(0);
  VirtualListHandle h = use_virtual_list();
  g_list = h;
  StateHandle<Selection> sel = use_selection();
  g_sel = sel;
  VirtualListProps p;
  p.count = g_cfg.count;
  p.row = [](u32 i) { return TestRow(i); };
  if (g_cfg.keyed) p.key = [](u32 i) -> u64 {
    g_key_calls++;
    return item_id(i);
  };
  p.row_height = g_cfg.row_height;
  p.estimate = g_cfg.estimate;
  p.overscan = g_cfg.overscan;
  p.recycle = g_cfg.recycle;
  p.version = g_cfg.version;
  p.classes = g_cfg.classes;
  p.handle = h;
  p.stick_to_bottom = g_cfg.stick;
  p.initial_index = g_cfg.initial_index;
  p.initial_align = g_cfg.initial_align;
  p.keyboard = g_cfg.keyboard;
  p.padding_top = g_cfg.padding_top;
  p.aria_label = "Items";
  p.on_visible = [](IndexRange r) {
    g_visible_calls++;
    g_visible_seen = r;
  };
  p.on_scroll = [] { on_scroll_hook(); };
  if (g_cfg.groups) p.group_header = [](u32 i) -> u32 { return item_id(i) / 10 * 10; };
  if (g_cfg.selection) {
    p.selection = sel;
    p.label = [](u32 i) -> Str {
      static char buf[32];
      int n = snprintf(buf, sizeof buf, "%s %u", item_id(i) % 3 == 0 ? "apple" : item_id(i) % 3 == 1 ? "banana" : "cherry", item_id(i));
      return Str(buf, (usize)n);
    };
    p.on_activate = [](u32 i) { g_activated = i; };
  }
  if (g_cfg.app_state) {
    p.row_state = [](u32 i) -> u32 {
      g_state_calls++;
      return item_id(i) < 1000 ? g_marks[item_id(i)] : 0;
    };
    p.row_state_version = g_marks_version;
    p.multiple = g_cfg.multiple;
    p.on_activate = [](u32 i) { g_activated = i; };
  }
  Node* page = div("p-0", VirtualList(p));
  if (g_cfg.keyboard) return page;
  return page->on_key_down([](Event& e) { app_key(e); })->on_text([](Event& e) { app_text(e); });
}

static void reset_globals() {
  g_cfg = {};
  memset(g_marks, 0, sizeof g_marks);
  g_marks_version = 0;
  g_row_renders = 0;
  g_activated = kNoIndex;
  g_visible_calls = 0;
  g_visible_seen = {};
  g_scroll_calls = 0;
  g_unmount_on_scroll = nullptr;
  g_state_calls = 0;
  g_key_calls = 0;
  g_app_keys = 0;
  g_app_texts = 0;
}

static void rerender(Screen& s) {
  g_tick.set(g_tick.get() + 1);
  s.act();
}

static Element* row_el(Screen& s, u32 id) {
  char buf[32];
  int n = snprintf(buf, sizeof buf, "row-%u", id);
  return s.query_by_test_id(Str(buf, (usize)n));
}

static Rect port(Screen& s) { return s.box(g_list.scroller()); }

static void press_at(Screen& s, V2 at, u8 mods = 0, MouseButton b = MouseButton::Left, u8 clicks = 1) {
  s.rt.input({.kind = EventKind::MouseDown, .mods = mods, .button = b, .clicks = clicks, .pos = at});
  s.rt.input({.kind = EventKind::MouseUp, .mods = mods, .button = b, .pos = at});
  s.act();
}

static V2 center(Rect r) { return {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f}; }

static void click_row(Screen& s, u32 id, u8 mods = 0, MouseButton b = MouseButton::Left) {
  Element* el = row_el(s, id);
  if (!el) {
    test::fail(__FILE__, __LINE__, "row %u is not rendered", id);
    return;
  }
  press_at(s, center(s.box(el)), mods, b);
}

static void type_text(Screen& s, Str text) {
  for (char c : text) {
    char buf[2] = {c, 0};
    s.rt.input({.kind = EventKind::Text, .codepoint = (u32)c, .text = Str(buf, 1)});
    s.act();
  }
}

// What one wheel notch scrolls (100 px on Windows and Linux, 40 on macOS).
static f32 notch_px() { return wheel_delta({.kind = EventKind::Wheel, .wheel = {0, -1}}).y; }

static void wheel_down(Screen& s, f32 notches) { s.wheel(g_list.scroller(), {0, -notches}); }

static String ranges_of(const Selection& sel) {
  String o;
  for (const IndexRange& r : sel.ranges) o.appendf("%s[%u,%u)", o.len() ? " " : "", r.start, r.end);
  return o;
}

// ---------------------------------------------------------------------------------------------
// The selection helper

TEST(ui_vlist_selection_ranges) {
  Selection s;
  EXPECT(s.empty());
  EXPECT_EQ(s.first(), kNoIndex);
  s.select(5);
  EXPECT_EQ(ranges_of(s).str(), "[5,6)");
  EXPECT_EQ(s.anchor, 5);
  EXPECT_EQ(s.cursor, 5);
  s.toggle(7);
  s.toggle(6);  // merges into one range
  EXPECT_EQ(ranges_of(s).str(), "[5,8)");
  EXPECT_EQ(s.size(), 3);
  s.toggle(6);  // splits it
  EXPECT_EQ(ranges_of(s).str(), "[5,6) [7,8)");
  EXPECT(s.contains(5));
  EXPECT(!s.contains(6));
  EXPECT(s.contains(7));
  // Shift extends from the anchor (6, the last toggle), replacing the selection; Ctrl+Shift adds.
  s.extend(10);
  EXPECT_EQ(ranges_of(s).str(), "[6,11)");
  EXPECT_EQ(s.anchor, 6);
  EXPECT_EQ(s.cursor, 10);
  s.extend(3);
  EXPECT_EQ(ranges_of(s).str(), "[3,7)");
  s.add({20, 30});
  s.add({40, 50});
  s.extend(1, true);
  EXPECT_EQ(ranges_of(s).str(), "[1,7) [20,30) [40,50)");
  s.add({7, 20});  // touching ranges merge
  EXPECT_EQ(ranges_of(s).str(), "[1,30) [40,50)");
  s.remove({10, 45});
  EXPECT_EQ(ranges_of(s).str(), "[1,10) [45,50)");
  EXPECT_EQ(s.first(), 1);
  EXPECT_EQ(s.last(), 49);
  // A million rows selected is one range.
  s.select_all(1000000);
  EXPECT_EQ(s.ranges.len, 1);
  EXPECT_EQ(s.size(), 1000000);
  EXPECT(s.contains(999999));
  EXPECT(!s.contains(1000000));
  // Splices: rows inserted split no range but shift the ones after; removed rows leave.
  s.ranges.clear();
  s.add({2, 5});
  s.add({8, 12});
  s.cursor = 9;
  s.anchor = 3;
  s.splice(4, 0, 3);  // three rows inserted at 4: [2,4) stays, [4,5) moves to [7,8)
  EXPECT_EQ(ranges_of(s).str(), "[2,4) [7,8) [11,15)");
  EXPECT_EQ(s.cursor, 12);
  EXPECT_EQ(s.anchor, 3);
  s.splice(3, 5, 0);  // rows [3,8) removed: [2,3) and the rest shifted by -5, touching ranges merge
  EXPECT_EQ(ranges_of(s).str(), "[2,3) [6,10)");
  EXPECT_EQ(s.anchor, 3);  // it was removed: the row now at 3
  EXPECT_EQ(s.cursor, 7);
  s.clamp(8);
  EXPECT_EQ(ranges_of(s).str(), "[2,3) [6,8)");
  s.clamp(0);
  EXPECT(s.empty());
  EXPECT_EQ(s.cursor, kNoIndex);
  // The last row removed with the count known: the anchor and cursor on it move to the new last row.
  Selection end;
  end.select(9);
  end.splice(9, 1, 0, 9);
  EXPECT(end.empty());
  EXPECT_EQ(end.anchor, 8);
  EXPECT_EQ(end.cursor, 8);
  end.select(3);
  end.splice(2, 0, 1, 11);  // inside the count: shifts as before
  EXPECT_EQ(ranges_of(end).str(), "[4,5)");
  EXPECT_EQ(end.cursor, 4);
  // A re-sort (here: reversing 10 rows) moves the selected rows, the anchor and the cursor with their
  // items; a filter that drops the cursor's item puts it on the first selected row.
  Selection m;
  m.select(5);
  m.extend(7);
  m.toggle(1);  // [1,2) [5,8), anchor and cursor 1
  m.set_cursor(6);
  m.remap(10, [](u32 i) { return 9 - i; });
  EXPECT_EQ(ranges_of(m).str(), "[2,5) [8,9)");
  EXPECT_EQ(m.anchor, 8);
  EXPECT_EQ(m.cursor, 3);
  m.remap(5, [](u32 i) { return i % 2 ? kNoIndex : i / 2; });  // only the even rows stay: the cursor's (3) goes
  EXPECT_EQ(ranges_of(m).str(), "[1,3) [4,5)");
  EXPECT_EQ(m.anchor, 4);
  EXPECT_EQ(m.cursor, 1);
  // Single selection: at most one row.
  Selection one;
  one.multiple = false;
  one.add({3, 9});
  EXPECT_EQ(ranges_of(one).str(), "[8,9)");
  one.extend(2);
  EXPECT_EQ(ranges_of(one).str(), "[2,3)");
  one.toggle(2);
  EXPECT(one.empty());
  u64 v = one.version;
  one.select_all(10);  // nothing in a single selection
  EXPECT(one.empty());
  EXPECT_EQ(one.version, v);
}

TEST(ui_vlist_selection_no_index_guard) {
  for (int mi = 0; mi < 2; mi++) {
    bool multi = mi == 0;
    Selection s;
    s.multiple = multi;
    s.select(3);
    u64 v = s.version;
    s.select(kNoIndex);
    EXPECT_EQ(ranges_of(s).str(), "[3,4)");
    EXPECT_EQ(s.anchor, 3u);
    EXPECT_EQ(s.cursor, 3u);
    EXPECT_EQ(s.version, v);
    s.toggle(kNoIndex);
    EXPECT_EQ(ranges_of(s).str(), "[3,4)");
    EXPECT_EQ(s.anchor, 3u);
    EXPECT_EQ(s.cursor, 3u);
    EXPECT_EQ(s.version, v);
    s.extend(kNoIndex, false);
    s.extend(kNoIndex, true);
    EXPECT_EQ(ranges_of(s).str(), "[3,4)");
    EXPECT_EQ(s.anchor, 3u);
    EXPECT_EQ(s.cursor, 3u);
    EXPECT_EQ(s.version, v);
    Selection empty;
    empty.multiple = multi;
    empty.select(kNoIndex);
    empty.toggle(kNoIndex);
    empty.extend(kNoIndex, false);
    EXPECT(empty.empty());
    EXPECT_EQ(empty.size(), 0u);
    EXPECT_EQ(empty.anchor, kNoIndex);
    EXPECT_EQ(empty.cursor, kNoIndex);
  }
}

TEST(ui_vlist_plan_negative_viewport_span) {
  reset_globals();
  g_cfg.count = 100;
  g_cfg.row_height = 28;
  g_cfg.overscan = 0;
  g_cfg.recycle = true;
  Screen s(ScreenOptions{.viewport = {300, -100}});
  route(s);
  s.mount(ListPage);
  EXPECT(g_list.rendered().count() <= g_cfg.count);
}

TEST(ui_vlist_overscan_nonfinite_and_negative) {
  auto rendered_for = [](f32 overscan) -> IndexRange {
    reset_globals();
    g_cfg.count = 200;
    g_cfg.row_height = 28;
    g_cfg.overscan = overscan;
    g_cfg.recycle = true;
    Screen s(ScreenOptions{.viewport = {300, 400}});
    route(s);
    s.mount(ListPage);
    return g_list.rendered();
  };
  IndexRange base = rendered_for(0.0f);
  EXPECT(base.count() > 0 && base.count() < 200u);
  const f32 bad[] = {-100.0f, __builtin_nanf(""), __builtin_inff()};
  for (f32 v : bad) {
    IndexRange r = rendered_for(v);
    EXPECT_EQ(r, base);
  }
}

// ---------------------------------------------------------------------------------------------
// Rendering and scrolling

TEST(ui_scrollbar_fix_list_viewport) {
  reset_globals();
  g_cfg.count = 10;
  g_cfg.row_height = 20;
  g_cfg.classes = "h-[100px] w-[100px] scrollbar-gutter-stable";
  Screen s;
  route(s);
  s.mount(ListPage);
  EXPECT_EQ(g_list.viewport_height(), 90.f);
  EXPECT_EQ(g_list.scroll_max(), 110.);
}

TEST(ui_scrollbar_list_percentage_padding) {
  Screen s({.viewport = {100, 100}});
  route(s);
  s.mount([]() {
    g_list = use_virtual_list();
    return VirtualList({.count = 10, .row = [](u32) { return div("h-[20px]"); },
                            .row_height = 20, .classes = "h-[100px] w-[100px] scrollbar-gutter-stable py-[10%]",
                            .handle = g_list});
  });
  Element* sc = g_list.scroller();
  REQUIRE(sc);
  EXPECT_EQ(scroll_max(sc).y, 130.f);
  EXPECT_NEAR(g_list.scroll_max(), scroll_max(sc).y, 1e-4);
  s.resize({150, 100});
  EXPECT_EQ(scroll_max(sc).y, 140.f);
  EXPECT_NEAR(g_list.scroll_max(), scroll_max(sc).y, 1e-4);
}

TEST(ui_vlist_only_rows_near_the_viewport_exist) {
  reset_globals();
  g_cfg.count = 1000000;
  Screen s;
  route(s);
  s.mount(ListPage);
  Element* sc = g_list.scroller();
  REQUIRE(sc);
  EXPECT(row_el(s, 0));
  EXPECT(row_el(s, 14));
  EXPECT(!row_el(s, 100));
  // 400 px of 28 px rows show rows 0 to 14; the overscan (240 px each way) all below them at the top.
  EXPECT_EQ(g_list.visible(), (IndexRange{0, 15}));
  IndexRange r = g_list.rendered();
  EXPECT_EQ(r, (IndexRange{0, 33}));
  EXPECT(s.ui.memory().elements < 150);
  EXPECT_EQ(g_list.content_height(), 28000000.0);
  EXPECT_EQ(g_list.viewport_height(), 400.0f);
  EXPECT_EQ(sc->scroll_size().y, kVirtualDomLimit);  // the DOM's scroll range is capped
  EXPECT_EQ(s.box(row_el(s, 3)), (Rect{0, 84, 300, 112}));
  EXPECT_EQ(g_visible_seen, (IndexRange{0, 15}));
}

TEST(ui_vlist_wheel_renders_incoming_rows_and_recycles_elements) {
  reset_globals();
  Screen s;
  route(s);
  s.mount(ListPage);
  Element* sc = g_list.scroller();
  REQUIRE(sc);
  f32 notch = notch_px();
  // Half the overscan is consumed before the list renders again: the first notch only paints.
  wheel_down(s, 1);
  EXPECT_EQ(sc->scroll().y, notch);
  EXPECT_EQ(g_list.scroll_offset(), (f64)notch);
  if (notch >= 100) EXPECT_EQ(s.rt.stats.render.rendered, 0);
  u32 calls = g_scroll_calls;
  EXPECT(calls >= 1);
  // Rows keep their positions in the content.
  Rect p = port(s);
  EXPECT_EQ(s.box(row_el(s, 10)).y0, p.y0 + 280 - notch);
  // Far down: rows come in, rendered in the frame of the scroll; their elements are recycled.
  u32 elements = s.ui.memory().elements;
  for (u32 i = 0; i < 30; i++) {
    wheel_down(s, 1);
    EXPECT_EQ(s.rt.stats.render.created, 0);
    EXPECT_EQ(s.rt.stats.render.removed, 0);
  }
  f64 off = g_list.scroll_offset();
  EXPECT_EQ(off, 31.0 * notch);
  u32 first = (u32)(off / 28);
  EXPECT(!row_el(s, 0));
  REQUIRE(row_el(s, first));
  EXPECT_EQ(s.box(row_el(s, first)).y0, p.y0 + (f32)(first * 28.0 - off));
  EXPECT(row_el(s, first + 14));
  EXPECT_EQ(s.ui.memory().elements, elements);
  // The visible rows as of this frame.
  EXPECT_EQ(g_list.visible().start, first);
  EXPECT_EQ(g_visible_seen, g_list.visible());
}

TEST(ui_vlist_keyed_rows_keep_their_elements) {
  reset_globals();
  static u32 ids[2000];
  for (u32 i = 0; i < 2000; i++) ids[i] = 1000 + i;
  g_cfg.recycle = false;
  g_cfg.keyed = true;
  g_cfg.ids = ids;
  Screen s;
  route(s);
  s.mount(ListPage);
  g_list.scroll_to_index(100, ScrollAlign::Start);
  s.act();
  Element* el = row_el(s, 1100);
  REQUIRE(el);
  Rect p = port(s);
  EXPECT_EQ(s.box(el).y0, p.y0);
  // Five items inserted above (a count change, no splice): the element of item 1100 stays, and the
  // first visible row stays in place (found again by its key).
  static u32 more[2005];
  for (u32 i = 0; i < 5; i++) more[i] = 9000 + i;
  for (u32 i = 0; i < 2000; i++) more[5 + i] = ids[i];
  g_cfg.ids = more;
  g_cfg.count = 1005;
  rerender(s);
  EXPECT_EQ(row_el(s, 1100), el);
  EXPECT_EQ(s.box(el).y0, p.y0);
  EXPECT_EQ(g_list.visible().start, 105);
  // Scrolling creates and destroys rows (no recycling).
  wheel_down(s, 10);
  EXPECT(s.rt.stats.render.created > 0);
  EXPECT(!row_el(s, 1100));
}

TEST(ui_vlist_scroll_to_index_alignments) {
  reset_globals();
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  g_list.scroll_to_index(500, ScrollAlign::Start);
  s.act();
  EXPECT_EQ(s.box(row_el(s, 500)).y0, p.y0);
  g_list.scroll_to_index(500, ScrollAlign::Center);
  s.act();
  Rect b = s.box(row_el(s, 500));
  EXPECT_EQ((b.y0 + b.y1) * 0.5f, (p.y0 + p.y1) * 0.5f);
  g_list.scroll_to_index(500, ScrollAlign::End);
  s.act();
  EXPECT_EQ(s.box(row_el(s, 500)).y1, p.y1);
  // Nearest: a row that shows whole does not move the list; one below aligns its bottom.
  f64 off = g_list.scroll_offset();
  g_list.scroll_to_index(495, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), off);
  g_list.scroll_to_index(520, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(s.box(row_el(s, 520)).y1, p.y1);
  g_list.scroll_to_index(400, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(s.box(row_el(s, 400)).y0, p.y0);
  // The ends.
  g_list.scroll_to_index(999, ScrollAlign::Start);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 28000.0 - 400);
  EXPECT(g_list.at_bottom());
  EXPECT_EQ(s.box(row_el(s, 999)).y1, p.y1);
  g_list.scroll_to_index(0, ScrollAlign::End);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 0.0);
  EXPECT(g_list.at_top());
  // Offsets from code.
  g_list.scroll_to_offset(1000);
  s.act();
  EXPECT_EQ(g_list.scroller()->scroll().y, 1000.0f);
  g_list.scroll_by(-30);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 970.0);
  EXPECT_EQ(g_list.index_at(970), 34);
  EXPECT_EQ(g_list.row_offset(34), 952.0);
  EXPECT_EQ(g_list.row_height(34), 28.0f);
  EXPECT_EQ(g_list.row_element(34), row_el(s, 34));
  EXPECT(!g_list.row_element(900));
}

TEST(ui_vlist_variable_heights_are_measured) {
  reset_globals();
  g_cfg.count = 100000;
  g_cfg.row_height = 0;
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  // The rendered rows are measured, the others are estimated.
  IndexRange r = g_list.rendered();
  for (u32 i = r.start; i < r.end; i++) EXPECT_EQ(g_list.row_height(i), item_h(i));
  EXPECT_EQ(g_list.row_height(90000), 32.0f);
  EXPECT_EQ(g_list.content_height(), g_list.row_offset(100000));
  EXPECT(g_list.content_height() > 99000.0 * 32);
  // Rows stack at their measured heights.
  EXPECT_EQ(s.box(row_el(s, 5)).y0, p.y0 + (f32)g_list.row_offset(5));
  // A far row lands exactly where it was asked, in one act(): estimated, rendered, measured, aligned.
  const ScrollAlign aligns[] = {ScrollAlign::Start, ScrollAlign::End, ScrollAlign::Center};
  for (ScrollAlign a : aligns) {
    g_list.scroll_to_index(50000, a);
    s.act();
    Element* el = row_el(s, 50000);
    REQUIRE(el);
    Rect b = s.box(el);
    if (a == ScrollAlign::Start) EXPECT_EQ(b.y0, p.y0);
    if (a == ScrollAlign::End) EXPECT_EQ(b.y1, p.y1);
    if (a == ScrollAlign::Center) EXPECT_NEAR((b.y0 + b.y1) * 0.5f, (p.y0 + p.y1) * 0.5f, 0.02);
    EXPECT_EQ(b.h(), item_h(50000));
  }
  // The last row's bottom is the content's end.
  g_list.scroll_to_index(99999, ScrollAlign::End);
  s.act();
  EXPECT_EQ(s.box(row_el(s, 99999)).y1, p.y1);
  EXPECT(g_list.at_bottom());
}

TEST(ui_vlist_rows_above_growing_keep_the_first_visible_row_in_place) {
  reset_globals();
  g_cfg.count = 1000;
  g_cfg.row_height = 0;
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  g_list.scroll_to_index(100, ScrollAlign::Start);
  s.act();
  Element* el = row_el(s, 100);
  REQUIRE(el);
  EXPECT_EQ(s.box(el).y0, p.y0);
  f64 off = g_list.scroll_offset();
  // The rows above it (in the overscan) grow by 10 px: measured, and the list moves with them.
  IndexRange r = g_list.rendered();
  EXPECT(r.start < 95);
  g_cfg.grow = 10;
  g_cfg.grow_below = 100;
  g_cfg.version++;
  rerender(s);
  EXPECT_EQ(s.box(el).y0, p.y0);
  EXPECT_EQ(g_list.scroll_offset(), off + 10.0 * (100 - r.start));
  // At the top the list stays at the top.
  g_list.scroll_to_offset(0);
  s.act();
  g_cfg.grow = 20;
  g_cfg.version++;
  rerender(s);
  EXPECT_EQ(g_list.scroll_offset(), 0.0);
  EXPECT_EQ(s.box(row_el(s, 0)).y0, p.y0);
}

// A touch flick on the list (7 moves of 16 px up, 8 ms apart: 2000 px/s), released: the list glides.
static void flick(Screen& s) {
  Rect r = port(s);
  V2 p = {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
  s.touch_down(1, p);
  for (u32 i = 1; i <= 7; i++) {
    s.clock += 8'000'000;
    s.touch_move(1, {p.x, p.y - 16.f * (f32)i});
  }
  s.touch_up(1, {p.x, p.y - 112});
}

// Rows above the first visible one measuring taller during a glide: anchoring moves the list with
// them, and the glide goes on from there (it does not pull the list back to its own path).
TEST(ui_vlist_touch_fling_keeps_anchoring) {
  f64 shift[2] = {}, glide[2] = {};
  for (u32 grow = 0; grow < 2; grow++) {
    reset_globals();
    g_cfg.row_height = 0;
    Screen s({.animate = true});
    route(s);
    s.mount(ListPage);
    g_list.scroll_to_index(100, ScrollAlign::Start);
    s.act();
    flick(s);
    s.advance(200);
    f64 before = g_list.scroll_offset();
    if (grow) {
      g_cfg.grow = 20;
      g_cfg.grow_below = g_list.index_at(before);
      g_cfg.version++;
      rerender(s);
    }
    shift[grow] = g_list.scroll_offset() - before;
    s.advance(3000);
    glide[grow] = g_list.scroll_offset() - (before + shift[grow]);
  }
  EXPECT_EQ(shift[0], 0.0);
  EXPECT(shift[1] >= 20);
  EXPECT(glide[0] > 300);
  EXPECT_NEAR(glide[1], glide[0], 1);
}

// An explicit jump during a glide ends it: the list stays where the code put it.
TEST(ui_vlist_jumps_stop_a_touch_fling) {
  reset_globals();
  Screen s({.animate = true});
  route(s);
  s.mount(ListPage);
  g_list.scroll_to_index(100, ScrollAlign::Start);
  s.act();
  flick(s);
  s.advance(100);
  REQUIRE(g_list.scroll_offset() > 2800 + 96);
  g_list.scroll_to_index(0, ScrollAlign::Start);
  s.act();
  s.advance(2000);
  EXPECT_EQ(g_list.scroll_offset(), 0.0);
  flick(s);
  s.advance(100);
  REQUIRE(g_list.scroll_offset() > 96);
  g_list.scroll_to_offset(500);
  s.act();
  s.advance(2000);
  EXPECT_EQ(g_list.scroll_offset(), 500.0);
}

TEST(ui_vlist_splices_keep_the_first_visible_row_in_place) {
  reset_globals();
  static u32 ids[1100];
  for (u32 i = 0; i < 1000; i++) ids[i] = i;
  g_cfg.ids = ids;
  const f32 heights[] = {28.0f, 0.0f};
  for (f32 rh : heights) {
    g_cfg.row_height = rh;
    g_cfg.count = 1000;
    for (u32 i = 0; i < 1000; i++) ids[i] = i;
    Screen s;
    route(s);
    s.mount(ListPage);
    Rect p = port(s);
    g_list.scroll_to_index(100, ScrollAlign::Start);
    s.act();
    REQUIRE(row_el(s, 100));
    // Ten items inserted at 50 (above), then five removed at 20.
    memmove(ids + 60, ids + 50, (1000 - 50) * sizeof(u32));
    for (u32 i = 0; i < 10; i++) ids[50 + i] = 5000 + i;
    g_list.splice(50, 0, 10);
    g_cfg.count = 1010;
    g_cfg.version++;
    rerender(s);
    REQUIRE(row_el(s, 100));
    EXPECT_EQ(s.box(row_el(s, 100)).y0, p.y0);
    EXPECT_EQ(g_list.visible().start, 110);
    memmove(ids + 20, ids + 25, (1010 - 25) * sizeof(u32));
    g_list.splice(20, 5, 0);
    g_cfg.count = 1005;
    g_cfg.version++;
    rerender(s);
    REQUIRE(row_el(s, 100));
    EXPECT_EQ(s.box(row_el(s, 100)).y0, p.y0);
    EXPECT_EQ(g_list.visible().start, 105);
    // Below the viewport: nothing moves.
    f64 off = g_list.scroll_offset();
    g_list.splice(900, 0, 3);
    g_cfg.count = 1008;
    rerender(s);
    EXPECT_EQ(g_list.scroll_offset(), off);
  }
}

TEST(ui_vlist_count_changes) {
  reset_globals();
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  g_list.scroll_to_index(900, ScrollAlign::Start);
  s.act();
  // Rows appended or removed at the end: the rows stay in place.
  g_cfg.count = 2000;
  rerender(s);
  EXPECT_EQ(s.box(row_el(s, 900)).y0, p.y0);
  EXPECT_EQ(g_list.content_height(), 56000.0);
  // Fewer rows than the offset shows: the list ends at its new end.
  g_cfg.count = 500;
  rerender(s);
  EXPECT(g_list.at_bottom());
  EXPECT_EQ(s.box(row_el(s, 499)).y1, p.y1);
  EXPECT(!row_el(s, 500));
  // Empty, then rows again.
  g_cfg.count = 0;
  rerender(s);
  EXPECT_EQ(g_list.rendered(), (IndexRange{}));
  EXPECT(!row_el(s, 0));
  g_cfg.count = 3;
  rerender(s);
  EXPECT(row_el(s, 2));
  EXPECT_EQ(g_list.visible(), (IndexRange{0, 3}));
}

TEST(ui_vlist_stick_to_bottom) {
  reset_globals();
  g_cfg.count = 200;
  g_cfg.row_height = 0;
  g_cfg.stick = true;
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  // Starts at its end.
  REQUIRE(row_el(s, 199));
  EXPECT_EQ(s.box(row_el(s, 199)).y1, p.y1);
  EXPECT(g_list.at_bottom());
  // Messages arrive: it stays at the end.
  for (u32 n = 201; n <= 205; n++) {
    g_cfg.count = n;
    rerender(s);
    REQUIRE(row_el(s, n - 1));
    EXPECT_EQ(s.box(row_el(s, n - 1)).y1, p.y1);
  }
  // Scrolled up, it stays where it is.
  s.wheel(g_list.scroller(), {0, 1});
  EXPECT(!g_list.at_bottom());
  f64 off = g_list.scroll_offset();
  u32 first = g_list.visible().start;
  f32 y = s.box(row_el(s, first)).y0;
  g_cfg.count = 210;
  rerender(s);
  EXPECT_EQ(g_list.scroll_offset(), off);
  EXPECT_EQ(s.box(row_el(s, first)).y0, y);
  // Back at the end, it sticks again.
  g_list.scroll_to_index(209, ScrollAlign::End);
  s.act();
  g_cfg.count = 211;
  rerender(s);
  EXPECT_EQ(s.box(row_el(s, 210)).y1, p.y1);
}

static Node* MessageScrollerTestPage() {
  g_tick = use_state<u32>(0);
  g_list = use_virtual_list();
  return components::MessageScroller({.count = g_cfg.count, .row = [](u32 i) { return TestRow(i); },
                                         .key = [](u32 i) -> u64 { return item_id(i); }, .version = g_cfg.version,
                                         .classes = g_cfg.classes, .handle = g_list, .aria_label = "Conversation"});
}

TEST(ui_message_scroller_follows_only_at_end) {
  reset_globals();
  g_cfg.count = 0;
  g_cfg.row_height = 0;
  Screen s;
  route(s);
  s.mount(MessageScrollerTestPage);
  auto expect_last = [&] {
    Element* last = row_el(s, g_cfg.count - 1);
    EXPECT(last);
    if (last) EXPECT_NEAR(s.box(last).y1, port(s).y1, 1);
  };
  g_cfg.count = 80;
  rerender(s);
  expect_last();
  g_cfg.count += 3;
  rerender(s);
  expect_last();
  g_cfg.grow_below = g_cfg.count;
  g_cfg.grow = 17;
  ++g_cfg.version;
  rerender(s);
  REQUIRE(row_el(s, g_cfg.count - 1));
  EXPECT_NEAR(s.box(row_el(s, g_cfg.count - 1)).h(), item_h(g_cfg.count - 1), 1);
  expect_last();

  g_list.scroll_to_offset(515);
  s.act();
  u32 id = g_list.visible().start;
  REQUIRE(row_el(s, id));
  f32 y = s.box(row_el(s, id)).y0;
  g_cfg.count += 4;
  rerender(s);
  REQUIRE(row_el(s, id));
  EXPECT_NEAR(s.box(row_el(s, id)).y0, y, 1);

  g_list.scroll_to_index(g_cfg.count - 1, ScrollAlign::End);
  s.act();
  ++g_cfg.count;
  rerender(s);
  expect_last();
}

TEST(ui_message_scroller_prepend_preserves_reading_position) {
  reset_globals();
  u32 ids[101];
  for (u32 i = 0; i < IW_COUNT(ids); ++i) ids[i] = 1000 + i;
  g_cfg.ids = ids + 21;
  g_cfg.count = 80;
  g_cfg.row_height = 0;
  Screen s;
  route(s);
  s.mount(MessageScrollerTestPage);
  g_list.scroll_to_offset(741);
  s.act();
  u32 id = item_id(g_list.visible().start);
  REQUIRE(row_el(s, id));
  f32 y = s.box(row_el(s, id)).y0;
  const u32 prepends[] = {1, 20};
  for (u32 n : prepends) {
    g_cfg.ids -= n;
    g_cfg.count += n;
    rerender(s);
    u32 first = g_list.visible().start;
    EXPECT_EQ(item_id(first), id);
    Element* drawn = row_el(s, id);
    REQUIRE(drawn);
    EXPECT_EQ(g_list.row_element(first), drawn);
    EXPECT_NEAR(s.box(drawn).y0, y, 1);
  }
}

static Node* StatefulConversation() {
  g_tick = use_state<u32>(0);
  g_list = use_virtual_list();
  return components::MessageScroller({.count = g_cfg.count, .row = [](u32 i) {
    auto expanded = use_state(false);
    return div("h-8", expanded.get() ? Str("Expanded") : Str("Collapsed"))
        ->test_id(row_test_id(item_id(i)))->on_click([expanded] { expanded.set(true); });
  }, .key = [](u32 i) -> u64 { return item_id(i); }, .recycle = false, .classes = "h-40", .handle = g_list});
}

TEST(ui_message_scroller_local_state_follows_key) {
  reset_globals();
  u32 ids[] = {50, 51, 52, 53};
  g_cfg.ids = ids + 1;
  g_cfg.count = 3;
  Screen s;
  route(s);
  s.mount(StatefulConversation);
  REQUIRE(row_el(s, 52));
  s.click(row_el(s, 52));
  g_cfg.ids = ids;
  ++g_cfg.count;
  rerender(s);
  REQUIRE(row_el(s, 52));
  EXPECT_EQ(testing::text_content(row_el(s, 52)).str(), "Expanded");
  REQUIRE(row_el(s, 51));
  EXPECT_EQ(testing::text_content(row_el(s, 51)).str(), "Collapsed");
}

static u64 g_epoch = 0;

// Rows whose callback keeps state (hooks of the row's instance), not recycled.
static Node* RekeyedRows() {
  g_tick = use_state<u32>(0);
  g_list = use_virtual_list();
  return VirtualList({.count = g_cfg.count, .recycle = false, .row = [](u32 i) {
    auto edited = use_state(false);
    return div("h-8", edited.get() ? Str("Edited") : Str("Clean"))
        ->test_id(row_test_id(item_id(i)))->on_click([edited] { edited.set(true); });
  }, .key = [](u32 i) -> u64 { return item_id(i); }, .epoch = g_epoch, .row_height = 32, .classes = "h-40",
     .handle = g_list});
}

// A new epoch (the keys name other items): the rows' instances and their state start over, even
// where a key stayed.
TEST(ui_vlist_epoch_remounts_row_state) {
  reset_globals();
  g_epoch = 0;
  u32 ids[] = {50, 51, 52};
  u32 swapped[] = {51, 50, 52};
  g_cfg.ids = ids;
  g_cfg.count = 3;
  Screen s;
  route(s);
  s.mount(RekeyedRows);
  s.click(row_el(s, 51));
  REQUIRE_EQ(testing::text_content(row_el(s, 51)).str(), "Edited");
  g_cfg.ids = swapped;
  g_epoch++;
  rerender(s);
  for (u32 id = 50; id < 53; id++) {
    REQUIRE(row_el(s, id));
    EXPECT_EQ(testing::text_content(row_el(s, id)).str(), "Clean");
  }
  // The same epoch: the state stays with its key.
  s.click(row_el(s, 52));
  rerender(s);
  EXPECT_EQ(testing::text_content(row_el(s, 52)).str(), "Edited");
}

static u32 model_calls[2];

static Node* DetachableListPage() {
  g_list = use_virtual_list();
  g_tick = use_state<u32>(0);
  if (g_tick.get() == 1) return div("");
  u32 model = g_tick.get() == 0 ? 0 : 1;
  return VirtualList({.count = 100, .row = [](u32 i) { return TestRow(i); },
                          .key = [model](u32 i) -> u64 { ++model_calls[model]; return i; },
                          .row_height = 28, .classes = "h-40", .handle = g_list,
                          .on_visible = [model](IndexRange) { ++model_calls[model]; },
                          .on_scroll = [model] { ++model_calls[model]; }});
}

TEST(ui_vlist_detached_handle_drops_model_callbacks) {
  reset_globals();
  model_calls[0] = model_calls[1] = 0;
  Screen s;
  route(s);
  s.mount(DetachableListPage);
  REQUIRE(model_calls[0] > 0);
  g_tick.set(1);
  s.act();
  REQUIRE(g_list.alive());
  REQUIRE(!g_list.scroller());
  u32 at_detach = model_calls[0];
  g_list.scroll_to_offset(600);
  g_list.scroll_by(20);
  EXPECT_EQ(g_list.scroll_offset(), 620.0);
  EXPECT_EQ(model_calls[0], at_detach);
  g_tick.set(2);
  s.act();
  EXPECT(g_list.scroller());
  EXPECT_EQ(g_list.scroll_offset(), 620.0);
  EXPECT(model_calls[1] > 0);
  EXPECT_EQ(model_calls[0], at_detach);
}

static VirtualListHandle switch_handles[2];

static Node* SwitchableList() {
  switch_handles[0] = use_virtual_list();
  switch_handles[1] = use_virtual_list();
  g_tick = use_state<u32>(0);
  u32 model = g_tick.get();
  if (model >= 2) return div("");
  return VirtualList({.count = 100, .row = [](u32 i) { return TestRow(i); },
                          .key = [model](u32 i) -> u64 { ++model_calls[model]; return i; },
                          .row_height = 28, .classes = "h-40", .handle = switch_handles[model],
                          .on_scroll = [model] { ++model_calls[model]; }});
}

TEST(ui_vlist_attachment_switch_and_final_cleanup) {
  reset_globals();
  model_calls[0] = model_calls[1] = 0;
  Screen s;
  route(s);
  s.mount(SwitchableList);
  g_tick.set(1);
  s.act();
  REQUIRE(model_calls[0] && model_calls[1]);
  u32 old_a = model_calls[0];
  switch_handles[0].scroll_to_offset(600);
  EXPECT_EQ(model_calls[0], old_a);
  EXPECT(!switch_handles[0].scroller());
  EXPECT_EQ(switch_handles[1].scroll_offset(), 0.0);
  g_tick.set(2);
  s.act();
  u32 old_b = model_calls[1];
  switch_handles[0].scroll_by(28);
  switch_handles[1].scroll_to_offset(300);
  EXPECT_EQ(model_calls[0], old_a);
  EXPECT_EQ(model_calls[1], old_b);
}

static Node* ListPane(u32 pane, VirtualListHandle handle) {
  Node* list = handle.alive() ? VirtualList({
      .count = 100, .row = [](u32 i) { return div("h-7", fmt("Row %u", i)); },
      .row_height = 28, .classes = "h-40", .handle = handle,
      .on_scroll = [pane] { ++model_calls[pane]; }}) : nullptr;
  return div("", list)->test_id(pane ? Str("right") : Str("left"));
}

static Node* SwappingPanes() {
  switch_handles[0] = use_virtual_list();
  switch_handles[1] = use_virtual_list();
  g_tick = use_state<u32>(0);
  u32 phase = g_tick.get();
  return div("", ListPane(0, phase == 2 ? VirtualListHandle{} : switch_handles[phase != 0]),
                ListPane(1, switch_handles[phase == 0]));
}

TEST(ui_vlist_attachment_two_pane_swap) {
  Screen s;
  route(s);
  s.mount(SwappingPanes);
  auto a = switch_handles[0], b = switch_handles[1];
  REQUIRE(a.scroller() && b.scroller());
  g_tick.set(1);
  s.act();
  Element* left = s.get_by_test_id("left")->first;
  Element* right = s.get_by_test_id("right")->first;
  REQUIRE(left && right && left != right);
  EXPECT_EQ(b.scroller(), left);
  EXPECT_EQ(a.scroller(), right);
  a.scroll_to_offset(280);
  b.scroll_to_offset(560);
  s.act();
  REQUIRE(s.get_by_test_id("left")->first && s.get_by_test_id("right")->first);
  EXPECT_EQ(s.get_by_test_id("left")->first->scroll().y, 560.0f);
  EXPECT_EQ(s.get_by_test_id("right")->first->scroll().y, 280.0f);
  g_tick.set(2);
  s.act();
  EXPECT(!b.scroller());
  REQUIRE(a.scroller() == s.get_by_test_id("right")->first && a.scroller());
  a.scroll_by(28);
  EXPECT_EQ(a.scroller()->scroll().y, 308.0f);
}

static Node* TransferringPanes() {
  g_list = use_virtual_list();
  g_tick = use_state<u32>(0);
  u32 phase = g_tick.get();
  return div("", ListPane(0, phase < 2 ? g_list : VirtualListHandle{}),
                ListPane(1, phase > 0 ? g_list : VirtualListHandle{}));
}

TEST(ui_vlist_attachment_stale_cleanup_keeps_new_owner) {
  Screen s;
  route(s);
  s.mount(TransferringPanes);
  REQUIRE(g_list.scroller() && g_list.scroller() == s.get_by_test_id("left")->first);
  g_tick.set(1);  // B acquires H while A still exists.
  s.act();
  Element* right = s.get_by_test_id("right")->first;
  REQUIRE(right && g_list.scroller() == right);
  g_tick.set(2);  // A's cleanup must not release B's binding.
  s.act();
  REQUIRE(g_list.scroller() == right);
  u32 old_calls = model_calls[0], new_calls = model_calls[1];
  g_list.scroll_to_offset(420);
  s.act();
  REQUIRE(s.get_by_test_id("right")->first);
  EXPECT_EQ(s.get_by_test_id("right")->first->scroll().y, 420.0f);
  EXPECT_EQ(model_calls[0], old_calls);
  EXPECT(model_calls[1] > new_calls);
}

static Node* HideableHistory() {
  g_list = use_virtual_list();
  g_tick = use_state<u32>(0);
  if (g_tick.get()) return div("");
  return VirtualList({.count = g_cfg.count, .row = [](u32 i) { return TestRow(i); },
                          .key = [](u32 i) -> u64 { return item_id(i); },
                          .row_height = 28, .classes = "h-40", .handle = g_list});
}

TEST(ui_vlist_attachment_restores_key_after_hidden_prepend) {
  reset_globals();
  u32 ids[100];
  for (u32 i = 0; i < IW_COUNT(ids); ++i) ids[i] = 1000 + i;
  g_cfg.ids = ids + 20;
  g_cfg.count = 80;
  Screen s;
  route(s);
  s.mount(HideableHistory);
  g_list.scroll_to_offset(20 * 28 + 5);
  s.act();
  REQUIRE(row_el(s, 1040));
  f32 y = s.box(row_el(s, 1040)).y0;
  g_tick.set(1);
  s.act();
  g_cfg.ids = ids;
  g_cfg.count = 100;
  g_tick.set(0);
  s.act();
  EXPECT_EQ(item_id(g_list.visible().start), 1040u);
  REQUIRE(row_el(s, 1040));
  EXPECT_EQ(g_list.row_element(g_list.visible().start), row_el(s, 1040));
  EXPECT_NEAR(s.box(row_el(s, 1040)).y0, y, 1);
}

TEST(ui_vlist_attachment_explicit_scroll_overrides_hidden_anchor) {
  reset_globals();
  u32 ids[120];
  for (u32 i = 0; i < IW_COUNT(ids); ++i) ids[i] = 1000 + i;
  g_cfg.ids = ids + 20;
  g_cfg.count = 100;
  Screen s({.viewport = {800, 720}});
  route(s);
  s.mount(HideableHistory);
  g_list.scroll_to_offset(565);
  s.act();
  g_tick.set(1);
  s.act();
  g_cfg.ids = ids;
  g_cfg.count = 120;
  g_list.scroll_to_offset(2500);
  EXPECT_EQ(g_list.scroll_offset(), 2500.0);
  g_tick.set(0);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 2500.0);
  EXPECT_EQ(g_list.visible(), (IndexRange{89, 95}));
  EXPECT_EQ(g_list.row_element(94), row_el(s, 1094));
  REQUIRE(row_el(s, 1094));
}

TEST(ui_vlist_initial_index) {
  reset_globals();
  g_cfg.initial_index = 300;
  g_cfg.initial_align = ScrollAlign::Center;
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  Rect b = s.box(row_el(s, 300));
  EXPECT_EQ((b.y0 + b.y1) * 0.5f, (p.y0 + p.y1) * 0.5f);
}

// ---------------------------------------------------------------------------------------------
// Selection from input

TEST(ui_vlist_pointer_selection) {
  reset_globals();
  g_cfg.selection = true;
  Screen s;
  route(s);
  s.mount(ListPage);
  Element* sc = g_list.scroller();
  REQUIRE(sc);
  EXPECT_EQ(testing::role_of(sc), Role::ListBox);
  click_row(s, 3);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[3,4)");
  EXPECT_EQ(s.doc.focus, sc);  // the list takes the focus, rows do not
  Element* r3 = row_el(s, 3);
  EXPECT_EQ(testing::role_of(r3), Role::Option);
  EXPECT(find_attr(r3, "aria-selected") && find_attr(r3, "aria-selected")->value == Str("true"));
  EXPECT(find_attr(r3, "data-state") && find_attr(r3, "data-state")->value == Str("selected"));
  EXPECT(find_attr(r3, "data-cursor"));
  EXPECT(!find_attr(row_el(s, 4), "data-state"));
  // Shift extends from the anchor, Ctrl (Cmd) toggles, Ctrl+Shift adds the range.
#if IW_OS_MACOS
  u8 primary = platform::ModSuper;
#else
  u8 primary = platform::ModCtrl;
#endif
  click_row(s, 6, platform::ModShift);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[3,7)");
  click_row(s, 10, primary);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[3,7) [10,11)");
  click_row(s, 4, primary);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[3,4) [5,7) [10,11)");
  click_row(s, 12, primary | platform::ModShift);  // the anchor is 4
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[3,13)");
  // A press on a selected row of a multiple selection selects it alone on release.
  Element* r5 = row_el(s, 5);
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = center(s.box(r5))});
  s.act();
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[3,13)");
  EXPECT_EQ(g_sel.get().cursor, 5);
  s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = center(s.box(r5))});
  s.act();
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[5,6)");
  // A secondary press keeps a selection that has the row, else selects it.
  click_row(s, 6, platform::ModShift);
  click_row(s, 5, 0, MouseButton::Right);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[5,7)");
  click_row(s, 9, 0, MouseButton::Right);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[9,10)");
  // A double click activates the row.
  Element* r8 = row_el(s, 8);
  V2 c8 = center(s.box(r8));
  press_at(s, c8);
  press_at(s, c8, 0, MouseButton::Left, 2);
  EXPECT_EQ(g_activated, 8);
  // A press below the last row clears the selection.
  g_cfg.count = 5;
  rerender(s);
  click_row(s, 2);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[2,3)");
  Rect p = port(s);
  press_at(s, {p.x0 + 50, p.y1 - 20});
  EXPECT(g_sel.get().empty());
}

TEST(ui_vlist_keyboard_selection) {
  reset_globals();
  g_cfg.selection = true;
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  s.focus(g_list.scroller());
  s.key(Key::Down);  // no cursor yet: the first row
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[0,1)");
  s.key(Key::Down);
  s.key(Key::Down);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[2,3)");
  s.key(Key::Down, platform::ModShift);
  s.key(Key::Down, platform::ModShift);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[2,5)");
  s.key(Key::Up, platform::ModShift);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[2,4)");
#if IW_OS_MACOS
  u8 primary = platform::ModSuper;
#else
  u8 primary = platform::ModCtrl;
#endif
  // Ctrl moves the cursor only; Ctrl+Space toggles the cursor row.
  s.key(Key::Down, primary);
  s.key(Key::Down, primary);
  EXPECT_EQ(g_sel.get().cursor, 5);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[2,4)");
  s.key(Key::Space, primary);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[2,4) [5,6)");
  s.key(Key::Space);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[5,6)");
  // End and Home: the cursor row is rendered and scrolled into view in the frame of the key.
  s.key(Key::End);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[999,1000)");
  REQUIRE(row_el(s, 999));
  EXPECT_EQ(s.box(row_el(s, 999)).y1, p.y1);
  s.key(Key::Home);
  EXPECT_EQ(g_list.scroll_offset(), 0.0);
  // PageDown moves about a viewport (14 rows of 28 px), scrolling the cursor in at the bottom.
  s.key(Key::PageDown);
  u32 c = g_sel.get().cursor;
  EXPECT(c >= 12 && c <= 14);
  s.key(Key::PageDown);
  u32 c2 = g_sel.get().cursor;
  EXPECT(c2 >= 2 * 12 && c2 <= 2 * 14);
  REQUIRE(row_el(s, c2));
  EXPECT_EQ(s.box(row_el(s, c2)).y1, p.y1);
  s.key(Key::PageUp);
  EXPECT(g_sel.get().cursor < c2);
  // Ctrl+A selects every row; Enter activates the cursor row.
  s.key(Key::A, primary);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[0,1000)");
  s.key(Key::Enter);
  EXPECT_EQ(g_activated, g_sel.get().cursor);
}

TEST(ui_vlist_type_to_select) {
  reset_globals();
  g_cfg.selection = true;
  Screen s;
  route(s);
  s.mount(ListPage);
  s.focus(g_list.scroller());
  // Labels: "apple 0", "banana 1", "cherry 2", "apple 3"...
  type_text(s, "b");
  EXPECT_EQ(g_sel.get().cursor, 1);
  type_text(s, "b");  // the same letter again: the next one
  EXPECT_EQ(g_sel.get().cursor, 4);
  s.advance(1500);  // a second apart: a new search
  type_text(s, "ch");
  EXPECT_EQ(g_sel.get().cursor, 5);
  s.advance(1500);
  type_text(s, "cherry 50");
  EXPECT_EQ(g_sel.get().cursor, 50);
  s.advance(1500);
  // Far rows are rendered and scrolled into view.
  type_text(s, "banana 997");
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[997,998)");
  REQUIRE(row_el(s, 997));
  Rect b = s.box(row_el(s, 997)), p = port(s);
  EXPECT(b.y0 >= p.y0 && b.y1 <= p.y1);
}

TEST(ui_vlist_keys_scroll_without_a_selection) {
  reset_globals();
  Screen s;
  route(s);
  s.mount(ListPage);
  s.focus(g_list.scroller());
  s.key(Key::Down);
  EXPECT_EQ(g_list.scroll_offset(), 40.0);
  s.key(Key::PageDown);
  EXPECT_EQ(g_list.scroll_offset(), 40.0 + 350);
  s.key(Key::End);
  EXPECT(g_list.at_bottom());
  REQUIRE(row_el(s, 999));
  s.key(Key::Home);
  EXPECT_EQ(g_list.scroll_offset(), 0.0);
}

// keyboard = false: the keys and typing are the app's. They reach its handler on an ancestor
// unprevented, and one it leaves gets the scroll container's default (End scrolls, Space does not).
TEST(ui_vlist_keyboard_off_leaves_keys_to_the_app) {
  reset_globals();
  g_cfg.keyboard = false;
  u32 before = detail::g_vlist_keyboard_conflicts;
  Screen s;
  route(s);
  s.mount(ListPage);
  EXPECT_EQ(detail::g_vlist_keyboard_conflicts, before);  // no label: nothing to report
  s.focus(g_list.scroller());
  s.key(Key::Down);  // the app's
  s.key(Key::Space);
  EXPECT_EQ(g_app_keys, 2u);
  EXPECT_EQ(g_list.scroll_offset(), 0.0);
  s.key(Key::End);
  EXPECT_EQ(g_app_keys, 3u);
  EXPECT(g_list.at_bottom());
}

// The likely misuse of keyboard = false: a label, which only the list's typing reads. A debug log
// says once that it is ignored (release builds neither log nor count it), and typing selects
// nothing: the text reaches the app unprevented. The keys stay the app's and presses still select.
TEST(ui_vlist_label_without_keyboard_is_reported) {
  reset_globals();
  g_cfg.keyboard = false;
  g_cfg.selection = true;  // with a label
  u32 before = detail::g_vlist_keyboard_conflicts;
  Screen s;
  route(s);
  s.mount(ListPage);
#if IW_DEBUG
  EXPECT(detail::g_vlist_keyboard_conflicts > before);
#else
  EXPECT_EQ(detail::g_vlist_keyboard_conflicts, before);
#endif
  s.focus(g_list.scroller());
  s.key(Key::Down);
  type_text(s, "b");
  EXPECT_EQ(g_app_texts, 1u);
  EXPECT(g_sel.get().empty());
  click_row(s, 4);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[4,5)");
}

// App-owned selection (row_state): the rows show the app's marks, re-render only when theirs
// change, and leave input to the app (index_of maps targets to rows).
TEST(ui_vlist_row_state_is_the_apps_selection) {
  reset_globals();
  g_cfg.app_state = true;
  g_marks[2] = kRowStateSelected;
  g_marks[3] = kRowStateSelected | kRowStateCursor;
  Screen s;
  route(s);
  s.mount(ListPage);
  Element* sc = g_list.scroller();
  REQUIRE(sc);
  EXPECT_EQ(testing::role_of(sc), Role::ListBox);
  Element* r2 = row_el(s, 2);
  Element* r3 = row_el(s, 3);
  Element* r4 = row_el(s, 4);
  REQUIRE(r2 && r3 && r4);
  EXPECT(find_attr(r2, "data-state") && find_attr(r2, "data-state")->value == Str("selected"));
  EXPECT(!find_attr(r2, "data-cursor"));
  EXPECT(find_attr(r3, "data-cursor"));
  EXPECT(find_attr(r4, "aria-selected") && find_attr(r4, "aria-selected")->value == Str("false"));
  EXPECT(!find_attr(r4, "data-state"));
  // A new version renders only the rows whose bits changed, app bits included.
  g_marks[3] = 0;
  g_marks[4] = kRowStateSelected | kRowStateCursor;
  g_marks[7] = kRowStateApp;
  g_marks_version++;
  g_row_renders = 0;
  rerender(s);
  EXPECT_EQ(g_row_renders, 3u);
  EXPECT(!find_attr(r3, "data-state") && !find_attr(r3, "data-cursor"));
  EXPECT(find_attr(r4, "data-state") && find_attr(r4, "data-cursor"));
  // The same version renders nothing; nor does a version whose bits are all the same.
  g_row_renders = 0;
  rerender(s);
  g_marks_version++;
  rerender(s);
  EXPECT_EQ(g_row_renders, 0u);
  // Input is the app's: presses, keys and typing select nothing; a double click activates.
  s.focus(sc);
  click_row(s, 5);
  s.key(Key::Down);
  type_text(s, "b");
  EXPECT_EQ(g_row_renders, 0u);
  EXPECT(!find_attr(row_el(s, 5), "data-state"));
  V2 c6 = center(s.box(row_el(s, 6)));
  press_at(s, c6);
  press_at(s, c6, 0, MouseButton::Left, 2);
  EXPECT_EQ(g_activated, 6u);
  // index_of: an element in a row (the row itself or its text) maps to its index, others to none.
  EXPECT_EQ(g_list.index_of(row_el(s, 5)), 5u);
  EXPECT_EQ(g_list.index_of(row_el(s, 5)->first ? row_el(s, 5)->first : row_el(s, 5)), 5u);
  EXPECT_EQ(g_list.index_of(sc), kNoIndex);
  EXPECT_EQ(g_list.index_of(nullptr), kNoIndex);
  wheel_down(s, 10);
  u32 first = g_list.visible().start;
  REQUIRE(row_el(s, first + 1));
  EXPECT_EQ(g_list.index_of(row_el(s, first + 1)), first + 1);
}

// The likely misuse: a selection and row_state both. The selection wins, a debug log says so once
// (release builds neither log nor count it).
TEST(ui_vlist_row_state_with_a_selection_is_reported) {
  reset_globals();
  g_cfg.app_state = true;
  g_cfg.selection = true;
  g_marks[1] = kRowStateSelected;
  u32 before = detail::g_vlist_state_conflicts;
  Screen s;
  route(s);
  s.mount(ListPage);
#if IW_DEBUG
  EXPECT(detail::g_vlist_state_conflicts > before);
#else
  EXPECT_EQ(detail::g_vlist_state_conflicts, before);
  EXPECT_EQ(detail::g_vlist_state_conflicts, 0u);
#endif
  EXPECT(!find_attr(row_el(s, 1), "data-state"));  // the selection's state, not row_state's
  click_row(s, 4);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[4,5)");
#if !IW_DEBUG
  EXPECT_EQ(detail::g_vlist_state_conflicts, 0u);
#endif
}

// ---------------------------------------------------------------------------------------------
// Sticky group headers

static Element* sticky_slot() {
  Element* sc = g_list.scroller();
  Element* content = sc ? sc->first : nullptr;
  for (Element* c = content ? content->first : nullptr; c; c = c->next) {
    const Attr* a = find_attr(c, "data-slot");
    if (a && a->value == Str("virtual-list-sticky")) return c;
  }
  return nullptr;
}

static Element* sticky_copy() {
  Element* slot = sticky_slot();
  return slot ? slot->first : nullptr;
}

static Node* StatefulStickyList() {
  g_list = use_virtual_list();
  return VirtualList({.count = 100, .recycle = false, .row = [](u32 i) {
    auto initial = use_state(i);
    return div("h-7", fmt("Initial %u", initial.get()));
  }, .key = [](u32 i) -> u64 { return 200 + i; }, .row_height = 28, .classes = "h-40", .handle = g_list,
     .group_header = [](u32 i) { return i / 10 * 10; }});
}

TEST(ui_vlist_attachment_sticky_copy_uses_item_key) {
  Screen s;
  route(s);
  s.mount(StatefulStickyList);
  REQUIRE(sticky_copy());
  EXPECT_EQ(testing::text_content(sticky_copy()).str(), "Initial 0");
  g_list.scroll_to_index(16, ScrollAlign::Start);
  s.act();
  REQUIRE(sticky_copy());
  EXPECT_EQ(testing::text_content(sticky_copy()).str(), "Initial 10");
}

TEST(ui_vlist_sticky_group_headers) {
  reset_globals();
  g_cfg.groups = true;
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  // At the top the first group's header shows itself (and its copy over it).
  Element* copy = sticky_copy();
  REQUIRE(copy);
  EXPECT_EQ(testing::text_content(copy).str(), "Group 0");
  EXPECT_EQ(s.box(copy).y0, p.y0);
  // Row 15 at the top: group 1's header (row 10, above) stays pinned.
  g_list.scroll_to_offset(15 * 28);
  s.act();
  copy = sticky_copy();
  REQUIRE(copy);
  EXPECT_EQ(testing::text_content(copy).str(), "Group 1");
  EXPECT_EQ(s.box(copy).y0, p.y0);
  // Group 2's header (row 20) arriving pushes it up.
  g_list.scroll_to_offset(19 * 28 + 13);
  s.act();
  copy = sticky_copy();
  REQUIRE(copy);
  EXPECT_EQ(testing::text_content(copy).str(), "Group 1");
  EXPECT_EQ(s.box(copy).y0, p.y0 - 13);
  // Past it, group 2's header is pinned.
  g_list.scroll_to_offset(20 * 28 + 5);
  s.act();
  copy = sticky_copy();
  REQUIRE(copy);
  EXPECT_EQ(testing::text_content(copy).str(), "Group 2");
  EXPECT_EQ(s.box(copy).y0, p.y0);
  // The copy is hidden from assistive technology: one row of that name.
  EXPECT_EQ(s.query_all_by_text("Group 2").len, 2);
}

// Bringing a row into view (Start, Nearest) keeps it clear of its group's pinned header: the area
// under that header is the top of the viewport. Header rows, Center and End are as without groups.
TEST(ui_vlist_scroll_to_index_clears_the_pinned_header) {
  reset_globals();
  g_cfg.groups = true;
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  auto below_header = [&](u32 id) {
    Element* copy = sticky_copy();
    Element* row = row_el(s, id);
    return copy && row && s.box(copy).y0 == p.y0 && s.box(row).y0 == s.box(copy).y1;
  };
  // Row 15, partly under group 1's pinned header, comes out from under it; from below, it lands there too.
  g_list.scroll_to_offset(15 * 28 - 10);
  s.act();
  g_list.scroll_to_index(15, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 14.0 * 28);
  REQUIRE(sticky_copy());
  EXPECT_EQ(testing::text_content(sticky_copy()).str(), "Group 1");
  EXPECT(below_header(15));
  g_list.scroll_to_offset(30 * 28);
  s.act();
  g_list.scroll_to_index(15, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 14.0 * 28);
  EXPECT(below_header(15));
  // Start too; a row clear of the header stays where it is (Nearest).
  g_list.scroll_to_index(25, ScrollAlign::Start);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 24.0 * 28);
  EXPECT(below_header(25));
  g_list.scroll_to_index(26, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 24.0 * 28);
  // A header row is its own top, a row below the viewport aligns its bottom, Center and End use the
  // whole viewport.
  g_list.scroll_to_index(30, ScrollAlign::Start);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 30.0 * 28);
  g_list.scroll_to_offset(0);
  s.act();
  g_list.scroll_to_index(25, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 26.0 * 28 - 400);
  g_list.scroll_to_index(45, ScrollAlign::Center);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 45.0 * 28 + 14 - 200);
  g_list.scroll_to_index(45, ScrollAlign::End);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 46.0 * 28 - 400);
}

// The row right below the first header goes to the list's top, its padding included (as row 0 does),
// when the padding, the header and the row fit in the viewport together.
TEST(ui_vlist_scroll_to_index_below_the_first_header_shows_the_padding) {
  reset_globals();
  g_cfg.groups = true;
  g_cfg.padding_top = 4;
  Screen s;
  route(s);
  s.mount(ListPage);
  g_list.scroll_to_offset(300);
  s.act();
  g_list.scroll_to_index(1, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 0.0);
  g_list.scroll_to_index(2, ScrollAlign::Start);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 4.0 + 28);
}

// When they do not fit, that row comes into view as the others do: under the pinned header (Start,
// Nearest from below), its bottom at the viewport's (Nearest from above), not hidden at offset 0.
TEST(ui_vlist_scroll_to_index_below_the_first_header_without_room_for_the_padding) {
  reset_globals();
  g_cfg.groups = true;
  g_cfg.padding_top = 36;
  g_cfg.classes = "h-[64px] w-[300px]";
  Screen s;
  route(s);
  s.mount(ListPage);
  Rect p = port(s);
  auto shown = [&] {
    Element* copy = sticky_copy();
    Element* row = row_el(s, 1);
    return copy && row && s.box(row).y0 >= s.box(copy).y1 && s.box(row).y1 <= p.y1;
  };
  // Row 1 spans 64 to 92 of the content (36 of padding, then the 28 of row 0, the pinned header).
  g_list.scroll_to_index(1, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 92.0 - 64);
  EXPECT(shown());
  g_list.scroll_to_index(1, ScrollAlign::Start);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 36.0);
  EXPECT(shown());
  g_list.scroll_to_offset(300);
  s.act();
  g_list.scroll_to_index(1, ScrollAlign::Nearest);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 36.0);
  EXPECT(shown());
}

// ---------------------------------------------------------------------------------------------
// Precision: a million rows of 28 px are 28 million px (f32 resolves 2 px there)

TEST(ui_vlist_end_of_a_million_rows_is_exact) {
  reset_globals();
  g_cfg.count = 1000000;
  Screen s;
  route(s);
  s.mount(ListPage);
  Element* sc = g_list.scroller();
  REQUIRE(sc);
  Rect p = port(s);
  g_list.scroll_to_index(999999, ScrollAlign::End);
  s.act();
  EXPECT_EQ(g_list.scroll_offset(), 28000000.0 - 400);
  EXPECT_EQ(sc->scroll().y, kVirtualDomLimit - 400);  // the scrollbar's thumb at its end
  REQUIRE(row_el(s, 999999));
  EXPECT_EQ(s.box(row_el(s, 999999)).y1, p.y1);
  EXPECT_EQ(s.box(row_el(s, 999990)).y0, p.y1 - 10 * 28);
  // The wheel scrolls real px there: a notch up shows the rows a notch above.
  f32 notch = notch_px();
  s.wheel(sc, {0, 1});
  EXPECT_EQ(g_list.scroll_offset(), 28000000.0 - 400 - notch);
  EXPECT_EQ(s.box(row_el(s, 999999)).y1, p.y1 + notch);
  // Every row of the viewport lands within 1/64 px of its exact position, anywhere in the list.
  const u32 targets[] = {123457u, 500001u, 777777u, 999000u};
  for (u32 target : targets) {
    g_list.scroll_to_index(target, ScrollAlign::Start);
    s.act();
    for (u32 k = 0; k < 14; k++) {
      Element* el = row_el(s, target + k);
      REQUIRE(el);
      EXPECT_NEAR(s.box(el).y0, p.y0 + 28.0f * k, 1.0 / 64);
    }
  }
  // The scrollbar maps the DOM's range onto the list's: dragging the thumb to the middle shows the
  // middle rows.
  sc->set_scroll({sc->scroll().x, (kVirtualDomLimit - 400) * 0.5f});
  scroll_to(sc, {0, (kVirtualDomLimit - 400) * 0.5f + 1});
  s.act();
  u32 mid = g_list.visible().start;
  EXPECT(mid > 499000 && mid < 501000);
  REQUIRE(row_el(s, mid));
}

// The scroller's own padding (p-1: 4 px above and below) is in the list's content height once: the
// DOM's scroll range ends where the list's does, with the last row 4 px above the bottom, in a list
// within the DOM's range and in one scaled into it.
TEST(ui_vlist_scroller_padding_ends_the_scroll_range_at_the_last_row) {
  const u32 counts[] = {100, 100000};
  for (u32 count : counts) {
    reset_globals();
    g_cfg.count = count;
    g_cfg.classes = "h-[400px] w-[300px] p-1";
    Screen s;
    route(s);
    s.mount(ListPage);
    Element* sc = g_list.scroller();
    REQUIRE(sc);
    Rect p = port(s);
    f64 end = 28.0 * count + 8 - 400;
    EXPECT_EQ(g_list.content_height(), 28.0 * count + 8);
    EXPECT_EQ(g_list.scroll_max(), end);
    EXPECT_EQ(scroll_max(sc).y, count == 100 ? (f32)end : kVirtualDomLimit + 8 - 400);
    // The scrollbar's thumb dragged to its end, then the wheel further down: nothing past the last row.
    scroll_to(sc, {0, scroll_max(sc).y});
    s.act();
    EXPECT_NEAR(g_list.scroll_offset(), end, 1e-6);
    REQUIRE(row_el(s, count - 1));
    EXPECT_NEAR(s.box(row_el(s, count - 1)).y1, p.y1 - 4, 1.0 / 64);
    s.wheel(sc, {0, -3});
    EXPECT_NEAR(g_list.scroll_offset(), end, 1e-6);
    EXPECT_EQ(sc->scroll().y, scroll_max(sc).y);
    REQUIRE(row_el(s, count - 1));
    EXPECT_NEAR(s.box(row_el(s, count - 1)).y1, p.y1 - 4, 1.0 / 64);
    // And the first row 4 px below the top at the start.
    scroll_to(sc, {0, 0});
    s.act();
    EXPECT_EQ(g_list.scroll_offset(), 0.0);
    REQUIRE(row_el(s, 0));
    EXPECT_EQ(s.box(row_el(s, 0)).y0, p.y0 + 4);
  }
}

// The app removed the last row without giving the selection the new count: the list clamps the
// anchor and the cursor before keys and clicks use them.
TEST(ui_vlist_rows_removed_at_the_end_clamp_the_selection) {
  reset_globals();
  g_cfg.count = 10;
  g_cfg.selection = true;
  Screen s;
  route(s);
  s.mount(ListPage);
  click_row(s, 9);
  EXPECT_EQ(g_sel.get().cursor, 9);
  g_sel.update([](Selection& x) { x.splice(9, 1, 0); });
  g_cfg.count = 9;
  rerender(s);
  s.focus(g_list.scroller());
  s.key(Key::Down);  // from the last row (8 now), not from nowhere (row 0)
  EXPECT_EQ(g_sel.get().cursor, 8);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[8,9)");
  // Shift+click extends from the clamped anchor, within the 9 rows.
  click_row(s, 3, platform::ModShift);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[3,9)");
  EXPECT_EQ(g_sel.get().size(), 6);
  // A splice with the count clamps right away.
  g_sel.update([](Selection& x) {
    x.select(8);
    x.splice(7, 2, 0, 7);
  });
  EXPECT_EQ(g_sel.get().anchor, 6);
  EXPECT_EQ(g_sel.get().cursor, 6);
}

// ---------------------------------------------------------------------------------------------
// The table

static const TableColumn kTestColumns[] = {
    {.title = "Name", .width = 200, .sortable = true},
    {.title = "Size", .width = 100, .min_width = 60, .sortable = true, .align_end = true},
    {.title = "Kind", .width = 150},
};
static u32 g_sorted = kNoIndex;
static u32 g_resized = kNoIndex;
static f32 g_resized_w = 0;
static SortDirection g_dir = SortDirection::None;

static Node* TablePage() {
  g_tick = use_state<u32>(0);
  VirtualListHandle h = use_virtual_list();
  g_list = h;
  StateHandle<Selection> sel = use_selection();
  g_sel = sel;
  VirtualTableProps p;
  p.columns = Slice<const TableColumn>(kTestColumns, 3);
  p.count = g_cfg.count;
  p.cell = [](u32 r, u32 c) -> Node* {
    if (c == 0) return txt("", fmt("file %u", r));
    if (c == 1) return txt("", fmt("%u KB", r * 3));
    return txt("", "Text");
  };
  p.handle = h;
  p.selection = sel;
  p.sort_column = 0;
  p.sort_direction = g_dir;
  p.on_sort = [](u32 c) { g_sorted = c; };
  p.on_resize = [](u32 c, f32 w) {
    g_resized = c;
    g_resized_w = w;
  };
  p.on_scroll = [] { on_scroll_hook(); };
  p.classes = "h-[300px] w-[300px]";
  p.aria_label = "Files";
  return div("p-0", VirtualTable(p));
}

TEST(ui_vlist_table_header_sorting_and_rows) {
  reset_globals();
  g_sorted = kNoIndex;
  g_dir = SortDirection::Ascending;
  Screen s;
  route(s);
  s.mount(TablePage);
  Element* grid = s.get_by_role(Role::Grid, "Files");
  REQUIRE(grid);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  EXPECT(find_attr(heads[0], "aria-sort") && find_attr(heads[0], "aria-sort")->value == Str("ascending"));
  EXPECT(find_attr(heads[1], "aria-sort") && find_attr(heads[1], "aria-sort")->value == Str("none"));
  EXPECT(!find_attr(heads[2], "aria-sort"));
  // Column widths: header cells and row cells alike.
  EXPECT_EQ(s.box(heads[0]).w(), 200.0f);
  EXPECT_EQ(s.box(heads[1]).w(), 100.0f);
  Element* cell = s.get_by_text("file 3");
  REQUIRE(cell);
  EXPECT_EQ(s.box(cell).w(), 200.0f);
  // 37 px rows under a 41 px header (h-10 and a border).
  Element* row = cell->parent;
  EXPECT_EQ(testing::role_of(row), Role::Row);
  EXPECT_EQ(s.box(row).h(), 37.0f);
  EXPECT_EQ(s.box(row).y0, s.box(heads[0]).y1 + 1 + 3 * 37);
  // A click on a sortable header sorts (the app does: on_sort) and leaves the focus where it was.
  s.focus(g_list.scroller());
  s.click(heads[1]);
  EXPECT_EQ(g_sorted, 1);
  EXPECT_EQ(s.doc.focus, g_list.scroller());
  // Sortable headers are in the tab order: Enter and Space sort.
  g_sorted = kNoIndex;
  s.focus(heads[0]);
  s.key(Key::Enter);
  EXPECT_EQ(g_sorted, 0);
  g_sorted = kNoIndex;
  s.key(Key::Space);
  EXPECT_EQ(g_sorted, 0);
  // Rows select like a list's.
  s.click(cell);
  EXPECT_EQ(ranges_of(g_sel.get()).str(), "[3,4)");
  EXPECT(find_attr(row, "data-state"));
}

TEST(ui_vlist_table_header_follows_horizontal_scroll) {
  reset_globals();
  Screen s;
  route(s);
  s.mount(TablePage);
  Element* sc = g_list.scroller();
  REQUIRE(sc);
  // Columns are 450 px wide in a 300 px table: the rows scroll horizontally, the header follows.
  EXPECT_EQ(sc->scroll_size().x, 450.0f);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  f32 x = s.box(heads[1]).x0;
  Element* cell = s.get_by_text("3 KB");
  REQUIRE(cell);
  EXPECT_EQ(s.box(cell).x0, x);
  scroll_to(sc, {120, 0});
  s.act();
  EXPECT_EQ(s.box(heads[1]).x0, x - 120);
  EXPECT_EQ(s.box(cell).x0, x - 120);
}

TEST(ui_vlist_table_column_resize) {
  reset_globals();
  g_resized = kNoIndex;
  g_sorted = kNoIndex;
  Screen s;
  route(s);
  s.mount(TablePage);
  Element* grip = s.get_by_role(Role::Separator, "Resize Name");
  REQUIRE(grip);
  Element* cell = s.get_by_text("file 2");
  REQUIRE(cell);
  // Different column widths do not create different class sets.
  REQUIRE(cell->next && cell->next->next);
  EXPECT_EQ(cell->class_set, cell->next->next->class_set);
  V2 at = center(s.box(grip));
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + 30, at.y});
  s.pointer_move({at.x + 50, at.y});
  EXPECT_EQ(s.box(cell).w(), 250.0f);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  EXPECT_EQ(s.box(heads[0]).w(), 250.0f);
  EXPECT_EQ(g_resized, kNoIndex);  // reported when the drag ends
  s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at.x + 50, at.y}});
  s.act();
  EXPECT_EQ(g_resized, 0);
  EXPECT_EQ(g_resized_w, 250.0f);
  EXPECT_EQ(g_sorted, kNoIndex);  // releasing the edge did not sort
  // Not below the column's minimum (its edge scrolled into view first).
  scroll_to(g_list.scroller(), {150, 0});
  s.act();
  Element* grip1 = s.get_by_role(Role::Separator, "Resize Size");
  REQUIRE(grip1);
  V2 at1 = center(s.box(grip1));
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at1});
  s.pointer_move({at1.x - 500, at1.y});
  s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at1.x - 500, at1.y}});
  s.act();
  EXPECT_EQ(s.box(heads[1]).w(), 60.0f);
  EXPECT_EQ(g_resized_w, 60.0f);
}

// A fill column takes the width the others leave; on_scroll reports the rows' scrolling; row_state
// marks table rows like list rows.
static const TableColumn kFillColumns[] = {
    {.title = "Name", .width = 120, .min_width = 120, .resizable = false, .fill = true, .head_classes = "h-8"},
    {.title = "Size", .width = 100, .align_end = true, .head_classes = "h-8 text-xs"},
};

static Node* FillTablePage() {
  g_tick = use_state<u32>(0);
  VirtualListHandle h = use_virtual_list();
  g_list = h;
  VirtualTableProps p;
  p.columns = Slice<const TableColumn>(kFillColumns, 2);
  p.count = g_cfg.count;
  p.cell = [](u32 r, u32 c) -> Node* { return txt("", c ? fmt("%u KB", r) : fmt("file %u", r)); };
  p.handle = h;
  p.row_state = [](u32 r) -> u32 { return r < 1000 ? g_marks[r] : 0; };
  p.row_state_version = g_marks_version;
  p.multiple = g_cfg.multiple;
  p.on_scroll = [] { on_scroll_hook(); };
  p.classes = g_cfg.classes;
  p.aria_label = "Files";
  return div("p-0", VirtualTable(p));
}

TEST(ui_vlist_table_fill_column_on_scroll_and_row_state) {
  reset_globals();
  g_marks[1] = kRowStateSelected;
  Screen s;
  route(s);
  s.mount(FillTablePage);
  EXPECT(s.get_by_role(Role::Grid, "Files"));
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 2);
  Element* name = s.get_by_text("file 1");
  REQUIRE(name);
  // 300 px wide: the name column fills what the 100 px size column leaves, header and rows alike.
  EXPECT_EQ(s.box(heads[0]).w(), 200.0f);
  EXPECT_EQ(s.box(name).w(), 200.0f);
  EXPECT_EQ(s.box(heads[1]).x0, 200.0f);
  EXPECT_EQ(s.box(heads[0]).h(), 32.0f);  // head_classes: h-8 over the component's h-10
  EXPECT(find_attr(heads[1], "aria-sort") == nullptr);
  EXPECT_EQ(g_list.scroller()->scroll_size().x, 300.0f);  // no horizontal scrolling
  // Narrower than the columns: the fill column keeps its width (its minimum), the rows scroll.
  g_cfg.classes = "h-[300px] w-[180px]";
  rerender(s);
  EXPECT_EQ(s.box(heads[0]).w(), 120.0f);
  EXPECT_EQ(g_list.scroller()->scroll_size().x, 220.0f);
  // row_state marks the row.
  Element* row = name->parent;
  EXPECT_EQ(testing::role_of(row), Role::Row);
  EXPECT(find_attr(row, "data-state") && find_attr(row, "data-state")->value == Str("selected"));
  EXPECT_EQ(g_list.index_of(name), 1u);
  EXPECT_EQ(g_list.index_of(heads[0]), kNoIndex);
  // on_scroll: once per scroll.
  u32 calls = g_scroll_calls;
  wheel_down(s, 1);
  EXPECT(g_scroll_calls > calls);
}

// on_scroll may unmount the list (the app closes the view it scrolled), from a wheel scroll, a
// clamp of the horizontal offset by the layout, or a handle call: it is delivered after the
// dispatch and the layout effects unwound (ASan in debug builds), at the start of the next frame.
TEST(ui_vlist_on_scroll_may_unmount_the_list) {
  reset_globals();
  {
    Screen s;
    route(s);
    s.mount(ListPage);
    VirtualListHandle h = g_list;
    g_unmount_on_scroll = &s;
    wheel_down(s, 1);  // the events module's scrolling: a Scroll event on the scroller
    EXPECT_EQ(g_scroll_calls, 1u);
    EXPECT(!h.alive());
  }
  reset_globals();
  g_cfg.classes = "h-[300px] w-[180px]";
  {
    Screen s;
    route(s);
    s.mount(FillTablePage);
    Element* sc = g_list.scroller();
    REQUIRE(sc);
    scroll_to(sc, {40, 0});
    s.act();
    EXPECT_EQ(g_scroll_calls, 1u);
    // Wider: the layout clamps the horizontal offset (the table's layout effect sees it).
    g_unmount_on_scroll = &s;
    g_cfg.classes = "h-[300px] w-[200px]";
    rerender(s);
    EXPECT_EQ(g_scroll_calls, 2u);
    EXPECT(!g_list.alive());
  }
  reset_globals();
  {
    Screen s;
    route(s);
    s.mount(ListPage);
    VirtualListHandle h = g_list;
    g_unmount_on_scroll = &s;
    h.scroll_to_offset(500);
    EXPECT_EQ(g_scroll_calls, 0u);  // not from the call
    EXPECT_EQ(h.scroll_offset(), 500.0);
    s.act();
    EXPECT_EQ(g_scroll_calls, 1u);
    EXPECT(!h.alive());
    h.scroll_to_offset(800);  // the handle of an unmounted list does nothing
    h.scroll_to_index(10);
    s.act();
    EXPECT_EQ(g_scroll_calls, 1u);
  }
  reset_globals();
  {
    Screen s;
    route(s);
    s.mount(ListPage);
    g_unmount_on_scroll = &s;
    g_list.scroll_to_index(300);
    s.act();
    EXPECT_EQ(g_scroll_calls, 1u);
    EXPECT(!g_list.alive());
  }
}

// A list hidden while the component holding its handle stays: a scroll through the handle only
// moves the offset the list starts from when shown again; nothing is told until then.
static bool g_hide_list = false;

static Node* HiddenChild() {
  // State of this render (its arena) that the callbacks point into.
  u32* seen = alloc<u32>(1);
  *seen = 0;
  VirtualListProps p;
  p.count = 1000;
  p.row = [](u32 i) { return TestRow(i); };
  p.row_height = 28;
  p.classes = "h-[400px] w-[300px]";
  p.handle = g_list;
  p.on_visible = [seen](IndexRange r) {
    (*seen)++;
    g_visible_calls++;
    g_visible_seen = r;
  };
  p.on_scroll = [seen] {
    (*seen)++;
    on_scroll_hook();
  };
  return VirtualList(p);
}

static Node* HiddenHostPage() {
  g_tick = use_state<u32>(0);
  VirtualListHandle h = use_virtual_list();
  g_list = h;
  return div("p-0", g_hide_list ? nullptr : component(HiddenChild));
}

TEST(ui_vlist_handle_of_a_hidden_list_keeps_the_offset) {
  reset_globals();
  g_hide_list = false;
  Screen s;
  route(s);
  s.mount(HiddenHostPage);
  REQUIRE(g_list.scroller());
  u32 visible = g_visible_calls, scrolls = g_scroll_calls;
  EXPECT(visible >= 1);
  g_hide_list = true;
  rerender(s);
  EXPECT(!g_list.scroller());
  g_list.scroll_to_offset(500);
  EXPECT_EQ(g_list.scroll_offset(), 500.0);
  s.act();
  EXPECT_EQ(g_visible_calls, visible);
  EXPECT_EQ(g_scroll_calls, scrolls);
  // Shown again: it starts there, and tells it once.
  g_hide_list = false;
  rerender(s);
  REQUIRE(g_list.scroller());
  EXPECT_EQ(g_list.scroll_offset(), 500.0);
  EXPECT_EQ(g_list.scroller()->scroll().y, 500.0f);
  EXPECT_EQ(g_list.visible().start, 500u / 28u);
  EXPECT_EQ(g_visible_calls, visible + 1);
  EXPECT_EQ(g_visible_seen, g_list.visible());
  EXPECT_EQ(g_scroll_calls, scrolls + 1);
  g_hide_list = false;
}

// on_scroll is told exactly once per change of the offsets it can read, and not for scrolls that
// move nothing.
TEST(ui_vlist_on_scroll_once_per_change) {
  reset_globals();
  Screen s;
  route(s);
  s.mount(ListPage);
  EXPECT_EQ(g_scroll_calls, 0u);  // mounting scrolls nothing
  s.focus(g_list.scroller());
  s.key(Key::Home);
  s.key(Key::Up);
  s.key(Key::PageUp);
  EXPECT_EQ(g_scroll_calls, 0u);  // at the top already
  wheel_down(s, 1);
  EXPECT_EQ(g_scroll_calls, 1u);
  g_list.scroll_to_offset(g_list.scroll_offset());
  s.act();
  EXPECT_EQ(g_scroll_calls, 1u);
  g_list.scroll_to_offset(1000);
  s.act();
  EXPECT_EQ(g_scroll_calls, 2u);
  s.key(Key::End);
  EXPECT_EQ(g_scroll_calls, 3u);
  s.key(Key::End);
  s.key(Key::Down);
  EXPECT_EQ(g_scroll_calls, 3u);  // at the end already
}

// The layout clamps the horizontal offset when the viewport widens or the columns narrow (no
// scroll event): on_scroll is told once, and the header follows.
TEST(ui_vlist_table_on_scroll_reports_layout_clamps) {
  reset_globals();
  g_cfg.classes = "h-[300px] w-[180px]";
  {
    Screen s;
    route(s);
    s.mount(FillTablePage);
    Element* sc = g_list.scroller();
    REQUIRE(sc);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 2);
    EXPECT_EQ(sc->scroll_size().x, 220.0f);
    scroll_to(sc, {40, 0});
    s.act();
    EXPECT_EQ(g_scroll_calls, 1u);
    EXPECT_EQ(s.box(heads[1]).x0, 80.0f);
    g_cfg.classes = "h-[300px] w-[200px]";
    rerender(s);
    EXPECT_EQ(sc->scroll().x, 20.0f);
    EXPECT_EQ(g_scroll_calls, 2u);
    EXPECT_EQ(s.box(heads[1]).x0, 100.0f);
  }
  reset_globals();
  {
    Screen s;
    route(s);
    s.mount(TablePage);
    Element* sc = g_list.scroller();
    REQUIRE(sc);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    scroll_to(sc, {150, 0});  // the end: 450 px of columns in 300
    s.act();
    EXPECT_EQ(g_scroll_calls, 1u);
    Element* grip = s.get_by_role(Role::Separator, "Resize Kind");
    REQUIRE(grip);
    V2 at = center(s.box(grip));
    s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
    s.act();
    s.pointer_move({at.x - 100, at.y});
    s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at.x - 100, at.y}});
    s.act();
    EXPECT_EQ(s.box(heads[2]).w(), 50.0f);
    EXPECT_EQ(sc->scroll().x, 50.0f);
    EXPECT_EQ(g_scroll_calls, 2u);
    EXPECT_EQ(s.box(heads[2]).x0, 250.0f);
  }
}

// row_state is asked for the rows coming in: not again for rows it answered while the callback,
// the rows and row_state_version are the same.
TEST(ui_vlist_row_state_is_asked_for_rows_coming_in) {
  reset_globals();
  g_cfg.app_state = true;
  g_cfg.overscan = 0;
  Screen s;
  route(s);
  s.mount(ListPage);
  REQUIRE(g_list.rendered().count() > 0);
  // A prop of the list that is not the rows' (its classes): no row asked.
  g_state_calls = 0;
  g_cfg.classes = "h-[400px] w-[320px]";
  rerender(s);
  EXPECT_EQ(g_state_calls, 0u);
  // Rows scrolled in: only they are asked.
  IndexRange before = g_list.rendered();
  g_state_calls = 0;
  g_list.scroll_to_offset(140);
  s.act();
  IndexRange after = g_list.rendered();
  u32 incoming = 0;
  for (u32 i = after.start; i < after.end; i++) incoming += before.contains(i) ? 0 : 1;
  EXPECT(incoming >= 1 && incoming < after.count());
  EXPECT_EQ(g_state_calls, incoming);
  // A new version: every rendered row is asked.
  g_state_calls = 0;
  g_marks_version++;
  rerender(s);
  EXPECT_EQ(g_state_calls, g_list.rendered().count());
}

// With row_state, `multiple` declares a multiple selection: aria-multiselectable.
TEST(ui_vlist_row_state_declares_multiple_selection) {
  reset_globals();
  g_cfg.app_state = true;
  {
    Screen s;
    route(s);
    s.mount(ListPage);
    EXPECT(!find_attr(g_list.scroller(), "aria-multiselectable"));
  }
  g_cfg.multiple = true;
  {
    Screen s;
    route(s);
    s.mount(ListPage);
    const Attr* a = find_attr(g_list.scroller(), "aria-multiselectable");
    EXPECT(a && a->value == Str("true"));
  }
  {
    Screen s;
    route(s);
    s.mount(FillTablePage);
    Element* grid = s.get_by_role(Role::Grid, "Files");
    REQUIRE(grid);
    const Attr* a = find_attr(grid, "aria-multiselectable");
    EXPECT(a && a->value == Str("true"));
  }
}

// Resizing next to a fill column, limits, and widths the app gives.
static TableColumn g_resize_cols[3];
static u32 g_resize_n = 0;
static u32 g_resize_c[8];
static f32 g_resize_w[8];
static Str g_resize_classes;
static Str g_resize_dir;  // the page's dir attribute ("rtl"); empty: none
static u32 g_resize_count = 100;

static void reset_resize_cols() {
  g_resize_cols[0] = {.title = "Name", .width = 120, .min_width = 120, .fill = true};
  g_resize_cols[1] = {.title = "Type", .width = 100, .min_width = 60};
  g_resize_cols[2] = {.title = "Size", .width = 100, .min_width = 60, .max_width = 300};
  g_resize_n = 0;
  g_resize_classes = "h-[300px] w-[600px]";
  g_resize_dir = {};
  g_resize_count = 100;
}

static Node* ResizeTablePage() {
  g_tick = use_state<u32>(0);
  VirtualListHandle h = use_virtual_list();
  g_list = h;
  VirtualTableProps p;
  p.columns = Slice<const TableColumn>(g_resize_cols, 3);
  p.count = g_resize_count;
  p.cell = [](u32 r, u32 c) -> Node* { return txt("", fmt("%u.%u", r, c)); };
  p.handle = h;
  p.on_resize = [](u32 c, f32 w) {
    if (g_resize_n >= 8) return;
    g_resize_c[g_resize_n] = c;
    g_resize_w[g_resize_n++] = w;
  };
  p.classes = g_resize_classes;
  p.aria_label = "Columns";
  p.on_scroll = [] { on_scroll_hook(); };
  Node* page = div("p-0", VirtualTable(p));
  if (g_resize_dir.len()) page->attr("dir", g_resize_dir);
  return page;
}

static void drag_grip(Screen& s, Str label, f32 dx) {
  Element* grip = s.get_by_role(Role::Separator, label);
  if (!grip) {
    test::fail(__FILE__, __LINE__, "no grip %.*s", (int)label.len(), label.ptr);
    return;
  }
  V2 at = center(s.box(grip));
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + dx, at.y});
  s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at.x + dx, at.y}});
  s.act();
}

// The dragged edge follows the pointer: a fill column before it keeps the width it showed (it gave
// the spare width back otherwise and the edge stayed); a fill column's own edge follows down to
// the width that fills the table.
TEST(ui_vlist_table_resize_moves_the_dragged_edge) {
  reset_globals();
  reset_resize_cols();
  Screen s;
  route(s);
  s.mount(ResizeTablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  EXPECT_EQ(s.box(heads[0]).w(), 400.0f);  // Name fills what 200 px of columns leave of 600
  Element* type_grip = s.get_by_role(Role::Separator, "Resize Type");
  Element* name_grip = s.get_by_role(Role::Separator, "Resize Name");
  REQUIRE(type_grip && name_grip);
  EXPECT_EQ(s.box(type_grip).x1, 500.0f);
  drag_grip(s, "Resize Type", 40);
  EXPECT_EQ(s.box(heads[1]).w(), 140.0f);
  EXPECT_EQ(s.box(heads[0]).w(), 400.0f);
  EXPECT_EQ(s.box(type_grip).x1, 540.0f);
  // on_resize: the fill column's width as it showed, then the dragged column's.
  REQUIRE_EQ(g_resize_n, 2u);
  EXPECT_EQ(g_resize_c[0], 0u);
  EXPECT_EQ(g_resize_w[0], 400.0f);
  EXPECT_EQ(g_resize_c[1], 1u);
  EXPECT_EQ(g_resize_w[1], 140.0f);
  // The fill column's own edge.
  drag_grip(s, "Resize Name", 40);
  EXPECT_EQ(s.box(heads[0]).w(), 440.0f);
  EXPECT_EQ(s.box(name_grip).x1, 440.0f);
  EXPECT_EQ(s.box(type_grip).x1, 580.0f);
  // Not below the width that fills the table: 600 less the 240 px of the others.
  drag_grip(s, "Resize Name", -200);
  EXPECT_EQ(s.box(heads[0]).w(), 360.0f);
  EXPECT_EQ(s.box(name_grip).x1, 360.0f);
  EXPECT_EQ(g_resize_c[g_resize_n - 1], 0u);
  EXPECT_EQ(g_resize_w[g_resize_n - 1], 360.0f);
}

// max_width bounds a drag; a width the app gives (an accepted width, a reset) replaces the table's
// within the limits, and the same one again leaves a drag's width alone.
TEST(ui_vlist_table_column_limits_and_given_widths) {
  reset_globals();
  reset_resize_cols();
  // Name fills up to 200 px: the columns end at x 400 of 900, so Size's edge has room to go before
  // it reaches the visible edge.
  g_resize_cols[0].max_width = 200;
  g_resize_classes = "h-[300px] w-[900px]";
  Screen s;
  route(s);
  s.mount(ResizeTablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  EXPECT_EQ(s.box(heads[2]).x1, 400.0f);
  drag_grip(s, "Resize Size", 500);
  EXPECT_EQ(s.box(heads[2]).w(), 300.0f);
  EXPECT_EQ(g_resize_w[g_resize_n - 1], 300.0f);
  g_resize_cols[2].width = 150;
  rerender(s);
  EXPECT_EQ(s.box(heads[2]).w(), 150.0f);
  g_resize_cols[1].width = 20;
  rerender(s);
  EXPECT_EQ(s.box(heads[1]).w(), 60.0f);
  g_resize_cols[2].width = 900;
  rerender(s);
  EXPECT_EQ(s.box(heads[2]).w(), 300.0f);
  drag_grip(s, "Resize Type", 10);
  EXPECT_EQ(s.box(heads[1]).w(), 70.0f);
  rerender(s);
  EXPECT_EQ(s.box(heads[1]).w(), 70.0f);
}

// Fewer rows clamp the vertical offset and a wider viewport the horizontal one in the same frame:
// one on_scroll.
TEST(ui_vlist_on_scroll_coalesces_a_frame) {
  reset_globals();
  g_cfg.classes = "h-[300px] w-[180px]";
  Screen s;
  route(s);
  s.mount(FillTablePage);
  Element* sc = g_list.scroller();
  REQUIRE(sc);
  scroll_to(sc, {40, 0});
  s.act();
  g_list.scroll_to_offset(5000);
  s.act();
  EXPECT_EQ(g_scroll_calls, 2u);
  g_cfg.count = 20;
  g_cfg.classes = "h-[300px] w-[200px]";
  rerender(s);
  EXPECT_EQ(sc->scroll().x, 20.0f);
  EXPECT(g_list.scroll_offset() < 5000.0);
  EXPECT_EQ(g_scroll_calls, 3u);
  // Changes between two frames: a burst of wheel input, several handle calls in one handler.
  g_cfg.count = 1000;
  rerender(s);
  g_list.scroll_to_offset(0);
  s.act();
  u32 calls = g_scroll_calls;
  V2 at = center(s.box(sc));
  for (u32 i = 0; i < 3; i++) s.rt.input({.kind = EventKind::Wheel, .pos = at, .wheel = {0, -1}});
  EXPECT_EQ(g_scroll_calls, calls);
  s.act();
  EXPECT_EQ(g_scroll_calls, calls + 1);
  EXPECT_NEAR(g_list.scroll_offset(), 3 * notch_px(), 0.5);
  g_list.scroll_to_offset(400);
  g_list.scroll_to_index(30, ScrollAlign::Start);
  g_list.scroll_by(10);
  s.act();
  EXPECT_EQ(g_scroll_calls, calls + 2);
}

// Positional initializers keep their meaning: max_width comes after the members before it.
TEST(ui_vlist_table_column_positional_initializer) {
  TableColumn c{"ID", 160, 48, true, false};
  EXPECT(c.sortable);
  EXPECT(!c.resizable);
  EXPECT_EQ(c.max_width, 0.0f);
}

// A narrower column moves its edge left: the fill column before it keeps its width.
TEST(ui_vlist_table_shrinking_a_column_moves_its_edge) {
  reset_globals();
  reset_resize_cols();
  Screen s;
  route(s);
  s.mount(ResizeTablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  Element* type_grip = s.get_by_role(Role::Separator, "Resize Type");
  REQUIRE(type_grip);
  EXPECT_EQ(s.box(type_grip).x1, 500.0f);
  drag_grip(s, "Resize Type", -40);
  EXPECT_EQ(s.box(heads[1]).w(), 60.0f);
  EXPECT_EQ(s.box(heads[0]).w(), 400.0f);
  EXPECT_EQ(s.box(type_grip).x1, 460.0f);
  Element* cell = s.get_by_text("0.0");
  REQUIRE(cell);
  EXPECT_EQ(s.box(cell).w(), 400.0f);
  REQUIRE(g_resize_n >= 1u);
  EXPECT_EQ(g_resize_c[g_resize_n - 1], 1u);
  EXPECT_EQ(g_resize_w[g_resize_n - 1], 60.0f);
}

// A fill column's max_width bounds what it fills and its own drag, also against the floor.
TEST(ui_vlist_table_fill_column_max_width) {
  reset_globals();
  reset_resize_cols();
  g_resize_cols[0].max_width = 1200;
  g_resize_classes = "h-[300px] w-[1800px]";
  Screen s;
  route(s);
  s.mount(ResizeTablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  Element* cell = s.get_by_text("0.0");
  REQUIRE(cell);
  EXPECT_EQ(s.box(heads[0]).w(), 1200.0f);
  EXPECT_EQ(s.box(cell).w(), 1200.0f);
  drag_grip(s, "Resize Name", -10);
  EXPECT_EQ(s.box(heads[0]).w(), 1200.0f);
  REQUIRE(g_resize_n >= 1u);
  EXPECT_EQ(g_resize_c[g_resize_n - 1], 0u);
  EXPECT_EQ(g_resize_w[g_resize_n - 1], 1200.0f);
  for (u32 i = 0; i < g_resize_n; i++) EXPECT(g_resize_w[i] <= 1200.0f);
}

// Limits changed in place clamp the width; a width that is not a number counts as the minimum
// once, not on every render.
TEST(ui_vlist_table_limits_and_nonfinite_widths) {
  reset_globals();
  reset_resize_cols();
  g_resize_cols[2].width = 300;
  g_resize_cols[2].max_width = 400;
  g_resize_cols[1].width = __builtin_nanf("");
  Screen s;
  route(s);
  s.mount(ResizeTablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  EXPECT_EQ(s.box(heads[2]).w(), 300.0f);
  EXPECT_EQ(s.box(heads[1]).w(), 60.0f);
  g_resize_cols[2].max_width = 100;
  rerender(s);
  EXPECT_EQ(s.box(heads[2]).w(), 100.0f);
  drag_grip(s, "Resize Type", 30);
  EXPECT_EQ(s.box(heads[1]).w(), 90.0f);
  rerender(s);
  EXPECT_EQ(s.box(heads[1]).w(), 90.0f);
}

// A width the app gives during a drag: the drag goes on from it.
TEST(ui_vlist_table_given_width_during_a_drag) {
  reset_globals();
  reset_resize_cols();
  Screen s;
  route(s);
  s.mount(ResizeTablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  Element* grip = s.get_by_role(Role::Separator, "Resize Type");
  REQUIRE(grip);
  V2 at = center(s.box(grip));
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + 10, at.y});
  EXPECT_EQ(s.box(heads[1]).w(), 110.0f);
  // 150 px: Type's edge at x 550, inside the 600 px table.
  g_resize_cols[1].width = 150;
  rerender(s);
  EXPECT_EQ(s.box(heads[1]).w(), 150.0f);
  s.pointer_move({at.x + 11, at.y});
  EXPECT_EQ(s.box(heads[1]).w(), 151.0f);
  s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at.x + 11, at.y}});
  s.act();
  EXPECT_EQ(s.box(heads[1]).w(), 151.0f);
  EXPECT_EQ(g_resize_w[g_resize_n - 1], 151.0f);
}

// Limits the app changes during a drag: the drag goes on from the widths they leave, so the columns
// stay within them. A 900 px table, Name filling 700 px, Type and Size 100, Size's edge dragged:
// - Name's minimum raised to 750 at +50 (Size 150, Name 650, clamped to 750), then +60: Name 750
//   and Size 150; the columns take 1000 px and the rows scroll.
// - Name's maximum lowered to 600 after the press, then +40: Name 600 and Size 140.
TEST(ui_vlist_table_limits_changed_during_a_drag) {
  reset_globals();
  reset_resize_cols();
  g_resize_classes = "h-[300px] w-[900px]";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Element* sc = g_list.scroller();
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    Element* grip = s.get_by_role(Role::Separator, "Resize Size");
    REQUIRE(sc && grip);
    REQUIRE_EQ(heads.len, 3);
    V2 at = center(s.box(grip));
    s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
    s.act();
    s.pointer_move({at.x + 50, at.y});
    EXPECT_EQ(s.box(heads[2]).w(), 150.0f);
    EXPECT_EQ(s.box(heads[0]).w(), 650.0f);
    g_resize_cols[0].min_width = 750;
    rerender(s);
    EXPECT_EQ(s.box(heads[0]).w(), 750.0f);
    s.pointer_move({at.x + 60, at.y});
    EXPECTF(s.box(heads[0]).w() == 750.0f && s.box(heads[2]).w() == 150.0f,
            "Name's minimum raised to 750 at +50, then +60: Name %g, Size %g; want 750, 150", (f64)s.box(heads[0]).w(),
            (f64)s.box(heads[2]).w());
    s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at.x + 60, at.y}});
    s.act();
    REQUIRE_EQ(g_resize_n, 2u);
    EXPECTF(g_resize_c[0] == 0 && g_resize_w[0] == 750.0f && g_resize_c[1] == 2 && g_resize_w[1] == 150.0f,
            "minimum raised: on_resize (%u,%g),(%u,%g); want (0,750),(2,150)", g_resize_c[0], (f64)g_resize_w[0],
            g_resize_c[1], (f64)g_resize_w[1]);
    EXPECT_EQ(sc->scroll_size().x, 1000.0f);
  }
  reset_resize_cols();
  g_resize_classes = "h-[300px] w-[900px]";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    Element* grip = s.get_by_role(Role::Separator, "Resize Size");
    REQUIRE(grip);
    REQUIRE_EQ(heads.len, 3);
    V2 at = center(s.box(grip));
    s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
    s.act();
    g_resize_cols[0].max_width = 600;
    rerender(s);
    EXPECT_EQ(s.box(heads[0]).w(), 600.0f);
    s.pointer_move({at.x + 40, at.y});
    EXPECTF(s.box(heads[0]).w() == 600.0f && s.box(heads[2]).w() == 140.0f,
            "Name's maximum lowered to 600 after the press, then +40: Name %g, Size %g; want 600, 140",
            (f64)s.box(heads[0]).w(), (f64)s.box(heads[2]).w());
    s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at.x + 40, at.y}});
    s.act();
    REQUIRE_EQ(g_resize_n, 2u);
    EXPECTF(g_resize_c[0] == 0 && g_resize_w[0] == 600.0f && g_resize_c[1] == 2 && g_resize_w[1] == 140.0f,
            "maximum lowered: on_resize (%u,%g),(%u,%g); want (0,600),(2,140)", g_resize_c[0], (f64)g_resize_w[0],
            g_resize_c[1], (f64)g_resize_w[1]);
  }
}

// A drag whose press ends without a release (the window lost the mouse capture: PointerCancel at
// the grip; another element took the capture) goes back to the width it started from, and
// on_resize hears nothing: moves with no button down over the grip afterwards leave the width alone.
TEST(ui_vlist_table_resize_ends_on_pointer_cancel) {
  reset_globals();
  g_resized = kNoIndex;
  Screen s;
  route(s);
  s.mount(TablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  Element* grip = s.get_by_role(Role::Separator, "Resize Name");
  REQUIRE(grip);
  V2 at = center(s.box(grip));
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + 30, at.y});
  EXPECT_EQ(s.box(heads[0]).w(), 230.0f);
  s.rt.input({.kind = EventKind::MouseCancel, .pos = {at.x + 30, at.y}});
  s.act();
  EXPECT_EQ(s.box(heads[0]).w(), 200.0f);
  EXPECT_EQ(g_resized, kNoIndex);
  // The grip went back with the edge: the pointer comes over it with no button down.
  s.pointer_move({at.x + 1, at.y});
  s.pointer_move({at.x + 2, at.y});
  EXPECT_EQ(s.box(heads[0]).w(), 200.0f);
  // Another element takes the capture mid-drag.
  V2 at1 = center(s.box(grip));
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at1});
  s.act();
  s.pointer_move({at1.x - 20, at1.y});
  EXPECT_EQ(s.box(heads[0]).w(), 180.0f);
  set_pointer_capture(&s.doc, heads[2]);
  s.act();
  EXPECT_EQ(s.box(heads[0]).w(), 200.0f);
  EXPECT_EQ(g_resized, kNoIndex);
  s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at1.x - 20, at1.y}});
  s.act();
  s.pointer_move({at1.x - 19, at1.y});
  s.pointer_move({at1.x - 18, at1.y});
  EXPECT_EQ(s.box(heads[0]).w(), 200.0f);
  EXPECT_EQ(g_resized, kNoIndex);
}

// The resize grips show where they are: a 1 px divider between header cells at rest (in the
// header's bottom border color; none after the last column), and on hover and while dragging a
// line of at least 3:1 against the header behind it: light and dark, the default theme and Files'
// theme (Blue's rows, rt.theme.set_row(*theme_find("blue"))).
static Node* GripTablePage() {
  VirtualTableProps p;
  p.columns = Slice<const TableColumn>(kTestColumns, 3);
  p.count = 20;
  p.cell = [](u32 r, u32) -> Node* { return txt("", fmt("file %u", r)); };
  p.classes = "h-[300px] w-[600px]";
  p.aria_label = "Files";
  return div("bg-background", VirtualTable(p));
}

// What shows of c over an opaque color.
static Color over(Color c, Color under) {
  f32 a = c.a / 255.f;
  auto mix = [a](u8 f, u8 b) { return (u8)(f * a + b * (1 - a) + .5f); };
  return {mix(c.r, under.r), mix(c.g, under.g), mix(c.b, under.b), 255};
}

// An element's style once its transitions end.
static const Style* settled(const Element* e) { return e->computed_style() ? e->computed_style() : e->style; }

// What shows behind el: its ancestors' backgrounds, from the root down.
static Color backdrop(const Element* el) {
  const Element* chain[64];
  u32 n = 0;
  for (const Element* p = el->parent; p && n < 64; p = p->parent) chain[n++] = p;
  Color c = rgb(0xffffff);
  while (n) c = over(settled(chain[--n])->background, c);
  return c;
}

// The contrast against the header behind it of what a grip paints (its background, its end edge):
// the larger. *edge: the end edge's width.
static f64 grip_contrast(const Element* grip, f32* edge) {
  const Style* st = settled(grip);
  Color under = backdrop(grip);
  u32 end = st->text.direction == Direction::Rtl ? 3 : 1;
  *edge = st->layout.border[end];
  f64 r = style_test::contrast_ratio(over(st->background, under), under);
  if (*edge > 0) r = max(r, style_test::contrast_ratio(over(st->border_color[end], under), under));
  return r;
}

TEST(ui_vlist_table_resize_grip_shows) {
  struct Case {
    const ThemeRow* row;  // null: the default theme
    ThemeMode mode;
    const char* name;
  };
  const ThemeRow* blue = theme_find("blue");
  REQUIRE(blue);
  const Case cases[] = {{nullptr, ThemeMode::Light, "light"},
                        {nullptr, ThemeMode::Dark, "dark"},
                        {blue, ThemeMode::Light, "files light"},
                        {blue, ThemeMode::Dark, "files dark"}};
  for (const Case& k : cases) {
    Screen s;
    route(s);
    s.rt.theme.set_mode(k.mode);
    if (k.row) s.rt.theme.set_row(*k.row);
    s.mount(GripTablePage);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    Element* grip = s.get_by_role(Role::Separator, "Resize Name");
    Element* last = s.get_by_role(Role::Separator, "Resize Kind");
    REQUIRE(grip && last);
    // At rest: a divider between cells, none after the last one.
    f32 edge = 0;
    f64 r = grip_contrast(grip, &edge);
    EXPECTF(edge == 1 && r > 1, "%s: a %g px divider at rest, contrast %.2f", k.name, (f64)edge, r);
    EXPECT_EQ(settled(grip)->border_color[1], settled(heads[0]->parent)->border_color[2]);
    r = grip_contrast(last, &edge);
    EXPECTF(edge == 0 && r == 1, "%s: a %g px divider after the last column, contrast %.2f", k.name, (f64)edge, r);
    // Hovered (the header row is too): 3:1 or more, the last column's grip as well.
    s.hover(grip);
    r = grip_contrast(grip, &edge);
    EXPECTF(r >= 3, "%s: hover contrast %.2f", k.name, r);
    s.hover(last);
    r = grip_contrast(last, &edge);
    EXPECTF(r >= 3, "%s: last column hover contrast %.2f", k.name, r);
    // Dragged: so while the pointer is on the edge and once it leaves the header.
    V2 at = center(s.box(grip));
    s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
    s.act();
    s.pointer_move({at.x + 20, at.y});
    EXPECT_EQ(s.box(heads[0]).w(), 220.0f);
    r = grip_contrast(grip, &edge);
    EXPECTF(r >= 3, "%s: drag contrast %.2f", k.name, r);
    s.pointer_move({at.x + 20, at.y + 120});
    r = grip_contrast(grip, &edge);
    EXPECTF(r >= 3, "%s: drag contrast %.2f with the pointer off the header", k.name, r);
    // Released there: a divider again.
    s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at.x + 20, at.y + 120}});
    s.act();
    grip_contrast(grip, &edge);
    EXPECTF(edge == 1, "%s: a %g px divider after the drag", k.name, (f64)edge);
  }
}

// Drags a column's edge to window x `to` and lets go there.
static void drag_grip_to(Screen& s, Str label, f32 to) {
  Element* grip = s.get_by_role(Role::Separator, label);
  if (!grip) {
    test::fail(__FILE__, __LINE__, "no grip %.*s", (int)label.len(), label.ptr);
    return;
  }
  V2 at = center(s.box(grip));
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({to, at.y});
  s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {to, at.y}});
  s.act();
}

// The dragged edge stops at the rows' visible right edge (the left one right to left), so it stays
// on screen to grab again; left to right, the columns after it may go past it and scroll sideways.
// A 900 px table, scrolled to 0, Name from x 0 (a fill column with a 1200 px maximum): its edge
// dragged to x 2000 ends at 900, not at 1200.
TEST(ui_vlist_table_resize_stops_at_the_visible_edge) {
  reset_globals();
  reset_resize_cols();
  g_resize_cols[0].max_width = 1200;
  g_resize_classes = "h-[300px] w-[900px]";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Element* sc = g_list.scroller();
    REQUIRE(sc);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    EXPECT_EQ(s.box(sc).x1, 900.0f);
    EXPECT_EQ(s.box(heads[0]).x0, 0.0f);
    EXPECT_EQ(sc->scroll().x, 0.0f);
    Element* grip = s.get_by_role(Role::Separator, "Resize Name");
    REQUIRE(grip);
    V2 at = center(s.box(grip));
    s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
    s.act();
    s.pointer_move({2000, at.y});
    EXPECTF(s.box(heads[0]).x1 == 900.0f, "Name's right edge at %g, the list's at 900", (f64)s.box(heads[0]).x1);
    EXPECT_EQ(s.box(grip).x1, 900.0f);
    // Inside, the edge follows the pointer.
    s.pointer_move({at.x + 100, at.y});
    EXPECT_EQ(s.box(heads[0]).w(), 800.0f);
    s.pointer_move({2000, at.y});
    s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {2000, at.y}});
    s.act();
    EXPECT_EQ(s.box(heads[0]).x1, 900.0f);
    REQUIRE(g_resize_n >= 1u);
    EXPECT_EQ(g_resize_c[g_resize_n - 1], 0u);
    EXPECT_EQ(g_resize_w[g_resize_n - 1], 900.0f);
    // Type and Size went past the edge: the rows scroll sideways to them.
    EXPECT_EQ(sc->scroll_size().x, 1100.0f);
    EXPECT_EQ(s.box(heads[2]).x0, 1000.0f);
    // Scrolled 150 px: Type shows from x 750, and its edge too stops at 900. Past it, Name (the fill
    // column before it) gives Type the width down to Name's 120 px minimum: Type 150 + 780.
    scroll_to(sc, {150, 0});
    s.act();
    EXPECT_EQ(s.box(heads[1]).x0, 750.0f);
    drag_grip_to(s, "Resize Type", 2000);
    EXPECT_EQ(s.box(heads[1]).x1, 900.0f);
    EXPECT_EQ(s.box(heads[1]).w(), 930.0f);
    EXPECT_EQ(s.box(heads[0]).w(), 120.0f);
    EXPECT_EQ(g_resize_w[g_resize_n - 1], 930.0f);
    // Narrower again, it grows again up to the visible edge, and no further: Name has no more.
    drag_grip(s, "Resize Type", -50);
    EXPECT_EQ(s.box(heads[1]).x1, 850.0f);
    drag_grip_to(s, "Resize Type", 2000);
    EXPECT_EQ(s.box(heads[1]).x1, 900.0f);
    EXPECT_EQ(s.box(heads[1]).w(), 930.0f);
  }
  // Right to left (the table sits at the right of the 1024 px page, x 124 to 1024): Name's left
  // edge dragged to x -1100 stops where Type and Size still show, as a scroller does not scroll
  // to content past its left edge: Name stays 700, its left edge at 324 and Size's at 124.
  reset_resize_cols();
  g_resize_cols[0].max_width = 1200;
  g_resize_classes = "h-[300px] w-[900px]";
  g_resize_dir = "rtl";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Element* sc = g_list.scroller();
    REQUIRE(sc);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    EXPECT_EQ(s.box(sc).x0, 124.0f);
    EXPECT_EQ(s.box(heads[0]).x1, 1024.0f);
    EXPECT_EQ(s.box(heads[0]).x0, 324.0f);
    drag_grip_to(s, "Resize Name", -1100);
    EXPECTF(s.box(heads[0]).x0 == 324.0f && s.box(heads[2]).x0 == 124.0f,
            "right to left: Name's left edge at %g, Size's at %g; want 324, 124", (f64)s.box(heads[0]).x0,
            (f64)s.box(heads[2]).x0);
    EXPECT_EQ(s.box(heads[0]).w(), 700.0f);
    REQUIRE(g_resize_n >= 1u);
    EXPECT_EQ(g_resize_c[g_resize_n - 1], 0u);
    EXPECT_EQ(g_resize_w[g_resize_n - 1], 700.0f);
  }
  g_resize_dir = {};
}

// Dragged past the rows' visible end, a column goes on growing with its edge there: the nearest fill
// column before it gives the width, down to that column's minimum, and takes it back first when the
// pointer comes back. A 900 px table, Name filling 700 px, Type and Size 100: Size's edge dragged
// 150 px right leaves Size 250 and Name 550, the edge at 900.
TEST(ui_vlist_table_resize_takes_width_from_the_fill_column_before_it) {
  reset_globals();
  reset_resize_cols();
  g_resize_classes = "h-[300px] w-[900px]";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    EXPECT_EQ(s.box(heads[0]).w(), 700.0f);
    EXPECT_EQ(s.box(heads[2]).x1, 900.0f);
    Element* grip = s.get_by_role(Role::Separator, "Resize Size");
    REQUIRE(grip);
    V2 at = center(s.box(grip));
    s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
    s.act();
    // Out, back past where it started, and out again: the widths follow the pointer alone.
    struct Step {
      f32 dx, size, name, edge;
    };
    const Step steps[] = {
        {150, 250, 550, 900}, {50, 150, 650, 900}, {0, 100, 700, 900}, {-30, 70, 700, 870}, {150, 250, 550, 900}};
    for (const Step& st : steps) {
      s.pointer_move({at.x + st.dx, at.y});
      EXPECTF(s.box(heads[2]).w() == st.size && s.box(heads[0]).w() == st.name && s.box(heads[2]).x1 == st.edge,
              "pointer %+g px: Size %g, Name %g, Size's edge at %g; want %g, %g, %g", (f64)st.dx, (f64)s.box(heads[2]).w(),
              (f64)s.box(heads[0]).w(), (f64)s.box(heads[2]).x1, (f64)st.size, (f64)st.name, (f64)st.edge);
    }
    // Size's 300 px maximum comes first: Name gives the 200 px that take Size there, no more.
    s.pointer_move({at.x + 2000, at.y});
    EXPECT_EQ(s.box(heads[2]).w(), 300.0f);
    EXPECT_EQ(s.box(heads[0]).w(), 500.0f);
    s.pointer_move({at.x + 150, at.y});
    s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at.x + 150, at.y}});
    s.act();
    // on_resize: Name's width as it shows, then Size's.
    REQUIRE_EQ(g_resize_n, 2u);
    EXPECT_EQ(g_resize_c[0], 0u);
    EXPECT_EQ(g_resize_w[0], 550.0f);
    EXPECT_EQ(g_resize_c[1], 2u);
    EXPECT_EQ(g_resize_w[1], 250.0f);
  }
  // Type's edge, at x 800, dragged 150 px right: Name gives 50 px, and Size, after it, goes past the
  // visible end; the rows scroll sideways to it.
  reset_resize_cols();
  g_resize_classes = "h-[300px] w-[900px]";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Element* sc = g_list.scroller();
    REQUIRE(sc);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    drag_grip(s, "Resize Type", 150);
    EXPECT_EQ(s.box(heads[1]).w(), 250.0f);
    EXPECT_EQ(s.box(heads[0]).w(), 650.0f);
    EXPECT_EQ(s.box(heads[1]).x1, 900.0f);
    EXPECT_EQ(s.box(heads[2]).x0, 900.0f);
    EXPECT_EQ(sc->scroll_size().x, 1000.0f);
  }
  // Name's 600 px minimum: it gives 100 of the 150 px, and Size's edge stops at 900.
  reset_resize_cols();
  g_resize_cols[0].min_width = 600;
  g_resize_classes = "h-[300px] w-[900px]";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    EXPECT_EQ(s.box(heads[0]).w(), 700.0f);
    drag_grip(s, "Resize Size", 150);
    EXPECT_EQ(s.box(heads[2]).w(), 200.0f);
    EXPECT_EQ(s.box(heads[0]).w(), 600.0f);
    EXPECT_EQ(s.box(heads[2]).x1, 900.0f);
    REQUIRE_EQ(g_resize_n, 2u);
    EXPECT_EQ(g_resize_w[0], 600.0f);
    EXPECT_EQ(g_resize_w[1], 200.0f);
  }
  // Name already at its minimum (Type 680 leaves it 120 px): Size's edge stays at 900.
  reset_resize_cols();
  g_resize_cols[1].width = 680;
  g_resize_classes = "h-[300px] w-[900px]";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    EXPECT_EQ(s.box(heads[0]).w(), 120.0f);
    drag_grip(s, "Resize Size", 150);
    EXPECT_EQ(s.box(heads[2]).w(), 100.0f);
    EXPECT_EQ(s.box(heads[0]).w(), 120.0f);
    EXPECT_EQ(s.box(heads[2]).x1, 900.0f);
  }
  // No fill column: three 300 px columns, Size with no maximum. Its edge stays at 900.
  reset_resize_cols();
  g_resize_cols[0] = {.title = "Name", .width = 300, .min_width = 120};
  g_resize_cols[1].width = 300;
  g_resize_cols[2].width = 300;
  g_resize_cols[2].max_width = 0;
  g_resize_classes = "h-[300px] w-[900px]";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    EXPECT_EQ(s.box(heads[2]).x1, 900.0f);
    drag_grip(s, "Resize Size", 150);
    EXPECT_EQ(s.box(heads[2]).w(), 300.0f);
    EXPECT_EQ(s.box(heads[0]).w(), 300.0f);
    EXPECT_EQ(s.box(heads[2]).x1, 900.0f);
    REQUIRE_EQ(g_resize_n, 1u);
    EXPECT_EQ(g_resize_c[0], 2u);
  }
  // Right to left (the table at x 124 to 1024 of the 1024 px page): Size's left edge, at 124,
  // dragged 150 px left leaves Size 250 and Name 550, the edge at 124.
  reset_resize_cols();
  g_resize_classes = "h-[300px] w-[900px]";
  g_resize_dir = "rtl";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    EXPECT_EQ(s.box(heads[2]).x0, 124.0f);
    EXPECT_EQ(s.box(heads[0]).w(), 700.0f);
    drag_grip(s, "Resize Size", -150);
    EXPECTF(s.box(heads[2]).w() == 250.0f && s.box(heads[0]).w() == 550.0f && s.box(heads[2]).x0 == 124.0f,
            "right to left: Size %g, Name %g, Size's left edge at %g; want 250, 550, 124", (f64)s.box(heads[2]).w(),
            (f64)s.box(heads[0]).w(), (f64)s.box(heads[2]).x0);
    REQUIRE_EQ(g_resize_n, 2u);
    EXPECT_EQ(g_resize_w[0], 550.0f);
    EXPECT_EQ(g_resize_w[1], 250.0f);
  }
  // Right to left, Type's edge, at x 224, dragged 150 px left: Name gives 150 px, so Size, after
  // it, stays on screen at x 124 to 224 (a scroller does not scroll to content past its left edge).
  reset_resize_cols();
  g_resize_classes = "h-[300px] w-[900px]";
  g_resize_dir = "rtl";
  {
    Screen s;
    route(s);
    s.mount(ResizeTablePage);
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 3);
    EXPECT_EQ(s.box(heads[1]).x0, 224.0f);
    drag_grip(s, "Resize Type", -150);
    EXPECTF(s.box(heads[1]).w() == 250.0f && s.box(heads[0]).w() == 550.0f && s.box(heads[2]).x0 == 124.0f,
            "right to left, Type's edge: Type %g, Name %g, Size's left edge at %g; want 250, 550, 124", (f64)s.box(heads[1]).w(),
            (f64)s.box(heads[0]).w(), (f64)s.box(heads[2]).x0);
    REQUIRE_EQ(g_resize_n, 2u);
    EXPECT_EQ(g_resize_c[0], 0u);
    EXPECT_EQ(g_resize_w[0], 550.0f);
    EXPECT_EQ(g_resize_c[1], 1u);
    EXPECT_EQ(g_resize_w[1], 250.0f);
  }
  g_resize_dir = {};
}

// A drag next to a fill column whose press ends without a release: the table is as before the
// press, the fill column filling again. A 900 px table, Name filling 700 px, Type and Size 100:
// Size's edge dragged 150 px right (Size 250, Name 550), then the window loses the mouse: Size 100
// and Name 700, and Name follows the table's width again (1000 px: 800; 800 px: 600).
TEST(ui_vlist_table_resize_cancel_lets_the_fill_column_fill_again) {
  reset_globals();
  reset_resize_cols();
  g_resize_classes = "h-[300px] w-[900px]";
  Screen s;
  route(s);
  s.mount(ResizeTablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  Element* grip = s.get_by_role(Role::Separator, "Resize Size");
  Element* cell = s.get_by_text("0.0");
  REQUIRE(grip && cell);
  V2 at = center(s.box(grip));
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + 150, at.y});
  EXPECT_EQ(s.box(heads[2]).w(), 250.0f);
  EXPECT_EQ(s.box(heads[0]).w(), 550.0f);
  s.rt.input({.kind = EventKind::MouseCancel, .pos = {at.x + 150, at.y}});
  s.act();
  EXPECT_EQ(s.box(heads[2]).w(), 100.0f);
  EXPECT_EQ(s.box(heads[0]).w(), 700.0f);
  EXPECT_EQ(g_resize_n, 0u);
  const f32 widths[] = {1000, 800};
  for (f32 w : widths) {
    g_resize_classes = w == 1000 ? Str("h-[300px] w-[1000px]") : Str("h-[300px] w-[800px]");
    rerender(s);
    cell = s.get_by_text("0.0");
    REQUIRE(cell);
    EXPECTF(s.box(heads[0]).w() == w - 200 && s.box(cell).w() == w - 200, "%g px table: Name %g, its cell %g; want %g",
            (f64)w, (f64)s.box(heads[0]).w(), (f64)s.box(cell).w(), (f64)(w - 200));
  }
  EXPECT_EQ(g_resize_n, 0u);
}

// A second finger's press on another grip takes the drag over: the first drag's widths stay, and
// the second one, cancelled, goes back to them. A 900 px table: Size's edge dragged 150 px right
// (Size 250, Name 550, no longer filling), then Type's edge 30 px and the system takes that
// contact: Type 100 again, Name stays 550 (in a 1000 px table too), nothing reported.
TEST(ui_vlist_table_resize_cancel_after_a_second_finger) {
  reset_globals();
  reset_resize_cols();
  g_resize_classes = "h-[300px] w-[900px]";
  Screen s;
  route(s);
  s.mount(ResizeTablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  Element* size_grip = s.get_by_role(Role::Separator, "Resize Size");
  Element* type_grip = s.get_by_role(Role::Separator, "Resize Type");
  REQUIRE(size_grip && type_grip);
  V2 a = center(s.box(size_grip));
  s.touch_down(1, a);
  s.touch_move(1, {a.x + 150, a.y});
  EXPECT_EQ(s.box(heads[2]).w(), 250.0f);
  EXPECT_EQ(s.box(heads[0]).w(), 550.0f);
  V2 b = center(s.box(type_grip));
  s.touch_down(2, b);
  s.touch_move(2, {b.x + 30, b.y});
  EXPECT_EQ(s.box(heads[1]).w(), 130.0f);
  s.touch_cancel(2, {b.x + 30, b.y});
  EXPECT_EQ(s.box(heads[1]).w(), 100.0f);
  EXPECT_EQ(s.box(heads[0]).w(), 550.0f);
  g_resize_classes = "h-[300px] w-[1000px]";
  rerender(s);
  EXPECT_EQ(s.box(heads[0]).w(), 550.0f);
  EXPECT_EQ(g_resize_n, 0u);
}

// A width the app gives during a drag replaces the width a cancel goes back to. A 600 px table,
// Name filling 400 px, Type and Size 100: Type's edge dragged 10 px right (110), the app gives Type
// 150, the drag goes on to 151, then the window loses the mouse: Type 150, the app's width, Name
// filling again (350), nothing reported.
TEST(ui_vlist_table_resize_cancel_keeps_a_width_given_during_the_drag) {
  reset_globals();
  reset_resize_cols();
  Screen s;
  route(s);
  s.mount(ResizeTablePage);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 3);
  Element* grip = s.get_by_role(Role::Separator, "Resize Type");
  REQUIRE(grip);
  V2 at = center(s.box(grip));
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + 10, at.y});
  EXPECT_EQ(s.box(heads[1]).w(), 110.0f);
  g_resize_cols[1].width = 150;
  rerender(s);
  s.pointer_move({at.x + 11, at.y});
  EXPECT_EQ(s.box(heads[1]).w(), 151.0f);
  s.rt.input({.kind = EventKind::MouseCancel, .pos = {at.x + 11, at.y}});
  s.act();
  EXPECT_EQ(s.box(heads[1]).w(), 150.0f);
  EXPECT_EQ(s.box(heads[0]).w(), 350.0f);
  EXPECT_EQ(g_resize_n, 0u);
}

// The keyed anchor search is bounded by a window around the anchor, not by how many rows went,
// and skipped when the app scrolls to a row with the change.
static u32 g_ids_all[100000];
static u32 g_ids_half[50000];

TEST(ui_vlist_keyed_anchor_search_is_bounded) {
  for (u32 i = 0; i < 100000; i++) g_ids_all[i] = i;
  for (u32 i = 0; i < 50000; i++) g_ids_half[i] = i;
  reset_globals();
  g_cfg.keyed = true;
  g_cfg.count = 100000;
  g_cfg.ids = g_ids_all;
  Screen s;
  route(s);
  s.mount(ListPage);
  g_list.scroll_to_index(99999, ScrollAlign::End);
  s.act();
  REQUIRE(g_list.visible().end == 100000u);
  // The anchor (near the end) is not in the 50,000 rows left.
  g_key_calls = 0;
  g_cfg.count = 50000;
  g_cfg.ids = g_ids_half;
  rerender(s);
  if (test::verbose()) printf("    key calls, anchor gone: %u\n", g_key_calls);
  EXPECT(g_key_calls < 4000u);
  // The app scrolls to the top with the change (a new filter): no search.
  g_cfg.count = 100000;
  g_cfg.ids = g_ids_all;
  rerender(s);
  g_list.scroll_to_index(99999, ScrollAlign::End);
  s.act();
  g_key_calls = 0;
  g_cfg.count = 50000;
  g_cfg.ids = g_ids_half;
  g_list.scroll_to_index(0, ScrollAlign::Start);
  rerender(s);
  if (test::verbose()) printf("    key calls, scrolled to the top: %u\n", g_key_calls);
  EXPECT_EQ(g_list.visible().start, 0u);
  EXPECT(g_key_calls < 4u * g_list.rendered().count() + 8u);
}

// state_bytes counts row_state's arrays.
TEST(ui_vlist_state_bytes_counts_row_state) {
  reset_globals();
  usize plain = 0;
  {
    Screen s;
    route(s);
    s.mount(ListPage);
    rerender(s);
    plain = g_list.state_bytes();
  }
  g_cfg.app_state = true;
  Screen s;
  route(s);
  s.mount(ListPage);
  g_marks_version++;
  rerender(s);
  u32 n = g_list.rendered().count();
  REQUIRE(n > 0);
  EXPECT(g_list.state_bytes() >= plain + 2u * n * sizeof(u32));
}

// ---------------------------------------------------------------------------------------------
// The gallery's demos

TEST(ui_vlist_gallery_files_and_contacts) {
  Screen s;
  route(s);
  s.mount(gallery::FilesDemo);
  Element* files = s.get_by_role(Role::ListBox, "Files");
  REQUIRE(files);
  EXPECT(s.query_by_text("Rows 1 to 9 of 100,000"));
  s.click(s.get_by_role(Role::Button, "Bottom"));
  EXPECT(s.query_by_text("zulu-99999.txt", testing::Match::Substring) || s.query_by_text("-99999.txt", testing::Match::Substring));
  EXPECT_EQ(s.doc.focus, files);
  s.key(Key::Home);
  EXPECT(s.query_by_text("1 selected"));
  EXPECT(s.query_by_text("Rows 1 to 9 of 100,000"));
  s.key(Key::Enter);
  EXPECT(s.query_by_text("Opened ", testing::Match::Substring));
  Screen c;
  route(c);
  c.mount(gallery::ContactsDemo);
  Element* contacts = c.query_by_role(Role::ListBox, "Contacts");
  EXPECT(!contacts);  // no selection: not a listbox
  EXPECT(c.query_all_by_text("A").len >= 1);
}

TEST(ui_vlist_gallery_chat_sticks_to_its_end) {
  Screen s;
  route(s);
  s.mount(gallery::ChatDemo);
  EXPECT(s.query_by_text("2000 messages"));
  s.click(s.get_by_role(Role::Button, "New message"));
  EXPECT(s.query_by_text("2001 messages"));
  s.click(s.get_by_role(Role::Button, "25 new messages"));
  EXPECT(s.query_by_text("2026 messages"));
}

TEST(ui_vlist_gallery_data_table) {
  Screen s;
  route(s);
  s.mount(gallery::DataTableDemo);
  Element* grid = s.get_by_role(Role::Grid, "Payments");
  REQUIRE(grid);
  EXPECT(s.query_by_text("0 of 10000 row(s) selected."));
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 5);  // the select column comes first
  // Amount ascending: the first row has the smallest amount.
  s.click(heads[3]);
  EXPECT(find_attr(heads[3], "aria-sort") && find_attr(heads[3], "aria-sort")->value == Str("ascending"));
  // Payment 9598 is the only $1.00 row in the original sample.
  Element* first = s.query_by_text("$1.00");
  REQUIRE(first);
  // Select it, sort the other way: the same payment stays selected (now the last row).
  s.click(first);
  EXPECT(s.query_by_text("1 of 10000 row(s) selected."));
  s.click(heads[3]);
  EXPECT(find_attr(heads[3], "aria-sort")->value == Str("descending"));
  EXPECT(s.query_by_text("1 of 10000 row(s) selected."));
  // The cursor and the anchor followed the payment too (to the last row): Shift+Up selects it and
  // the row above it, not a row where the payment was.
  s.key(Key::Up, platform::ModShift);
  EXPECT(s.query_by_text("2 of 10000 row(s) selected."));
#if IW_OS_MACOS
  u8 primary = platform::ModSuper;
#else
  u8 primary = platform::ModCtrl;
#endif
  s.key(Key::End, primary);  // the cursor only: the last row renders, the selection stays
  Array<Element*> picked = s.query_all_by_text("$1.00");
  REQUIRE_EQ(picked.len, 1);
  Element* row = picked[0];
  while (row && !find_attr(row, "aria-selected")) row = row->parent;
  REQUIRE(row);
  EXPECT(find_attr(row, "aria-selected")->value == Str("true"));
  EXPECT(s.query_by_text("2 of 10000 row(s) selected."));
  // The filter narrows the rows.
  s.type(s.get_by_placeholder("Filter emails..."), "ken");
  Element* count = s.query_by_text(" row(s) selected.", testing::Match::Substring);
  REQUIRE(count);
  EXPECT(testing::text_content(count).str() != Str("2 of 10000 row(s) selected."));
}
// ---------------------------------------------------------------------------------------------
TEST(ui_vlist_gallery_data_table_columns_and_selection_action) {
  Screen s;
  route(s);
  s.mount(gallery::DataTableDemo);
  auto menu = [&] { s.click(s.get_by_role(Role::Button, "Table options")); };
  REQUIRE(s.query_by_role(Role::Button, "Table options"));
  menu();
  s.click(s.get_by_role(Role::MenuItemCheckbox, "Status"));
  auto heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 4);
  EXPECT(!s.query_by_role(Role::ColumnHeader, "Status"));
  s.click(heads[2]);  // Amount moved left, but its sort and cells still refer to amounts.
  Element* first = s.query_by_text("$1.00");
  REQUIRE(first);
  s.click(first);
  menu();
  s.click(s.get_by_role(Role::MenuItemCheckbox, "Amount"));
  EXPECT(!s.query_by_text("$1.00"));
  EXPECT(s.query_by_text("1 of 10000 row(s) selected."));
  menu();
  s.click(s.get_by_role(Role::MenuItemCheckbox, "Amount"));
  heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 4);
  REQUIRE(find_attr(heads[2], "aria-sort"));
  EXPECT_EQ(find_attr(heads[2], "aria-sort")->value, Str("ascending"));
  first = s.query_by_text("$1.00");
  REQUIRE(first);
  while (first && !find_attr(first, "aria-selected")) first = first->parent;
  REQUIRE(first);
  EXPECT_EQ(find_attr(first, "aria-selected")->value, Str("true"));
  menu();
  s.click(s.get_by_role(Role::MenuItem, "Clear selection"));
  EXPECT(s.query_by_text("0 of 10000 row(s) selected."));
}

// ---------------------------------------------------------------------------------------------
// Rows that go and come back (a filter typed and erased): the cells of the rows that go leave
// their heap blocks (text, glyph caches, scroll state) to the rows that come.

static Str g_word = "alpha";      // the first word of every cell row's name
static bool g_list_shown = true;  // CellListPage shows its list
static bool g_star_cell = false;  // CellRow starts with a cell that has a ::before box

// A table's row: truncated text cells, each a scroll container. The star cell keeps its ::before
// styles in its cold block, which the cascade takes, before layout takes the text cells' blocks.
static Node* CellRow(u32 i) {
  return div("flex h-7 items-center gap-2 px-2 text-sm",
                g_star_cell ? div("w-2 before:content-['*']") : nullptr,
                txt("min-w-0 flex-1 truncate", fmt("%.*s %u.txt", (int)g_word.len(), g_word.ptr, i)),
                txt("w-16 min-w-0 truncate text-right", fmt("%u KB", i * 7 + 1)))
      ->test_id(row_test_id(i));
}

static Node* CellListPage() {
  g_tick = use_state<u32>(0);
  VirtualListHandle h = use_virtual_list();
  g_list = h;
  if (!g_list_shown) return div("p-0");
  VirtualListProps p;
  p.count = g_cfg.count;
  p.row = [](u32 i) { return CellRow(i); };
  p.row_height = 28;
  p.classes = "h-[400px] w-[300px]";
  p.handle = h;
  if (g_cfg.groups) p.group_header = [](u32 i) -> u32 { return i / 10 * 10; };
  return div("p-0", VirtualList(p));
}

// Two full paints: a text drawn in consecutive frames keeps its glyphs' positions (a glyph cache).
static void paint_twice(Screen& s) {
  for (u32 i = 0; i < 2; i++) {
    s.rt.repaint();
    s.act();
  }
}

// 40 -> 3 -> 40 rows, warm: the rows that come take every block the rows that went gave back, and
// allocate nothing. The list mounts with 3 items. Mounted with 40, it would render the 40 rows of
// the window it guesses before its first layout, then 33: the 7 rows that go fill the pool up to
// 33 rows' blocks, 30 rows go and come, and 3 rows' blocks wait for rows that never come.
static void rows_coming_back(bool star_cell) {
  reset_globals();
  g_cfg.count = 3;
  g_word = "alpha";
  g_list_shown = true;
  g_star_cell = star_cell;
  Screen s;
  route(s);
  s.mount(CellListPage);
  paint_twice(s);
  u64 allocs = 0;
  auto show = [&](u32 count) {  // counts the list's allocations, not the queries'
    g_cfg.count = count;
    u64 at = heap_alloc_count();
    rerender(s);
    paint_twice(s);
    allocs += heap_alloc_count() - at;
  };
  auto round = [&] {
    show(3);
    EXPECT(row_el(s, 2) && !row_el(s, 3) && !row_el(s, 20));
    show(40);
    EXPECT(row_el(s, 20));
  };
  show(40);
  round();  // warm: the tree's pools and maps, the glyphs in the atlas, the blocks a row gives back
  // Warm again: the first row that went taught the pool what a row gives back, and the pool kept
  // none of that row's 2 texts, so the 2 records that keep them are new in this round.
  round();
  allocs = 0;
  round();
  g_star_cell = false;  // the next tests' rows
  transient_detail::RowPool* rows = transient_detail::row_pool(&s.doc);
  REQUIRE(rows);  // the list's lease keeps it
  if (test::verbose())
    printf("  40 -> 3 -> 40 rows of %s2 truncated cells, warm: %llu heap allocations, %u cold blocks left\n",
           star_cell ? "a ::before cell and " : "", (unsigned long long)allocs, rows->colds.count);
  EXPECT_EQ(allocs, 0);
  EXPECT_EQ(rows->colds.count, 0u);  // a block left would wait for a row that does not come
}

TEST(ui_vlist_rows_coming_back_allocate_nothing) { rows_coming_back(false); }

TEST(ui_vlist_rows_coming_back_with_a_before_box_allocate_nothing) { rows_coming_back(true); }

// A recycled block is like a new one: rows of "alpha" go (the filter matches nothing), rows of
// "beta" come and draw beta's glyphs, the pixels of a list that only ever showed beta.
TEST(ui_vlist_rows_coming_back_draw_their_own_text) {
  constexpr i32 w = 300, h = 3 * 28;
  auto read = [](Screen& s, Array<Color>* out) {
    out->clear();
    for (i32 y = 0; y < h; y++)
      for (i32 x = 0; x < w; x++) out->push(s.pixel(x, y));
  };
  auto first_cell = [](Screen& s) -> TextLayout* {
    Element* row = row_el(s, 0);
    return row && row->first ? row->first->text_layout : nullptr;
  };
  reset_globals();
  g_list_shown = true;
  Array<Color> first, replayed, fresh;
  bool cached = false;
  {
    g_word = "alpha";
    g_cfg.count = 3;
    Screen s(ScreenOptions{.pixels = true});
    route(s);
    s.mount(CellListPage);
    paint_twice(s);
    REQUIRE(first_cell(s) && positioned_cache(first_cell(s)));
    g_cfg.count = 0;
    rerender(s);
    REQUIRE(!row_el(s, 0));
    g_word = "beta";
    g_cfg.count = 3;
    rerender(s);
    read(s, &first);
    // Drawn once: only a block from the rows that went can hold the positions already.
    cached = first_cell(s) && positioned_cache(first_cell(s));
    paint_twice(s);
    read(s, &replayed);
  }
  {
    Screen s(ScreenOptions{.pixels = true});
    route(s);
    s.mount(CellListPage);
    paint_twice(s);
    read(s, &fresh);
  }
  REQUIRE_EQ(first.len, fresh.len);
  u32 differ[2] = {};
  for (u32 i = 0; i < fresh.len; i++) {
    differ[0] += first[i] != fresh[i];
    differ[1] += replayed[i] != fresh[i];
  }
  EXPECT(cached);
  EXPECTF(differ[0] == 0, "first paint: %u pixels differ from a fresh list's", differ[0]);
  EXPECTF(differ[1] == 0, "replayed paint: %u pixels differ from a fresh list's", differ[1]);
}

// The pool lives while a list does: after the last list unmounts, the heap holds what it held
// before the list mounted.
TEST(ui_vlist_row_pool_ends_with_the_last_list) {
  reset_globals();
  g_list_shown = false;
  Screen s;
  route(s);
  s.mount(CellListPage);
  auto cycle = [&] {
    g_word = "alpha";
    g_cfg.count = 40;
    g_list_shown = true;
    rerender(s);
    paint_twice(s);
    g_cfg.count = 0;  // "alphaz": nothing matches
    rerender(s);
    g_cfg.count = 40;
    rerender(s);
    paint_twice(s);
    g_list_shown = false;
    rerender(s);
    EXPECT(!g_list.scroller());
  };
  cycle();  // warm: styles, shaping, the atlas, the tree's pools
  HeapUse before = heap_use();
  cycle();
  HeapUse after = heap_use();
  EXPECT(!s.doc.transient_labels);
  if (test::verbose())
    printf("  list mounted, emptied, filled and unmounted: live heap %lld bytes after%s\n",
           (long long)(after.live - before.live), after.exact ? "" : " (not exact in this build)");
  if (after.exact) EXPECT_EQ(after.live, before.live);
}

// Lists A and B: A takes handle H, B takes H too and binds it last, A renders again and finds H
// taken, a spacer goes, and A takes H2.
static VirtualListHandle g_handles[2];  // H, H2
static u32 g_phase = 0;  // 0: A has H; 1: B takes H; 2: A renders again; 3: the spacer goes; 4: A takes H2

static Node* SharedHandlePage() {
  g_tick = use_state<u32>(0);
  g_handles[0] = use_virtual_list();
  g_handles[1] = use_virtual_list();
  VirtualListProps a;
  a.count = g_cfg.count;
  a.row = [](u32 i) { return CellRow(i); };
  a.row_height = 28;
  a.classes = "h-[400px] w-[300px]";
  a.handle = g_handles[g_phase == 4];
  a.version = g_phase >= 2;  // the list is memoized: new props render it again
  VirtualListProps b;
  b.count = 40;
  b.row = [](u32 i) { return div("h-7", fmt("Row %u", i)); };  // no test ids: row_el finds A's rows
  b.row_height = 28;
  b.classes = "h-40 w-[300px]";
  b.handle = g_handles[0];
  return div("flex", div("", VirtualList(a))->test_id("a"),
                div("", g_phase ? VirtualList(b) : nullptr)->test_id("b"), g_phase < 3 ? div("") : nullptr);
}

// A list whose handle another list took renders nothing and gives back its share of the pool. When
// it takes another handle, its new column is registered, even at the old column's address, and its
// rows recycle.
TEST(ui_vlist_list_losing_its_handle_gives_back_its_row_lease) {
  reset_globals();
  g_cfg.count = 40;
  g_word = "alpha";
  g_list_shown = true;
  g_star_cell = false;
  g_phase = 0;
  Screen s;
  route(s);
  s.mount(SharedHandlePage);
  paint_twice(s);
  Element* a = s.get_by_test_id("a");
  Element* b = s.get_by_test_id("b");
  REQUIRE(a->first && a->first == g_handles[0].scroller());
  Element* c1 = a->first->first->first;  // the scroller's content's column
  g_phase = 1;
  rerender(s);
  g_phase = 2;
  rerender(s);
  REQUIRE(!a->first && b->first && b->first == g_handles[0].scroller());
  transient_detail::RowPool* rows = transient_detail::row_pool(&s.doc);
  REQUIRE(rows);  // B's lease keeps it
  u32 leases = 0;
  for (transient_detail::RowLease* l = rows->leases; l; l = l->next) leases++;
  EXPECT_EQ(leases, 1u);
  EXPECT(rows->leases && rows->leases->column == b->first->first->first);
  // C2, A's new column, should take C1's memory: the tree's pool hands out the block of a size
  // that was freed last. Unmounting A freed C1, its content and its scroller last, and mounting it
  // takes 3 blocks of that size before its column: for its scroller, its handlers and its content.
  // The spacer goes in a pass of its own: its block is the first of the 3, and C2 takes C1's.
  g_phase = 3;
  rerender(s);
  g_phase = 4;
  rerender(s);
  paint_twice(s);
  REQUIRE(a->first && a->first == g_handles[1].scroller());
  Element* c2 = a->first->first->first;
  REQUIRE_EQ(c2, c1);  // a lease that kept C1 would not register C2
  u64 allocs = 0;
  auto show = [&](u32 count) {  // counts the lists' allocations, not the queries'
    g_cfg.count = count;
    u64 at = heap_alloc_count();
    rerender(s);
    paint_twice(s);
    allocs += heap_alloc_count() - at;
  };
  auto round = [&] {
    show(3);
    EXPECT(row_el(s, 2) && !row_el(s, 3) && !row_el(s, 20));
    show(40);
    EXPECT(row_el(s, 20));
  };
  round();  // warm
  allocs = 0;
  round();
  if (test::verbose())
    printf("  leases after A found H taken: %u; 40 -> 3 -> 40 in A, its column at C1's address, warm: %llu heap allocations\n",
           leases, (unsigned long long)allocs);
  EXPECT_EQ(allocs, 0);
}

// A row whose cells go while it stays (a grid's line that a filter thins: its cards go, the line
// stays): the blocks they give back count as the row's, and the cells that come back take them.
// The row's own state hides and shows its 2 cells, and the list does not render again: the row's
// share is what its cells gave back at once, not what they gave back in 10 renders.
static StateHandle<bool> g_cells;  // the first row shows its cells

static Node* ThinningListPage() {
  g_tick = use_state<u32>(0);
  VirtualListProps p;
  p.count = 3;
  p.row = [](u32 i) -> Node* {
    StateHandle<bool> cells = use_state(true);
    if (i == 0) g_cells = cells;
    bool shown = i || cells.get();
    return div("flex h-7 items-center gap-2 px-2 text-sm",
                  shown ? txt("min-w-0 flex-1 truncate", fmt("alpha %u.txt", i)) : nullptr,
                  shown ? txt("w-16 min-w-0 truncate text-right", fmt("%u KB", i * 7 + 1)) : nullptr)
        ->test_id(row_test_id(i));
  };
  p.row_height = 28;
  p.classes = "h-[400px] w-[300px]";
  return div("p-0", VirtualList(p));
}

TEST(ui_vlist_cells_leaving_a_row_that_stays_allocate_nothing) {
  using transient_detail::kRowBlocks;
  using transient_detail::kRowText;
  reset_globals();
  Screen s;
  route(s);
  s.mount(ThinningListPage);
  paint_twice(s);
  u64 allocs = 0;
  auto cells = [&](bool shown) {  // counts the row's allocations, not the queries'
    u64 at = heap_alloc_count();
    g_cells.set(shown);
    s.act();
    paint_twice(s);
    allocs += heap_alloc_count() - at;
  };
  auto round = [&] {
    cells(false);
    EXPECT(!s.query_by_text("alpha 0.txt") && s.query_by_text("alpha 1.txt"));
    cells(true);
    EXPECT(s.query_by_text("alpha 0.txt"));
  };
  round();  // warm: the pool learns the row's share
  round();  // and keeps the cells' blocks
  transient_detail::RowPool* rows = transient_detail::row_pool(&s.doc);
  REQUIRE(rows && rows->leases);
  u32 share[kRowBlocks];
  memcpy(share, rows->leases->per_row, sizeof share);
  allocs = 0;
  for (u32 i = 0; i < 10; i++) round();
  const u32* after = rows->leases->per_row;
  if (test::verbose())
    printf("  a row's 2 cells hidden and shown 10 times by the row's state, warm: %llu heap allocations; the row's "
           "share: %u texts, %u cold blocks, %u scroll records (after: %u, %u, %u)\n",
           (unsigned long long)allocs, share[0], share[1], share[2], after[0], after[1], after[2]);
  EXPECT_EQ(allocs, 0);
  EXPECT_EQ(share[kRowText], 2u);  // the row's 2 texts
  for (u32 k = 0; k < kRowBlocks; k++) EXPECT_EQ(after[k], share[k]);  // not 10 times the cells' blocks
}

// A grouped list pins the header of its first visible row's group in a slot next to its column
// (the files grid's group heading). The slot stays mounted while no header is pinned (nothing
// matches the filter), and the header that comes back takes the blocks the one that went gave back:
// the list registers the slot as a column of one row, and its other elements (the content, the
// scroller) do not recycle.
TEST(ui_vlist_pinned_header_coming_back_allocates_nothing) {
  reset_globals();
  g_cfg.count = 3;
  g_cfg.groups = true;  // row 0 heads the first group: pinned while the list shows rows
  g_word = "alpha";
  g_list_shown = true;
  Screen s;
  route(s);
  s.mount(CellListPage);
  paint_twice(s);
  u64 allocs = 0;
  auto show = [&](u32 count) {  // counts the list's allocations, not the queries'
    g_cfg.count = count;
    u64 at = heap_alloc_count();
    rerender(s);
    paint_twice(s);
    allocs += heap_alloc_count() - at;
  };
  show(40);
  Element* slot = sticky_slot();
  REQUIRE(slot && sticky_copy());
  auto round = [&] {
    show(0);
    EXPECT(!row_el(s, 0) && sticky_slot() == slot && !sticky_copy());  // the slot stays, empty
    show(40);
    EXPECT(row_el(s, 20) && sticky_slot() == slot && sticky_copy());
  };
  round();  // warm: the tree's pools and maps, the glyphs in the atlas, the blocks a row gives back
  round();  // the first row and header that went taught the pool their shares: it kept none of theirs
  allocs = 0;
  round();
  transient_detail::RowPool* rows = transient_detail::row_pool(&s.doc);
  REQUIRE(rows);
  const transient_detail::RowLease* header = nullptr;  // the slot's
  for (const transient_detail::RowLease* l = rows->leases; l; l = l->next)
    if (l->column == slot) header = l;
  if (test::verbose())
    printf("  40 -> 0 -> 40 rows of a grouped list, its first row pinned, warm: %llu heap allocations, %u cold "
           "blocks left; the header's share: %u rows of %u texts\n",
           (unsigned long long)allocs, rows->colds.count, header ? header->rows : 0,
           header ? header->per_row[transient_detail::kRowText] : 0);
  EXPECT_EQ(allocs, 0);
  EXPECT_EQ(rows->colds.count, 0u);
  // In the caps as a row of a column of one row, also while no header is pinned: the copy's 2 texts.
  EXPECT(header && header->rows == 1 && header->per_row[transient_detail::kRowText] == 2u);
  Element* copy = sticky_copy();
  REQUIRE(copy);
  EXPECT(transient_detail::recycles(copy));
  EXPECT(!transient_detail::recycles(copy->parent->parent));  // the content, the column's parent
}

// Benchmarks (numbers print with -v)

static f64 median_of(Array<f64>& v) {
  for (u32 i = 1; i < v.len; i++)
    for (u32 j = i; j > 0 && v[j - 1] > v[j]; j--) {
      f64 t = v[j];
      v[j] = v[j - 1];
      v[j - 1] = t;
    }
  return v.len ? v[v.len / 2] : 0;
}

static void wheel_frame(Screen& s, V2 at, f32 notches) {
  s.rt.input({.kind = EventKind::Wheel, .pos = at, .wheel = {0, notches}});
  s.rt.frame(s.canvas);
}

struct WheelNumbers {
  f64 ms = 0, ms_render = 0;
  u32 frames = 0, rendered_frames = 0;
  u64 allocs = 0;
  u32 created = 0, removed = 0;
};

// Wheel frames down through the list (a notch each), after a warm-up.
static WheelNumbers wheel_through(Screen& s, u32 frames) {
  Element* sc = g_list.scroller();
  V2 at = center(s.box(sc));
  s.pointer_move(at);
  // Warm-up: the glyph atlas rasterizes each digit at each pen phase the rows' texts use once.
  for (u32 i = 0; i < 150; i++) wheel_frame(s, at, -1);
  g_list.scroll_to_offset(0);
  s.rt.frame(s.canvas);
  for (u32 i = 0; i < 20; i++) wheel_frame(s, at, -1);
  Array<f64> ms, msr;
  ms.reserve(frames);
  msr.reserve(frames);
  WheelNumbers out;
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < frames; i++) {
    wheel_frame(s, at, -1);
    const FrameStats& f = s.rt.stats;
    ms.push(f.total_ms);
    if (f.render.rendered) {
      msr.push(f.total_ms);
      out.rendered_frames++;
    }
    out.created += f.render.created;
    out.removed += f.render.removed;
  }
  out.allocs = heap_alloc_count() - a0;
  out.ms = median_of(ms);
  out.ms_render = median_of(msr);
  out.frames = frames;
  return out;
}

TEST(ui_vlist_bench_mount_and_wheel) {
  u32 frames = test::verbose() ? 300 : 20;
  struct Case {
    const char* name;
    const char* id;  // the config of tools\vlist_bench.ps1's records
    u32 count;
    f32 row_height;
    bool recycle;
  } cases[] = {
      {"100k fixed rows, recycled", "100k-fixed", 100000, 28, true},
      {"100k variable rows, recycled", "100k-measured", 100000, 0, true},
      {"1M fixed rows, recycled", "1m-fixed", 1000000, 28, true},
      {"1M fixed rows, keyed", "1m-fixed-keyed", 1000000, 28, false},
      {"1M variable rows, recycled", "1m-measured", 1000000, 0, true},
  };
  for (const Case& c : cases) {
    reset_globals();
    g_cfg.count = c.count;
    g_cfg.row_height = c.row_height;
    g_cfg.recycle = c.recycle;
    g_cfg.keyed = !c.recycle;
    g_cfg.bench = true;
    g_cfg.classes = "h-[720px] w-[400px]";
    Screen s;
    route(s);
    u64 t0 = time_ns();
    s.mount(ListPage);
    f64 mount_ms = (f64)(time_ns() - t0) * 1e-6;
    REQUIRE(g_list.scroller());
    f64 first_frame_ms = s.rt.stats.total_ms;
    WheelNumbers w = wheel_through(s, frames);
    if (c.recycle) {
      EXPECT_EQ(w.allocs, 0);
      EXPECT_EQ(w.created, 0);
      EXPECT_EQ(w.removed, 0);
    }
    EXPECT(w.rendered_frames > 0);
    if (test::verbose())
      printf("  %s: mount %.2f ms (%u elements); wheel %.3f ms a frame (median of %u), %.3f ms when rows come in "
             "(%u frames), %u elements created, %u removed, %llu heap allocations\n",
             c.name, mount_ms, s.ui.memory().elements, w.ms, w.frames, w.ms_render, w.rendered_frames, w.created,
             w.removed, (unsigned long long)w.allocs);
    // Machine readable (tools\vlist_bench.ps1).
    if (test::verbose())
      printf("BENCH %s mount_ms=%.3f first_frame_ms=%.3f wheel_ms=%.4f wheel_rows_in_ms=%.4f elements=%u "
             "allocs_per_frame=%.3f created_per_frame=%.3f\n",
             c.id, mount_ms, first_frame_ms, w.ms, w.ms_render, s.ui.memory().elements, (f64)w.allocs / w.frames,
             (f64)w.created / w.frames);
  }
}

TEST(ui_vlist_bench_scrollbar_drag_and_jumps) {
  reset_globals();
  g_cfg.count = 1000000;
  g_cfg.bench = true;
  g_cfg.classes = "h-[720px] w-[400px]";
  Screen s;
  route(s);
  s.mount(ListPage);
  Element* sc = g_list.scroller();
  REQUIRE(sc);
  // Drag the overlay scrollbar's thumb from the top to the bottom.
  ElementBox b = element_box(sc, &s.doc);
  ScrollbarGeometry g;
  s.pointer_move(center(b.padding));
  s.act();
  REQUIRE(scrollbar_geometry(sc, b.padding, 1, &g));
  V2 at = center(g.thumb);
  s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = at});
  s.rt.frame(s.canvas);
  u32 frames = test::verbose() ? 300 : 30;
  // Warm-up: the same drag and back to the top (the first frames that replace every row grow the
  // tree's pools and maps, the glyph atlas rasterizes the digits at the pen phases the rows use).
  for (u32 i = 1; i <= frames; i++) {
    s.rt.input({.kind = EventKind::MouseMove, .pos = {at.x, at.y + g.range * (f32)i / (f32)frames}});
    s.rt.frame(s.canvas);
  }
  s.rt.input({.kind = EventKind::MouseMove, .pos = at});
  s.rt.frame(s.canvas);
  EXPECT(g_list.at_top());
  Array<f64> ms;
  ms.reserve(frames);
  u64 a0 = heap_alloc_count();
  u32 rendered = 0;
  for (u32 i = 1; i <= frames; i++) {
    s.rt.input({.kind = EventKind::MouseMove, .pos = {at.x, at.y + g.range * (f32)i / (f32)frames}});
    s.rt.frame(s.canvas);
    ms.push(s.rt.stats.total_ms);
    rendered += s.rt.stats.render.rendered > 0;
    Element* el = g_list.row_element(g_list.visible().start);
    EXPECTF(el != nullptr, "frame %u shows no rows", i);
  }
  u64 drag_allocs = heap_alloc_count() - a0;
  EXPECT_EQ(drag_allocs, 0);
  s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = {at.x, at.y + g.range}});
  s.act();
  EXPECT(g_list.at_bottom());
  f64 drag_ms = median_of(ms);
  // Jumps to random rows (scroll_to_index): every row rendered again.
  Array<f64> jm;
  u64 seed = 12345;
  for (u32 i = 0; i < frames; i++) {
    seed = seed * 6364136223846793005ull + 1442695040888963407ull;
    u32 target = (u32)((seed >> 33) % 1000000);
    g_list.scroll_to_index(target, ScrollAlign::Start);
    s.rt.frame(s.canvas);
    jm.push(s.rt.stats.total_ms);
    EXPECTF(g_list.visible().start == target, "jump %u: %u shows first", target, g_list.visible().start);
  }
  if (test::verbose())
    printf("  1M rows: scrollbar drag %.3f ms a frame (median of %u, %u rendered rows, %llu heap allocations), "
           "jump to a random row %.3f ms a frame\n",
           drag_ms, frames, rendered, (unsigned long long)drag_allocs, median_of(jm));
  if (test::verbose())
    printf("BENCH 1m-fixed-drag drag_ms=%.4f drag_allocs_per_frame=%.3f jump_ms=%.4f\n", drag_ms,
           (f64)drag_allocs / frames, median_of(jm));
}

TEST(ui_vlist_bench_memory_per_row) {
  const f32 heights[] = {28.0f, 0.0f};
  for (f32 rh : heights) {
    reset_globals();
    g_cfg.count = 1000000;
    g_cfg.row_height = rh;
    Screen s;
    route(s);
    s.mount(ListPage);
    // The list's own data: fixed heights keep nothing per row, variable heights 4 bytes per row and
    // 8 bytes per 64 rows.
    MemoryStats m = s.ui.memory();
    f64 per_row = (f64)g_list.state_bytes() / 1000000.0;
    if (rh > 0) EXPECT(g_list.state_bytes() < 16 * 1024);
    else EXPECT(per_row < 4.5);
    if (test::verbose()) {
      printf("  1M %s rows: %u elements, %u components, %.1f KB of elements, %.1f KB of components, list state "
             "%.1f KB (%.3f bytes a row)\n",
             rh > 0 ? "fixed" : "variable", m.elements, m.components, (f64)m.element_bytes / 1024,
             (f64)m.component_bytes / 1024, (f64)g_list.state_bytes() / 1024, per_row);
      printf("BENCH %s state_bytes_per_row=%.4f element_kb=%.1f component_kb=%.1f elements=%u\n",
             rh > 0 ? "1m-fixed-memory" : "1m-measured-memory", per_row, (f64)m.element_bytes / 1024,
             (f64)m.component_bytes / 1024, m.elements);
    }
    EXPECT(m.elements < 300);
  }
}

// A log or a chat: a row appended each frame to a million measured rows, stuck to the end. The row
// heights grow at the end in O(added + log n) (no pass over every block).
TEST(ui_vlist_bench_append_to_a_million_measured_rows) {
  u32 frames = test::verbose() ? 300 : 20;
  reset_globals();
  g_cfg.count = 1000000;
  g_cfg.row_height = 0;
  g_cfg.stick = true;
  g_cfg.bench = true;
  g_cfg.classes = "h-[720px] w-[400px]";
  Screen s;
  route(s);
  s.mount(ListPage);
  REQUIRE(g_list.scroller());
  EXPECT(g_list.at_bottom());
  // Warm-up: the glyphs of the new rows' digits.
  for (u32 i = 0; i < 40; i++) {
    g_cfg.count++;
    rerender(s);
  }
  Array<f64> ms;
  ms.reserve(frames);
  for (u32 i = 0; i < frames; i++) {
    g_cfg.count++;
    g_tick.set(g_tick.get() + 1);
    s.rt.frame(s.canvas);
    ms.push(s.rt.stats.total_ms);
  }
  s.act();
  EXPECT_EQ(g_list.count(), g_cfg.count);
  EXPECT(g_list.at_bottom());
  EXPECT_EQ(g_list.visible().end, g_cfg.count);
  f64 append_ms = median_of(ms);
  if (test::verbose()) {
    printf("  1M measured rows: a row appended and the list stuck to its end %.3f ms a frame (median of %u)\n",
           append_ms, frames);
    printf("BENCH 1m-measured-append append_ms=%.4f\n", append_ms);
  }
}

TEST(ui_vlist_nonfinite_index_and_negative_plan_span) {
  const f64 kNan64 = __builtin_nan("");
  const f64 kInf64 = __builtin_huge_val();
  const f32 kNan32 = __builtin_nanf("");
  const f32 kInf32 = __builtin_huge_valf();

  // Fixed-height list: NaN and +/-Inf passed to index_at and scroll_to.
  reset_globals();
  g_cfg.count = 100;
  g_cfg.row_height = 28;
  g_cfg.overscan = 0;
  g_cfg.recycle = true;
  {
    Screen s;
    route(s);
    s.mount(ListPage);
    REQUIRE(g_list.scroller());
    EXPECT_EQ(g_list.index_at(kNan64), 0u);
    EXPECT_EQ(g_list.index_at(-kInf64), 0u);
    EXPECT_EQ(g_list.index_at(kInf64), 99u);
    g_list.scroll_to_offset(kNan64);
    s.act();
    EXPECT(g_list.scroll_offset() == 0.0);
    EXPECT(g_list.visible().start < g_cfg.count);

    // Negative span in plan(): overscan = -500 makes viewport + 2 * overscan = -600.
    g_cfg.overscan = -500.0f;
    rerender(s);
    EXPECT(g_list.visible().start <= g_list.visible().end);

    // NaN and +Inf overscan in plan().
    g_cfg.overscan = kNan32;
    rerender(s);
    EXPECT(g_list.visible().start <= g_list.visible().end);

    g_cfg.overscan = kInf32;
    rerender(s);
    EXPECT(g_list.visible().end <= g_cfg.count);

    // NaN row_height falls back safely without UB.
    g_cfg.overscan = 0;
    g_cfg.row_height = kNan32;
    rerender(s);
    EXPECT_EQ(g_list.index_at(kNan64), 0u);
    EXPECT_EQ(g_list.index_at(kInf64), 99u);
  }
  {
    // Negative viewport height before first layout must not cast negative span to u32 in plan().
    reset_globals();
    g_cfg.count = 100;
    g_cfg.row_height = 28;
    g_cfg.overscan = 0;
    g_cfg.recycle = true;
    Screen s({.viewport = {400, -100.0f}});
    route(s);
    s.mount(ListPage);
    EXPECT(g_list.visible().end <= g_cfg.count);
  }
}

}  // namespace iw::ui::test_vlist
