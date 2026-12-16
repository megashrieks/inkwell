# `ui/virtual_list.h`

Virtualized scrollable lists and data tables with row recycling, fixed or Fenwick-indexed variable row heights, `f64` sub-pixel scroll precision beyond DOM limits, sticky group headers, range-compressed multi-selection, and sortable resizable table columns.

`ui/virtual_list.h` builds on `ui/tree.h` so a list or table of a million rows mounts only the rows near the viewport (plus `overscan` pixels beyond each edge). All APIs must be called on the UI thread.

- **Row rendering and recycling**: `VirtualList` renders one bounded scroll container holding a content box sized to all rows and an absolutely positioned row column offset to the first rendered row. Give `VirtualListProps::classes` a bounded height (such as `"h-96"` or `"min-h-0 flex-1"`); an unbounded container grows to fit every row and defeats virtualization. Each `row` callback must return one element (or a component rendering one element) without vertical outer margins. With `recycle = true` (default), rows scrolling out lend their DOM elements to rows scrolling in, ending stale transitions and clearing text selections whenever the item key changes; rows with local component hooks or uncontrolled inputs set `recycle = false` and provide stable `key` callbacks (bumping `epoch` to remount when key meanings change).
- **Fixed and variable heights**: when `row_height > 0`, positions are computed in `O(1)` (`i * row_height`) with zero per-row storage. When `row_height == 0`, unmeasured rows start at `estimate` (clamped to at least `1` px), are measured after each layout, and live in a 64-row-block Fenwick tree (`O(log n)` offsets and hit lookups, about 4 bytes per row).
- **Precision beyond DOM limits**: internal offsets use `f64`, while the DOM content height is capped at `262144` px (`kVirtualDomLimit`, where `f32` still resolves `1/64` px). Above that limit, DOM scroll offsets scale proportionally so the scrollbar thumb remains accurate while wheel events scroll in exact real logical pixels and every row lands within `1/64` px of its true position.
- **Anchoring and notifications**: when rows above the first visible row change height, or items are inserted or removed above it via `VirtualListHandle::splice` or keyed count changes (searching within up to 1024 rows of the prior index), the first visible row stays anchored on screen unless scrolled to the top. `stick_to_bottom` keeps an end-scrolled list pinned to the bottom as rows append or grow. `on_visible` and `on_scroll` coalesce into at most one deferred frame-start timer per list so callbacks can safely update state or unmount the list.
- **Selection and tables**: pass a `StateHandle<Selection>` from `use_selection` for built-in pointer, keyboard, and 1-second prefix type-to-select handling, or pass `row_state` with `kRowStateSelected`, `kRowStateCursor`, and app bits starting at `kRowStateApp` when the application model owns selection. `VirtualTable` layers a horizontally synchronized header with single- or multi-level sorting (`SortDirection`, `TableSort`) and draggable column resizing (`TableColumn`) over `VirtualList`.

Public signatures and examples share `u8`, `u32`, `u64`, `f32`, `f64`, and `usize` (`base/core.h`), `Str` (`base/str.h`), `Array` and `Slice` (`base/array.h`), `Fn` (`base/fn.h`), `Element` and `ScrollAlign` (`ui/dom.h`), and `Node`, `Site`, `Ref`, and `StateHandle` (`ui/tree.h`, including `div`, `txt`, and `fmt`).

```cpp
u32 const kNoIndex;
```

Sentinel `u32` value (`0xFFFFFFFF`) indicating the absence of a valid row or column index across virtual lists, selections, and tables.

- Returned by `Selection::first`, `Selection::last`, `VirtualListHandle::index_of`, and `VirtualListHandle::index_at` when no row matches or the list is empty.
- Used as the default value for `Selection::anchor`, `Selection::cursor`, `TableSort::column`, `VirtualTableProps::sort_column`, and the optional `count` parameter of `Selection::splice`, and as the "filtered out" return value from `Selection::remap` callbacks and the "ungrouped" return value from `VirtualListProps::group_header`.

Example (`kNoIndex.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

auto example() { return kNoIndex; }
```

Returns `kNoIndex` (`0xFFFFFFFF`), demonstrating direct use of the sentinel constant when initializing optional row indices, sort columns, or filter-out results in `Selection::remap`. Comparing query results such as `VirtualListHandle::index_of` or `Selection::first` against `kNoIndex` avoids confusing missing indices with row `0`.

```cpp
struct IndexRange {
  u32 start = 0, end = 0;
  bool empty() const;
  u32 count() const;
  bool contains(u32 i) const;
  bool operator==(const IndexRange&) const = default;
};
```

Half-open row index interval `[start, end)` used for `Selection::ranges`, `VirtualListHandle::visible`, `VirtualListHandle::rendered`, and `VirtualListProps::on_visible`.

- `start` (default `0`) is the inclusive first row index; `end` (default `0`) is the exclusive upper bound.
- Any interval with `end <= start` represents an empty range (`empty() == true`, `count() == 0`, `contains(i) == false`).

```cpp
// IndexRange member
bool empty() const;
```

Returns `true` when `end <= start` (zero rows in `[start, end)`), or `false` when `end > start`.

- Runs in `O(1)` time without touching external state.
- Treats both equal endpoints (`{4, 4}`) and inverted endpoints (`{5, 3}`) as empty.

Example (`type_IndexRange.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const IndexRange& self) {
  return self.empty();
}
```

Calls `self.empty()` on a `const IndexRange&` to test whether the half-open interval contains zero rows (`end <= start`). Checking `empty()` before indexing into an application array guards against both zero-length ranges (`{0, 0}`) and inverted bounds.

```cpp
// IndexRange member
u32 count() const;
```

Returns the number of row indices in `[start, end)`: `end - start` when `end > start`, or `0` when `empty()`.

- Safe against unsigned underflow when `end < start`.
- Runs in `O(1)` time.

Example (`IndexRange_count.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const IndexRange& self) {
  return self.count();
}
```

Calls `self.count()` on a `const IndexRange&` to retrieve the exact number of rows covered by `[start, end)` without risking unsigned wraparound on empty ranges. This is useful for sizing buffers or displaying visible-row counters from `VirtualListHandle::visible`.

```cpp
// IndexRange member
bool contains(u32 i) const;
```

Returns `true` when `i >= start && i < end`, and `false` otherwise (always `false` when the range is empty).

- Uses half-open semantics so `contains(start)` is `true` for non-empty ranges while `contains(end)` is always `false`.
- Runs in `O(1)` time.

Example (`IndexRange_contains.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const IndexRange& self) {
  return self.contains(1);
}
```

Calls `self.contains(1)` on a `const IndexRange&` to test whether row index `1` lies within the half-open interval `[start, end)`. Typical callers check whether a keyboard cursor or updated item currently intersects `VirtualListHandle::visible()` or `VirtualListHandle::rendered()`.

```cpp
// IndexRange member
bool operator==(const IndexRange&) const = default;
```

Defaulted memberwise equality comparing `start == o.start && end == o.end`.

- Compares endpoint values literally, so two empty ranges with different coordinates (such as `{0, 0}` and `{3, 3}`) compare unequal.
- Runs in `O(1)` time.

Example (`IndexRange_operator.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const IndexRange& self, const IndexRange& arg0) {
  return self.operator==(arg0);
}
```

Calls `self.operator==(arg0)` on two `const IndexRange&` values to verify whether both intervals have identical `start` and `end` bounds. `VirtualList` relies on this equality check to suppress redundant `on_visible` notifications when the visible slice has not moved.

```cpp
struct Selection {
  Array<IndexRange> ranges;
  u32 anchor = kNoIndex;
  u32 cursor = kNoIndex;
  bool multiple = true;
  u64 version = 0;
  bool contains(u32 i) const;
  u64 size() const;
  bool empty() const;
  u32 first() const;
  u32 last() const;
  void clear();
  void select(u32 i);
  void toggle(u32 i);
  void add(IndexRange r);
  void remove(IndexRange r);
  void extend(u32 i, bool keep = false);
  void select_all(u32 count);
  void set_cursor(u32 i);
  void splice(u32 at, u32 removed, u32 inserted, u32 count = kNoIndex);
  void remap(u32 count, const Fn<u32(u32)>& where, Array<u8>* scratch = nullptr);
  void clamp(u32 count);
};
```

Range-compressed row selection model shared by `VirtualList` and `VirtualTable`, pairing sorted disjoint intervals with a keyboard `cursor` and Shift-extension `anchor`.

- `ranges` (`Array<IndexRange>`) stays sorted, disjoint, and merged so adjacent ranges combine automatically; selecting all one million rows occupies a single `IndexRange{0, 1000000}`.
- `anchor` (default `kNoIndex`) marks the fixed endpoint for Shift+click and Shift+arrow extensions; `cursor` (default `kNoIndex`) identifies the focused row highlighted with `data-cursor`.
- `multiple` (default `true`) controls whether more than one row can be selected at a time; setting `false` restricts `add`, `extend`, and `select_all` to single-selection semantics.
- `version` (default `0`) increments on every mutating method so lists and tables re-render only when selection state actually changed. Call `splice` on insertions/removals, `remap` on reorders/filters, and `clamp` when shrinking row count directly, always inside `StateHandle<Selection>::update` when owned by `use_selection`.

Example (`type_Selection.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self) {
  return self.clear();
}
```

Calls `self.clear()` on a `Selection&` to drop all selected intervals while leaving `anchor` and `cursor` intact and incrementing `version`. Pass this mutation inside `StateHandle<Selection>::update` when clearing a selection from a toolbar button or Escape shortcut.

```cpp
// Selection member
bool contains(u32 i) const;
```

Returns `true` when row index `i` falls inside any interval in `ranges`, or `false` otherwise.

- Performs a binary search over `ranges` in `O(log ranges.len)` time, independent of how many individual rows are selected.
- Safe to call with `kNoIndex` (returns `false` unless `ranges` includes `0xFFFFFFFF`, which cannot occur for valid row counts).

Example (`Selection_contains.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Selection& self) {
  return self.contains(1);
}
```

Calls `self.contains(1)` on a `const Selection&` to query in `O(log ranges.len)` time whether row `1` is currently selected. Application toolbars and custom row renderers use this check to enable row-specific actions without scanning every selected index.

```cpp
// Selection member
u64 size() const;
```

Returns the total count of selected rows (`u64`) by summing `r.count()` across all intervals in `ranges`.

- Runs in `O(ranges.len)` time rather than `O(selected rows)`, so a million-row range reports its size in one iteration.
- Returns `0` when `empty()` is `true`.

Example (`Selection_size.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Selection& self) {
  return self.size();
}
```

Calls `self.size()` on a `const Selection&` to compute the total number of selected rows as a `u64` across all compressed ranges. Status bars and bulk-action buttons read `size()` to render counts such as `"12 selected"` in `O(ranges.len)` time.

```cpp
// Selection member
bool empty() const;
```

Returns `true` when `ranges.len == 0` (no rows selected), or `false` otherwise.

- Runs in `O(1)` time.
- Ignores `anchor` and `cursor`, which may remain set after `clear()`.

Example (`Selection_empty.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Selection& self) {
  return self.empty();
}
```

Calls `self.empty()` on a `const Selection&` to check in constant time whether any rows are currently selected. Menus and action bars guard destructive bulk commands with `!sel.empty()` so zero-selection clicks remain disabled.

```cpp
// Selection member
u32 first() const;
```

Returns the lowest selected row index (`ranges[0].start`), or `kNoIndex` when `ranges` is empty.

- Runs in `O(1)` time because `ranges` is maintained in strictly increasing order.
- Useful for inspecting the active item in a single-selection list or finding the top of a multi-selection.

Example (`Selection_first.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Selection& self) {
  return self.first();
}
```

Calls `self.first()` on a `const Selection&` to retrieve the smallest selected row index in `O(1)` time, or `kNoIndex` if nothing is selected. Single-select detail panes read `first()` to load the currently highlighted record directly.

```cpp
// Selection member
u32 last() const;
```

Returns the highest selected row index (`ranges.last().end - 1`), or `kNoIndex` when `ranges` is empty.

- Runs in `O(1)` time because `ranges` is sorted and every stored interval is non-empty.
- Equals `first()` whenever exactly one row is selected.

Example (`Selection_last.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Selection& self) {
  return self.last();
}
```

Calls `self.last()` on a `const Selection&` to obtain the largest selected row index in `O(1)` time, or `kNoIndex` when the selection is empty. Pairing `first()` and `last()` quickly bounds the span of selected rows for range summaries or scroll jumps.

```cpp
// Selection member
void clear();
```

Removes all intervals from `ranges` and increments `version`.

- Preserves `anchor` and `cursor` so keyboard navigation continues smoothly from the last focused row.
- Increments `version` even if `ranges` was already empty.

Example: `type_Selection.inc`, above.

```cpp
// Selection member
void select(u32 i);
```

Replaces the selection with the single row `i`, sets both `anchor` and `cursor` to `i`, and increments `version`.

- Passing `i == kNoIndex` is a no-op that leaves `ranges`, `anchor`, `cursor`, and `version` unchanged.
- Works identically whether `multiple` is `true` or `false`.

Example (`Selection_select.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self) {
  return self.select(1);
}
```

Calls `self.select(1)` on a `Selection&` to clear any existing intervals, select only row `1`, move both `anchor` and `cursor` to `1`, and bump `version`. This mirrors a plain primary click or unmodified arrow-key move inside a `VirtualList`.

```cpp
// Selection member
void toggle(u32 i);
```

Flips the selection state of row `i` (removing `{i, i + 1}` if selected or adding `{i, i + 1}` otherwise), moves both `anchor` and `cursor` to `i`, and increments `version`.

- Passing `i == kNoIndex` is a no-op that leaves state and `version` unchanged.
- When `multiple == false` and `i` was unselected, adding `i` replaces any previously selected row because `add` enforces single-selection mode.

Example (`Selection_toggle.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self) {
  return self.toggle(1);
}
```

Calls `self.toggle(1)` on a `Selection&` to invert row `1`'s membership, update `anchor` and `cursor` to `1`, and increment `version`. This matches Ctrl+click (Cmd+click on macOS) or Ctrl+Space in a multi-select `VirtualList`.

```cpp
// Selection member
void add(IndexRange r);
```

Adds the half-open interval `r` (`[r.start, r.end)`) to `ranges`, merging any overlapping or adjacent ranges, and increments `version`.

- If `r.empty()`, returns immediately without modifying `ranges` or `version`.
- When `multiple == false`, clears `ranges` and selects only the last row of the interval (`{r.end - 1, r.end}`).
- Does not modify `anchor` or `cursor`.

Example (`Selection_add.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self, IndexRange r) {
  return self.add(r);
}
```

Calls `self.add(r)` on a `Selection&` to merge the half-open `IndexRange` `r` into `ranges` and increment `version` while preserving existing `anchor` and `cursor` values. Adjacent intervals automatically coalesce into one range so repeated additions never fragment storage.

```cpp
// Selection member
void remove(IndexRange r);
```

Removes every index in the half-open interval `r` (`[r.start, r.end)`) from `ranges`, trimming, erasing, or splitting existing intervals as needed, and increments `version`.

- If `r.empty()`, returns immediately without modifying `ranges` or `version`.
- Does not modify `anchor` or `cursor`.

Example (`Selection_remove.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self, IndexRange r) {
  return self.remove(r);
}
```

Calls `self.remove(r)` on a `Selection&` to subtract the half-open `IndexRange` `r` from `ranges` and bump `version`. When `r` lies strictly inside an existing selected interval, `remove` automatically splits that interval into left and right pieces.

```cpp
// Selection member
void extend(u32 i, bool keep = false);
```

Extends the selection from `anchor` to row `i` (inclusive on both ends), moves `cursor` to `i`, and increments `version`.

- If `i == kNoIndex`, returns immediately without modifying state or `version`.
- If `anchor == kNoIndex`, initializes `anchor = i` first.
- When `multiple == false`, selects only `{i, i + 1}` regardless of `keep`. When `multiple == true`, replaces `ranges` with `[min(anchor, i), max(anchor, i) + 1)` if `keep == false` (Shift+click / Shift+arrows), or merges that span into existing `ranges` if `keep == true` (Ctrl+Shift / Cmd+Shift).

Example (`Selection_extend.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self) {
  return self.extend(1);
}
```

Calls `self.extend(1)` on a `Selection&` (with default `keep = false`) to select the inclusive span from `anchor` through row `1`, move `cursor` to `1`, and bump `version`. Pass `keep = true` to union the new range with existing selections as in Ctrl+Shift+click.

```cpp
// Selection member
void select_all(u32 count);
```

Selects all rows in `[0, count)` as a single interval when `multiple == true`, and increments `version`.

- When `multiple == false`, does nothing (leaves `ranges` and `version` unchanged).
- When `count == 0` and `multiple == true`, clears `ranges` and increments `version`. Leaves `anchor` and `cursor` unchanged.

Example (`Selection_select_all.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self) {
  return self.select_all(1);
}
```

Calls `self.select_all(1)` on a `Selection&` to replace `ranges` with `{0, 1}` in multi-select mode and increment `version`. In a million-row list, `select_all(1000000)` stores one single `IndexRange` in `O(1)` memory.

```cpp
// Selection member
void set_cursor(u32 i);
```

Sets `cursor = i` and increments `version` without changing `ranges` or `anchor`.

- Passing `kNoIndex` clears the keyboard cursor highlight (`data-cursor`).
- Used by Ctrl+arrow (Cmd+arrow on macOS) navigation to move focus across rows without altering the selection.

Example (`Selection_set_cursor.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self) {
  return self.set_cursor(1);
}
```

Calls `self.set_cursor(1)` on a `Selection&` to move the keyboard focus cursor to row `1` and bump `version` without modifying `ranges` or `anchor`. Virtual lists use this operation for modifier-assisted cursor movement and right-click context focus.

```cpp
// Selection member
void splice(u32 at, u32 removed, u32 inserted, u32 count = kNoIndex);
```

Updates selected ranges, `anchor`, and `cursor` after `removed` items starting at `at` were deleted and `inserted` items were inserted at `at` (removals applied before insertions), then increments `version`.

- Indices below `at` stay fixed; indices in `[at, at + removed)` leave `ranges` (while `anchor`/`cursor` inside the removed block move to `at`); indices at or above `at + removed` shift by `(i64)inserted - (i64)removed`, merging adjacent intervals if removal closed the gap between them.
- When `count != kNoIndex` (the new total row count after the splice), calls `clamp(count)` afterward so removing trailing rows clamps `anchor` and `cursor` onto the new last row (or `kNoIndex` if empty).

Example (`Selection_splice.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self) {
  return self.splice(1, 1, 1);
}
```

Calls `self.splice(1, 1, 1)` on a `Selection&` to reflect replacing one row at index `1` with one newly inserted row, dropping any prior selection on old index `1` while keeping indices above and below aligned. Pair `Selection::splice` with `VirtualListHandle::splice` when editing list data in place.

```cpp
// Selection member
void remap(u32 count, const Fn<u32(u32)>& where, Array<u8>* scratch = nullptr);
```

Translates the selection, `anchor`, and `cursor` across a reorder or filter where `where(old_index)` returns the new index in `[0, count)` (or `kNoIndex` / any value `>= count` when the item was filtered out), then increments `version`.

- Rebuilds minimal sorted, merged intervals in `O(selected rows + count)` time using a `count`-byte bitmap.
- Pass an optional persistent `Array<u8>* scratch` buffer to avoid temporary heap allocations on repeated sorts or live search filtering; `remap` resizes `*scratch` to `count` and reuses its capacity.
- If `anchor` or `cursor` mapped out of range (`>= count`), it falls back to `first()` (or `kNoIndex` if no selected items survived).

Example (`Selection_remap.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self, const Fn<u32(u32)>& where) {
  return self.remap(1, where);
}
```

Calls `self.remap(1, where)` on a `Selection&` to map every previously selected index, `anchor`, and `cursor` through `where` into the new `1`-row layout. Passing a reused `Array<u8>*` scratch buffer makes repeated live-filter or sort remaps allocation-free once warmed up.

```cpp
// Selection member
void clamp(u32 count);
```

Removes any selected indices at or past `count`, clamps `anchor` and `cursor` into `[0, count - 1]` (or `kNoIndex` when `count == 0`), and increments `version`.

- Safe to call when `count == 0` (empties `ranges` and sets `anchor = cursor = kNoIndex`).
- `VirtualList` also clamps out-of-bounds selections automatically before processing pointer or keyboard input if the caller shrank `VirtualListProps::count` without clamping.

Example (`Selection_clamp.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Selection& self) {
  return self.clamp(1);
}
```

Calls `self.clamp(1)` on a `Selection&` to discard any selected rows at index `1` or higher and bring `anchor` and `cursor` back within `[0, 0]`. Call `clamp` after truncating a backing array when full `splice` or `remap` tracking is unnecessary.

```cpp
struct SelectionOptions {
  bool multiple = true;  // false: at most one row (Selection::multiple)
};
```

Configuration passed to `use_selection` when creating a component-owned selection state.

- `multiple` (default `true`): initializes `Selection::multiple` on mount. Setting `false` restricts the selection to at most one row.

```cpp
StateHandle<Selection> use_selection(const SelectionOptions& o = {}, Site site = Site());
```

Hook that allocates a component-owned `StateHandle<Selection>` initialized with `Selection::multiple = o.multiple` on mount.

- `o` defaults to `{}` (`multiple = true`); `site` defaults to the caller's source location (`Site`) and opens a `HookScope`.
- Because initialization runs lazily on mount, later changes to `o.multiple` do not overwrite the stored `Selection`; update `Selection::multiple` explicitly via `StateHandle::update` if toggling modes dynamically.
- Pass the returned `StateHandle<Selection>` to `VirtualListProps::selection` or `VirtualTableProps::selection`.

Example (`use_selection.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_selection({.multiple = false});
}
```

Calls `use_selection({.multiple = false})` inside a component render to create a single-selection `StateHandle<Selection>` scoped to that component's lifetime. Pass the returned handle to `VirtualListProps::selection` or `VirtualTableProps::selection` to enable click and keyboard single-row selection.

```cpp
u32 const kRowStateSelected;
```

Row-state bit (`1u << 0`) returned from `VirtualListProps::row_state` or `VirtualTableProps::row_state` to mark a row as selected in app-owned selection mode.

- Causes the reconciled row element to receive `aria-selected="true"` and `data-state="selected"` (unselected rows in `row_state` mode receive `aria-selected="false"`).
- Ignored when `VirtualListProps::selection` is also alive (debug builds log a one-time conflict message).

```cpp
u32 const kRowStateCursor;
```

Row-state bit (`1u << 1`) returned from `VirtualListProps::row_state` or `VirtualTableProps::row_state` to mark a row as the keyboard cursor row in app-owned selection mode.

- Causes the reconciled row element to receive the `data-cursor=""` attribute so `data-cursor:` utility classes highlight it.
- Can be combined with `kRowStateSelected` and app-defined bits starting at `kRowStateApp`.

```cpp
u32 const kRowStateApp;
```

Lowest application-defined row-state bit (`1u << 2`) available for custom per-row flags returned by `VirtualListProps::row_state` or `VirtualTableProps::row_state`.

- Bits `2..23` (`kRowStateApp` and the `21` bits above it, `22` app bits total) are tracked per rendered row; changing any of those bits across a `row_state_version` bump forces that row's callback to re-render so it can reflect states such as cut, drop-target, or pending-sync.
- Bits `24..31` are masked off internally and do not trigger re-renders; keep custom bit flags within `1u << 2` through `1u << 23`.

Example (`row_state.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

u32 example(bool selected, bool cursor, bool cut) {
  return (selected ? kRowStateSelected : 0u) | (cursor ? kRowStateCursor : 0u) | (cut ? kRowStateApp : 0u);
}
```

Combines `kRowStateSelected`, `kRowStateCursor`, and `kRowStateApp` into a `u32` bitmask representing a row's selected, cursor, and custom cut state for `VirtualListProps::row_state`. Whenever `row_state_version` bumps, the list re-renders only rows whose returned bits actually changed.

```cpp
struct VirtualListHandle {
  Ref<VirtualListState> ref;
  bool alive() const;
  void scroll_to_index(u32 index, ScrollAlign align = ScrollAlign::Nearest) const;
  u32 index_of(const Element* el) const;
  void scroll_to_offset(f64 y) const;
  void scroll_by(f64 dy) const;
  f64 scroll_offset() const;
  f64 scroll_max() const;
  f64 content_height() const;
  f32 viewport_height() const;
  bool at_top() const;
  bool at_bottom() const;
  IndexRange visible() const;
  IndexRange rendered() const;
  u32 count() const;
  usize state_bytes() const;
  f64 row_offset(u32 index) const;
  f32 row_height(u32 index) const;
  u32 index_at(f64 y) const;
  Element* scroller() const;
  Element* row_element(u32 index) const;
  void splice(u32 at, u32 removed, u32 inserted) const;
  void reset_heights() const;
  void focus() const;
};
```

Trivially copyable handle to a virtual list's persistent state (`Ref<VirtualListState> ref`), created with `use_virtual_list` and bound via `VirtualListProps::handle` or `VirtualTableProps::handle`.

- Owned by the component that called `use_virtual_list`: scroll offset, measured heights, and keyed reading anchor survive unmounting and remounting the `VirtualList` itself, and are released when the owning component unmounts.
- Safe to capture by value in event handlers, effects, and timers. When `!alive()`, every mutator is a no-op, numeric queries return `0`, index queries return `kNoIndex`, range queries return `{}`, element queries return `nullptr`, and `at_top()` / `at_bottom()` return `true`.
- Binding the same handle to a second `VirtualList` transfers ownership cleanly so unmount cleanup of the previous list cannot detach the new one. Calling `scroll_to_offset` or `scroll_by` while detached replaces the saved keyed reading anchor using the last measured viewport without invoking the old model.

```cpp
// VirtualListHandle member
bool alive() const;
```

Returns `true` while the component that called `use_virtual_list` remains mounted, or `false` after it unmounts (or on a default-constructed handle).

- Note that `alive()` reflects the owning component's lifetime, not whether a `VirtualList` is currently mounted with the handle (check `scroller() != nullptr` to test active list mounting).
- Runs in `O(1)` time.

Example (`type_VirtualListHandle.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.alive();
}
```

Calls `self.alive()` on a `const VirtualListHandle&` to check whether the component that created the handle via `use_virtual_list` is still mounted. Checking `alive()` lets asynchronous callbacks skip unnecessary work once the owning view has unmounted.

```cpp
// VirtualListHandle member
void scroll_to_index(u32 index, ScrollAlign align = ScrollAlign::Nearest) const;
```

Scrolls the list so row `index` appears according to `align` (`ScrollAlign::Nearest` by default).

- Clamps `index` to `count() - 1`; no-op when `!alive()` or `count() == 0`.
- Cancels any active touch fling or smooth scroll motion, updates the list offset immediately, schedules a re-render (taking effect in the current frame if called from a layout effect), and runs up to `4` layout refinement passes for variable-height lists as newly rendered rows are measured.
- With sticky `group_header`, `ScrollAlign::Start` and `ScrollAlign::Nearest` align non-header rows below their group's pinned header (row `1` below header `0` aligns to `0` when top padding, header, and row fit together in the viewport); `ScrollAlign::Center` and `ScrollAlign::End` use the entire viewport.

Example (`VirtualListHandle_scroll_to_index.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.scroll_to_index(0);
}
```

Calls `self.scroll_to_index(0)` on a `const VirtualListHandle&` (using default `ScrollAlign::Nearest`) to bring row `0` into view and stop any active fling motion. Pass `ScrollAlign::Start` or `ScrollAlign::Center` to pin search hits or jump targets to a predictable screen position.

```cpp
// VirtualListHandle member
u32 index_of(const Element* el) const;
```

Returns the row index (`0 .. count() - 1`) that contains DOM element `el`, or `kNoIndex` if the handle is dead, `el == nullptr`, or `el` lies outside rendered rows.

- Walks `el` and its ancestors up to the row column or sticky group-header slot; returns `kNoIndex` for clicks in empty space below the last row or inside a `VirtualTable` header.
- Essential for app-owned `row_state` event handlers attached to an ancestor of the list. Runs in `O(rendered rows + depth)` time.

Example (`VirtualListHandle_index_of.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self, const Element* target) {
  return self.index_of(target);
}
```

Calls `self.index_of(target)` on a `const VirtualListHandle&` to resolve an event's `Element*` target back to its logical row index (or `kNoIndex` outside rows). Ancestor pointer and context-menu handlers use `index_of` to connect DOM targets with application rows in `row_state` mode.

```cpp
// VirtualListHandle member
void scroll_to_offset(f64 y) const;
```

Scrolls directly to real logical pixel offset `y` from the top of the content, clamped to `[0, scroll_max()]`.

- Cancels any pending `scroll_to_index` and stops active fling or smooth-scroll motion. Non-finite inputs clamp safely (`+inf` to `scroll_max()`, `NaN` or `-inf` to `0`).
- When the list is currently unmounted (detached), clears any saved keyed reading anchor and stores the new starting offset for the next mount without queuing `on_scroll` or `on_visible`.
- When mounted and the clamped offset changed, places rows immediately, settles visible ranges, and queues a deferred `on_scroll` notification.

Example (`VirtualListHandle_scroll_to_offset.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.scroll_to_offset(1.0);
}
```

Calls `self.scroll_to_offset(1.0)` on a `const VirtualListHandle&` to move the list to `1.0` logical pixels from the top of its scrolled content, clamping automatically to `[0, scroll_max()]`. Unlike DOM scroll offsets, `y` is always in real `f64` pixels even on lists taller than `262144` px.

```cpp
// VirtualListHandle member
void scroll_by(f64 dy) const;
```

Scrolls relative to the current `scroll_offset()` by `dy` real logical pixels, forwarding directly to `scroll_to_offset(scroll_offset() + dy)`.

- Positive `dy` scrolls downward toward later rows; negative `dy` scrolls upward toward row `0`, clamped to `[0, scroll_max()]`.
- No-op when `!alive()`.

Example (`VirtualListHandle_scroll_by.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.scroll_by(1.0);
}
```

Calls `self.scroll_by(1.0)` on a `const VirtualListHandle&` to advance the vertical scroll position by `1.0` real logical pixels relative to the current offset. Custom wheel accelerators, toolbar step buttons, or drag-auto-scroll timers call `scroll_by` without reading `scroll_offset()` manually.

```cpp
// VirtualListHandle member
f64 scroll_offset() const;
```

Returns the current vertical scroll offset in real logical pixels (`f64`), or `0` when `!alive()`.

- Exact across lists of any height, including lists taller than `kVirtualDomLimit` (`262144` px) where the DOM element's `scroll().y` is scaled down.
- Reflects programmatic calls (`scroll_to_offset`, `scroll_to_index`) immediately before the next render paints.

Example (`VirtualListHandle_scroll_offset.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.scroll_offset();
}
```

Calls `self.scroll_offset()` on a `const VirtualListHandle&` to read the list's current real vertical scroll position in `f64` logical pixels. Applications read `scroll_offset()` inside `on_scroll` callbacks to persist scroll position or update custom scroll indicators.

```cpp
// VirtualListHandle member
f64 scroll_max() const;
```

Returns the largest valid vertical scroll offset (`max(0.0, content_height() - viewport_height)` in `f64` logical pixels), or `0` when `!alive()`.

- Before the first layout completes, uses the mounted document's viewport height as the viewport estimate.
- Returns `0` whenever all rows plus padding fit within the viewport.

Example (`VirtualListHandle_scroll_max.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.scroll_max();
}
```

Calls `self.scroll_max()` on a `const VirtualListHandle&` to retrieve the maximum reachable vertical scroll offset in real `f64` logical pixels. Dividing `scroll_offset()` by `scroll_max()` (when positive) gives an exact `[0, 1]` scroll progress fraction across any list height.

```cpp
// VirtualListHandle member
f64 content_height() const;
```

Returns the total vertical height of the scrolled content in real logical pixels (`f64`): `padding_top` + all row heights + `padding_bottom` + the scroller element's own vertical padding, or `0` when `!alive()`.

- Exact in `O(1)` for both fixed-height lists (`count * row_height`) and variable-height lists (cached Fenwick total).
- Can exceed `kVirtualDomLimit` (`262144` px) freely because it is computed in `f64`.

Example (`VirtualListHandle_content_height.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.content_height();
}
```

Calls `self.content_height()` on a `const VirtualListHandle&` to query the total real logical pixel height of all rows and vertical padding combined. Telemetry overlays and custom minimaps use `content_height()` to scale markers proportionally across millions of rows.

```cpp
// VirtualListHandle member
f32 viewport_height() const;
```

Returns the scroll container's padding-box height (`f32` logical pixels) as measured in the most recent layout pass, or `0` when `!alive()` or before the first layout.

- Reflects the list's own bounded scroll container height, not the outer window height.
- Updates automatically whenever the scroll container resizes.

Example (`VirtualListHandle_viewport_height.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.viewport_height();
}
```

Calls `self.viewport_height()` on a `const VirtualListHandle&` to read the scroll container's latest laid-out padding-box height in logical pixels. Custom page-step controls use `viewport_height()` to compute proportional `scroll_by` distances.

```cpp
// VirtualListHandle member
bool at_top() const;
```

Returns `true` when `!alive()` or `scroll_offset() <= 0`, and `false` otherwise.

- Runs in `O(1)` time.
- Note that an unmounted/dead handle returns `true` because its effective offset is `0`.

Example (`VirtualListHandle_at_top.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.at_top();
}
```

Calls `self.at_top()` on a `const VirtualListHandle&` to check whether the list is positioned at the very top of its content. Headers and toolbars use `at_top()` to show or hide a top scroll-shadow divider only once the user scrolls down.

```cpp
// VirtualListHandle member
bool at_bottom() const;
```

Returns `true` when `!alive()` or `scroll_offset() >= scroll_max() - 1` (within `1` logical pixel of the end), and `false` otherwise.

- Matches the same 1 px tolerance used internally by `VirtualListProps::stick_to_bottom` to keep chat logs pinned while new messages arrive.
- Runs in `O(1)` time and returns `true` for a dead or empty handle.

Example (`VirtualListHandle_at_bottom.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.at_bottom();
}
```

Calls `self.at_bottom()` on a `const VirtualListHandle&` to test whether the scroll position sits within `1` logical pixel of the end of the list. Chat and log views use `at_bottom()` to toggle a floating `"Jump to latest"` button when the user scrolls up.

```cpp
// VirtualListHandle member
IndexRange visible() const;
```

Returns the half-open `IndexRange` of rows intersecting the viewport as of the last settled frame, or `{}` when `!alive()`, unmounted, or empty.

- Matches the range delivered to `VirtualListProps::on_visible` (though `visible()` reflects the latest settled state immediately, while `on_visible` delivers asynchronously at the next frame start).
- Always a subset of `rendered()` once a frame has settled.

Example (`VirtualListHandle_visible.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.visible();
}
```

Calls `self.visible()` on a `const VirtualListHandle&` to retrieve the half-open `IndexRange` of rows currently intersecting the list viewport. Data-fetching layers inspect `visible()` to prioritize loading thumbnails or metadata for on-screen items first.

```cpp
// VirtualListHandle member
IndexRange rendered() const;
```

Returns the half-open `IndexRange` of rows currently materialized as DOM elements (visible rows plus `overscan` and any recycling pool cushion), or `{}` when `!alive()`, unmounted, or empty.

- Every index `i` inside `rendered()` has a live DOM element reachable via `row_element(i)` once committed.
- Runs in `O(1)` time.

Example (`VirtualListHandle_rendered.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.rendered();
}
```

Calls `self.rendered()` on a `const VirtualListHandle&` to inspect the half-open `IndexRange` of rows currently mounted in the DOM including overscan. Tests and diagnostics compare `rendered().count()` against `count()` to confirm virtualization stays bounded.

```cpp
// VirtualListHandle member
u32 count() const;
```

Returns the list's current row count (`u32`) as last configured by `VirtualListProps::count` or adjusted by `VirtualListHandle::splice`, or `0` when `!alive()`.

- Reflects `splice` edits immediately even before the next component render runs.
- Runs in `O(1)` time.

Example (`VirtualListHandle_count.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.count();
}
```

Calls `self.count()` on a `const VirtualListHandle&` to read the list's current row count without threading the backing container into helper callbacks. Guarding programmatic index jumps against `count()` prevents unintended clamping on empty lists.

```cpp
// VirtualListHandle member
usize state_bytes() const;
```

Returns the memory footprint in bytes (`usize`) held by the list's internal state (the state struct plus heap capacities of height/Fenwick arrays, recycling slot arrays, item-key arrays, and row-state caches; DOM `Element` memory is excluded), or `0` when `!alive()`.

- Constant with respect to `count` when `row_height > 0` (fixed height keeps zero per-row storage).
- Scales at roughly `4` bytes per row plus `8` bytes per 64-row block when `row_height == 0` (variable heights).

Example (`VirtualListHandle_state_bytes.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.state_bytes();
}
```

Calls `self.state_bytes()` on a `const VirtualListHandle&` to inspect the heap bytes owned directly by the list's virtualization bookkeeping. Benchmarks and memory panels use `state_bytes()` to confirm fixed-height lists stay O(1) and variable-height lists stay near 4 bytes per row.

```cpp
// VirtualListHandle member
f64 row_offset(u32 index) const;
```

Returns the top vertical offset of row `min(index, count())` from the top of the scrolled content in real `f64` logical pixels (including `padding_top` and the scroller's own top padding), or `0` when `!alive()`.

- Passing `index == count()` returns the bottom edge of the last row (before `padding_bottom`).
- Runs in `O(1)` for fixed-height lists and `O(log n)` for variable-height lists.

Example (`VirtualListHandle_row_offset.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.row_offset(0);
}
```

Calls `self.row_offset(0)` on a `const VirtualListHandle&` to compute row `0`'s top coordinate in real `f64` logical pixels from the start of the scrolled content. Calling `row_offset(i)` lets callers position custom overlays or compute exact `scroll_to_offset` targets.

```cpp
// VirtualListHandle member
f32 row_height(u32 index) const;
```

Returns the logical pixel height (`f32`) of row `index`, or `0` when `!alive()` or `index >= count()`.

- Returns `VirtualListProps::row_height` for fixed-height lists; for variable-height lists, returns the last measured height or `VirtualListProps::estimate` if row `index` has not been rendered and measured yet.
- Runs in `O(1)` time.

Example (`VirtualListHandle_row_height.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.row_height(0);
}
```

Calls `self.row_height(0)` on a `const VirtualListHandle&` to read row `0`'s current logical pixel height (fixed height, measured height, or `estimate` before measurement). Returning `0` signals either an out-of-range index or a dead handle.

```cpp
// VirtualListHandle member
u32 index_at(f64 y) const;
```

Returns the row index at real logical pixel offset `y` from the top of the scrolled content, clamped to `[0, count() - 1]`, or `kNoIndex` when `!alive()` or `count() == 0`.

- Offsets at or above `padding_top` return `0`; offsets past the bottom of the last row return `count() - 1`.
- Runs in `O(1)` for fixed-height lists and `O(log n)` for variable-height lists via Fenwick-tree binary descent.

Example (`VirtualListHandle_index_at.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.index_at(1.0);
}
```

Calls `self.index_at(1.0)` on a `const VirtualListHandle&` to map content coordinate `1.0` px to the row index covering that vertical position (or `kNoIndex` in an empty list). Custom drag-and-drop insertion indicators use `index_at` to locate the drop slot from pointer coordinates.

```cpp
// VirtualListHandle member
Element* scroller() const;
```

Returns the live scroll container `Element*` when `alive()` and a `VirtualList` is currently mounted with this handle, or `nullptr` otherwise.

- Useful for reading horizontal scroll (`scroller()->scroll().x`), checking focus (`e.target == handle.scroller()`), or inspecting laid-out viewport geometry.
- The returned pointer is owned by `Document` and remains valid only while the list stays mounted.

Example (`VirtualListHandle_scroller.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.scroller();
}
```

Calls `self.scroller()` on a `const VirtualListHandle&` to obtain the mounted scroll container `Element*` (or `nullptr` if unmounted). Ancestor keyboard handlers compare `e.target == list.scroller()` to decide whether keys belong to the list, and tables read horizontal scroll from it.

```cpp
// VirtualListHandle member
Element* row_element(u32 index) const;
```

Returns the live `Element*` for rendered row `index`, or `nullptr` when `!alive()`, unmounted, or `!rendered().contains(index)`.

- Walks the row column's child list from `rendered().start` to `index` in `O(index - rendered().start)` time.
- With recycling enabled, the returned element may be reassigned to a different item after scrolling; never store it across frames.

Example (`VirtualListHandle_row_element.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.row_element(0);
}
```

Calls `self.row_element(0)` on a `const VirtualListHandle&` to fetch the mounted `Element*` for row `0` when row `0` lies inside `rendered()`, or `nullptr` when virtualized away. Diagnostics, tests, and anchored popovers call `row_element` to measure a visible row's screen rect.

```cpp
// VirtualListHandle member
void splice(u32 at, u32 removed, u32 inserted) const;
```

Notifies the list before the next render that `removed` items at `at` were deleted and `inserted` items were inserted at `at` (removals first), keeping measured heights, recycling slot identities, and scroll anchoring synchronized.

- Clamps `at` to `count()` and `removed` to `count() - at`; returns immediately if `!alive()` or both `removed` and `inserted` are `0`.
- Shifts measured variable heights (rebuilding the Fenwick tree), translates unkeyed recycling slot keys so stale text selections clear properly, shifts `rendered` when the edit occurs strictly above it, anchors the first visible row in place on screen (unless at top, or pinned to the end when `stick_to_bottom` is active), clears any pending `scroll_to_index` target that is now `>= count` to `kNoIndex` (rather than clamping it), and triggers a re-render.
- Multiple `splice` calls before a render apply sequentially in call order. Always call `splice` before rendering the updated `VirtualListProps::count` when inserting or deleting large blocks above the viewport.

Example (`VirtualListHandle_splice.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.splice(1, 1, 1);
}
```

Calls `self.splice(1, 1, 1)` on a `const VirtualListHandle&` to inform the list that one item at index `1` was replaced by one new item before the next render. Calling `splice` preserves measured variable heights and keeps the viewport anchored on the reader's current row without visual jumps.

```cpp
// VirtualListHandle member
void reset_heights() const;
```

Discards all measured variable row heights (resetting every row back to `VirtualListProps::estimate`) and triggers a re-render to re-measure visible rows.

- No-op when `!alive()` or when the list uses a fixed `row_height > 0`.
- Call after global layout changes that resize every row at once, such as changing font size, line density, or column wrapping mode.

Example (`VirtualListHandle_reset_heights.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.reset_heights();
}
```

Calls `self.reset_heights()` on a `const VirtualListHandle&` to discard cached variable-height measurements and schedule fresh measurement on the next layout pass. Settings handlers call `reset_heights()` when toggling compact versus comfortable row density.

```cpp
// VirtualListHandle member
void focus() const;
```

Requests keyboard focus on the list's scroll container via `Ui::focus(scroller())`.

- No-op when `!alive()` or when no `VirtualList` is currently mounted with this handle.
- Works even when `VirtualListProps::focusable == false` because the scroll container still receives `tab_index(-1)` for programmatic and pointer focus.

Example (`VirtualListHandle_focus.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListHandle& self) {
  return self.focus();
}
```

Calls `self.focus()` on a `const VirtualListHandle&` to move keyboard focus onto the list's scroll container programmatically. Command palettes and search views call `focus()` when pressing Down from a filter input to transfer navigation directly into the result rows.

```cpp
VirtualListHandle use_virtual_list(Site site = Site());
```

Hook that allocates component-owned state and returns a trivially copyable `VirtualListHandle` bound to that state.

- `site` defaults to the caller's source location (`Site`) and opens a `HookScope`.
- Pass the returned handle to `VirtualListProps::handle` or `VirtualTableProps::handle`; state persists across conditional unmounts of the list until the calling component itself unmounts.

Example (`use_virtual_list.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_virtual_list();
}
```

Calls `use_virtual_list()` inside a component render to create a persistent `VirtualListHandle` scoped to the calling component. Capturing the returned handle in button clicks, effects, or keyboard shortcuts allows imperative scrolling and visibility queries outside the list's own render.

```cpp
struct VirtualListProps {
  u32 count = 0;
  bool recycle = true;
  bool stick_to_bottom = false;
  bool focusable = true;
  bool keyboard = true;
  bool multiple = false;
  ScrollAlign initial_align = ScrollAlign::Start;
  Fn<Node*(u32 index)> row{};
  Fn<u64(u32 index)> key{};
  u64 epoch = 0;
  f32 row_height = 0;
  f32 estimate = 32;
  f32 overscan = 240;
  f32 padding_top = 0, padding_bottom = 0;
  u32 initial_index = 0;
  u64 version = 0;
  Str classes;
  VirtualListHandle handle;
  StateHandle<Selection> selection;
  Fn<u32(u32 index)> row_state{};
  u64 row_state_version = 0;
  Fn<u32(u32 index)> group_header{};
  Fn<Str(u32 index)> label{};
  Fn<void(u32 index)> on_activate{};
  Fn<void(IndexRange visible)> on_visible{};
  Fn<void()> on_scroll{};
  Ref<Element*> scroller_ref;
  Str role;
  Str aria_label;
  u64 selection_version = 0;
  bool operator==(const VirtualListProps& o) const;
};
```

Configuration struct passed to `VirtualList(const VirtualListProps&)`.

- **Data and identity**: `count` (default `0`), `row` (`Fn<Node*(u32)>`, called inside a memoized per-row component; returning `nullptr` falls back to an empty `div("")`), `key` (`Fn<u64(u32)>`, defaults to row index when null), `version` (default `0`, bump whenever row data changes), `recycle` (default `true`), and `epoch` (default `0`, bump to force full remount of non-recycled row hooks and elements).
- **Sizing and scroll**: `row_height` (default `0`; `> 0` selects the `O(1)` fixed-height fast path, `0` selects measured variable heights), `estimate` (default `32`, clamped to `>= 1`), `overscan` (default `240` px beyond each edge, clamped to `>= 0`), `padding_top` / `padding_bottom` (default `0`, clamped to `>= 0`), `initial_index` (default `0`), `initial_align` (default `ScrollAlign::Start`), and `stick_to_bottom` (default `false`, starts at the end and stays pinned while scrolled within 1 px of the end).
- **Styling, handle, and focus**: `classes` (merged onto `"relative isolate overflow-auto group/vlist"` so rows can style on `group-focus-visible/vlist:...`; give a bounded height), `handle` (optional `VirtualListHandle` from `use_virtual_list`), `scroller_ref` (optional `Ref<Element*>` for scroll restoration), `focusable` (default `true`, puts container in tab order with `tab_index(0)` versus `-1`), `keyboard` (default `true`; set `false` when an ancestor owns arrow keys and typing, and do not also set `label`), `role` (defaults to `"listbox"` when `selection` or `row_state` is active), and `aria_label`.
- **Selection, grouping, and callbacks**: `selection` (`StateHandle<Selection>` from `use_selection`) OR app-owned `row_state` (`Fn<u32(u32)>` returning `kRowState*` bits) + `row_state_version` (default `0`) + `multiple` (default `false`, sets `aria-multiselectable="true"` on `"listbox"`). Never pass both `selection` and `row_state` (`row_state` is ignored and debug builds log once). `group_header` (`Fn<u32(u32)>`) enables sticky pinned group headers; `label` (`Fn<Str(u32)>`) enables 1-second case-insensitive prefix type-to-select; `on_activate` runs on Enter (when selectable) or left double-click; `on_visible` and `on_scroll` deliver coalesced deferred notifications at the next frame start. `selection_version` (default `0`) is populated automatically by `VirtualList()`.

Example (`type_VirtualListProps.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr Str kTags[] = {"Layout", "Paint", "Text", "Input"};
  return VirtualList({.count = 1000,
           .row =
               [](u32 i) {
                 return div(
                     "flex h-8 items-center justify-between border-b border-border/60 px-3 text-sm text-foreground",
                     txt("font-medium", fmt("Entry #%04u", i + 1)),
                     txt("text-xs text-muted-foreground", kTags[i % 4]));
               },
           .row_height = 32,
           .classes = "h-[162px] w-72 rounded-md border border-border bg-card"});
}
```

Renders a bounded `1000`-row `VirtualList` (`row_height = 32`, `h-[162px] w-72`) where each row formats `"Entry #0001"` alongside a cycling category label (`Layout`, `Paint`, `Text`, `Input`). Because the scroll container has a bounded height, only rows near the viewport plus overscan exist as DOM elements.

```cpp
// VirtualListProps member
bool operator==(const VirtualListProps& o) const;
```

Member equality operator used by `component` memoization to skip re-rendering `VirtualList` when props are unchanged.

- Compares callbacks (`row`, `key`, `group_header`, `label`, `on_activate`, `on_visible`, `on_scroll`, `row_state`) by raw byte equality, handles (`handle.ref`, `selection`, `scroller_ref`) by slot index and generation, string views (`classes`, `role`, `aria_label`) by pointer and length identity, and all scalar fields by value.
- Because `VirtualList()` copies `selection.get().version` into `selection_version` before memo comparison, selection mutations automatically invalidate memoization while unchanged renders skip work.

Example (`VirtualListProps_operator.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualListProps& self, const VirtualListProps& o) {
  return self.operator==(o);
}
```

Calls `self.operator==(o)` on two `const VirtualListProps&` instances to check whether a `VirtualList` render can be memo-skipped. Passing stable callbacks, view slices, and version counters allows parent components to re-render without re-running virtual list reconciliation.

```cpp
Node* VirtualList(const VirtualListProps& p);
```

Renders a virtualized scrollable list component (`Node*`) configured by `VirtualListProps`, snapshotting `p.selection.get().version` into `selection_version` when `p.selection.alive()`.

- Returns a memoized component `Node*` that callers can key with `->key(...)` like any `component` node.
- With `selection` alive and `keyboard == true`, handles Up/Down/PageUp/PageDown/Home/End (with Shift to extend, Ctrl or Cmd on macOS for cursor-only movement, Ctrl+Shift or Cmd+Shift to add a range), Space / Ctrl+Space / Shift+Space, Ctrl+A / Cmd+A, Enter activation, printable prefix type-to-select via `label` (repeating the same ASCII character cycles matches), and pointer selection (including deferred single-row collapse on release when pressing a row of a multi-selection so drags work, secondary-button context selection, empty-area clear, and left double-click activation). Without `selection` and with `keyboard == true` (and no `row_state`), arrow keys scroll `40` px and PageUp/PageDown/Space/Shift+Space scroll by `max(40, 0.875 * viewport)`.
- Row elements in `selection` or `row_state` mode automatically receive `aria-selected`, `data-state="selected"` (when selected), `data-cursor` (on cursor row), and default `role="option"` when no explicit role is set.

Example: `type_VirtualListProps.inc`, above.

```cpp
enum class SortDirection : u8 {
  None, Ascending, Descending
};
```

Sort ordering state (`u8`) for sortable columns in `VirtualTable` (`TableSort::direction` and `VirtualTableProps::sort_direction`).

- `SortDirection::None` (`0`): column is not sorted (header displays the neutral up-down sort icon and `aria-sort="none"`).
- `SortDirection::Ascending` (`1`): ascending order (header displays the upward arrow icon and `aria-sort="ascending"` when primary).
- `SortDirection::Descending` (`2`): descending order (header displays the downward arrow icon and `aria-sort="descending"` when primary).

Example (`type_SortDirection.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

constexpr auto example = SortDirection::Ascending;
```

Initializes a `constexpr` variable with `SortDirection::Ascending`, illustrating how applications store and cycle sort direction state for `VirtualTableProps::sort_direction` or `TableSort::direction`. Toggle between `Ascending`, `Descending`, and `None` inside `on_sort` handlers.

```cpp
struct TableColumn {
  Str title;
  f32 width = 160;
  f32 min_width = 48;
  bool sortable = false;
  bool resizable = true;
  bool align_end = false;
  bool fill = false;
  Str cell_classes;
  Str head_classes;
  f32 max_width = 0;
};
```

Descriptor for one column in `VirtualTableProps::columns`.

- `title` (`Str`): default header text and accessible label (used as `aria-label` on resizable headers so the resize grip label does not pollute the header's accessible name).
- `width` (default `160`), `min_width` (default `48`), and `max_width` (default `0`, meaning unbounded): logical pixel sizing bounds. Normalized so `min_width >= 0`, positive `max_width >= min_width`, and non-finite `width` falls back to `min_width`. Changing `width` across renders adopts the new width (even mid-drag); resizing in the UI updates internal widths and reports them via `on_resize`.
- `sortable` (default `false`): makes the header keyboard-focusable (`tab_index(0)`), adds sort icons and ARIA sort attributes, and wires click / Enter / Space to `on_sort` (or `on_sort_add` with Shift).
- `resizable` (default `true`): attaches a draggable vertical separator grip (`aria-label="Resize <title>"`) at the column's trailing edge (reversing drag sign automatically in RTL layouts).
- `align_end` (default `false`): right-aligns header and cell contents (ideal for numbers and file sizes).
- `fill` (default `false`): allows the column to grow past `width` (up to `max_width`) to absorb spare table width. Dragging a column edge freezes `fill` columns at or before it at their measured widths (reporting them to `on_resize` on release); dragging a trailing `fill` column enforces a minimum width floor so no empty gap opens.
- `cell_classes` and `head_classes`: optional utility classes merged into the column's body cells and header cell.

Example (`type_TableColumn.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

TableColumn example() { return {.title = "Name", .width = 200, .sortable = true}; }
```

Constructs a `TableColumn` titled `"Name"` with an initial width of `200` px and `sortable = true`, inheriting `min_width = 48`, `resizable = true`, and unbounded `max_width = 0`. Pass a `Slice<const TableColumn>` of descriptors into `VirtualTableProps::columns`.

```cpp
struct VirtualTableProps {
  Slice<const TableColumn> columns;
  u32 count = 0;
  f32 row_height = 37;
  Fn<Node*(u32 row, u32 column)> cell{};
  Fn<Node*(u32 column)> header{};
  Fn<u64(u32 row)> key{};
  u64 epoch = 0;
  u64 version = 0;
  StateHandle<Selection> selection;
  Fn<u32(u32 row)> row_state{};
  u64 row_state_version = 0;
  VirtualListHandle handle;
  u32 sort_column = kNoIndex;
  SortDirection sort_direction = SortDirection::None;
  bool recycle = true;
  bool multiple = false;
  Slice<const TableSort> sorts;
  Fn<void(u32 column)> on_sort{};
  Fn<void(u32 column)> on_sort_add{};
  Fn<void(u32 column, f32 width)> on_resize{};
  Fn<void(u32 row)> on_activate{};
  Fn<Str(u32 row)> label{};
  Fn<void(IndexRange visible)> on_visible{};
  Fn<void()> on_scroll{};
  Str classes;
  Str row_classes;
  Str aria_label;
  u64 selection_version = 0;
  bool operator==(const VirtualTableProps& o) const;
};
```

Configuration struct passed to `VirtualTable(const VirtualTableProps&)`.

- **Columns and rows**: `columns` (`Slice<const TableColumn>`, must outlive the render; changing the slice pointer or length resets table column widths and frozen-fill state), `count` (default `0`), `row_height` (default `37` px; `> 0` enforces fixed row height via `--vt-rh`, `0` falls back to `37` px variable estimate), `cell` (`Fn<Node*(u32 row, u32 column)>`), `header` (optional custom header cell renderer; defaults to truncated `TableColumn::title`), `key`, `epoch`, `version`, and `recycle` (default `true`).
- **Selection, handle, and callbacks**: `selection` (`StateHandle<Selection>`) OR app-owned `row_state` + `row_state_version` + `multiple` (default `false`), `handle` (`VirtualListHandle`), `on_activate`, `label` (type-to-select), `on_visible`, and `on_scroll` (fires for both vertical and horizontal scroll changes).
- **Sorting and resizing**: single-column `sort_column` (default `kNoIndex`) and `sort_direction` (default `SortDirection::None`), OR multi-column `sorts` (`Slice<const TableSort>`, takes precedence when non-empty; double-buffer updates into a distinct array because equality compares slice contents), `on_sort` (header click / Enter / Space), `on_sort_add` (Shift+click / Shift+Enter / Shift+Space; falls back to `on_sort` when null), and `on_resize` (fired on pointer release for the resized column and any frozen preceding `fill` columns).
- **Styling and auto-populated versions**: `classes` (root table box; give a bounded height), `row_classes` (appended to every data row), `aria_label`, plus `selection_version` and `widths_version` populated automatically by `VirtualTable()`.

Example (`type_VirtualTableProps.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr TableColumn kCols[] = {
      {.title = "File", .width = 160, .sortable = true, .fill = true},
      {.title = "Kind", .width = 92},
      {.title = "Size", .width = 84, .align_end = true},
  };
  static constexpr Str kKinds[] = {"Header", "Source", "Asset", "Doc"};
  return VirtualTable({.columns = Slice<const TableColumn>(kCols, 3),
           .count = 250,
           .row_height = 36,
           .cell =
               [](u32 r, u32 c) {
                 if (c == 0) return txt("font-medium text-foreground", fmt("module_%03u.h", r + 1));
                 if (c == 1) return txt("text-muted-foreground", kKinds[r % 4]);
                 return txt("text-muted-foreground tabular-nums", fmt("%u KB", 12 + (r * 7) % 84));
               },
           .sort_column = 0,
           .sort_direction = SortDirection::Ascending,
           .classes = "h-48 w-96 overflow-hidden rounded-md border border-border bg-card"});
}
```

Renders a bounded `250`-row `VirtualTable` (`h-48 w-96`, `row_height = 36`) with a pinned sortable `fill` column (`File`, sorted ascending), a fixed `Kind` column, and a right-aligned `Size` column. Only visible rows plus overscan are mounted while the header stays pinned above vertical scrolling and tracks horizontal scroll.

```cpp
// VirtualTableProps member
bool operator==(const VirtualTableProps& o) const;
```

Member equality operator used by `component` memoization to avoid re-rendering `VirtualTable` when props are unchanged.

- Compares `columns` by pointer and length (`data` and `len`), `sorts` element-by-element (`TableSort::operator==`), callbacks by raw bytes, handles by slot index and generation, string views (`classes`, `row_classes`, `aria_label`) by pointer and length identity, and scalar fields (including `selection_version` and `widths_version` populated by `VirtualTable()`) by value.
- Because `sorts` compares by content against the previously stored slice, write updated multi-sort levels into a separate buffer rather than mutating the active slice in place.

Example (`VirtualTableProps_operator.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const VirtualTableProps& self, const VirtualTableProps& o) {
  return self.operator==(o);
}
```

Calls `self.operator==(o)` on two `const VirtualTableProps&` structs to determine whether a `VirtualTable` instance can skip re-rendering. Updating `TableColumn::width` in place still triggers re-renders because `VirtualTable()` hashes column dimensions into `widths_version` before comparing props.

```cpp
Node* VirtualTable(const VirtualTableProps& p);
```

Renders a virtualized data table component (`Node*`) with a pinned horizontally synchronized header row over a `VirtualList` body, snapshotting `selection_version` and hashing all column `{width, min_width, max_width}` values into `widths_version`.

- Assigns `role="grid"` when selectable (`selection` alive or `row_state` set) and `role="table"` otherwise, with `aria-rowcount` (`count + 1` including the header), `aria-colcount`, and `aria-multiselectable="true"` when multi-selectable. Rows use `role="row"` and cells use `role="gridcell"` (when selectable) or `role="cell"`.
- Propagates column widths via inherited CSS custom properties (`--vt-c<n>`, `--vt-w`, `--vt-rh`) so dragging a column resize grip updates header and cell widths smoothly without re-rendering row contents (unless a preceding `fill` column freezes).
- Clicking a sortable header calls `prevent_default()` on `PointerDown` so keyboard focus remains on the table rows, while Tab navigation can still focus sortable headers and trigger sorting with Enter or Space (adding a sort level with Shift).

Example: `type_VirtualTableProps.inc`, above.

```cpp
struct TableSort {
  u32 column = kNoIndex;
  SortDirection direction = SortDirection::Ascending;
  u8 priority = 0;
  bool operator==(const TableSort&) const = default;
};
```

Descriptor for one level in a multi-column sort passed through `VirtualTableProps::sorts`.

- `column` (default `kNoIndex`): zero-based index into `VirtualTableProps::columns`.
- `direction` (default `SortDirection::Ascending`): sort order (`SortDirection::None` entries are ignored).
- `priority` (default `0`): optional 1-based display priority used when the table shows a subset of the application's sort levels (for example, when another level sorts a hidden column); `0` defaults to the entry's 1-based position in `sorts`. Level `1` receives `aria-sort`, higher-numbered levels receive `aria-description="Sort priority N, ascending|descending"`, and any sorted header displays a muted numeric priority badge whenever `sorts.len > 1` or its priority exceeds `1`.
- Defaulted `operator==` compares `column`, `direction`, and `priority`.

Example (`sort.inc`):

```cpp
#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

TableSort example(u32 column) { return {.column = column, .direction = SortDirection::Descending}; }
```

Constructs a `TableSort` targeting `column` with `SortDirection::Descending` and default `priority = 0` (using its slice position as its sort rank). Store multiple `TableSort` descriptors in a double-buffered array and pass them to `VirtualTableProps::sorts` to display multi-column sort indicators.
