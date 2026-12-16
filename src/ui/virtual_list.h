#pragma once
// Virtualized lists and tables: only the rows near the viewport exist as elements, so a list of a
// million rows mounts and scrolls as cheaply as one of thirty. A list is a component (ui/tree.h)
// that renders the rows a callback describes, a selection helper shared by lists and tables
// (click, Shift and Ctrl/Cmd ranges, keyboard, select all; ranges, so a million selected rows are
// one range), and a table on top of the list (a header with sortable, resizable columns that stays
// while the rows scroll, horizontal scrolling).
//
//   // A file list: 28 px rows, a selection, keyboard navigation and type-to-select.
//   struct FilesProps { const Array<FileEntry>* files; bool operator==(const FilesProps&) const = default; };
//   Node* Files(const FilesProps& p) {
//     VirtualListHandle list = use_virtual_list();  // to scroll from code: list.scroll_to_index(i)
//     StateHandle<Selection> sel = use_selection();
//     const Array<FileEntry>* files = p.files;
//     return VirtualList({.count = files->len,
//                             .row = [files](u32 i) {
//                               const FileEntry& f = (*files)[i];
//                               return div("flex h-7 items-center gap-2 px-2 text-sm hover:bg-accent/50 "
//                                             "aria-selected:bg-accent data-cursor:ring-1 data-cursor:ring-ring",
//                                             icon("size-4", f.dir ? icons::Folder : icons::File),
//                                             txt("truncate", f.name.str()));
//                             },
//                             .row_height = 28,
//                             .classes = "min-h-0 flex-1 outline-none",
//                             .handle = list,
//                             .selection = sel,
//                             .label = [files](u32 i) { return (*files)[i].name.str(); },
//                             .on_activate = [files](u32 i) { open_entry((*files)[i]); }});
//   }
//
// Unity builds: an app that uses this header includes "ui/virtual_list.cpp" with its other
// implementation files.
//
// Elements. The list renders one scroll container (VirtualListProps::classes: give it a bounded
// height, "h-96" or "min-h-0 flex-1": a list as tall as its content renders every row), with a
// content box as tall as all the rows, and inside it a column holding the rendered rows (absolutely
// positioned at the top of the content box, moved by Element::offset). Each row callback returns
// ONE element (or a component rendering one element); rows stack in that column without gaps, so
// their border boxes are their heights: put spacing inside rows (padding, borders), not vertical
// margins. The list's padding_top and padding_bottom pad the content.
//
// Rows render through a memoized component per row: a row renders again only when its index, its
// selection or cursor state, VirtualListProps::version or the row callback (its function and
// captured bytes) changed. Bump `version` when the data the rows show changes. Element nodes a row
// callback returns get, when the list has a selection: aria-selected="true" and
// data-state="selected" on selected rows (the component's data-[state=selected]: classes work), data-cursor
// on the keyboard cursor row, role="option" when they have no role, and the pointer handlers of the
// selection.
//
// Recycling (VirtualListProps::recycle, on by default): a row that scrolls out gives its element to
// a row that scrolls in, which updates it in place (text, attributes): no elements, text layouts or
// layout caches are created or freed while scrolling, so scrolling allocates nothing. The element
// of a row then belongs to a slot, not to an item: state kept below a row (use_state in a row
// component, an uncontrolled input's text) moves to another item when the row is recycled. Rows
// with their own state turn recycling off: rows are then keyed by VirtualListProps::key and mount
// and unmount as they come and go. Transitions on a recycled row's element (hover colors) end at
// once: a row showing another item does not fade from the previous item's colors. A text selection
// in a recycled row ends when the row's item key (VirtualListProps::key, else the index, which
// splice() moves) changes; reusing a key for different content, or changing unkeyed data without
// splice(), keeps the selection on the new text (as with recycle off).
//
// Heights. row_height > 0: every row is that tall (positions are i * row_height, nothing is
// measured: the fast path for files and tables). Otherwise rows start at `estimate` and are
// measured after each layout that rendered them; heights live in a Fenwick tree over blocks of 64
// rows (offsets and the row at an offset in O(log n), 4 bytes per row; fixed heights keep no per
// row data at all).
//
// Precision. Offsets inside the list are f64 (exact for millions of rows), the element tree's are
// f32. The DOM scroll space is capped at kVirtualDomLimit px: up to it the scroll container's
// scroll offset is the list's (wheel, scrollbar, scroll_into_view and the router's scroll
// restoration work as for any scroll container); beyond it the DOM offset is the list's scaled
// down (the overlay scrollbar's thumb stays exact), the list scrolls by the wheel itself (in real
// px: a notch is a notch at row 999,999 too) and places its rows from the f64 offset, so every
// row lands within 1/64 px of its exact position and the end of a 28 million px list is reached
// exactly. scroll_into_view on a row then moves by the scaled delta: move the list with
// VirtualListHandle::scroll_to_index.
//
// Scrolling. The wheel and the overlay scrollbar work as for any scroll container. Frames that
// scroll within the rendered rows (VirtualListProps::overscan px are rendered beyond each edge of
// the viewport) only paint; when rows come in, the list renders the new ones in the same frame, so
// no blank rows ever show.
//
// Anchoring (CSS overflow-anchor): when rows above the first visible row change height (measured
// at last) or rows are inserted or removed above it (VirtualListHandle::splice, or a count change
// with keys), that row stays where it is on screen, unless the list is scrolled to the top. With
// stick_to_bottom, a list scrolled to its end stays at its end while rows are added or grow (a chat
// log), until the user scrolls up.
//
// Keyboard (the scroll container is focusable; it keeps the focus, rows do not take it): with a
// selection, Up, Down, PageUp, PageDown, Home and End move the cursor row and select it, with Shift
// they extend the selection from the anchor, with Ctrl (Cmd on macOS) they move the cursor only;
// Ctrl+Space toggles the cursor row, Space selects it, Ctrl+A selects all, Enter activates it
// (on_activate), printable characters select the next row whose label starts with what was typed
// (VirtualListProps::label, a second apart starts a new search). The cursor row is rendered and
// scrolled into view in the frame of the key. Without a selection the keys scroll (Space by a page,
// Shift+Space back).
//
// VirtualListProps::keyboard = false leaves the keys and typing to the app, when the rows are not
// what the keys move through (a grid's rows are lines of cards; Up and Down go to the card above or
// below). Handle them on an ancestor of the list and prevent the ones used: the list takes none,
// and a key left unprevented gets the default of a focused scroll container (the arrows, PageUp,
// PageDown, Home and End without modifiers scroll it). Giving a label too is a mistake: typing does
// not select with it, and debug builds log once and count it in detail::g_vlist_keyboard_conflicts.
//
//   // A grid of cards, `cols` to a line: the app's cursor moves by a card or a line.
//   VirtualList({.count = (cards + cols - 1) / cols, .keyboard = false, .row = card_line, .handle = list});
//   // On an ancestor: ->on_key_down([list](Event& e) { if (e.target == list.scroller()) grid_keys(e); })
//
// Pointer: a press selects the row (Ctrl/Cmd toggles, Shift extends from the anchor, Ctrl+Shift
// adds the range); a press on a selected row of a multiple selection selects it alone on release,
// so the selection can be dragged; a secondary press selects the row unless it is selected (a
// context menu then reads the selection, its cursor is the row pressed); a double click activates
// it; a press below the last row clears the selection. Every press moves the cursor to its row.
//
// Sticky group headers (VirtualListProps::group_header): the header row of the first visible row's
// group stays pinned at the top of the viewport (a second copy of it, rendered by the row callback
// with the header's index), pushed up by the next group's header as it arrives. Bringing a row into
// view with Start or Nearest (scroll_to_index, the keyboard's cursor) keeps it clear of that header:
// the area under the pinned header of the row's group is the top of the viewport (the row right
// below the first header goes to the list's top, as row 0, when the list's top padding, that header
// and the row fit in the viewport together). Center and End use the whole viewport.
//
// App-owned selection (VirtualListProps::row_state, instead of `selection`): when the selection
// lives in the app's data (marks on items that follow sorting and filtering, a model outside the
// UI), the list asks row_state(index) for each rendered row and gives its element the selection's
// attributes (kRowStateSelected: aria-selected="true" and data-state="selected"; kRowStateCursor:
// data-cursor). Bits from kRowStateApp up are the app's (a cut item, a drop target): the row
// renders again when any bit changes, so its callback can read them from the app. Input is the
// app's: the list does not select or move on presses, keys or typing (a double click still calls
// on_activate); handle them on an ancestor of the list (prevent the keys it uses) and map an
// event's target to its row with VirtualListHandle::index_of. Bump row_state_version when states
// change: the list then calls row_state once per rendered row (about 40) and renders only the rows
// whose bits changed; other renders (scrolling, a prop of the list) ask only the rows coming in.
// multiple = true declares a multiple selection (aria-multiselectable). Giving
// both `selection` and row_state is a mistake: row_state is ignored and debug builds log once
// and count it in detail::g_vlist_state_conflicts.
//
//   // A model that marks its items: selection survives a re-sort.
//   VirtualTable({.columns = kColumns, .count = model->rows.len, .cell = cell,
//                     .row_state = [model](u32 i) { return model->rows[i].selected ? kRowStateSelected : 0u; },
//                     .row_state_version = model->selection_seq, .multiple = true});
//   // On an ancestor: ->on_pointer_down([model, list](Event& e) { u32 i = list.index_of(e.target); ... })
//
// Not thread safe: the UI thread.
#include "ui/tree.h"

namespace iw::ui {

constexpr u32 kNoIndex = 0xFFFFFFFF;

// Rows [start, end).
struct IndexRange {
  u32 start = 0, end = 0;
  bool empty() const { return end <= start; }
  u32 count() const { return end > start ? end - start : 0; }
  bool contains(u32 i) const { return i >= start && i < end; }
  bool operator==(const IndexRange&) const = default;
};

// The largest DOM scroll offset a list uses (see Precision at the top): 2^18 px, where f32 still
// resolves 1/64 px.
constexpr f32 kVirtualDomLimit = 262144;

// VirtualListProps::row_state bits (see App-owned selection at the top).
constexpr u32 kRowStateSelected = 1u << 0;
constexpr u32 kRowStateCursor = 1u << 1;
constexpr u32 kRowStateApp = 1u << 2;  // this bit and the 21 above it are the app's
namespace detail {
extern u32 g_vlist_state_conflicts;     // debug builds: lists given both a selection and row_state
extern u32 g_vlist_keyboard_conflicts;  // debug builds: lists given a label with keyboard = false
}

// -----------------------------------------------------------------------------------------------
// Selection

// Which rows are selected: sorted ranges, so selecting all of a million rows is one range and
// unselected rows cost nothing. With the anchor Shift extends from and the keyboard cursor. Lists
// and tables take a StateHandle<Selection> (use_selection) and edit it from pointer and keyboard
// input; apps edit it too (through StateHandle::update). Indices: when items are inserted or
// removed, call splice so the selection follows them (a re-sort selects other items: map them
// through the app's keys).
struct Selection {
  Array<IndexRange> ranges;  // sorted, disjoint and never adjacent (merged)
  u32 anchor = kNoIndex;     // Shift+click and Shift+arrows extend from here
  u32 cursor = kNoIndex;     // the keyboard cursor row (data-cursor)
  bool multiple = true;      // false: at most one row
  u64 version = 0;           // bumped by every change: lists re-render only the rows whose state changed

  bool contains(u32 i) const;  // O(log ranges)
  u64 size() const;            // selected rows
  bool empty() const { return ranges.len == 0; }
  u32 first() const;           // the lowest selected row, kNoIndex when none
  u32 last() const;            // the highest selected row, kNoIndex when none

  // Edits. Each bumps version.
  void clear();                       // nothing selected (anchor and cursor stay)
  void select(u32 i);                 // only i: anchor and cursor move to i
  void toggle(u32 i);                 // Ctrl/Cmd+click: flips i; anchor and cursor move to i
  void add(IndexRange r);             // selects r (single selection: its last row only)
  void remove(IndexRange r);
  // Shift+click, Shift+arrows: the rows from the anchor to i, replacing the selection (keep: added to
  // it, Ctrl+Shift); the cursor moves to i, the anchor stays (i becomes the anchor when there is none).
  void extend(u32 i, bool keep = false);
  void select_all(u32 count);         // rows [0, count)
  void set_cursor(u32 i);
  // Items were removed and inserted at `at` (removed first): the selected rows, the anchor and the
  // cursor after them shift like the items; removed rows leave the selection. An anchor or cursor on
  // a removed row moves to `at`; count (the rows after the splice, when the caller knows it) clamps
  // them, so removing the last rows moves them to the new last row.
  void splice(u32 at, u32 removed, u32 inserted, u32 count = kNoIndex);
  // The items were reordered or filtered (a sort, a search): where(i) is the new index of the item at
  // old index i (kNoIndex or >= count: filtered out), count the rows after. Selected rows, the anchor
  // and the cursor follow their items (map indices through the app's keys); an anchor or cursor whose
  // item is gone moves to the first selected row. O(selected rows + count), one temporary allocation
  // (none with a scratch array the caller keeps: it is reused once large enough).
  void remap(u32 count, const Fn<u32(u32)>& where, Array<u8>* scratch = nullptr);
  // The list has count rows: rows at and past it leave the selection, the anchor and cursor clamp.
  void clamp(u32 count);
};

struct SelectionOptions {
  bool multiple = true;  // false: at most one row (Selection::multiple)
};

// A selection held by the calling component (StateHandle<Selection>: give it to a list or table).
StateHandle<Selection> use_selection(const SelectionOptions& o = {}, Site site = Site());

// -----------------------------------------------------------------------------------------------
// VirtualList

struct VirtualListState;  // virtual_list.cpp

// Handle to a list's state, for code outside the list's render: scrolling, what shows, splices.
// Create it with use_virtual_list in the component that renders the list and pass it as
// VirtualListProps::handle (a list without one keeps its own state). Trivially copyable: capture it
// in callbacks. The state belongs to the component that called use_virtual_list: it outlives the
// list (a list mounted again starts where it was) and is gone with that component (then every call
// does nothing and every query returns zero, kNoIndex or null). Calls take effect at once in the
// state and render in the next frame (from a layout effect: in this frame). While the list is
// unmounted, its keyed reading position survives prepends. Scrolling the detached handle replaces
// that anchor using the last measured list viewport, without calling the previous model. Binding
// the handle to another list transfers ownership; cleanup of the former list cannot detach it.
struct VirtualListHandle {
  Ref<VirtualListState> ref;

  bool alive() const;
  // Scrolls so row index shows as align says. Rows not measured yet are estimated: the list renders
  // the row, measures what it rendered and aligns again before that frame paints. With sticky group
  // headers, Start and Nearest keep the row below its group's pinned header (see the top).
  void scroll_to_index(u32 index, ScrollAlign align = ScrollAlign::Nearest) const;
  // The rendered row an element belongs to (an event's target: a press, a context menu on a row),
  // kNoIndex for elements outside the rows (the space below the last row, the table's header).
  // O(rendered rows).
  u32 index_of(const Element* el) const;
  // Scrolls to an offset from the top of the content (real px, clamped), or by a delta. While the
  // list is not mounted (hidden), only the offset it starts from when mounted again changes.
  void scroll_to_offset(f64 y) const;
  void scroll_by(f64 dy) const;
  // Real px (f64): the scroll offset, its largest value, the content height (rows and padding), the
  // viewport height (the scroll container's padding box, as of the last layout).
  f64 scroll_offset() const;
  f64 scroll_max() const;
  f64 content_height() const;
  f32 viewport_height() const;
  bool at_top() const;
  bool at_bottom() const;  // within a px of the end
  // Rows intersecting the viewport, and rows rendered (visible and overscan), as of the last frame.
  IndexRange visible() const;
  IndexRange rendered() const;
  u32 count() const;
  // Heap bytes the list's own state holds (per row heights, slot bookkeeping; elements excluded):
  // constant for fixed heights, about 4 bytes a row for variable ones.
  usize state_bytes() const;
  // A row's top offset in the content and its height (estimated while not measured), the row at an
  // offset (clamped to the rows; kNoIndex in an empty list).
  f64 row_offset(u32 index) const;
  f32 row_height(u32 index) const;
  u32 index_at(f64 y) const;
  // The scroll container, and a rendered row's element (null when it is not rendered).
  Element* scroller() const;
  Element* row_element(u32 index) const;
  // Items were removed and inserted at `at` (removed first), before the list renders the new count:
  // measured heights move with their items and the first visible row stays in place (anchoring).
  // Several splices before a render apply in order. Without splices a count change keeps the rows
  // in place (items appended or removed at the end), or, with VirtualListProps::key, looks the first
  // visible row's key up near its old index.
  void splice(u32 at, u32 removed, u32 inserted) const;
  // Forgets measured heights (rows changed size as a whole: a font size, a density setting).
  void reset_heights() const;
  // Moves the keyboard focus to the list.
  void focus() const;
};
VirtualListHandle use_virtual_list(Site site = Site());

struct VirtualListProps {
  u32 count = 0;
  // See Recycling at the top.
  bool recycle = true;
  // Keep the end in view while rows are added or grow, as long as the list is scrolled to its end.
  // The list then starts at its end too.
  bool stick_to_bottom = false;
  // The scroll container is in the tab order (false: it still takes the focus on a press; a list
  // driven from elsewhere, like a command palette's input, turns this off).
  bool focusable = true;
  // The list handles the keys and typing (see Keyboard at the top). false: the app does, on an
  // ancestor of the list.
  bool keyboard = true;
  // With row_state: the app's selection can hold several rows (aria-multiselectable on the
  // listbox; a `selection` says it itself).
  bool multiple = false;
  ScrollAlign initial_align = ScrollAlign::Start;
  // Row `index` (see Elements and Recycling at the top): one element node, or a component rendering
  // one element. Called during the row's own render.
  Fn<Node*(u32 index)> row{};
  // Stable item identity. Used to refresh a recycled row when its item changes, to key the
  // element when recycling is off, and to find the first visible item after a count change.
  // Null: the index.
  Fn<u64(u32 index)> key{};
  // Rows that are not recycled remount (new row instances and elements: the row callback's hooks and
  // the elements' state start over; the root keys stay the callback's) when it changes:
  // bump it when the keys name other items than before (items replaced without stable keys, new
  // keys for the same items). The keys still anchor the scroll position.
  u64 epoch = 0;
  // > 0: every row is this tall (logical px), nothing is measured. 0: variable heights.
  f32 row_height = 0;
  // Variable heights: the height of rows not measured yet.
  f32 estimate = 32;
  // Logical px rendered beyond each edge of the viewport (rows that are scrolled in without a render).
  f32 overscan = 240;
  // Space above the first row and below the last one, inside the scrolled content.
  f32 padding_top = 0, padding_bottom = 0;
  // The first row to show (aligned as initial_align) when the list mounts.
  u32 initial_index = 0;
  // Rows render again when it changes (the data they show changed); they are memoized otherwise.
  u64 version = 0;
  // Classes of the scroll container (size, border, rounding, focus ring). The list adds
  // "relative isolate overflow-auto" and the group/vlist group (rows can style themselves with
  // group-focus-visible/vlist:... when the list has the keyboard focus).
  Str classes;
  // Optional: scroll and query the list from outside (use_virtual_list).
  VirtualListHandle handle;
  // Optional: rows are selectable with the pointer and the keyboard (see Keyboard and Pointer).
  StateHandle<Selection> selection;
  // Optional, instead of `selection`: the app owns which rows are selected (see App-owned
  // selection at the top). row_state(index) returns kRowState* bits; bump row_state_version when
  // they change.
  Fn<u32(u32 index)> row_state{};
  u64 row_state_version = 0;
  // Sticky group headers: the index of the header row of the group row `index` belongs to (its own
  // index for a header row), kNoIndex for rows outside any group.
  Fn<u32(u32 index)> group_header{};
  // Type-to-select: the text of a row (what typing matches the start of, case-insensitively).
  Fn<Str(u32 index)> label{};
  // Enter on the cursor row, a double click on a row.
  Fn<void(u32 index)> on_activate{};
  // Notifications (on_visible, on_scroll) are not called from the event dispatch, the layout effect
  // or the handle call that caused them: the list queues one per change (at most one pending per
  // list) and delivers it at the start of the next frame, which the runtime asks for at once (the
  // testing toolkit's act() runs it). It tells the state as of then: changes in between coalesce
  // (a scroll and a clamp of the horizontal offset are one on_scroll). Either may set state (it
  // renders in that frame) or unmount the list.
  // The rows intersecting the viewport changed.
  Fn<void(IndexRange visible)> on_visible{};
  // The list scrolled: once whenever the offsets it can read changed, in either axis (wheel,
  // scrollbar, keys, code, anchoring, and the layout clamping an offset when the content or the
  // viewport changes); not for scrolls that do not move (Home at the top). Read the vertical
  // offset from the handle (VirtualListHandle::scroll_offset), the horizontal one from the
  // scroller. A request whose offset the list clamps to the one it has (scroll_to_offset past the
  // end, already there) moves nothing and tells nothing: read scroll_offset() after the call.
  Fn<void()> on_scroll{};
  // Optional: filled with the scroll container (router scroll restoration: use_scroll_restoration).
  Ref<Element*> scroller_ref;
  // ARIA role and label of the scroll container (default role: "listbox" with a selection).
  Str role;
  Str aria_label;
  // Set by VirtualList(): the selection's version, so a selection change renders the list again.
  u64 selection_version = 0;

  bool operator==(const VirtualListProps& o) const;
};

// The list (a component node: key it like any other).
Node* VirtualList(const VirtualListProps& p);

// Key lookups (VirtualListProps::key calls) made to find the first visible row again after count
// changes, by every list so far (tests and benches).
u64 virtual_list_anchor_probes();

// -----------------------------------------------------------------------------------------------
// VirtualTable: a VirtualList of rows of cells under a header row. The header stays above the rows
// (outside the vertical scroll) and follows their horizontal scroll; columns are as wide as their
// widths (the rows scroll horizontally when they are wider than the table), sortable columns sort
// on a header click (the app sorts: on_sort; Shift adds a sort level: on_sort_add, sorts), resizable
// ones resize by dragging their header's right edge (not below min_width, and not past the rows'
// visible right edge, the left one right to left: the edge stays on screen to grab again, while the
// columns after it may go past and scroll sideways; right to left, it stops short of the visible
// left edge by their widths, so they stay on screen, as a scroller does not scroll past its left
// edge). Dragged further, the column goes on growing with its edge there while the nearest fill
// column before it gives the width, down to that column's min_width. That edge shows a 1 px divider
// in the border color (none after the last column) and, on hover and while dragging, a 2 px line in
// muted-foreground (3:1 or more against the header). The header, rows and cells use the component's
// table classes (table.tsx) by default.

enum class SortDirection : u8 { None, Ascending, Descending };

// One level of a multi-column sort: the rows are sorted by the first level, ties by the next.
struct TableSort {
  u32 column = kNoIndex;
  SortDirection direction = SortDirection::Ascending;
  // The level's 1-based priority when it differs from its place in the slice (a table that shows
  // some of the app's levels: the others are on hidden columns); 0: its place.
  u8 priority = 0;
  bool operator==(const TableSort&) const = default;
};

struct TableColumn {
  Str title;
  // Width, logical px. The table starts from it and adopts a different one when it renders (the
  // app's accepted width, a reset): resizing changes the table's width, the app keeps it with
  // on_resize and gives it back.
  f32 width = 160;
  f32 min_width = 48;
  bool sortable = false;
  bool resizable = true;
  bool align_end = false;  // right aligned content (numbers)
  // Grows past its width to fill the table when the columns are narrower than the table (a file
  // name column), up to max_width; its width is then its minimum. Cost: none (a flex-grow class on
  // its cells). Resizing a column freezes fill columns before it at the width they show (the
  // dragged edge follows the pointer either way; on_resize reports them too; once released, they
  // take no spare width until the columns change; a press that ends without its release lets them
  // fill again), and the nearest one gives the dragged column the width that would take its edge
  // past the rows' visible end (right to left, past where the columns after it still fit), down
  // to its min_width (a 900 px table, Name 700 filling, Type and Size 100: Size's edge dragged
  // 150 px right, Size is 250 and Name 550; right to left, Type's edge dragged 150 px left, Type
  // is 250, Name 550, and Size stays on screen); a fill column itself does not go below the width
  // that fills the table.
  bool fill = false;
  Str cell_classes;        // merged into the column's cells
  Str head_classes;        // merged into the column's header cell ("h-8 text-xs": a compact header)
  // 0: none. Resizing, the given width and a fill column's spare width stay within
  // min_width..max_width (min_width wins when they cross; a width that is not a number is
  // min_width). Last, so positional initializers of the members above keep their meaning.
  f32 max_width = 0;
};

struct VirtualTableProps {
  // The columns (static tables or app data that outlives the render). Widths are the table's
  // (resizing changes them) and start from TableColumn::width; a different columns slice starts
  // over.
  Slice<const TableColumn> columns;
  u32 count = 0;
  f32 row_height = 37;   // the component's rows: p-2 cells of text-sm and a border
  // The content of a cell (the table makes the cell around it).
  Fn<Node*(u32 row, u32 column)> cell{};
  // Optional: the content of a header cell (default: the column's title).
  Fn<Node*(u32 column)> header{};
  Fn<u64(u32 row)> key{};  // as VirtualListProps::key
  u64 epoch = 0;           // as VirtualListProps::epoch
  u64 version = 0;
  StateHandle<Selection> selection;
  // Optional, instead of `selection`: the app's selection (VirtualListProps::row_state).
  Fn<u32(u32 row)> row_state{};
  u64 row_state_version = 0;
  VirtualListHandle handle;
  // Sorting is the app's: it sorts its rows on on_sort(column) and says how they are sorted.
  u32 sort_column = kNoIndex;
  SortDirection sort_direction = SortDirection::None;
  bool recycle = true;
  bool multiple = false;  // as VirtualListProps::multiple (aria-multiselectable on the grid)
  // Several sort levels (first: the primary sort), instead of sort_column and sort_direction when
  // set. Compared by content (a new array of the same levels renders nothing), so write changed
  // levels to another array than the one the table last rendered (double-buffer them). The primary
  // column's header gets aria-sort; every sorted header shows its direction, and its priority
  // when there are several levels (aria-description "Sort priority N"). A level's priority
  // (TableSort::priority) replaces its place when set: the primary level is the one of priority 1.
  Slice<const TableSort> sorts;
  Fn<void(u32 column)> on_sort{};
  // Shift+click or Shift+Enter on a sortable header: add the column as a sort level (or change its
  // level). Null: Shift sorts like a plain click.
  Fn<void(u32 column)> on_sort_add{};
  // A column was resized, to persist widths: on the release of its drag. A press that ends without
  // one (the window loses the mouse capture, another element takes it) reports nothing and puts the
  // columns back as they were before it (Name 200 dragged to 230: 200 again).
  Fn<void(u32 column, f32 width)> on_resize{};
  Fn<void(u32 row)> on_activate{};
  Fn<Str(u32 row)> label{};  // type-to-select
  Fn<void(IndexRange visible)> on_visible{};
  // The rows scrolled, in either axis (as VirtualListProps::on_scroll; read the offset from the
  // handle: VirtualListHandle::scroll_offset).
  Fn<void()> on_scroll{};
  // Classes of the table's box (size, border, rounding) and extra classes of every row.
  Str classes;
  Str row_classes;
  Str aria_label;
  // Set by VirtualTable(): the selection's version.
  u64 selection_version = 0;
  // Set by VirtualTable(): the columns' widths, so a changed TableColumn::width renders the table.
  u64 widths_version = 0;

  bool operator==(const VirtualTableProps& o) const;
};

// The table (a component node).
Node* VirtualTable(const VirtualTableProps& p);

}  // namespace iw::ui
