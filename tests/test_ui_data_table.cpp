// DataTable (ui/components/data_table.h): the order (filter, stable multi-level sorts by 64-bit keys
// and by comparison), header sorting with Shift levels (aria-sort, priorities), the filter, column
// visibility, checkbox selection with Shift ranges and Select all, the keyboard, the empty and
// loading states, and a warm scroll and selection without heap allocations.
#include "test.h"
#include "ui/components/components.h"
#include "ui/testing.h"
#include "../apps/gallery/table_demo.h"

#include <stdio.h>

namespace iw::ui::test_data_table {

using testing::Role;
using testing::Screen;
using platform::EventKind;
using platform::Key;
using platform::MouseButton;
using namespace components;

static Str attr_of(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str("(none)");
}

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static void press_at(Screen& s, V2 at, u8 mods = 0) {
  s.rt.input({.kind = EventKind::MouseDown, .mods = mods, .button = MouseButton::Left, .clicks = 1, .pos = at});
  s.rt.input({.kind = EventKind::MouseUp, .mods = mods, .button = MouseButton::Left, .pos = at});
  s.act();
}

static void press(Screen& s, Element* el, u8 mods = 0) {
  Rect r = s.box(el);
  press_at(s, {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f}, mods);
}

// Items: a group (0..2), a score (0..4) and a name; many ties, so stability shows.
constexpr u32 kItems = 12;
static u32 group_of(u32 i) { return i % 3; }
static u32 score_of(u32 i) { return (i * 7) % 5; }

enum Col : u32 { Group, Score, Name };
constexpr DataTableColumn kColumns[] = {
    {.title = "Group", .width = 100, .sortable = true},
    {.title = "Score", .width = 100, .sortable = true, .align_end = true},
    {.title = "Name", .width = 140, .sortable = true, .hideable = false},
};

static u64 key_of(u32 item, u32 column) {
  return column == Group ? group_of(item) : column == Score ? score_of(item) : item;
}
static i32 compare_of(u32 a, u32 b, u32 column) {
  u64 x = key_of(a, column), y = key_of(b, column);
  return x < y ? -1 : x > y ? 1 : 0;
}

struct Config {
  u32 count = kItems;
  bool by_compare = false;  // compare instead of sort_key
  bool loading = false;
  bool selectable = true;
  bool multiple = true;
  bool recycle = true;
  bool unsorted = false;  // neither sort_key nor compare
  bool keyed = false;     // DataTableOptions::key: the record
  bool key_flip = false;  // keyed: another key function (records numbered from the end)
  bool inputs = false;    // the Name cells hold an uncontrolled input
  bool both = false;      // sort_key and a (reversed) compare: sort_key sorts
  bool query_only = false;  // a filter written for a non-empty query only: q.len() && ...
  u32 compare_salt = 0;   // the compare's capture
  u32 min_score = 0;      // the filter's captured threshold
  u32 removed = 0;        // the filter's captured removed records (bit i: item i), whatever the query
  u32 shift = 0;          // item i shows record i + shift (records removed from the front)
  u64 version = 0;
  const u32* ids = nullptr;  // set: item i shows record ids[i] (the key function captures the array)
};
static Config g_cfg;
static DataTableHandle g_table;
static u32 g_activated = kNoIndex;
static u32 g_bad_columns = 0;  // sort_key calls with a column past the columns
static u32 g_key_calls = 0;    // sort_key calls

static u32 record_of(u32 item) { return g_cfg.ids ? g_cfg.ids[item] : item + g_cfg.shift; }

static Node* name_cell(u32 item, u32 column) {
  if (column == Name && g_cfg.inputs)
    return div("flex items-center gap-2", txt("", fmt("Item %02u", record_of(item))),
                  Input({.classes = "h-6 w-24", .placeholder = "Note"}));
  if (column == Name) return txt("", fmt("Item %02u", record_of(item)));
  return txt("", fmt("%u", (u32)key_of(item, column)));
}

static Node* Page() {
  DataTableOptions o{.columns = Slice<const DataTableColumn>(kColumns, 3),
                     .count = g_cfg.count,
                     .version = g_cfg.version,
                     .filter = [least = g_cfg.min_score, removed = g_cfg.removed](u32 item, Str q) {
                       char buf[16];
                       int n = snprintf(buf, sizeof buf, "Item %02u", item);
                       bool gone = item < 32 && (removed >> item & 1);
                       return score_of(item) >= least && !gone && find(Str(buf, (usize)n), q) >= 0;
                     },
                     .selectable = g_cfg.selectable,
                     .multiple = g_cfg.multiple};
  if (g_cfg.query_only)
    o.filter = [](u32 item, Str q) {
      char buf[16];
      int n = snprintf(buf, sizeof buf, "Item %02u", item);
      return q.len() && find(Str(buf, (usize)n), q) >= 0;
    };
  if (g_cfg.keyed && g_cfg.key_flip) o.key = [](u32 item) -> u64 { return kItems - 1 - record_of(item); };
  else if (g_cfg.keyed && g_cfg.ids) o.key = [ids = g_cfg.ids](u32 item) -> u64 { return ids[item]; };
  else if (g_cfg.keyed) o.key = [](u32 item) -> u64 { return record_of(item); };
  if (g_cfg.unsorted) {
  } else if (g_cfg.by_compare) {
    o.compare = [](u32 a, u32 b, u32 c) { return compare_of(a, b, c); };
  } else {
    o.sort_key = [](u32 item, u32 c) {
      g_bad_columns += c >= 3;
      g_key_calls++;
      return key_of(item, c);
    };
  }
  if (g_cfg.both)
    o.compare = [salt = g_cfg.compare_salt](u32 a, u32 b, u32 c) {
      (void)salt;
      return compare_of(b, a, c);
    };
  DataTableHandle t = use_data_table(o);
  g_table = t;
  return div("flex w-[600px] flex-col gap-2 p-4",
                div("flex items-center gap-2", DataTableFilter(t, {}), DataTableColumnsMenu(t, {})),
                DataTable({.table = t,
                               .cell = [](u32 item, u32 c) { return name_cell(item, c); },
                               .on_activate = [](u32 item) { g_activated = item; },
                               .loading = g_cfg.loading,
                               .recycle = g_cfg.recycle,
                               .classes = "h-[560px] rounded-md border",
                               .aria_label = "Items"}),
                txt("text-sm", fmt("%llu of %u row(s) selected.", (unsigned long long)t.selected(), t.rows())));
}

static void mount(Screen& s, Config c = {}) {
  g_cfg = c;
  g_activated = kNoIndex;
  g_bad_columns = 0;
  route(s);
  s.mount(Page);
}

// The page renders again with g_cfg as it is now.
static void rerender(Screen& s) {
  g_table.tick.set(g_table.tick.get() + 1);
  s.act();
}

static const Selection& selection() { return g_table.selection.get(); }

// The expected rows: a stable insertion sort of the items by the levels.
static void expected(u32* out, u32 n, const TableSort* levels, u32 nlevels) {
  for (u32 i = 0; i < n; i++) {
    u32 x = i, j = i;
    for (; j > 0; j--) {
      i32 r = 0;
      for (u32 l = 0; l < nlevels && !r; l++) {
        r = compare_of(out[j - 1], x, levels[l].column);
        if (levels[l].direction == SortDirection::Descending) r = -r;
      }
      if (r <= 0) break;
      out[j] = out[j - 1];
    }
    out[j] = x;
  }
}

static bool rows_are(const TableSort* levels, u32 nlevels) {
  u32 want[kItems];
  expected(want, kItems, levels, nlevels);
  if (g_table.rows() != kItems) return false;
  for (u32 r = 0; r < kItems; r++)
    if (g_table.item(r) != want[r]) return false;
  return true;
}

// The order alone: sort keys and comparisons agree with a stable reference on many ties, over
// two levels in each direction, with a filter.
TEST(ui_data_table_order_stable_multi_level) {
  constexpr u32 n = 1500;
  static u32 want[n];
  Fn<bool(u32, Str)> filter = [](u32 item, Str q) { return !q.len() || item % 4 != 0; };
  Fn<u64(u32, u32)> key = [](u32 item, u32 c) -> u64 { return c == 0 ? (item * 2654435761u) % 7 : (item * 40503u) % 11; };
  Fn<i32(u32, u32, u32)> cmp = [](u32 a, u32 b, u32 c) {
    u64 x = c == 0 ? (a * 2654435761u) % 7 : (a * 40503u) % 11, y = c == 0 ? (b * 2654435761u) % 7 : (b * 40503u) % 11;
    return x < y ? -1 : x > y ? 1 : 0;
  };
  static const SortDirection dirs[] = {SortDirection::Ascending, SortDirection::Descending};
  DataTableOrder by_key, by_cmp;
  for (SortDirection d0 : dirs)
    for (SortDirection d1 : dirs) {
      TableSort levels[] = {{.column = 0, .direction = d0}, {.column = 1, .direction = d1}};
      by_key.build(n, Slice<const TableSort>(levels, 2), "x", filter, key, {});
      by_cmp.build(n, Slice<const TableSort>(levels, 2), "x", filter, {}, cmp);
      // The reference: the filtered items, stable insertion sorted.
      u32 m = 0;
      for (u32 i = 0; i < n; i++) {
        if (i % 4 == 0) continue;
        u32 j = m++;
        for (; j > 0; j--) {
          i32 r = 0;
          for (u32 l = 0; l < 2 && !r; l++) {
            r = cmp(want[j - 1], i, levels[l].column);
            if (levels[l].direction == SortDirection::Descending) r = -r;
          }
          if (r <= 0) break;
          want[j] = want[j - 1];
        }
        want[j] = i;
      }
      REQUIRE_EQ(by_key.size(), m);
      REQUIRE_EQ(by_cmp.size(), m);
      u32 bad_key = 0, bad_cmp = 0;
      for (u32 r = 0; r < m; r++) {
        bad_key += by_key.at(r) != want[r];
        bad_cmp += by_cmp.at(r) != want[r];
      }
      EXPECT_EQ(bad_key, 0);
      EXPECT_EQ(bad_cmp, 0);
    }
  // No query and no levels: the identity, without storage.
  by_key.build(n, {}, "", filter, key, {});
  EXPECT(by_key.identity);
  EXPECT_EQ(by_key.size(), n);
  EXPECT_EQ(by_key.at(7), 7);
  // Building again into warm arrays allocates nothing.
  TableSort levels[] = {{.column = 1, .direction = SortDirection::Descending}};
  by_key.build(n, Slice<const TableSort>(levels, 1), "x", filter, key, {});
  u64 a0 = heap_alloc_count();
  by_key.build(n, Slice<const TableSort>(levels, 1), "x", filter, key, {});
  by_cmp.build(n, Slice<const TableSort>(levels, 1), "x", filter, {}, cmp);
  EXPECT_EQ(heap_alloc_count() - a0, 0);
}

// A header click sorts by that column alone (ascending, descending, unsorted); Shift+click adds a
// level, flips it, then removes it. Only the first level has aria-sort; later ones describe their
// priority and show it. The same through sort keys and through comparisons.
TEST(ui_data_table_header_sort_levels) {
  for (u32 mode = 0; mode < 2; mode++) {
    Screen s;
    mount(s, {.by_compare = mode == 1});
    Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
    REQUIRE_EQ(heads.len, 4);  // Select, Group, Score, Name
    Element* group = s.get_by_role(Role::ColumnHeader, "Group");
    Element* score = s.get_by_role(Role::ColumnHeader, "Score");
    EXPECT_EQ(attr_of(group, "aria-sort"), "none");
    EXPECT(g_table.rows() == kItems && g_table.item(5) == 5);
    press(s, group);
    TableSort a[] = {{.column = Group, .direction = SortDirection::Ascending}};
    EXPECT(rows_are(a, 1));
    EXPECT_EQ(attr_of(group, "aria-sort"), "ascending");
    press(s, score, platform::ModShift);
    TableSort ab[] = {{.column = Group, .direction = SortDirection::Ascending},
                      {.column = Score, .direction = SortDirection::Ascending}};
    EXPECT(rows_are(ab, 2));
    EXPECT_EQ(attr_of(group, "aria-sort"), "ascending");
    EXPECT_EQ(attr_of(score, "aria-sort"), "(none)");
    EXPECT_EQ(attr_of(score, "aria-description"), "Sort priority 2, ascending");
    EXPECT(find(testing::text_content(score).str(), "2") >= 0);  // the priority, shown
    press(s, score, platform::ModShift);
    ab[1].direction = SortDirection::Descending;
    EXPECT(rows_are(ab, 2));
    EXPECT_EQ(attr_of(score, "aria-description"), "Sort priority 2, descending");
    press(s, score, platform::ModShift);
    EXPECT(rows_are(a, 1));
    EXPECT_EQ(attr_of(score, "aria-sort"), "none");
    // Shift+Enter on a focused header adds a level, as Shift+click does.
    s.focus(score);
    s.key(Key::Enter, platform::ModShift);
    ab[1].direction = SortDirection::Ascending;
    EXPECT(rows_are(ab, 2));
    // A plain click: that column alone, ascending, descending, then unsorted.
    press(s, score);
    TableSort b[] = {{.column = Score, .direction = SortDirection::Ascending}};
    EXPECT(rows_are(b, 1));
    EXPECT_EQ(attr_of(group, "aria-sort"), "none");
    press(s, score);
    b[0].direction = SortDirection::Descending;
    EXPECT(rows_are(b, 1));
    EXPECT_EQ(attr_of(score, "aria-sort"), "descending");
    press(s, score);
    EXPECT_EQ(g_table.sorts().len, 0);
    EXPECT_EQ(attr_of(score, "aria-sort"), "none");
    EXPECT_EQ(g_table.item(3), 3);
  }
}

// The filter narrows the rows; nothing left: the empty state.
TEST(ui_data_table_filter_and_empty) {
  Screen s;
  mount(s);
  EXPECT(!s.query_by_text("No results."));
  Element* input = s.get_by_placeholder("Filter...");
  s.type(input, "Item 1");
  EXPECT_EQ(g_table.rows(), 2);  // Item 10, Item 11
  EXPECT(s.query_by_text("Item 10"));
  EXPECT(!s.query_by_text("Item 05"));
  EXPECT(s.query_by_text("0 of 2 row(s) selected."));
  s.type(input, "x");
  EXPECT_EQ(g_table.rows(), 0);
  Element* empty = s.get_by_text("No results.");
  REQUIRE(empty);
  EXPECT(testing::role_of(empty) == Role::Status);
}

// The columns menu hides and shows the hideable columns; the cells and sorts follow.
TEST(ui_data_table_column_visibility) {
  Screen s;
  mount(s);
  s.click(s.get_by_role(Role::Button, "Columns"));
  EXPECT(s.query_by_role(Role::MenuItemCheckbox, "Group"));
  EXPECT(!s.query_by_role(Role::MenuItemCheckbox, "Name"));  // not hideable
  s.click(s.get_by_role(Role::MenuItemCheckbox, "Group"));
  EXPECT(!g_table.visible(Group));
  EXPECT(!s.query_by_role(Role::ColumnHeader, "Group"));
  EXPECT_EQ(s.get_all_by_role(Role::ColumnHeader).len, 3);
  s.key(Key::Escape);
  // Sorting the column after the hidden one still sorts by it.
  press(s, s.get_by_role(Role::ColumnHeader, "Score"));
  TableSort a[] = {{.column = Score, .direction = SortDirection::Ascending}};
  EXPECT(rows_are(a, 1));
  g_table.set_visible(Group, true);
  s.act();
  EXPECT(s.query_by_role(Role::ColumnHeader, "Group"));
  EXPECT_EQ(attr_of(s.get_by_role(Role::ColumnHeader, "Score"), "aria-sort"), "ascending");
}

// The row checkboxes toggle rows, Shift adds the range from the anchor; Select all is mixed while
// some rows are selected; the selection follows its items through a sort.
TEST(ui_data_table_checkbox_selection) {
  Screen s;
  mount(s);
  Array<Element*> boxes = s.get_all_by_role(Role::Checkbox, "Select row");
  REQUIRE(boxes.len >= kItems);
  press(s, boxes[1]);
  EXPECT(s.query_by_text("1 of 12 row(s) selected."));
  EXPECT_EQ(attr_of(boxes[1], "aria-checked"), "true");
  press(s, boxes[4], platform::ModShift);
  EXPECT(s.query_by_text("4 of 12 row(s) selected."));
  Element* all = s.get_by_role(Role::Checkbox, "Select all");
  EXPECT_EQ(attr_of(all, "aria-checked"), "mixed");
  press(s, boxes[6]);  // toggles, the others stay
  EXPECT(s.query_by_text("5 of 12 row(s) selected."));
  press(s, boxes[6]);
  EXPECT(s.query_by_text("4 of 12 row(s) selected."));
  // Sorted, the same items stay selected: items 1 .. 4.
  press(s, s.get_by_role(Role::ColumnHeader, "Score"));
  u32 picked = 0;
  const Selection& x = g_table.selection.get();
  for (u32 r = 0; r < g_table.rows(); r++)
    if (x.contains(r)) picked |= 1u << g_table.item(r);
  EXPECT_EQ(picked, 0b11110u);
  s.click(all);
  EXPECT(s.query_by_text("12 of 12 row(s) selected."));
  EXPECT_EQ(attr_of(all, "aria-checked"), "true");
  s.click(all);
  EXPECT(s.query_by_text("0 of 12 row(s) selected."));
  // Without selection: no checkbox column.
  Screen s2;
  mount(s2, {.selectable = false});
  EXPECT(!s2.query_by_role(Role::Checkbox));
  EXPECT_EQ(s2.get_all_by_role(Role::ColumnHeader).len, 3);
  EXPECT(s2.query_by_role(Role::Table, "Items"));
}

// The keyboard: the arrows move the cursor row and Shift extends; Enter activates the item.
TEST(ui_data_table_keyboard) {
  Screen s;
  mount(s);
  press(s, s.get_by_role(Role::ColumnHeader, "Score"));
  press(s, s.get_by_text("Item 00"));
  EXPECT(s.query_by_text("1 of 12 row(s) selected."));
  s.key(Key::Down);
  s.key(Key::Down, platform::ModShift);
  EXPECT(s.query_by_text("2 of 12 row(s) selected."));
  s.key(Key::Enter);
  EXPECT_EQ(g_activated, g_table.item(2));
  EXPECT(s.get_by_role(Role::Grid, "Items"));
}

// Loading: skeleton rows in a status, aria-busy, no rows.
TEST(ui_data_table_loading) {
  Screen s;
  mount(s, {.loading = true});
  Element* status = s.get_by_role(Role::Status, "Loading");
  REQUIRE(status);
  EXPECT_EQ(attr_of(status, "data-slot"), "data-table-loading");
  Element* box = status->parent;
  EXPECT_EQ(attr_of(box, "data-slot"), "data-table");
  EXPECT_EQ(attr_of(box, "aria-busy"), "true");
  EXPECT(!s.query_by_text("Item 00"));
  EXPECT(!s.query_by_text("No results."));
}

// Scrolling a long table and selecting rows re-render without heap allocations once warm.
TEST(ui_data_table_warm_scroll_and_select_allocate_nothing) {
  Screen s;
  mount(s, {.count = 100000});
  press(s, s.get_by_role(Role::ColumnHeader, "Score"));
  EXPECT_EQ(g_table.rows(), 100000);
  Element* grid = s.get_by_role(Role::Grid, "Items");
  Rect r = s.box(grid);
  V2 at = {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
  auto round = [&] {
    for (u32 i = 0; i < 8; i++) {
      s.rt.input({.kind = EventKind::Wheel, .pos = at, .wheel = {0, -3}});
      s.act();
    }
    for (u32 i = 0; i < 8; i++) {
      s.rt.input({.kind = EventKind::Wheel, .pos = at, .wheel = {0, 3}});
      s.act();
    }
    press_at(s, at);
    s.key(Key::Down, platform::ModShift);
  };
  for (u32 i = 0; i < 24; i++) round();
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 6; i++) round();
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  EXPECT(s.query_by_text("2 of 100000 row(s) selected."));
}

// The gallery's states example: invoices sorted by comparison, then loading, then no data.
TEST(ui_data_table_gallery_states) {
  Screen s;
  route(s);
  s.mount([]() { return div("w-[720px] p-4", component(gallery::DataTableStatesDemo)); });
  Element* amount = s.get_by_role(Role::ColumnHeader, "Amount");
  press(s, amount);
  press(s, amount);
  EXPECT_EQ(attr_of(amount, "aria-sort"), "descending");
  Array<Element*> amounts = s.get_all_by_text("$550.00");
  REQUIRE_EQ(amounts.len, 1);
  EXPECT(s.box(amounts[0]).y0 < s.box(s.get_by_text("$150.00")).y0);
  s.click(s.get_by_role(Role::Switch, "Loading"));
  EXPECT(s.query_by_role(Role::Status, "Loading"));
  EXPECT(!s.query_by_text("$550.00"));
  s.click(s.get_by_role(Role::Switch, "Loading"));
  s.click(s.get_by_role(Role::Switch, "No data"));
  EXPECT(s.query_by_text("No results."));
  EXPECT(s.query_by_text("0 of 0 row(s) selected.", testing::Match::Substring));
}

// The items changed (version and count): without a key the old indices name other records, so the
// selection, the anchor and the cursor go; with a key they follow their records.
TEST(ui_data_table_replaced_items_selection) {
  for (u32 keyed = 0; keyed < 2; keyed++) {
    Screen s;
    mount(s, {.keyed = keyed == 1});
    press(s, s.get_all_by_role(Role::Checkbox, "Select row")[1]);  // record 1 (B)
    REQUIRE(selection().contains(1));
    // Record 0 (A) is deleted: record 1 is item 0 now, item 1 is record 2 (C).
    g_cfg.shift = 1;
    g_cfg.count = kItems - 1;
    g_cfg.version++;
    rerender(s);
    const Selection& x = selection();
    if (keyed) {
      EXPECT_EQ(x.size(), 1);
      EXPECT(x.contains(0));
      EXPECT_EQ(x.anchor, 0);
      EXPECT_EQ(x.cursor, 0);
      EXPECT_EQ(attr_of(s.get_all_by_role(Role::Checkbox, "Select row")[0], "aria-checked"), "true");
    } else {
      EXPECT_EQ(x.size(), 0);
      EXPECT_EQ(x.anchor, kNoIndex);
      EXPECT_EQ(x.cursor, kNoIndex);
    }
    // A sort (the same items) keeps the selection by index.
    press(s, s.get_by_role(Role::ColumnHeader, "Name"));
    press(s, s.get_by_role(Role::ColumnHeader, "Name"));  // descending: item 0 is the last row
    if (keyed) EXPECT(selection().contains(kItems - 2));
  }
}

// Restored sorts on columns the table does not have are dropped, never given to sort_key.
TEST(ui_data_table_set_sorts_drops_unknown_columns) {
  Screen s;
  mount(s);
  TableSort levels[] = {{.column = 3, .direction = SortDirection::Ascending},
                        {.column = Score, .direction = SortDirection::Descending},
                        {.column = kNoIndex, .direction = SortDirection::Ascending}};
  g_table.set_sorts(Slice<const TableSort>(levels, 3));
  s.act();
  EXPECT_EQ(g_bad_columns, 0);
  REQUIRE_EQ(g_table.sorts().len, 1);
  EXPECT_EQ(g_table.sorts()[0].column, Score);
  EXPECT(rows_are(levels + 1, 1));
}

// Callbacks that change: a sort_key given later makes the columns sortable, and a filter with
// another threshold (the same query and version) filters again.
TEST(ui_data_table_callback_changes) {
  Screen s;
  mount(s, {.unsorted = true});
  Element* group = s.get_by_role(Role::ColumnHeader, "Group");
  EXPECT_EQ(attr_of(group, "aria-sort"), "(none)");
  g_cfg.unsorted = false;
  rerender(s);
  group = s.get_by_role(Role::ColumnHeader, "Group");
  EXPECT_EQ(attr_of(group, "aria-sort"), "none");
  press(s, group);
  TableSort a[] = {{.column = Group, .direction = SortDirection::Ascending}};
  EXPECT(rows_are(a, 1));
  s.type(s.get_by_placeholder("Filter..."), "Item");
  EXPECT_EQ(g_table.rows(), kItems);
  g_cfg.min_score = 3;
  rerender(s);
  u32 want = 0;
  for (u32 i = 0; i < kItems; i++) want += score_of(i) >= 3;
  EXPECT_EQ(g_table.rows(), want);
  for (u32 r = 0; r < g_table.rows(); r++) EXPECT(score_of(g_table.item(r)) >= 3);
}

// An empty filter box still filters: a record the app removes (the filter drops it) leaves the rows
// when the version is bumped, and comes back the same way (#194).
TEST(ui_data_table_version_refilters_empty_query) {
  Screen s;
  mount(s);
  EXPECT_EQ(g_table.rows(), kItems);
  EXPECT(s.query_by_text("Item 03"));
  g_cfg.removed = 1u << 3;
  g_cfg.version++;
  rerender(s);
  EXPECT_EQ(g_table.rows(), kItems - 1);
  EXPECT(!s.query_by_text("Item 03"));
  for (u32 r = 0; r < g_table.rows(); r++) EXPECT(g_table.item(r) != 3);
  g_cfg.removed = 0;
  g_cfg.version++;
  rerender(s);
  EXPECT_EQ(g_table.rows(), kItems);
  EXPECT(s.query_by_text("Item 03"));
}

// A filter written for a non-empty query only (q.len() && ...) rejects every item for the empty
// query and hides every row: debug builds say so once per table, and a filter that returns true for
// the empty query is not reported. Release builds log nothing and only check the rows.
static u32 g_empty_filter_logs = 0;
TEST(ui_data_table_empty_query_rejecting_filter_is_reported) {
  g_empty_filter_logs = 0;
#if IW_DEBUG
  auto observer = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "DataTable (use_data_table at ") && strstr(msg, "rejects every item for the empty query") &&
        strstr(msg, "return true when the query is empty"))
      g_empty_filter_logs++;
  };
#endif
  {
    Screen s;
    mount(s, {.query_only = true});
    EXPECT_EQ(g_table.rows(), 0u);
    g_cfg.version++;
    rerender(s);
    EXPECT_EQ(g_table.rows(), 0u);
  }
  u32 rejecting = g_empty_filter_logs;
  {
    Screen s;
    mount(s);
    EXPECT_EQ(g_table.rows(), kItems);
    g_cfg.version++;
    rerender(s);
  }
#if IW_DEBUG
  iw_test_log_observer = observer;
  EXPECT_EQ(rejecting, 1u);
#else
  EXPECT_EQ(rejecting, 0u);
#endif
  EXPECT_EQ(g_empty_filter_logs, rejecting);
}

static Element* row_of(Element* el) {
  while (el && testing::role_of(el) != Role::Row) el = el->parent;
  return el;
}

// recycle = false: a row's element stays with its item through a sort (cell state does not move to
// another record); recycled, the element shows another item.
TEST(ui_data_table_recycle_off_keeps_elements) {
  for (u32 recycle = 0; recycle < 2; recycle++) {
    Screen s;
    mount(s, {.recycle = recycle == 1});
    Element* before = row_of(s.get_by_text("Item 00"));
    REQUIRE(before);
    press(s, s.get_by_role(Role::ColumnHeader, "Name"));
    press(s, s.get_by_role(Role::ColumnHeader, "Name"));
    Element* after = row_of(s.get_by_text("Item 00"));
    if (recycle) EXPECT(after != before);
    else EXPECT(after == before);
  }
}

// Loading keeps the selection: Select all is disabled, presses over the skeleton change nothing.
TEST(ui_data_table_loading_keeps_selection) {
  Screen s;
  mount(s);
  Array<Element*> boxes = s.get_all_by_role(Role::Checkbox, "Select row");
  press(s, boxes[1]);
  press(s, boxes[3], platform::ModShift);
  REQUIRE_EQ(selection().size(), 3);
  g_cfg.loading = true;
  rerender(s);
  Element* all = s.get_by_role(Role::Checkbox, "Select all");
  EXPECT_EQ(attr_of(all, "data-disabled"), "");
  s.click(all);
  EXPECT_EQ(selection().size(), 3);
  press(s, s.get_by_role(Role::Status, "Loading"));
  EXPECT_EQ(selection().size(), 3);
  s.key(Key::Home);
  s.key(Key::A, platform::ModCtrl);
  EXPECT_EQ(selection().size(), 3);
  g_cfg.loading = false;
  rerender(s);
  EXPECT(s.query_by_text("3 of 12 row(s) selected."));
  EXPECT(selection().contains(1) && selection().contains(3));
}

// multiple turned off: the selection keeps one row, Select all goes.
TEST(ui_data_table_single_selection_mode_change) {
  Screen s;
  mount(s);
  press(s, s.get_by_text("Item 02"));
  s.key(Key::Down, platform::ModShift);
  s.key(Key::Down, platform::ModShift);  // rows 2 .. 4, the cursor on 4
  REQUIRE_EQ(selection().size(), 3);
  g_cfg.multiple = false;
  rerender(s);
  EXPECT_EQ(selection().size(), 1);
  EXPECT(selection().contains(4));
  EXPECT(!selection().multiple);
  EXPECT(!s.query_by_role(Role::Checkbox, "Select all"));
  EXPECT_EQ(s.get_all_by_role(Role::ColumnHeader).len, 4);
  press(s, s.get_all_by_role(Role::Checkbox, "Select row")[7], platform::ModShift);
  EXPECT_EQ(selection().size(), 1);
  g_cfg.multiple = true;
  rerender(s);
  EXPECT(s.query_by_role(Role::Checkbox, "Select all"));
  EXPECT(selection().multiple);
}

// A hidden primary sort column: the shown secondary level keeps priority 2 (no aria-sort).
TEST(ui_data_table_hidden_primary_keeps_priority) {
  Screen s;
  mount(s);
  press(s, s.get_by_role(Role::ColumnHeader, "Group"));
  press(s, s.get_by_role(Role::ColumnHeader, "Score"), platform::ModShift);
  g_table.set_visible(Group, false);
  s.act();
  Element* score = s.get_by_role(Role::ColumnHeader, "Score");
  EXPECT_EQ(attr_of(score, "aria-sort"), "(none)");
  EXPECT_EQ(attr_of(score, "aria-description"), "Sort priority 2, ascending");
  EXPECT(find(testing::text_content(score).str(), "2") >= 0);
  EXPECT_EQ(attr_of(s.get_by_role(Role::ColumnHeader, "Name"), "aria-sort"), "none");
}

// A comparison may return any negative or positive value, INT_MIN too, in either direction.
TEST(ui_data_table_order_compare_extremes) {
  constexpr u32 n = 40;
  Fn<i32(u32, u32, u32)> cmp = [](u32 a, u32 b, u32) -> i32 {
    u32 x = (a * 7) % n, y = (b * 7) % n;
    return x < y ? i32(-2147483647 - 1) : x > y ? 2147483647 : 0;
  };
  DataTableOrder order;
  TableSort desc[] = {{.column = 0, .direction = SortDirection::Descending}};
  order.build(n, Slice<const TableSort>(desc, 1), "", {}, {}, cmp);
  REQUIRE_EQ(order.size(), n);
  u32 bad = 0;
  for (u32 r = 1; r < n; r++) bad += (order.at(r - 1) * 7) % n < (order.at(r) * 7) % n;
  EXPECT_EQ(bad, 0);
}

static Element* find_input(Element* el) {
  if (!el || el->tag == Tag::Input) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* f = find_input(c)) return f;
  return nullptr;
}

// The note input in the row of the record shown as `name`.
static Element* note_of(Screen& s, Str name) {
  Element* text = s.query_by_text(name);
  return text ? find_input(row_of(text)) : nullptr;
}

// recycle = false: a cell's own state (an uncontrolled input) stays with its record through sorts;
// when the items change it follows the record's key, and without a key the rows start over (the
// note does not show up on another record).
TEST(ui_data_table_unrecycled_rows_follow_records) {
  for (u32 keyed = 0; keyed < 2; keyed++) {
    Screen s;
    mount(s, {.recycle = false, .keyed = keyed == 1, .inputs = true});
    REQUIRE(note_of(s, "Item 01"));
    s.type(note_of(s, "Item 01"), "edited");
    REQUIRE_EQ(note_of(s, "Item 01")->text, "edited");
    Element* name = s.get_by_role(Role::ColumnHeader, "Name");
    press(s, name);
    press(s, name);  // descending
    EXPECT_EQ(note_of(s, "Item 01")->text, "edited");
    press(s, name);  // unsorted
    // Record 0 is deleted: record 1 is item 0 now.
    g_cfg.shift = 1;
    g_cfg.count = kItems - 1;
    g_cfg.version++;
    rerender(s);
    REQUIRE(note_of(s, "Item 01") && note_of(s, "Item 02"));
    if (keyed) EXPECT_EQ(note_of(s, "Item 01")->text, "edited");
    for (u32 r = keyed ? 2 : 1; r < kItems; r++) {
      char buf[16];
      int n = snprintf(buf, sizeof buf, "Item %02u", r);
      Element* note = note_of(s, Str(buf, (usize)n));
      EXPECT(note && note->text == Str(""));
    }
  }
}

// A new key function: the keys are taken again before the items change, so the selection follows
// the selected record, not the record that had its key under the old function.
TEST(ui_data_table_key_function_change) {
  Screen s;
  mount(s, {.keyed = true});
  g_cfg.key_flip = true;
  rerender(s);
  press(s, s.get_all_by_role(Role::Checkbox, "Select row")[1]);
  REQUIRE(selection().contains(1));
  g_cfg.version++;
  rerender(s);
  EXPECT_EQ(selection().size(), 1);
  EXPECT(selection().contains(1));
  // Without a key the next change clears the selection.
  g_cfg.keyed = false;
  rerender(s);
  EXPECT(selection().contains(1));
  g_cfg.version++;
  rerender(s);
  EXPECT_EQ(selection().size(), 0);
}

// A refresh with the same records under a new key function (one capturing the new array): the
// selection and the rows' elements follow the records from the old keys.
TEST(ui_data_table_refresh_with_captured_items) {
  static const u32 first[kItems] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
  static const u32 reversed[kItems] = {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};
  Screen s;
  mount(s, {.recycle = false, .keyed = true, .inputs = true, .ids = first});
  press(s, s.get_all_by_role(Role::Checkbox, "Select row")[1]);  // Item 01
  s.type(note_of(s, "Item 01"), "edited");
  g_cfg.ids = reversed;
  g_cfg.version++;
  rerender(s);
  EXPECT_EQ(selection().size(), 1);
  EXPECT(selection().contains(10));
  EXPECT_EQ(record_of(g_table.item(10)), 1);
  EXPECT_EQ(note_of(s, "Item 01")->text, "edited");
}

// Every row's note is empty.
static bool notes_empty(Screen& s) {
  for (u32 r = 0; r < kItems; r++) {
    char buf[16];
    int n = snprintf(buf, sizeof buf, "Item %02u", r);
    Element* note = note_of(s, Str(buf, (usize)n));
    if (!note || note->text != Str("")) return false;
  }
  return true;
}

// New keys for the same items (no new version): an element made for one record never goes to
// another (the rows remount); the same keys from a new function keep the elements, their focus
// and caret.
TEST(ui_data_table_rekey_same_items) {
  static const u32 copy[kItems] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
  Screen s;
  mount(s, {.recycle = false, .keyed = true, .inputs = true});
  Element* note = note_of(s, "Item 01");
  s.type(note, "edited");
  s.key(Key::Left);
  s.key(Key::Left);  // the caret before "ed"
  g_cfg.ids = copy;  // another function, the same keys
  rerender(s);
  EXPECT(note_of(s, "Item 01") == note);
  EXPECT(s.rt.doc.focus == note);
  s.rt.input({.kind = EventKind::Text, .codepoint = 'X'});  // typed where the caret was, not refocused
  s.act();
  EXPECT_EQ(note->text, "editXed");
  g_cfg.ids = nullptr;
  g_cfg.key_flip = true;  // Item 10 has Item 01's key now
  rerender(s);
  EXPECT(notes_empty(s));
  // Without a key: the items are the rows' identities again.
  s.type(note_of(s, "Item 02"), "fresh");
  REQUIRE_EQ(note_of(s, "Item 02")->text, "fresh");
  g_cfg.keyed = false;
  rerender(s);
  EXPECT(notes_empty(s));
}

// A new key function on an empty table: nothing to compare, the table stays empty and takes items.
TEST(ui_data_table_empty_key_change) {
  Screen s;
  mount(s, {.count = 0, .keyed = true});
  g_cfg.key_flip = true;
  rerender(s);
  EXPECT_EQ(g_table.rows(), 0);
  EXPECT(s.query_by_text("No results."));
  g_cfg.count = kItems;
  g_cfg.version++;
  rerender(s);
  EXPECT_EQ(g_table.rows(), kItems);
}

// The record whose name shows at height y.
static u32 record_at(Element* el, Screen& s, f32 y) {
  if (el->tag == Tag::Text && el->text.len() > 5 && memcmp(el->text.ptr, "Item ", 5) == 0) {
    Rect r = s.box(el);
    if (r.y0 <= y && y < r.y1) {
      u32 v = 0;
      for (usize i = 5; i < el->text.len() && el->text[i] >= '0' && el->text[i] <= '9'; i++) v = v * 10 + (u32)(el->text[i] - '0');
      return v;
    }
  }
  for (Element* c = el->first; c; c = c->next)
    if (u32 v = record_at(c, s, y); v != kNoIndex) return v;
  return kNoIndex;
}

// Items appended (then removed) without keys above the rows in view (sorted by name, descending):
// the scroll position follows the first visible item (its key, the item, is the same in the new items).
TEST(ui_data_table_unkeyed_append_keeps_anchor) {
  Screen s;
  mount(s, {.count = 100000});
  Element* name = s.get_by_role(Role::ColumnHeader, "Name");
  press(s, name);
  press(s, name);
  REQUIRE_EQ(g_table.item(0), 99999);
  Element* grid = s.get_by_role(Role::Grid, "Items");
  Rect r = s.box(grid);
  V2 at = {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
  for (u32 i = 0; i < 20; i++) {
    s.rt.input({.kind = EventKind::Wheel, .pos = at, .wheel = {0, -3}});
    s.act();
  }
  u32 before = record_at(s.rt.doc.root, s, at.y);
  REQUIRE(before != kNoIndex && before < 99990);  // scrolled: the position anchors
  g_cfg.count = 200000;
  g_cfg.version++;
  u64 probes = virtual_list_anchor_probes();
  rerender(s);
  REQUIRE_EQ(g_table.item(0), 199999);
  EXPECT_EQ(record_at(s.rt.doc.root, s, at.y), before);
  EXPECT(virtual_list_anchor_probes() - probes <= 4);  // the old index, then shifted by the new items
  // The new items removed again: the anchor (past the new count) moves up by the removed count.
  g_cfg.count = 100000;
  g_cfg.version++;
  probes = virtual_list_anchor_probes();
  rerender(s);
  REQUIRE_EQ(g_table.item(0), 99999);
  EXPECT_EQ(record_at(s.rt.doc.root, s, at.y), before);
  EXPECT(virtual_list_anchor_probes() - probes <= 4);
}

// Keyed changes of 100k items with rows selected re-render without heap allocations once warm.
TEST(ui_data_table_warm_version_bumps_allocate_nothing) {
  Screen s;
  mount(s, {.count = 100000, .keyed = true});
  press(s, s.get_by_text("Item 02"));
  for (u32 i = 0; i < 3; i++) s.key(Key::Down, platform::ModShift);
  REQUIRE_EQ(selection().size(), 4);
  auto bump = [&] {
    g_cfg.version++;
    rerender(s);
  };
  for (u32 i = 0; i < 24; i++) bump();
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 6; i++) bump();
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  EXPECT_EQ(selection().size(), 4);
  EXPECT(selection().contains(2) && selection().contains(5));
}

// With sort_key, compare does not sort: a new compare sorts nothing again; without sort_key
// (the strategy switches) compare sorts.
TEST(ui_data_table_unused_compare_change) {
  Screen s;
  mount(s, {.both = true});
  press(s, s.get_by_role(Role::ColumnHeader, "Score"));
  TableSort asc[] = {{.column = Score, .direction = SortDirection::Ascending}};
  REQUIRE(rows_are(asc, 1));
  g_key_calls = 0;
  g_cfg.compare_salt = 7;
  rerender(s);
  EXPECT_EQ(g_key_calls, 0);
  EXPECT(rows_are(asc, 1));
  g_cfg.unsorted = true;  // no sort_key: the reversed compare sorts
  rerender(s);
  TableSort desc[] = {{.column = Score, .direction = SortDirection::Descending}};
  EXPECT(rows_are(desc, 1));
}

// Passing more than kDataTableMaxColumns columns clamps to kDataTableMaxColumns in release builds
// without resetting sorts, visibility, widths, or bumping view on subsequent renders.
TEST(ui_data_table_over_max_columns_clamps_without_resetting) {
  static DataTableColumn cols[kDataTableMaxColumns + 1];
  static char names[kDataTableMaxColumns + 1][12];
  static usize g_ncols = 0;
  static DataTableHandle g_wide;
  for (u32 i = 0; i <= kDataTableMaxColumns; i++) {
    int n = snprintf(names[i], sizeof names[i], "Col %u", i);
    cols[i] = {.title = Str(names[i], (usize)n), .width = 80, .sortable = true};
  }
#if IW_DEBUG
  g_ncols = kDataTableMaxColumns;
#else
  g_ncols = kDataTableMaxColumns + 1;
#endif
  Screen s;
  route(s);
  s.mount(+[]() {
    DataTableHandle t = use_data_table({.columns = Slice<const DataTableColumn>(cols, g_ncols),
                                            .count = kItems,
                                            .sort_key = [](u32 item, u32 c) { return (u64)(item + c); }});
    g_wide = t;
    return DataTable({.table = t,
                          .cell = [](u32 item, u32 c) { return txt("", fmt("%u:%u", item, c)); },
                          .classes = "h-[300px] w-[600px]"});
  });
  REQUIRE_EQ(g_wide.ref.get().columns.len, kDataTableMaxColumns);
  g_wide.sort(0);
  g_wide.set_visible(1, false);
  s.act();
  REQUIRE_EQ(g_wide.ref.get().nsorts, 1u);
  REQUIRE(!g_wide.visible(1));
  u32 view = g_wide.ref.get().view;
  u64 gen = g_wide.ref.get().gen;
  g_wide.tick.set(g_wide.tick.get() + 1);
  s.act();
  g_wide.tick.set(g_wide.tick.get() + 1);
  s.act();
  EXPECT_EQ(g_wide.ref.get().view, view);
  EXPECT_EQ(g_wide.ref.get().gen, gen);
  EXPECT_EQ(g_wide.ref.get().nsorts, 1u);
  EXPECT(!g_wide.visible(1));
}

// Non-finite and non-positive column width / min_width values are sanitized to positive finite
// defaults so neither stored widths nor VirtualTable column descriptors hold NaN, Inf, or <= 0.
TEST(ui_data_table_sanitizes_non_finite_and_negative_column_widths) {
  static const DataTableColumn bad_cols[] = {
      {.title = "NaN", .width = __builtin_nanf(""), .min_width = __builtin_nanf("")},
      {.title = "PosInf", .width = __builtin_inff(), .min_width = __builtin_inff()},
      {.title = "Neg", .width = -10.f, .min_width = -10.f},
      {.title = "NegInf", .width = -__builtin_inff(), .min_width = 0.f},
  };
  static DataTableHandle g_bad;
  Screen s;
  route(s);
  s.mount(+[]() {
    DataTableHandle t = use_data_table({.columns = Slice<const DataTableColumn>(bad_cols, IW_COUNT(bad_cols)), .count = 2, .selectable = false});
    g_bad = t;
    return DataTable({.table = t,
                          .cell = [](u32 item, u32 c) { return txt("", fmt("%u:%u", item, c)); },
                          .classes = "h-[240px] w-[600px]"});
  });
  DataTableState& st = g_bad.ref.get();
  const DataTableState::Bank& bank = components::detail::data_table_bank(st);
  REQUIRE_EQ(bank.count, (u32)IW_COUNT(bad_cols));
  for (u32 c = 0; c < IW_COUNT(bad_cols); c++) {
    EXPECTF(__builtin_isfinite(st.widths[c]) && st.widths[c] > 0, "col %u width=%g", c, (f64)st.widths[c]);
    EXPECTF(__builtin_isfinite(bank.columns[c].width) && bank.columns[c].width > 0, "bank col %u width=%g", c,
            (f64)bank.columns[c].width);
    EXPECTF(__builtin_isfinite(bank.columns[c].min_width) && bank.columns[c].min_width > 0, "bank col %u min_width=%g", c,
            (f64)bank.columns[c].min_width);
  }
  Array<Element*> headers = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(headers.len, IW_COUNT(bad_cols));
  for (u32 c = 0; c < headers.len; c++) {
    Rect r = s.box(headers[c]);
    EXPECTF(__builtin_isfinite(r.w()) && r.w() > 0, "header %u box width=%g", c, (f64)r.w());
  }
}

}  // namespace iw::ui::test_data_table