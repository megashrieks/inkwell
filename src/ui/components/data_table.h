#pragma once
// DataTable: a table of many rows (a million as cheaply as thirty: only the rows in view exist, see
// VirtualTable in ui/virtual_list.h) built from the Table parts' classes, with what a data table
// needs around them: column definitions, sorting (stable, several columns with Shift), filtering,
// column visibility, row selection with checkboxes, resizable columns, keyboard navigation, and
// empty and loading states.
//
//   constexpr DataTableColumn kColumns[] = {
//       {.title = "Status", .width = 130, .sortable = true, .cell_classes = "capitalize"},
//       {.title = "Email", .width = 260, .sortable = true, .hideable = false},
//       {.title = "Amount", .width = 120, .sortable = true, .align_end = true},
//   };
//   Node* Payments() {
//     DataTableHandle table = use_data_table({
//         .columns = Slice<const DataTableColumn>(kColumns, 3),
//         .count = payments.len,
//         .sort_key = [](u32 item, u32 column) -> u64 { return payment_key(item, column); },
//         .filter = [](u32 item, Str query) { return find(payment_email(item), query) >= 0; }});
//     return div("flex flex-col gap-4",
//                   div("flex items-center gap-2", DataTableFilter(table, {.placeholder = "Filter emails..."}),
//                          DataTableColumnsMenu(table, {})),
//                   DataTable({.table = table,
//                                  .cell = [](u32 item, u32 column) { return payment_cell(item, column); },
//                                  .classes = "h-[420px] rounded-md border",
//                                  .aria_label = "Payments"}),
//                   txt("text-sm text-muted-foreground",
//                           fmt("%llu of %u row(s) selected.", table.selected(), table.rows())));
//   }
//
// Items and rows. The app's data are `count` items (0 .. count-1, the app's indices); the table shows
// rows: the items that pass the filter, in sort order (DataTableHandle::item(row)). Callbacks get
// items and logical columns (indices into DataTableOptions::columns), never rows or visible
// columns. The selection is of rows (StateHandle<Selection>, ranges), and follows its items when
// the order changes (a sort, a filter). Bump DataTableOptions::version when the data change: the
// rows are filtered (with an empty query too) and sorted again; with
// DataTableOptions::key the selection follows the selected items' keys, else it is cleared.
//
// Sorting. A header click sorts by that column (ascending, descending, then unsorted); Shift+click
// (Shift+Enter on a focused header) adds the column as the next sort level, or flips it, then
// removes it. Sorts are stable: equal rows keep item order. With sort_key, each level is a byte-wise
// counting sort of 64-bit keys (O(n), byte passes every key shares are skipped); otherwise compare
// sorts by a stable merge sort.
//
// Selection: the first column holds checkboxes (Select all in the header: indeterminate while
// some rows are selected); a press on a row's checkbox toggles it, with Shift it adds the range
// from the anchor. Rows select as in a VirtualList (click, Ctrl/Cmd and Shift ranges, the arrow
// keys, Page, Home, End, Shift to extend, Ctrl+A, Space, Enter activates: DataTableProps::on_activate).
//
// Performance: the order (filter and sort) is computed in the render after what it depends on
// changed, into arrays kept across renders; re-renders that change nothing in it (a selection, a
// hover, scrolling) allocate nothing once warm.
//
// Unity builds: include "ui/virtual_list.cpp" with the app's other implementation files.
#include "base/hash.h"
#include "ui/components/button.h"
#include "ui/components/feedback.h"
#include "ui/components/form.h"
#include "ui/components/menu.h"
#include "ui/icons.h"
#include "ui/virtual_list.h"

namespace iw::ui::components {

constexpr u32 kDataTableMaxSorts = 8;
constexpr u32 kDataTableMaxColumns = 64;

// The checkbox of a row (not focusable: the rows have the keyboard) and the states over the rows.
constexpr Str kDataTableRowCheckboxExtra = "grid place-content-center";
constexpr Str kDataTableRowCheckbox = class_literals::joined<kCheckbox, kDataTableRowCheckboxExtra>;
constexpr Str kDataTable = "relative flex min-h-0 flex-col";
constexpr Str kDataTableBody = "min-h-0 flex-1";
constexpr Str kDataTableEmpty =
    "pointer-events-none absolute inset-x-0 top-[37px] flex h-24 items-center justify-center text-sm "
    "text-muted-foreground";
constexpr Str kDataTableLoading = "pointer-events-none absolute inset-x-0 top-[37px] bottom-0 overflow-hidden bg-background";
constexpr Str kDataTableLoadingRow = "flex h-[37px] items-center gap-4 border-b border-border px-3";

struct DataTableColumn {
  Str title;
  f32 width = 160;  // initial width, logical px
  f32 min_width = 48;
  bool sortable = false;
  bool hideable = true;  // listed in DataTableColumnsMenu
  bool resizable = true;
  bool align_end = false;  // aligned to the end (numbers): right, left in right to left tables
  bool hidden = false;     // hidden at first
  Str cell_classes;  // merged into the column's cells
};

// The rows: the items that pass the filter, sorted. Usable without a table (tests, benchmarks).
// Arrays are kept and reused: building again allocates nothing once they are large enough.
struct DataTableOrder {
  bool identity = true;  // every item in item order: no storage
  u32 count = 0;         // items
  Array<u32> items;      // row -> item (not identity)
  Array<u32> scratch;
  Array<u64> keys, scratch_keys;

  u32 size() const { return identity ? count : items.len; }
  u32 at(u32 row) const { return identity ? row : items[row]; }

  // Levels whose direction is None are skipped. With neither key nor compare, the rows are not sorted.
  void build(u32 n, Slice<const TableSort> sorts, Str query, const Fn<bool(u32 item, Str query)>& filter,
             const Fn<u64(u32 item, u32 column)>& key, const Fn<i32(u32 a, u32 b, u32 column)>& compare) {
    count = n;
    TableSort levels[kDataTableMaxSorts];
    u32 nlevels = 0;
    if (key || compare)
      for (const TableSort& s : sorts)
        if (s.direction != SortDirection::None && nlevels < kDataTableMaxSorts) levels[nlevels++] = s;
    // The filter sees every query, the empty one included: it can drop items on its own (removed
    // records). A leading run of passing items needs no storage: all passing and unsorted is the identity.
    u32 passed = n;
    if (filter)
      for (passed = 0; passed < n && filter(passed, query);) passed++;
    identity = passed == n && !nlevels;
    items.clear();
    if (identity) return;
    items.reserve(n);
    for (u32 i = 0; i < passed; i++) items.data[i] = i;
    items.len = passed;
    for (u32 i = passed + 1; i < n; i++)
      if (filter(i, query)) items.data[items.len++] = i;
    if (!nlevels || items.len < 2) return;
    if (key) {
      // Least significant level first: each pass is stable, so earlier levels decide and ties keep
      // the previous level's order (item order under all of them).
      for (u32 l = nlevels; l-- > 0;) sort_by_key(levels[l].column, levels[l].direction == SortDirection::Descending, key);
    } else {
      merge_sort(Slice<const TableSort>(levels, nlevels), compare);
    }
  }

 private:
  void sort_by_key(u32 column, bool descending, const Fn<u64(u32, u32)>& key) {
    u32 n = items.len;
    keys.resize(n);
    scratch_keys.resize(n);
    scratch.resize(n);
    u64 flip = descending ? ~0ull : 0;
    u64 *k = keys.data, *k2 = scratch_keys.data;
    u32 *v = items.data, *v2 = scratch.data;
    u32 hist[8][256];
    memset(hist, 0, sizeof hist);
    for (u32 r = 0; r < n; r++) {
      u64 x = key(v[r], column) ^ flip;
      k[r] = x;
      for (u32 b = 0; b < 8; b++) hist[b][(x >> (b * 8)) & 255]++;
    }
    for (u32 b = 0; b < 8; b++) {
      u32* h = hist[b];
      u32 shift = b * 8;
      if (h[(k[0] >> shift) & 255] == n) continue;  // every key has this byte: the pass moves nothing
      u32 sum = 0;
      for (u32 d = 0; d < 256; d++) {
        u32 c = h[d];
        h[d] = sum;
        sum += c;
      }
      for (u32 r = 0; r < n; r++) {
        u32 at = h[(k[r] >> shift) & 255]++;
        k2[at] = k[r];
        v2[at] = v[r];
      }
      swap(k, k2);
      swap(v, v2);
    }
    if (v != items.data) memcpy(items.data, v, (usize)n * sizeof(u32));
  }

  void merge_sort(Slice<const TableSort> levels, const Fn<i32(u32, u32, u32)>& compare) {
    u32 n = items.len;
    scratch.resize(n);
    auto cmp = [&](u32 a, u32 b) {
      for (const TableSort& s : levels) {
        i32 r = compare(a, b, s.column);
        // The sign flips without negating r (-INT_MIN overflows).
        if (r) return s.direction != SortDirection::Descending ? r : r > 0 ? -1 : 1;
      }
      return 0;
    };
    u32 *src = items.data, *dst = scratch.data;
    // Runs of 8 by insertion sort, then bottom-up merges; both stable.
    constexpr u32 kRun = 8;
    for (u32 lo = 0; lo < n; lo += kRun) {
      u32 hi = min(n, lo + kRun);
      for (u32 i = lo + 1; i < hi; i++) {
        u32 x = src[i], j = i;
        for (; j > lo && cmp(src[j - 1], x) > 0; j--) src[j] = src[j - 1];
        src[j] = x;
      }
    }
    for (u32 width = kRun; width < n; width *= 2) {
      for (u32 lo = 0; lo < n; lo += 2 * width) {
        u32 mid = min(n, lo + width), hi = min(n, lo + 2 * width), a = lo, b = mid, o = lo;
        while (a < mid && b < hi) dst[o++] = cmp(src[b], src[a]) < 0 ? src[b++] : src[a++];
        while (a < mid) dst[o++] = src[a++];
        while (b < hi) dst[o++] = src[b++];
      }
      swap(src, dst);
    }
    if (src != items.data) memcpy(items.data, src, (usize)n * sizeof(u32));
  }
};

struct DataTableOptions {
  // The columns (static, or app data that outlives the table). A different slice starts over
  // (sorts, visibility and widths).
  Slice<const DataTableColumn> columns;
  u32 count = 0;     // items
  u64 version = 0;   // bump when the items change: the rows are filtered and sorted again
  // Sorting: an ascending 64-bit key of an item in a column (fast: counting sorts by byte), or, when null, a
  // comparison (< 0: a before b). Null both: the columns do not sort.
  Fn<u64(u32 item, u32 column)> sort_key{};
  Fn<i32(u32 a, u32 b, u32 column)> compare{};
  // Whether an item is shown for the query (DataTableFilter's text, empty when the box is). Runs for
  // every item whenever the rows are built, also with an empty query: return true there to show the
  // item, false to drop it (e.g. a removed record after a version bump). query is valid during the call.
  Fn<bool(u32 item, Str query)> filter{};
  // An item's identity: unique, and the record's across changes (a new key function, one capturing
  // the new items, gives a record the key it had). When the items change (version or count), the
  // selection follows the selected items' keys to their new rows, and rows that are not recycled
  // keep their elements; without key the selection is cleared (with the anchor and the cursor) and
  // those rows start over. New keys for the same items (the key function changed, the version did
  // not) remount the rows that are not recycled when any item's key changed.
  Fn<u64(u32 item)> key{};
  bool selectable = true;  // the checkbox column and the row selection
  bool multiple = true;    // false: at most one selected row (no Select all)
};

struct DataTableState {
  struct Bank {
    TableColumn columns[kDataTableMaxColumns + 1];
    u32 logical[kDataTableMaxColumns + 1];  // kNoIndex: the checkbox column
    u32 count = 0;
  };

  Slice<const DataTableColumn> columns;
  u32 count = 0;
  u64 version = 0;
  Fn<u64(u32, u32)> sort_key{};
  Fn<i32(u32, u32, u32)> compare{};
  Fn<bool(u32, Str)> filter{};
  Fn<u64(u32)> key{};
  bool selectable = true, multiple = true;
  bool loading = false;  // the latest DataTable render's
  // The view: sort levels (logical columns), the filter query, hidden columns and widths.
  TableSort sorts[kDataTableMaxSorts]{};
  u32 nsorts = 0;
  String query;
  u64 hidden = 0;
  f32 widths[kDataTableMaxColumns]{};
  u64 view = 1;  // bumped by sort and filter changes
  // What the order was built from, the order and the previous one (the selection follows items).
  u64 built_view = 0, built_version = 0;
  u32 built_count = kNoIndex;
  DataTableOrder order, previous;
  Array<u32> where;  // item -> row, while remapping the selection
  u64 gen = 0;       // bumped by every build: the rows render again
  // Bumped when the rows' keys name other items (items replaced without keys, new keys for the same
  // items): rows that are not recycled remount (VirtualTableProps::epoch).
  u64 epoch = 0;
  Array<u8> remap_scratch;  // Selection::remap's
  // VirtualTable's columns and sorts, double-buffered (a new slice: the table sees the change).
  Bank banks[2];
  u32 bank = 0;
  u64 bank_hidden = 0;
  bool bank_valid = false, bank_selectable = false, bank_sortable = false;
  // With DataTableOptions::key: the built items' keys (item_keys) and, while the selection is
  // remapped after the items changed, the old ones and the new items in key order. keys_valid:
  // item_keys are the built items' (a snapshot the next change of the items maps from, whatever
  // key function comes then); keys_stale: the key function changed, the keys are taken again.
  Array<u64> item_keys, prev_item_keys;
  DataTableOrder by_key;
  bool keys_valid = false, keys_stale = false;
  TableSort shown[2][kDataTableMaxSorts]{};
  u32 nshown[2] = {};
  u32 shown_bank = 0;
  // The latest DataTable render's callbacks.
  Fn<Node*(u32 item, u32 column)> cell{};
  Fn<Str(u32 item)> label{};
  Fn<void(u32 item)> on_activate{};
  StateHandle<Selection> selection;
  StateHandle<u64> tick;
#if IW_DEBUG
  Site site;                         // use_data_table's caller, for diagnostics
  bool warned_empty_filter = false;  // the filter rejected every item for the empty query (logged once)
#endif

  void changed() {
    if (tick.alive()) tick.set(tick.get() + 1);
  }
  u32 level_of(u32 column) const {
    for (u32 l = 0; l < nsorts; l++)
      if (sorts[l].column == column) return l;
    return kNoIndex;
  }
};

// The table's state, from use_data_table. Trivially copyable: capture it in callbacks. Calls change
// the view and render the component that called use_data_table again.
struct DataTableHandle {
  Ref<DataTableState> ref;
  StateHandle<u64> tick;
  StateHandle<Selection> selection;

  u32 rows() const {
    DataTableState* s = ref.ptr();
    return s ? s->order.size() : 0;
  }
  u32 item(u32 row) const {
    DataTableState* s = ref.ptr();
    return s && row < s->order.size() ? s->order.at(row) : kNoIndex;
  }
  Str query() const {
    DataTableState* s = ref.ptr();
    return s ? s->query.str() : Str();
  }
  void set_query(Str q) const {
    DataTableState* s = ref.ptr();
    if (!s || s->query.str() == q) return;
    s->query.clear();
    s->query.append(q);
    s->view++;
    s->changed();
  }
  Slice<const TableSort> sorts() const {
    DataTableState* s = ref.ptr();
    return s ? Slice<const TableSort>(s->sorts, s->nsorts) : Slice<const TableSort>();
  }
  void set_sorts(Slice<const TableSort> levels) const {
    DataTableState* s = ref.ptr();
    if (!s) return;
    s->nsorts = 0;
    for (const TableSort& l : levels)
      if (s->nsorts < kDataTableMaxSorts && l.direction != SortDirection::None && l.column < s->columns.len &&
          s->level_of(l.column) == kNoIndex)
        s->sorts[s->nsorts++] = {.column = l.column, .direction = l.direction};
    s->view++;
    s->changed();
  }
  // A header click (add: with Shift). Without add: the column alone, ascending, descending, then
  // unsorted. With add: a new last level (ascending), or the column's level flips, then goes.
  void sort(u32 column, bool add = false) const {
    DataTableState* s = ref.ptr();
    if (!s || column >= s->columns.len) return;
    u32 l = s->level_of(column);
    if (!add) {
      SortDirection next = SortDirection::Ascending;
      if (s->nsorts == 1 && l == 0)
        next = s->sorts[0].direction == SortDirection::Ascending ? SortDirection::Descending : SortDirection::None;
      s->nsorts = 0;
      if (next != SortDirection::None) s->sorts[s->nsorts++] = {.column = column, .direction = next};
    } else if (l == kNoIndex) {
      if (s->nsorts == kDataTableMaxSorts) return;
      s->sorts[s->nsorts++] = {.column = column, .direction = SortDirection::Ascending};
    } else if (s->sorts[l].direction == SortDirection::Ascending) {
      s->sorts[l].direction = SortDirection::Descending;
    } else {
      for (u32 k = l + 1; k < s->nsorts; k++) s->sorts[k - 1] = s->sorts[k];
      s->nsorts--;
    }
    s->view++;
    s->changed();
  }
  bool visible(u32 column) const {
    DataTableState* s = ref.ptr();
    return s && column < s->columns.len && !(s->hidden >> column & 1);
  }
  void set_visible(u32 column, bool show) const {
    DataTableState* s = ref.ptr();
    if (!s || column >= s->columns.len || visible(column) == show) return;
    s->hidden ^= 1ull << column;
    s->changed();
  }
  f32 width(u32 column) const {
    DataTableState* s = ref.ptr();
    return s && column < s->columns.len ? s->widths[column] : 0;
  }
  u64 selected() const { return selection.alive() ? selection.get().size() : 0; }
  void clear_selection() const {
    if (selection.alive() && !selection.get().empty()) selection.update([](Selection& x) { x.clear(); });
  }
};

namespace detail {

// The current items' keys (DataTableOptions::key), once per change of the items.
inline void data_table_keys(DataTableState& s) {
  s.item_keys.resize(s.count);
  for (u32 i = 0; i < s.count; i++) s.item_keys[i] = s.key(i);
  s.keys_valid = true;
  s.keys_stale = false;
}

// A new key function (or none) for the same items: the keys are taken again; rows that are not
// recycled remount when they name other items (an element stays with the item it was made for).
inline void data_table_rekey(DataTableState& s) {
  if (!s.keys_stale) return;
  s.keys_stale = false;
  if (!s.key) {
    if (s.keys_valid) s.epoch++;
    s.keys_valid = false;
    return;
  }
  if (!s.keys_valid) {
    data_table_keys(s);
    s.epoch++;
    return;
  }
  swap(s.item_keys, s.prev_item_keys);
  data_table_keys(s);
  if (s.count && memcmp(s.item_keys.data, s.prev_item_keys.data, sizeof(u64) * s.count)) s.epoch++;
}

// The current item with this key (s.by_key sorted), kNoIndex when none.
inline u32 data_table_find(const DataTableState& s, u64 key) {
  const Array<u32>& v = s.by_key.items;
  u32 lo = 0, hi = v.len;
  while (lo < hi) {
    u32 mid = lo + (hi - lo) / 2;
    if (s.item_keys[v[mid]] < key) lo = mid + 1;
    else hi = mid;
  }
  return lo < v.len && s.item_keys[v[lo]] == key ? v[lo] : kNoIndex;
}

inline void data_table_build(DataTableState& s) {
  bool first = s.built_count == kNoIndex;
  bool replaced = !first && (s.built_version != s.version || s.built_count != s.count);
  bool remap = !first && s.selection.alive();
  if (remap) {
    const Selection& x = s.selection.get();
    remap = x.ranges.len || x.anchor != kNoIndex || x.cursor != kNoIndex;
  }
  // Old items' keys, when the items changed: the selection and the rows follow them.
  bool keyed = replaced && s.keys_valid && s.key;
  if (first || replaced) {
    swap(s.item_keys, s.prev_item_keys);
    s.keys_valid = s.keys_stale = false;
    if (s.key) data_table_keys(s);
    if (replaced && !keyed) s.epoch++;
  } else {
    data_table_rekey(s);
  }
  swap(s.order, s.previous);
  s.order.build(s.count, Slice<const TableSort>(s.sorts, s.nsorts), s.query.str(), s.filter, s.sort_key, s.compare);
#if IW_DEBUG
  // A filter written for a non-empty query only (q.len() && ...) hides every row now that it runs
  // with the empty query too.
  if (!s.warned_empty_filter && s.filter && s.count && !s.query.len() && !s.order.identity && !s.order.items.len) {
    s.warned_empty_filter = true;
    log_info("ui: DataTable (use_data_table at %s:%u): the filter rejects every item for the empty query; return true when "
             "the query is empty (the filter now also runs with an empty query), e.g. "
             "[](u32 item, Str q) { return !q.len() || matches(item, q); } (logged once per table)",
             s.site.file ? s.site.file : "?", s.site.line);
  }
#endif
  s.built_view = s.view;
  s.built_version = s.version;
  s.built_count = s.count;
  s.gen++;
  if (!remap) return;
  if (replaced && !keyed) {
    // Indices name other items now: nothing to follow.
    s.selection.update([](Selection& x) {
      x.clear();
      x.anchor = x.cursor = kNoIndex;
    });
    return;
  }
  // The selected rows, the anchor and the cursor follow their items (a filtered out item leaves):
  // by index while the items are the same, else by key.
  u32 rows = s.order.size();
  s.where.resize(s.count);
  for (u32& r : s.where) r = kNoIndex;
  for (u32 r = 0; r < rows; r++) s.where[s.order.at(r)] = r;
  DataTableState* p = &s;
  if (keyed) {
    TableSort level{.column = 0};
    s.by_key.build(s.count, Slice<const TableSort>(&level, 1), Str(), Fn<bool(u32, Str)>(),
                   [p](u32 item, u32) { return p->item_keys[item]; }, Fn<i32(u32, u32, u32)>());
    s.selection.update([p, rows](Selection& x) {
      x.remap(rows, [p](u32 old) {
        if (old >= p->previous.size()) return kNoIndex;
        u32 item = p->previous.at(old);
        if (item >= p->prev_item_keys.len) return kNoIndex;
        item = data_table_find(*p, p->prev_item_keys[item]);
        return item < p->where.len ? p->where[item] : kNoIndex;
      }, &p->remap_scratch);
    });
    return;
  }
  s.selection.update([p, rows](Selection& x) {
    x.remap(rows, [p](u32 old) {
      if (old >= p->previous.size()) return kNoIndex;
      u32 item = p->previous.at(old);
      return item < p->where.len ? p->where[item] : kNoIndex;
    }, &p->remap_scratch);
  });
}

inline f32 data_table_min_width(f32 v) { return __builtin_isfinite(v) && v > 0 ? v : 48.f; }
inline f32 data_table_width(f32 w, f32 lo) { return max(lo, __builtin_isfinite(w) && w > 0 ? w : 160.f); }

inline const DataTableState::Bank& data_table_bank(DataTableState& s) {
  bool sortable = s.sort_key || s.compare;
  if (s.bank_valid && s.bank_hidden == s.hidden && s.bank_selectable == s.selectable && s.bank_sortable == sortable)
    return s.banks[s.bank];
  s.bank ^= 1;
  s.bank_valid = true;
  s.bank_hidden = s.hidden;
  s.bank_selectable = s.selectable;
  s.bank_sortable = sortable;
  DataTableState::Bank& b = s.banks[s.bank];
  b.count = 0;
  if (s.selectable) {
    b.columns[0] = {.title = "Select", .width = 40, .min_width = 40, .resizable = false};
    b.logical[b.count++] = kNoIndex;
  }
  for (u32 c = 0; c < s.columns.len; c++) {
    if (s.hidden >> c & 1) continue;
    const DataTableColumn& d = s.columns[c];
    b.columns[b.count] = {.title = d.title,
                          .width = s.widths[c],
                          .min_width = data_table_min_width(d.min_width),
                          .sortable = d.sortable && sortable,
                          .resizable = d.resizable,
                          .align_end = d.align_end,
                          .cell_classes = d.cell_classes};
    b.logical[b.count++] = c;
  }
  return b;
}

inline u32 data_table_logical(DataTableState* s, u32 visible) {
  if (!s) return kNoIndex;
  const DataTableState::Bank& b = s->banks[s->bank];
  return visible < b.count ? b.logical[visible] : kNoIndex;
}

inline Slice<const TableSort> data_table_shown(DataTableState& s, const DataTableState::Bank& b) {
  TableSort now[kDataTableMaxSorts];
  u32 n = 0;
  for (u32 l = 0; l < s.nsorts; l++)
    for (u32 v = 0; v < b.count; v++)
      if (b.logical[v] == s.sorts[l].column)
        now[n++] = {.column = v, .direction = s.sorts[l].direction, .priority = (u8)(l + 1)};
  u32 cur = s.shown_bank;
  bool same = n == s.nshown[cur];
  for (u32 i = 0; same && i < n; i++) same = now[i] == s.shown[cur][i];
  if (!same) {
    cur = s.shown_bank ^= 1;
    for (u32 i = 0; i < n; i++) s.shown[cur][i] = now[i];
    s.nshown[cur] = n;
  }
  return Slice<const TableSort>(s.shown[cur], s.nshown[cur]);
}

inline Node* data_table_head(Ref<DataTableState> ref, u32 visible) {
  DataTableState* s = ref.ptr();
  u32 c = data_table_logical(s, visible);
  if (!s) return nullptr;
  if (c == kNoIndex) {
    // Single selection: no Select all, the column is named for assistive technology only.
    if (!s->multiple) return el(Tag::Span, "sr-only", "Select");
    u64 selected = s->selection.alive() ? s->selection.get().size() : 0;
    u32 rows = s->order.size();
    bool all = rows && selected >= rows;
    // While loading the rows are not shown: Select all waits for them.
    return component(CheckboxRoot, CheckboxProps{.checked = all,
                                            .indeterminate = selected && !all,
                                            .disabled = s->loading,
                                            .label = "Select all",
                                            .on_checked_change = [ref](bool) {
                                              DataTableState* s = ref.ptr();
                                              if (!s || s->loading || !s->multiple || !s->selection.alive()) return;
                                              u32 n = s->order.size();
                                              bool every = n && s->selection.get().size() >= n;
                                              s->selection.update([every, n](Selection& x) {
                                                if (every) x.clear();
                                                else x.select_all(n);
                                              });
                                            }});
  }
  return txt("min-w-0 truncate", s->columns[c].title);
}

inline Node* data_table_cell(Ref<DataTableState> ref, u32 row, u32 visible) {
  DataTableState* s = ref.ptr();
  u32 c = data_table_logical(s, visible);
  if (!s || row >= s->order.size()) return nullptr;
  if (c != kNoIndex) return s->cell ? s->cell(s->order.at(row), c) : nullptr;
  bool on = s->selection.alive() && s->selection.get().contains(row);
  Node* indicator = on ? el(Tag::Span, kCheckboxIndicator, icon("size-3.5", icons::Check))
                             ->data("slot", "checkbox-indicator")
                             ->data("state", "checked")
                       : nullptr;
  return el(Tag::Span, kDataTableRowCheckbox, indicator)
      ->role("checkbox")
      ->aria("checked", on ? Str("true") : Str("false"))
      ->aria("label", "Select row")
      ->data("state", on ? Str("checked") : Str("unchecked"))
      ->data("slot", "checkbox")
      ->on(EventType::PointerDown, [ref, row](Event& e) {
        DataTableState* s = ref.ptr();
        if (!s || !s->selection.alive() || e.button != platform::MouseButton::Left) return;
        e.stop_propagation();  // the row's press would select this row alone
        bool shift = (e.mods & platform::ModShift) != 0;
        s->selection.update([row, shift](Selection& x) {
          if (shift) x.extend(row, true);
          else x.toggle(row);
        });
      });
}

}  // namespace detail

// The table's state: call it in the component that renders the DataTable (and its filter and menu).
// The rows are filtered and sorted here, when what they depend on changed.
inline DataTableHandle use_data_table(const DataTableOptions& o, Site site = Site()) {
  HookScope scope(site);
  Ref<DataTableState> ref = use_ref(DataTableState{});
  StateHandle<u64> tick = use_state<u64>(0);
  StateHandle<Selection> selection = use_selection({.multiple = o.multiple});
  DataTableState& s = ref.get();
  usize ncols = min<usize>(o.columns.len, kDataTableMaxColumns);
  if (o.columns.data != s.columns.data || ncols != s.columns.len) {
    IW_ASSERT(o.columns.len <= kDataTableMaxColumns);
    s.columns = Slice<const DataTableColumn>(o.columns.data, ncols);
    s.hidden = 0;
    for (u32 c = 0; c < s.columns.len; c++) {
      f32 lo = detail::data_table_min_width(s.columns[c].min_width);
      s.widths[c] = detail::data_table_width(s.columns[c].width, lo);
      if (s.columns[c].hidden) s.hidden |= 1ull << c;
    }
    s.nsorts = 0;
    s.view++;
    s.bank_valid = false;
  }
  if (o.selectable != s.selectable) s.bank_valid = false;
  // New callbacks (Fn compares by bytes: the function and its captures) sort or filter again when
  // they are in use; the bank sees whether the columns sort.
  if (memcmp(&o.filter, &s.filter, sizeof o.filter)) s.view++;
  // Only the callback that sorts counts: sort_key when set, else compare.
  bool by_key = (bool)o.sort_key;
  if (s.nsorts && (by_key != (bool)s.sort_key || (by_key ? memcmp(&o.sort_key, &s.sort_key, sizeof o.sort_key)
                                                          : memcmp(&o.compare, &s.compare, sizeof o.compare))))
    s.view++;
  // Another key function (or none): the keys are taken again. The snapshot of the built items' keys
  // stays: when the items change in the same render (a function capturing the new items), the
  // selection follows the records from it.
  if (memcmp(&o.key, &s.key, sizeof o.key)) s.keys_stale = true;
  if (o.multiple != selection.get().multiple) {
    bool multiple = o.multiple;
    selection.update([multiple](Selection& x) {
      x.multiple = multiple;
      x.version++;
      if (multiple || x.size() <= 1) return;
      x.select(x.cursor != kNoIndex && x.contains(x.cursor) ? x.cursor : x.first());
    });
  }
  s.count = o.count;
  s.version = o.version;
  s.sort_key = o.sort_key;
  s.compare = o.compare;
  s.filter = o.filter;
  s.key = o.key;
  s.selectable = o.selectable;
  s.multiple = o.multiple;
  s.selection = selection;
  s.tick = tick;
#if IW_DEBUG
  s.site = site;
#endif
  if (s.built_view != s.view || s.built_version != s.version || s.built_count != s.count) detail::data_table_build(s);
  else detail::data_table_rekey(s);
  return {ref, tick, selection};
}

struct DataTableProps {
  DataTableHandle table;
  // The content of a cell: an item in a logical column (the table makes the cell around it).
  Fn<Node*(u32 item, u32 column)> cell{};
  Fn<Str(u32 item)> label{};          // type-to-select
  Fn<void(u32 item)> on_activate{};   // Enter on the cursor row, a double click
  // Skeleton rows over the table, aria-busy; the selection stays as it is (Select all is disabled,
  // presses and keys do not change it).
  bool loading = false;
  // See Recycling in ui/virtual_list.h: false gives each row its own element (cells holding their own
  // state, an uncontrolled input, do not move to another item when the rows scroll or sort).
  bool recycle = true;
  f32 row_height = 37;
  u64 version = 0;  // bump when what the cells show changes without the items changing
  Str empty = "No results.";
  Str classes;      // the box: size (a bounded height), border, rounding
  Str row_classes;
  Str aria_label;
};

// The table: a VirtualTable (role grid with a selection, else table) in a box with the empty and
// loading states. Render it in the component that called use_data_table.
inline Node* DataTable(const DataTableProps& p) {
  Ref<DataTableState> ref = p.table.ref;
  DataTableState* s = ref.ptr();
  if (!s) return nullptr;
  s->cell = p.cell;
  s->label = p.label;
  s->on_activate = p.on_activate;
  s->loading = p.loading;
  const DataTableState::Bank& bank = detail::data_table_bank(*s);
  Slice<const TableSort> shown = detail::data_table_shown(*s, bank);
  u32 rows = p.loading ? 0 : s->order.size();
  u64 version = hash_combine(hash_combine(hash_u64(s->gen), hash_bytes(&p.cell, sizeof p.cell)), p.version);
  VirtualTableProps t{.columns = Slice<const TableColumn>(bank.columns, bank.count),
                      .count = rows,
                      .row_height = p.row_height,
                      .cell = [ref](u32 row, u32 c) { return detail::data_table_cell(ref, row, c); },
                      .header = [ref](u32 c) { return detail::data_table_head(ref, c); },
                      // A row's identity: the record's key, else the item. It anchors the scroll
                      // position; with the epoch it keys the rows that are not recycled (sorts and
                      // filters keep them, items replaced without keys and new keys remount them).
                      .key = [ref](u32 row) -> u64 {
                        DataTableState* s = ref.ptr();
                        if (!s || row >= s->order.size()) return row;
                        u32 item = s->order.at(row);
                        if (s->key && s->keys_valid && item < s->item_keys.len) return s->item_keys[item];
                        return item;
                      },
                      .epoch = s->epoch,
                      .version = version,
                      .recycle = p.recycle,
                      .sorts = shown,
                      .on_sort = [table = p.table](u32 c) { table.sort(detail::data_table_logical(table.ref.ptr(), c)); },
                      .on_sort_add =
                          [table = p.table](u32 c) { table.sort(detail::data_table_logical(table.ref.ptr(), c), true); },
                      .on_resize =
                          [ref](u32 c, f32 w) {
                            DataTableState* s = ref.ptr();
                            u32 l = detail::data_table_logical(s, c);
                            if (l != kNoIndex && l < s->columns.len && __builtin_isfinite(w) && w > 0)
                              s->widths[l] = max(detail::data_table_min_width(s->columns[l].min_width), w);
                          },
                      .row_classes = p.row_classes,
                      .aria_label = p.aria_label};
  if (s->selectable && !p.loading) t.selection = p.table.selection;
  if (p.on_activate)
    t.on_activate = [ref](u32 row) {
      DataTableState* s = ref.ptr();
      if (s && s->on_activate && row < s->order.size()) s->on_activate(s->order.at(row));
    };
  if (p.label)
    t.label = [ref](u32 row) -> Str {
      DataTableState* s = ref.ptr();
      return s && s->label && row < s->order.size() ? s->label(s->order.at(row)) : Str();
    };
  t.classes = kDataTableBody;
  Node* state = nullptr;
  if (p.loading)
    state = div(kDataTableLoading,
                   repeat(6, [&](u32) { return div(kDataTableLoadingRow, Skeleton({.classes = "h-4 w-full"})); }))
                ->role("status")
                ->aria("label", "Loading")
                ->data("slot", "data-table-loading");
  else if (!rows && p.empty.len())
    state = div(kDataTableEmpty, p.empty)->role("status")->data("slot", "data-table-empty");
  Node* box = div(detail::merge(kDataTable, p.classes), VirtualTable(t), state)->data("slot", "data-table");
  if (p.loading) box->aria("busy", "true");
  return box;
}

struct DataTableFilterProps {
  Str placeholder = "Filter...";
  Str classes;
};

// The filter: a text input whose text filters the rows (DataTableOptions::filter).
inline Node* DataTableFilter(DataTableHandle table, const DataTableFilterProps& p) {
  return Input({.classes = detail::merge("max-w-sm", p.classes),
                    .placeholder = p.placeholder,
                    .value = table.query(),
                    .on_input = [table](Event& e) { table.set_query(e.text); }});
}

struct DataTableColumnsMenuProps {
  Str label = "Columns";            // the trigger button's
  Str heading = "Toggle columns";   // the menu's label
  Str classes;                      // the trigger button's
};

// A dropdown menu that shows and hides the hideable columns; extra menu items follow them.
template<typename... C>
Node* DataTableColumnsMenu(DataTableHandle table, const DataTableColumnsMenuProps& p, C&&... extra) {
  DataTableState* s = table.ref.ptr();
  u32 n = s ? (u32)s->columns.len : 0;
  return DropdownMenu(
      {},
      DropdownMenuTrigger({},
                          Button({.variant = ButtonVariant::Outline, .classes = detail::merge("ms-auto", p.classes)},
                                 p.label, icon("", icons::ChevronDown))),
      DropdownMenuContent({.align = overlay::AnchoredAlign::End},
                          p.heading.len() ? DropdownMenuLabel({}, p.heading) : nullptr,
                          repeat(n,
                                    [&](u32 c) -> Node* {
                                      if (!s->columns[c].hideable) return nullptr;
                                      return DropdownMenuCheckboxItem({.checked = table.visible(c),
                                                                       .on_checked_change = [table, c](bool show) {
                                                                         table.set_visible(c, show);
                                                                       }},
                                                                      s->columns[c].title);
                                    }),
                          forward<C>(extra)...));
}

}  // namespace iw::ui::components
