// Virtualized lists and tables (ui/virtual_list.h).
//
// A list renders one scroll container (the scroller) holding a content box as tall as every row
// (--vlist-h, capped at kVirtualDomLimit), and inside it a column of the rendered rows, absolutely
// positioned at the content's top and moved to the first rendered row by Element::offset. The
// state (VirtualListState) keeps the list's own scroll offset in f64 px: the DOM offset is that
// offset (lists up to kVirtualDomLimit px) or that offset scaled into the DOM's range (taller
// lists); rows are placed relative to the DOM offset, so their positions are exact either way.
//
// Frames: the scroller's Scroll event (wheel, scrollbar, scroll_into_view, the router) updates the
// offset, moves the column and the sticky header (paint only) and renders the list again only when
// the rows within half the overscan of the viewport are not all rendered. After every render, and
// whenever the scroller or the column of rows is resized (layout_observe), after_layout() reads the
// viewport, measures the rendered rows (variable heights), keeps the first visible row in place
// (anchoring), aligns a pending scroll_to_index, writes the DOM offset and asks for another render
// when the rendered rows no longer cover the viewport: all before the frame paints.
//
// Recycling: rendered rows are keyed by slots. A row that goes out frees its slot, a row that comes
// in takes a free slot, so its element (and the elements below it) are updated in place. The slots
// in use (the pool) only grow, or shrink when far more than the viewport needs: the rendered range
// is widened to the pool rather than destroying elements a frame later created again.
#include "ui/virtual_list.h"
#include "ui/class_literals.h"
#include "ui/anim.h"
#include "ui/events.h"
#include "ui/scroll_motion_internal.h"
#include "ui/icons.h"
#include "ui/layout.h"
#include "ui/static_selection_internal.h"
#include "ui/row_pool_internal.h"

namespace iw::ui {

namespace detail {
u32 g_vlist_state_conflicts = 0;
u32 g_vlist_keyboard_conflicts = 0;
}

namespace vl {

#if IW_OS_MACOS
constexpr u8 kVlPrimary = platform::ModSuper;  // Cmd
#else
constexpr u8 kVlPrimary = platform::ModCtrl;
#endif
constexpr f64 kVlLine = 40;               // px an arrow key scrolls without a selection (Chrome's)
constexpr u64 kVlTypeAheadNs = 1000000000;  // type-to-select: a second apart starts a new search

// The first range ending after i (r.len when none).
static u32 first_after(const Array<IndexRange>& r, u32 i) {
  u32 lo = 0, hi = r.len;
  while (lo < hi) {
    u32 mid = lo + (hi - lo) / 2;
    if (r[mid].end <= i) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

}  // namespace vl

// =============================================================================================
// Selection

bool Selection::contains(u32 i) const {
  u32 k = vl::first_after(ranges, i);
  return k < ranges.len && ranges[k].start <= i;
}

u64 Selection::size() const {
  u64 n = 0;
  for (const IndexRange& r : ranges) n += r.count();
  return n;
}

u32 Selection::first() const { return ranges.len ? ranges[0].start : kNoIndex; }
u32 Selection::last() const { return ranges.len ? ranges.last().end - 1 : kNoIndex; }

void Selection::clear() {
  ranges.clear();
  version++;
}

void Selection::select(u32 i) {
  if (i == kNoIndex) return;
  ranges.clear();
  ranges.push({i, i + 1});
  anchor = cursor = i;
  version++;
}

void Selection::toggle(u32 i) {
  if (i == kNoIndex) return;
  if (contains(i)) remove({i, i + 1});
  else add({i, i + 1});
  anchor = cursor = i;
  version++;
}

void Selection::add(IndexRange r) {
  if (r.empty()) return;
  version++;
  if (!multiple) {
    ranges.clear();
    ranges.push({r.end - 1, r.end});
    return;
  }
  // The ranges r overlaps or touches merge into it.
  u32 k = r.start ? vl::first_after(ranges, r.start - 1) : 0;
  u32 m = k;
  while (m < ranges.len && ranges[m].start <= r.end) m++;
  if (m > k) {
    r.start = min(r.start, ranges[k].start);
    r.end = max(r.end, ranges[m - 1].end);
    ranges.remove_range(k, m);
  }
  ranges.insert(k, r);
}

void Selection::remove(IndexRange r) {
  if (r.empty()) return;
  version++;
  u32 k = vl::first_after(ranges, r.start);
  while (k < ranges.len && ranges[k].start < r.end) {
    IndexRange& x = ranges[k];
    if (x.start < r.start) {
      if (x.end > r.end) {  // r splits x in two
        IndexRange right = {r.end, x.end};
        x.end = r.start;
        ranges.insert(k + 1, right);
        return;
      }
      x.end = r.start;
      k++;
    } else if (x.end > r.end) {
      x.start = r.end;
      return;
    } else {
      ranges.remove(k);
    }
  }
}

void Selection::extend(u32 i, bool keep) {
  if (i == kNoIndex) return;
  if (anchor == kNoIndex) anchor = i;
  if (!multiple) {
    ranges.clear();
    ranges.push({i, i + 1});
  } else {
    if (!keep) ranges.clear();
    add({min(anchor, i), max(anchor, i) + 1});
  }
  cursor = i;
  version++;
}

void Selection::select_all(u32 count) {
  if (!multiple) return;
  ranges.clear();
  if (count) ranges.push({0, count});
  version++;
}

void Selection::set_cursor(u32 i) {
  cursor = i;
  version++;
}

void Selection::splice(u32 at, u32 removed, u32 inserted, u32 count) {
  i64 d = (i64)inserted - (i64)removed;
  u64 cut = (u64)at + removed;
  Array<IndexRange> out;
  out.reserve(ranges.len + 1);
  auto put = [&](u64 s, u64 e) {
    if (e <= s) return;
    if (out.len && out.last().end >= s) out.last().end = max(out.last().end, (u32)e);
    else out.push({(u32)s, (u32)e});
  };
  for (const IndexRange& x : ranges) {
    put(x.start, min<u64>(x.end, at));
    u64 s = max<u64>(x.start, cut);
    if (s < x.end) put((u64)((i64)s + d), (u64)((i64)x.end + d));
  }
  ranges = move(out);
  auto map = [&](u32 v) -> u32 {
    if (v == kNoIndex || v < at) return v;
    if (v < cut) return at;
    return (u32)((i64)v + d);
  };
  anchor = map(anchor);
  cursor = map(cursor);
  version++;
  if (count != kNoIndex) clamp(count);
}

void Selection::remap(u32 count, const Fn<u32(u32)>& where, Array<u8>* scratch) {
  Array<u8> local;
  Array<u8>& keep = scratch ? *scratch : local;
  keep.resize(count);
  if (count) memset(keep.data, 0, count);
  for (const IndexRange& r : ranges)
    for (u32 i = r.start; i < r.end; i++) {
      u32 j = where(i);
      if (j < count) keep[j] = 1;
    }
  ranges.clear();
  for (u32 i = 0; i < count;) {
    if (!keep[i]) {
      i++;
      continue;
    }
    u32 s = i;
    while (i < count && keep[i]) i++;
    ranges.push({s, i});
  }
  auto map = [&](u32 v) -> u32 {
    if (v == kNoIndex) return v;
    u32 j = where(v);
    return j < count ? j : first();
  };
  anchor = map(anchor);
  cursor = map(cursor);
  version++;
}

void Selection::clamp(u32 count) {
  while (ranges.len && ranges.last().start >= count) ranges.pop();
  if (ranges.len && ranges.last().end > count) ranges.last().end = count;
  auto fix = [count](u32 v) { return v != kNoIndex && v >= count ? (count ? count - 1 : kNoIndex) : v; };
  anchor = fix(anchor);
  cursor = fix(cursor);
  version++;
}

StateHandle<Selection> use_selection(const SelectionOptions& o, Site site) {
  HookScope scope(site);
  return use_state_with([multiple = o.multiple] {
    Selection s;
    s.multiple = multiple;
    return s;
  });
}

// =============================================================================================
// Row heights

namespace vl {

constexpr u32 kBlockBits = 6;  // 64 rows a block
constexpr u32 kBlockRows = 1u << kBlockBits;

// Variable row heights: one f32 per row (< 0: not measured, the estimate) and a Fenwick tree of
// the blocks' totals, so offsets and the row at an offset cost O(log n + 64). Sums are f64: they
// add f32 values exactly up to far beyond any list.
struct Heights {
  Array<f32> h;
  Array<f64> fen;  // 1-based
  u32 nb = 0;      // blocks
  u32 top = 0;     // the largest power of two <= nb (the descent's first step)
  f32 estimate = 32;
  f64 total = 0;
  u64 rows_summed = 0;  // rows block_sum visited (tests count the work of a resize)

  u32 count() const { return h.len; }
  f32 get(u32 i) const {
    if (i >= h.len) return estimate;
    f32 v = h.data[i];
    return v < 0 ? estimate : v;
  }
  bool measured(u32 i) const { return h.data[i] >= 0; }
  f64 block_sum(u32 b) {
    f64 s = 0;
    u32 start = b << kBlockBits, end = min(h.len, start + kBlockRows);
    for (u32 i = start; i < end; i++) s += get(i);
    rows_summed += end - start;
    return s;
  }
  void set_top() {
    top = 0;
    if (nb) {
      top = 1;
      while (top <= nb / 2) top *= 2;
    }
  }
  void build() {
    nb = (h.len + kBlockRows - 1) >> kBlockBits;
    fen.resize(nb + 1);
    fen[0] = 0;
    total = 0;
    for (u32 k = 1; k <= nb; k++) {
      f64 s = block_sum(k - 1);
      fen[k] = s;
      total += s;
    }
    for (u32 k = 1; k <= nb; k++) {
      u32 p = k + (k & (0u - k));
      if (p <= nb) fen[p] += fen[k];
    }
    set_top();
  }
  void add(u32 b, f64 d) {
    for (u32 k = b + 1; k <= nb; k += k & (0u - k)) fen.data[k] += d;
    total += d;
  }
  // The blocks [0, b).
  f64 prefix(u32 b) const {
    f64 s = 0;
    for (u32 k = b; k; k &= k - 1) s += fen.data[k];
    return s;
  }
  // The rows [0, i), i <= count.
  f64 offset(u32 i) const {
    if (i > h.len) return offset(h.len) + (f64)(i - h.len) * estimate;  // rows not set up yet
    u32 b = i >> kBlockBits;
    f64 s = prefix(b);
    for (u32 j = b << kBlockBits; j < i; j++) s += get(j);
    return s;
  }
  // The row at offset y (count > 0): the last row for y past the end.
  u32 find(f64 y) const {
    if (!(y > 0) || !h.len) return 0;
    u32 pos = 0;
    f64 rem = y;
    for (u32 step = top; step; step >>= 1) {
      u32 k = pos + step;
      if (k <= nb && fen.data[k] <= rem) {
        pos = k;
        rem -= fen.data[k];
      }
    }
    u32 i = pos << kBlockBits, end = min(h.len, i + kBlockRows);
    for (; i < end; i++) {
      f32 v = get(i);
      if (rem < v) return i;
      rem -= v;
    }
    return min(i, h.len - 1);
  }
  // Measured: true when the row's height changed.
  bool set(u32 i, f32 v) {
    f32 old = get(i);
    h.data[i] = v;
    if (v == old) return false;
    add(i >> kBlockBits, (f64)v - (f64)old);
    return true;
  }
  // Rows appended or removed at the end: O(rows added + log n), the blocks before stay as they are.
  void resize(u32 n) {
    u32 old = h.len;
    if (n == old) return;
    if (!old || !fen.len) {
      h.resize(n);
      for (u32 i = old; i < n; i++) h.data[i] = -1;
      build();
      return;
    }
    u32 nb2 = (n + kBlockRows - 1) >> kBlockBits;
    if (n < old) {
      // The new last block loses its rows past n; the Fenwick entries of the blocks before it only
      // cover blocks before it.
      if (n & (kBlockRows - 1)) {
        f64 d = 0;
        for (u32 i = n, e = min(old, (nb2 << kBlockBits)); i < e; i++) d -= get(i);
        add(nb2 - 1, d);
      }
      h.resize(n);
      fen.resize(nb2 + 1);
      nb = nb2;
      total = prefix(nb);
      set_top();
      return;
    }
    h.resize(n);
    for (u32 i = old; i < n; i++) h.data[i] = -1;
    // The old last block, when partial, gains rows at the estimate.
    if (old & (kBlockRows - 1)) {
      u32 b = old >> kBlockBits;
      add(b, (f64)(min(n, (b + 1) << kBlockBits) - old) * estimate);
    }
    fen.resize(nb2 + 1);
    for (u32 k = nb + 1; k <= nb2; k++) {
      // fen[k] covers the blocks (k - lowbit(k), k]: this one and those the entries before it hold.
      f64 s = block_sum(k - 1);
      fen.data[k] = s + prefix(k - 1) - prefix(k - (k & (0u - k)));
      total += s;
    }
    nb = nb2;
    set_top();
  }
  void splice(u32 at, u32 removed, u32 inserted) {
    u32 n = h.len;
    at = min(at, n);
    removed = min(removed, n - at);
    u32 tail = n - at - removed, m = n - removed + inserted;
    if (m > n) h.resize(m);
    if (tail) memmove(h.data + at + inserted, h.data + at + removed, (usize)tail * sizeof(f32));
    for (u32 i = at; i < at + inserted; i++) h.data[i] = -1;
    if (m < n) h.resize(m);
    build();
  }
  void reset() {
    for (u32 i = 0; i < h.len; i++) h.data[i] = -1;
    build();
  }
  void set_estimate(f32 e) {
    if (e == estimate) return;
    estimate = e;
    build();
  }
  void release() {
    h.release();
    fen.release();
    nb = top = 0;
    total = 0;
  }
};

}  // namespace vl

// =============================================================================================
// List state

struct VirtualListState {
  Ref<VirtualListState> self;
  u64 binding_generation = 0;
  // From the list's last render.
  Ui* ui = nullptr;
  Document* doc = nullptr;
  StateHandle<u32> kick;  // the list component's state: renders it again
  Ref<Element*> scroller_ref, column_ref, sticky_ref;
  Fn<u64(u32)> key;
  Fn<u32(u32)> group_header;
  Fn<Str(u32)> label;
  Fn<void(u32)> on_activate;
  Fn<void(IndexRange)> on_visible;
  Fn<void()> on_scroll;
  Fn<void()> follow;  // the table's header follows the horizontal offset (library code: called at once)
  StateHandle<Selection> sel;
  bool controlled = false;  // row_state without a selection: input is the app's
  bool keyboard = true;     // false: keys and typing are the app's
  u32 count = 0;
  f32 fixed = 0;  // > 0: every row is this tall
  f32 overscan = 240;
  // Space above the first row and below the last one in scroll coordinates: the list's padding and the
  // scroller's own (sc_pt, sc_pb: the content box starts below the scroller's padding top).
  f32 pad_top = 0, pad_bottom = 0;
  f32 list_pt = 0, list_pb = 0, sc_pt = 0, sc_pb = 0;
  bool recycle = true;
  bool stick = false;
  bool started = false;     // initial_index or stick_to_bottom applied
  bool mounted = false;     // a list renders this state
  bool view_known = false;  // view_h comes from a layout
  bool variable = false;    // heights holds the rows (variable heights)
  vl::Heights heights;
  // The list's scroll offset (real px) and the DOM offset showing it.
  f64 offset = 0;
  f32 dom = 0, dom_x = 0;
  // What on_scroll was last told: the list's offset and the scroller's horizontal offset; what
  // on_visible was last told. A notification is pending (one per list): the timer delivering it.
  f64 told_y = 0;
  f32 told_x = 0;
  IndexRange told_visible;
  bool notify_queued = false;
  TimerId notify_timer;
  // row_state's bits of the rendered rows, and what they were asked under: reused for the rows that
  // stay while the callback, the rows (count, version) and row_state_version are the same.
  Array<u32> state_bits, state_next;
  IndexRange state_rows;
  Fn<u32(u32)> state_fn;
  u64 state_version = 0, state_data = 0;
  u32 state_count = 0;
  u32 state_sticky = kNoIndex, state_sticky_bits = 0;
  f32 view_h = 0, view_w = 0;  // the scroller's padding box
  f32 dom_h = -1;              // the content height in the DOM (last render)
  bool pinned = false;         // scrolled to the end
  // Rows: rendered (keyed by slots when recycling), visible, the pinned group header.
  IndexRange rendered, visible;
  Array<u32> slots, slots_next, slots_free;  // slot of each rendered row
  // Recycling: the item (key) each rendered row shows (last render) and each slot showed (last
  // layout); a slot whose item changed shows another item in the same elements (finish_recycled).
  // Unkeyed lists key items by index, which splice() translates. Every u64 is a key: whether a
  // slot showed an item, and whether a splice removed it, are kept beside the key.
  struct Shown {
    u64 key = 0;
    bool shown = false, removed = false;
  };
  Array<u64> row_keys;
  Array<Shown> slot_keys;
  u64 sticky_row_key = 0;  // the pinned group header's item (last render)
  bool sticky_row = false;
  Shown sticky_key;  // the same for the pinned group header
  u32 pool = 0, next_slot = 0;
  bool pool_trim = false;  // the first layout found a smaller viewport than the window's: the pool shrinks to it
  u32 sticky = kNoIndex;
  // A pending scroll_to_index: aligned again after each measurement until the heights settle.
  u32 goto_index = kNoIndex;
  ScrollAlign goto_align = ScrollAlign::Nearest;
  u32 goto_passes = 0;
  // The first visible row, its key and where it shows (count changes with keys).
  u32 anchor_index = kNoIndex;
  u64 anchor_key = 0;
  f64 anchor_screen = 0;
  // Input.
  u32 press_single = kNoIndex;  // a press on a row of a multiple selection: selects it alone on release
  char typed[64] = {};
  u32 typed_len = 0;
  u64 typed_at = 0;
  // Resize observation of the scroller and of the column (variable heights).
  Element* observed_sc = nullptr;
  Element* observed_col = nullptr;
  u32 renders = 0;
};

namespace vl {

using St = VirtualListState;

enum RowFlags : u32 {
  kRowSelectable = 1u << 0,
  kRowSelected = 1u << 1,
  kRowCursor = 1u << 2,
  kRowSticky = 1u << 3,
  kRowLast = 1u << 4,
};

static Element* el_of(Ref<Element*> r) {
  Element** p = r.ptr();
  return p ? *p : nullptr;
}

template<typename F> static bool fn_eq(const F& a, const F& b) { return memcmp((const void*)&a, (const void*)&b, sizeof(F)) == 0; }
template<typename T> static bool handle_eq(const T& a, const T& b) { return a.index == b.index && a.gen == b.gen; }

static f64 rows_h(const St* st) { return st->fixed > 0 ? (f64)st->count * st->fixed : st->heights.total; }
static f64 content_h(const St* st) { return (f64)st->pad_top + rows_h(st) + (f64)st->pad_bottom; }
// The scroller's own padding (in content_h): the DOM adds it around the content box.
static f64 sc_pad(const St* st) { return (f64)st->sc_pt + (f64)st->sc_pb; }
// The content box's height (--vlist-h): the content without the scroller's padding, capped.
static f32 dom_height(const St* st) {
  f64 h = content_h(st) - sc_pad(st);
  return h > (f64)kVirtualDomLimit ? kVirtualDomLimit : (f32)h;
}
static bool scaled(const St* st) { return content_h(st) - sc_pad(st) > (f64)kVirtualDomLimit; }
// The top of row i (i <= count) in the content.
static f64 row_off(const St* st, u32 i) {
  return (f64)st->pad_top + (st->fixed > 0 ? (f64)i * st->fixed : st->heights.offset(i));
}
static f32 row_h(const St* st, u32 i) { return st->fixed > 0 ? st->fixed : st->heights.get(i); }
// The row at offset y of the content (clamped to the rows), kNoIndex without rows.
static u32 index_at(const St* st, f64 y) {
  if (!st->count) return kNoIndex;
  y -= st->pad_top;
  if (st->fixed > 0) {
    if (!(y > 0)) return 0;
    f64 i = floor(y / st->fixed);
    if (!(i >= 0)) return 0;
    return !(i < (f64)st->count) ? st->count - 1 : (u32)i;
  }
  return st->heights.find(y);
}
// The viewport height: the scroller's padding box after a layout, the window's before.
static f64 viewport(const St* st) {
  f64 h = st->view_known ? (f64)st->view_h : (st->doc ? (f64)st->doc->viewport.y : 0.0);
  return __builtin_isfinite(h) && h > 0 ? h : 0.0;
}
static f64 max_offset(const St* st) { return max(0.0, content_h(st) - viewport(st)); }

// The DOM offset showing the list's offset `real`, and back. The DOM scrolls the content box and the
// scroller's padding around it: its range ends where the list's does.
static f32 dom_of(const St* st, f64 real) {
  if (!scaled(st)) return (f32)real;
  f64 v = viewport(st), mr = content_h(st) - v, md = (f64)kVirtualDomLimit + sc_pad(st) - v;
  return mr > 0 && md > 0 ? (f32)(real * md / mr) : 0;
}
static f64 real_of(const St* st, f32 dom) {
  if (st->dom_h < kVirtualDomLimit) return dom;
  f64 v = viewport(st), mr = content_h(st) - v, md = (f64)st->dom_h + sc_pad(st) - v;
  return mr > 0 && md > 0 ? (f64)dom * mr / md : 0;
}

static void kick(St* st) {
  if (st->kick.alive()) st->kick.set(st->kick.get() + 1);
}

// The group header pinned at the top: the header of the first visible row's group.
static u32 sticky_header(const St* st) {
  if (!st->group_header || !st->count) return kNoIndex;
  u32 g = st->group_header(index_at(st, st->offset));
  return g < st->count ? g : kNoIndex;
}

// Where scroll_to_index puts the list's offset for row i (from offset `real`).
static f64 target(const St* st, u32 i, ScrollAlign a, f64 real) {
  f64 top = row_off(st, i), h = row_h(st, i), v = viewport(st);
  // The first and last rows show the list's padding too.
  if (i == 0) top = 0;
  if (i + 1 == st->count) h = content_h(st) - top;
  // Start and Nearest keep a row clear of its group's pinned header: the offset putting the row's
  // top under that header. The row right below the first header shows the padding too (offset 0, as
  // row 0) when the padding, that header and the row fit in the viewport together.
  f64 start = top;
  if (st->group_header) {
    u32 g = st->group_header(i);
    if (g < i) start = i == 1 && top + h <= v ? 0 : top - row_h(st, g);
  }
  switch (a) {
    case ScrollAlign::Start: return start;
    case ScrollAlign::Center: return top + h * 0.5 - v * 0.5;
    case ScrollAlign::End: return top + h - v;
    case ScrollAlign::Nearest:
      if (start < real) return start;
      if (top + h > real + v) return h > v - (top - start) ? start : top + h - v;
      return real;
  }
  return real;
}

// Moves the column of rows to the first rendered row and the sticky header to the viewport's top
// (paint only).
static f32 sticky_y(const St* st);
static void place(St* st) {
  Element* col = el_of(st->column_ref);
  if (!col) return;
  IndexRange r = st->rendered;
  f32 y = 0;
  if (!r.empty() && r.start <= st->count) {
    f64 top = row_off(st, r.start);
    y = scaled(st) ? (f32)((f64)st->dom + (top - st->offset) - st->sc_pt) : (f32)(top - st->sc_pt);
  }
  col->set_offset({0, y});
  if (Element* sk = el_of(st->sticky_ref)) sk->set_offset({0, sticky_y(st)});
}

static f32 sticky_y(const St* st) {
  u32 sh = st->sticky;
  if (sh == kNoIndex || sh >= st->count) return st->dom - st->sc_pt;
  f64 real = st->offset;
  Element* sk = el_of(st->sticky_ref);
  f64 hh = sk && sk->first ? sk->first->rect.h() : row_h(st, sh);
  // The next group's header pushes the pinned one up as it arrives.
  f64 push = 0;
  u32 first = index_at(st, real);
  for (u32 i = max(first, sh) + 1; i < st->count; i++) {
    f64 y = row_off(st, i) - real;
    if (y >= hh) break;
    if (st->group_header && st->group_header(i) == i) {
      push = min(0.0, y - hh);
      break;
    }
  }
  return (f32)((f64)st->dom + push - st->sc_pt);
}

// An explicit jump (scroll_to_index, scroll_to_offset, keyboard) ends a touch fling or smooth scroll
// of the scroller, as scroll_to does. Anchoring (set_offset from after_layout) does not: a glide
// moves on from the anchored offset.
static void stop_motion(St* st) {
  if (Element* sc = el_of(st->scroller_ref)) scroll_detail::stop_motion(st->doc, sc);
}

// Sets the list's offset (clamped) and the DOM offset showing it, then places the rows. Writes the
// scroller's offset directly (layout settles it against the content the next render gives it). The
// caller queues the notification (notify) once its own work is done.
static void set_offset(St* st, f64 real) {
  // An explicit scroll while detached replaces the saved keyed reading position.
  if (!st->mounted) st->anchor_index = kNoIndex;
  if (!isfinite(real)) real = real > 0 ? max_offset(st) : 0.0;
  real = clamp(real, 0.0, max_offset(st));
  f32 dom = dom_of(st, real);
  if (!scaled(st)) real = dom;  // the DOM's offset is the list's
  st->offset = real;
  st->dom = dom;
  st->pinned = real >= max_offset(st) - 1;
  if (Element* sc = el_of(st->scroller_ref)) {
    if (sc->scroll().y != dom) {
      sc->set_scroll({sc->scroll().x, dom});
      events_note_scroll();
      mark_dirty(sc, DirtyPaint);
    }
  }
  place(st);
}

// The list's state after a callback of the app ran: null when the callback unmounted the list (or
// the component owning its handle). Callbacks run from copies (a render they cause replaces them).
static St* still_mounted(Ref<St> self) {
  St* st = self.ptr();
  return st && st->mounted ? st : nullptr;
}

static f32 scroll_x(const St* st) {
  Element* sc = el_of(st->scroller_ref);
  return sc ? sc->scroll().x : 0;
}

// Notifications. on_visible and on_scroll may unmount the list, and with it the elements whose
// handlers the event dispatch is walking or the layout effect the frame is running: they are not
// called from there. A change queues one notification per list (a timer due at once), delivered at
// the start of the next frame (the runtime asks for it), after the dispatch and the effects that
// moved the list unwound; it tells what changed since the last one, once (a vertical move and a
// clamp of the horizontal offset in the same frame are one on_scroll).
static void deliver(Ref<St> self) {
  St* st = self.ptr();
  if (!st) return;
  st->notify_queued = false;
  st->notify_timer = {};
  if (!st->mounted) return;
  if (!(st->visible == st->told_visible)) {
    IndexRange vis = st->visible;
    st->told_visible = vis;
    if (st->on_visible) {
      Fn<void(IndexRange)> fn = st->on_visible;
      fn(vis);
      if (!(st = still_mounted(self))) return;
    }
  }
  f32 x = scroll_x(st);
  if (st->offset == st->told_y && x == st->told_x) return;
  st->told_y = st->offset;
  st->told_x = x;
  if (st->on_scroll) {
    Fn<void()> fn = st->on_scroll;
    fn();
  }
}

// The offsets or the visible rows may have changed: the header follows at once (the table's own
// code), the app's callbacks are queued (deliver).
static void notify(St* st) {
  if (!st->mounted) return;
  if (st->follow) st->follow();
  if (st->notify_queued) return;
  f32 x = scroll_x(st);
  bool moved = st->offset != st->told_y || x != st->told_x, shown = !(st->visible == st->told_visible);
  if (!moved && !shown) return;
  if (!st->on_scroll && !st->on_visible) {  // nothing to tell: nothing to queue
    st->told_y = st->offset;
    st->told_x = x;
    st->told_visible = st->visible;
    return;
  }
  if (!st->ui) return;
  Ref<St> self = st->self;
  st->notify_queued = true;
  st->notify_timer = st->ui->set_timeout([self] { deliver(self); }, 0);
}

// Whether the rendered rows no longer cover the viewport and half the overscan around it (or the
// content height or the pinned header changed): the list renders again.
static bool needs_render(const St* st) {
  if (dom_height(st) != st->dom_h) return true;
  if (sticky_header(st) != st->sticky) return true;
  IndexRange r = st->rendered;
  if (!st->count) return !r.empty();
  if (r.empty() || r.end > st->count) return true;
  f64 m = st->overscan * 0.5, v = viewport(st);
  if (r.start > 0 && row_off(st, r.start) > st->offset - m) return true;
  if (r.end < st->count && row_off(st, r.end) < st->offset + v + m) return true;
  return false;
}

// After the offset moved or the layout changed: the visible rows, the anchor of keyed count
// changes, and a render when rows must come in (true: it asked for one). The caller notifies.
static bool settle(St* st) {
  IndexRange vis = {};
  if (st->count) {
    f64 real = st->offset, v = viewport(st);
    u32 a = index_at(st, real);
    u32 b = index_at(st, real + v);
    vis = {a, (v > 0 && row_off(st, b) < real + v) ? b + 1 : max(a, b)};
    if (v > 0 && vis.empty()) vis.end = a + 1;
  }
  st->visible = vis;  // told by deliver
  st->anchor_index = !st->key || vis.empty() ? kNoIndex : vis.start;
  if (st->anchor_index != kNoIndex) {
    st->anchor_screen = row_off(st, vis.start) - st->offset;
    st->anchor_key = st->key(vis.start);
  }
  bool render = needs_render(st);
  if (render) kick(st);
  return render;
}

// After a scroll event or a scroll from the list itself.
static void scrolled(St* st) {
  place(st);
  settle(st);
  notify(st);
}

// Measures the rendered rows (variable heights). True when a height changed.
static bool measure(St* st, Element* col) {
  if (st->fixed > 0) return false;
  IndexRange r = st->rendered;
  bool changed = false;
  if (r.end <= st->count && col->child_count == r.count()) {
    Element* c = col->first;
    for (u32 i = r.start; i < r.end && c; i++, c = c->next) changed |= st->heights.set(i, c->rect.h());
  } else if (IW_DEBUG && col->child_count != r.count()) {
    log_info("virtual list: %u row elements for %u rows (each row must render one element)", col->child_count, r.count());
  }
  if (st->sticky != kNoIndex && st->sticky < st->count && !r.contains(st->sticky)) {
    Element* sk = el_of(st->sticky_ref);
    if (sk && sk->first) changed |= st->heights.set(st->sticky, sk->first->rect.h());
  }
  return changed;
}

// Recycled rows show another item: transitions running on their elements end at once, and a text
// selection or drag in them ends (it would move to the new item's text). Compared by item, not by
// index: a splice or a keyed count change moves items under rows that stay rendered.
static void finish_recycled(St* st, Element* col) {
  IndexRange r = st->rendered;
  if (!st->recycle || !st->doc || st->slots.len != r.count() || st->row_keys.len != r.count()) return;
  if (st->slot_keys.len < st->next_slot) st->slot_keys.resize(st->next_slot);
  Element* c = col->first;
  for (u32 k = 0; k < r.count() && c; k++, c = c->next) {
    St::Shown& was = st->slot_keys[st->slots[k]];
    u64 key = st->row_keys[k];
    if (was.shown && !was.removed && was.key == key) continue;
    if (was.shown) {
      if (anim_running(c)) anim_finish(st->doc, c);
      static_selection::forget_subtree(st->doc, c);
    }
    was = {key, true, false};
  }
  St::Shown& sticky = st->sticky_key;
  if (sticky.shown && st->sticky_row && (sticky.removed || sticky.key != st->sticky_row_key))
    if (Element* sk = el_of(st->sticky_ref)) static_selection::forget_subtree(st->doc, sk);
  sticky = {st->sticky_row_key, st->sticky_row, false};
}

static void after_layout(St* st);
static IndexRange wanted(const St* st);

struct ListBinding {
  Ref<VirtualListState> ref;
  u64 generation = 0;

  St* ptr() const {
    St* st = ref.ptr();
    return st && st->mounted && st->binding_generation == generation ? st : nullptr;
  }
};

static void observe(St* st, Element* sc, Element* col) {
  ListBinding self{st->self, st->binding_generation};
  if (st->observed_sc != sc) {
    layout_observe(sc, [self](Element*) { after_layout(self.ptr()); });
    st->observed_sc = sc;
  }
  Element* want = st->fixed > 0 ? nullptr : col;
  if (st->observed_col != want) {
    if (st->observed_col) layout_observe(st->observed_col, nullptr);
    if (want) layout_observe(want, [self](Element*) { after_layout(self.ptr()); });
    st->observed_col = want;
  }
}

// After every render of the list and every resize of its scroller or of its column of rows (see
// the top of the file).
static void after_layout(St* st) {
  if (!st || !st->mounted) return;
  Element* sc = el_of(st->scroller_ref);
  Element* col = el_of(st->column_ref);
  if (!sc || !col || !sc->style) return;
  observe(st, sc, col);
  const LayoutStyle& ls = sc->style->layout;
  Rect port = scrollport_local(sc, ls);
  f32 vh = port.h(), vw = port.w();
  f32 basis = detail::layout_padding_basis(sc);
  f32 pt = max(0.0f, resolve(ls.padding[SideTop], basis)), pb = max(0.0f, resolve(ls.padding[SideBottom], basis));
  if (pt != st->sc_pt || pb != st->sc_pb) {
    st->sc_pt = pt;
    st->sc_pb = pb;
    st->pad_top = st->list_pt + pt;
    st->pad_bottom = st->list_pb + pb;
  }
  f64 real = st->offset;
  // The first visible row and where it shows, before heights change (anchoring).
  u32 anchor = index_at(st, real);
  f64 screen = anchor != kNoIndex ? row_off(st, anchor) - real : 0;
  bool top = real <= 0;
  bool pinned = st->stick && st->pinned;
  bool first_view = !st->view_known;
  st->view_h = vh;
  st->view_w = vw;
  st->view_known = true;
  bool changed = measure(st, col);
  if (changed && !pinned && !top && anchor != kNoIndex) real = row_off(st, anchor) - screen;
  if (pinned) real = max_offset(st);
  if (st->goto_index != kNoIndex) {
    if (st->goto_index < st->count) real = target(st, st->goto_index, st->goto_align, real);
    else st->goto_index = kNoIndex;
  }
  set_offset(st, real);
  finish_recycled(st, col);
  // The first render guessed the window's height: rows rendered for it beyond the list's own viewport go.
  if (first_view && st->recycle && st->pool > wanted(st).count()) {
    st->pool_trim = true;
    kick(st);
  }
  bool again = settle(st);
  // A pending scroll_to_index stays while the heights it was aligned with change (each round
  // measures the rows it rendered), at most a few rounds.
  if (st->goto_index != kNoIndex) {
    if (!changed || !again || st->goto_passes <= 1) st->goto_index = kNoIndex;
    else st->goto_passes--;
  }
  notify(st);
}

static void detach(St* st) {
  st->mounted = false;
  // A handle swap can keep the DOM alive; on final unmount the element refs may already be clear.
  if (Element* e = el_of(st->column_ref); e && e == st->observed_col) layout_observe(e, nullptr);
  if (Element* e = el_of(st->scroller_ref); e && e == st->observed_sc) layout_observe(e, nullptr);
  // A pending notification is dropped, and what was told is told again after a remount.
  if (st->notify_queued && st->ui) st->ui->clear_timer(st->notify_timer);
  st->notify_queued = false;
  st->notify_timer = {};
  st->told_visible = {};
  st->ui = nullptr;
  st->doc = nullptr;
  // The callbacks belong to the render that gave them (their captures may point into it): none
  // runs until a render gives new ones. The handle (and its scroll position) can outlive them.
  st->key = nullptr;
  st->group_header = nullptr;
  st->label = nullptr;
  st->on_activate = nullptr;
  st->on_visible = nullptr;
  st->on_scroll = nullptr;
  st->follow = nullptr;
  st->state_fn = nullptr;
  st->sel = {};
  st->kick = {};
  st->scroller_ref = st->column_ref = st->sticky_ref = {};
  st->observed_sc = st->observed_col = nullptr;
  st->rendered = {};
  st->visible = {};
  st->slots.clear();
  st->slots_free.clear();
  st->row_keys.clear();
  st->slot_keys.clear();
  st->sticky_row_key = 0;
  st->sticky_row = false;
  st->sticky_key = {};
  st->pool = st->next_slot = 0;
  st->sticky = kNoIndex;
  st->state_rows = {};
  st->state_sticky = kNoIndex;
  st->dom_h = -1;
  st->press_single = kNoIndex;
}


// One ListImpl owns one attachment, even when its caller supplies a different handle.
struct ListAttachment {
  ListBinding current;
  ListBinding bind(Ref<VirtualListState> next) {
    if (handle_eq(current.ref, next)) return current;
    if (St* owned = current.ptr()) detach(owned);
    current = {next, 0};
    if (St* st = next.ptr()) {
      if (st->mounted) detach(st);
      current.generation = ++st->binding_generation;
      st->mounted = true;
    }
    return current;
  }
};

// ---------------------------------------------------------------------------------------------
// Rendering

// The rows within the overscan around the viewport at the list's offset. At either end of the list
// the window keeps its height (the overscan the end cuts off goes to the other side), so the number
// of rows rendered does not change between the ends and the middle.
static IndexRange wanted(const St* st) {
  if (!st->count) return {};
  f64 v = viewport(st), o = st->overscan, span = v + 2 * o;
  if (!(span > 0)) span = 0.0;
  f64 top = st->offset - o;
  top = min(top, content_h(st) - span);
  if (!(top > 0)) top = 0.0;
  u32 a = index_at(st, top);
  u32 b = index_at(st, top + span) + 1;
  return {a, min(b, st->count)};
}

// The rows to render, and their slots when recycling.
static IndexRange plan(St* st) {
  IndexRange w = wanted(st);
  if (!st->recycle) {
    st->rendered = w;
    st->slots.clear();
    st->slots_free.clear();
    st->pool = st->next_slot = 0;
    return w;
  }
  u32 n = w.count();
  // Fixed heights: as many rows as a window of that height can intersect, wherever it is.
  if (st->fixed > 0) {
    f64 span = max(0.0, viewport(st) + 2.0 * st->overscan);
    f64 need = ceil(span / st->fixed) + 1.0;
    if (__builtin_isfinite(need) && need > 0) n = max(n, (u32)min((f64)st->count, need));
  }
  // The pool grows to what the viewport needs and shrinks when far larger (rows of another size).
  if (n > st->pool || st->pool > n + n / 4 + 8 || st->pool_trim) st->pool = n;
  st->pool_trim = false;
  // A jump frees every slot at once: room for them up front, not grown push by push.
  if (st->slots_free.cap < st->pool) st->slots_free.reserve(st->pool);
  u32 b = min(st->count, w.start + st->pool);
  u32 a = b > st->pool ? b - st->pool : 0;
  IndexRange r = {min(a, w.start), b};
  IndexRange o = st->rendered;
  bool keep = st->slots.len == o.count();
  if (keep) {
    for (u32 i = o.start; i < o.end; i++)
      if (!r.contains(i)) st->slots_free.push(st->slots[i - o.start]);
  } else {
    st->slots_free.clear();
    st->next_slot = 0;
  }
  st->slots_next.resize(r.count());
  for (u32 k = 0; k < r.count(); k++) {
    u32 i = r.start + k;
    u32 s;
    if (keep && o.contains(i)) {
      s = st->slots[i - o.start];
    } else if (st->slots_free.len) {
      s = st->slots_free.last();
      st->slots_free.pop();
    } else {
      s = st->next_slot++;
    }
    st->slots_next[k] = s;
  }
  Array<u32> t = move(st->slots);
  st->slots = move(st->slots_next);
  st->slots_next = move(t);
  st->rendered = r;
  return r;
}

// A count change without splices: rows stay in place (appended or removed at the end), or with
// keys the first visible row is found again near its old index: at its old index, shifted by the
// count change, then within the count change plus 256 rows either way, at most kAnchorWindow (a
// filter of a long list that leaves the row out asks at most 2 * kAnchorWindow keys, not one per
// row). Rows inserted or removed in larger blocks above it: splice() keeps it in place.
constexpr u32 kAnchorWindow = 1024;
static u64 g_anchor_probes = 0;

static bool probe(const Fn<u64(u32)>& key, u32 i, u64 k) {
  g_anchor_probes++;
  return key(i) == k;
}

static u32 find_key(const Fn<u64(u32)>& key, u64 k, u32 at, u32 n, u32 old) {
  u32 window = min((n > old ? n - old : old - n) + 256, kAnchorWindow);
  // The item stayed, or every added (removed) item went above it.
  i64 shifted = (i64)at + (i64)n - (i64)old;
  bool stay = at < n, shift = shifted >= 0 && shifted < (i64)n && shifted != (i64)at;
  if (stay && probe(key, at, k)) return at;
  if (shift && probe(key, (u32)shifted, k)) return (u32)shifted;
  auto tried = [&](u32 i) { return (stay && i == at) || (shift && i == (u32)shifted); };
  u32 near = min(at, n - 1);
  for (u32 d = 0; d <= window; d++) {
    bool up = d && d <= near, down = near + d < n;
    if (!up && !down) break;
    if (down && !tried(near + d) && probe(key, near + d, k)) return near + d;
    if (up && !tried(near - d) && probe(key, near - d, k)) return near - d;
  }
  return kNoIndex;
}

static void count_changed(St* st, const VirtualListProps& p) {
  u32 old = st->count, n = p.count;
  bool pinned = st->stick && st->pinned;
  f64 real = st->offset;
  bool top = real <= 0;
  u32 moved_to = kNoIndex;
  // Not when the list goes somewhere else anyway (scroll_to_offset(0), scroll_to_index before the render).
  if (p.key && !top && st->goto_index == kNoIndex && st->anchor_index != kNoIndex && st->anchor_index < old && n) {
    u32 j = find_key(p.key, st->anchor_key, st->anchor_index, n, old);
    if (j != kNoIndex && j != st->anchor_index) {
      // Rows were inserted or removed above it: measured heights move with the rows below.
      if (st->variable) {
        if (j > st->anchor_index) st->heights.splice(0, 0, j - st->anchor_index);
        else st->heights.splice(0, st->anchor_index - j, 0);
      }
      moved_to = j;
    }
  }
  st->count = n;
  if (st->variable) st->heights.resize(n);
  if (moved_to != kNoIndex) real = row_off(st, moved_to) - st->anchor_screen;
  if (pinned) real = max_offset(st);
  st->offset = clamp(real, 0.0, max_offset(st));
  if (st->goto_index != kNoIndex && st->goto_index >= n) st->goto_index = kNoIndex;
}

static void configure(St* st, const VirtualListProps& p) {
  st->key = p.key;
  st->group_header = p.group_header;
  st->label = p.label;
  st->on_activate = p.on_activate;
  st->on_visible = p.on_visible;
  st->on_scroll = p.on_scroll;
  st->sel = p.selection;
  st->controlled = !p.selection.alive() && p.row_state;
  st->keyboard = p.keyboard;
  st->overscan = __builtin_isfinite(p.overscan) && p.overscan > 0 ? p.overscan : 0.0f;
  st->list_pt = __builtin_isfinite(p.padding_top) && p.padding_top > 0 ? p.padding_top : 0.0f;
  st->list_pb = __builtin_isfinite(p.padding_bottom) && p.padding_bottom > 0 ? p.padding_bottom : 0.0f;
  st->pad_top = st->list_pt + st->sc_pt;
  st->pad_bottom = st->list_pb + st->sc_pb;
  st->stick = p.stick_to_bottom;
  if (st->recycle != p.recycle) {
    st->recycle = p.recycle;
    st->slots.clear();
  }
  bool fixed = isfinite(p.row_height) && p.row_height > 0;
  f32 est = isfinite(p.estimate) && p.estimate > 1.0f ? p.estimate : 1.0f;
  if (fixed && st->variable) {
    st->heights.release();
    st->variable = false;
  } else if (!fixed && !st->variable) {
    st->heights.estimate = est;
    st->heights.h.clear();
    st->heights.resize(st->count);
    st->heights.build();
    st->variable = true;
  }
  st->fixed = fixed ? p.row_height : 0;
  if (!fixed) st->heights.set_estimate(est);
  if (p.count != st->count) count_changed(st, p);
}

struct VRowProps {
  Fn<Node*(u32)> row;
  u64 version = 0;
  u64 item_key = 0;
  u32 index = 0;
  u32 flags = 0;  // RowFlags
  bool operator==(const VRowProps& o) const {
    return index == o.index && flags == o.flags && version == o.version && item_key == o.item_key && fn_eq(row, o.row);
  }
};

static bool node_has_attr(const Node* n, Str name) {
  const ElementNode* e = (const ElementNode*)n;
  for (u32 k = 0; k < e->attr_count; k++)
    if (e->attrs[k].name == name) return true;
  return false;
}

// One row: the row callback's element, with the selection's attributes.
static Node* VRow(const VRowProps& p) {
  Node* n = p.row ? p.row(p.index) : nullptr;
  if (!n) return div("");  // every row is one element
  if (!(p.flags & (kRowSelectable | kRowLast)) || n->kind != NodeKind::Element) return n;
  n = clone(n);
  if (p.flags & kRowSelectable) {
    bool on = (p.flags & kRowSelected) != 0;
    n->aria("selected", on ? Str("true") : Str("false"));
    if (on) n->data("state", "selected");
    if (p.flags & kRowCursor) n->data("cursor", "");
    if (!node_has_attr(n, "role")) n->role("option");
  }
  if (p.flags & kRowLast) n->data("last", "");
  return n;
}

// The list component's props: the public ones and what tables add.
struct ListProps {
  VirtualListProps p;
  Str content_classes;  // the content box (tables: as wide as the columns)
  Str column_classes;   // the column of rows
  Fn<void()> follow;    // called at once when the offsets may have changed (the table's header)
  bool mark_last = false;  // data-last on the last row
  bool operator==(const ListProps& o) const {
    return p == o.p && content_classes == o.content_classes && column_classes == o.column_classes &&
           fn_eq(follow, o.follow) && mark_last == o.mark_last;
  }
};

constexpr Str kVlScroller = "relative isolate overflow-auto group/vlist";
constexpr Str kVlContent = "relative w-full shrink-0 h-(--vlist-h)";
constexpr Str kVlColumn = "absolute inset-x-0 top-0 flex flex-col";
constexpr Str kVlSticky = "absolute inset-x-0 top-0 z-10 flex flex-col";

// A list's shares of its document's row pool (ui/row_pool_internal.h): the rows of its column, and
// the pinned group header in its slot, a column of one row.
struct RowLeases {
  transient_detail::RowLease rows, header;
};

// cn(base, extra) in the render region.
static Str merge_classes(Str base, Str extra) {
  if (!extra.len()) return base;
  return fmt("%.*s %.*s", (int)base.len(), base.ptr, (int)extra.len(), extra.ptr);
}

static void on_scroll_event(St* st, Event& e);
static void on_wheel(St* st, Event& e);
static void on_key(St* st, Event& e);
static void on_text(St* st, Event& e);
static void on_press(St* st, Event& e);
static void on_release(St* st, Event& e);
static void on_double(St* st, Event& e);

// The app's row_state bits from kRowStateApp up, above the list's own flags.
constexpr u32 kRowAppShift = 6;

// The list's flags of a row from its row_state bits.
static u32 state_flags(u32 s) {
  return kRowSelectable | (s & kRowStateSelected ? kRowSelected : 0) | (s & kRowStateCursor ? kRowCursor : 0) |
         ((s & 0x00FFFFFCu) << kRowAppShift);
}

static u32 row_flags(const Selection* sel, u32 i) {
  u32 f = kRowSelectable;
  if (sel->contains(i)) f |= kRowSelected;
  if (sel->cursor == i) f |= kRowCursor;
  return f;
}

// row_state of the rows r (st->state_bits) and of the pinned header (returned): the bits of rows
// asked before are reused while the callback, the rows and row_state_version are the same, so a
// render asks only the rows coming in (scrolling) or none (a prop of the list changed).
static u32 row_states(St* st, const VirtualListProps& p, IndexRange r, u32 sticky) {
  bool same = st->state_count == st->count && st->state_data == p.version &&
              st->state_version == p.row_state_version && fn_eq(st->state_fn, p.row_state);
  IndexRange o = same ? st->state_rows : IndexRange{};
  st->state_next.resize(r.count());
  for (u32 k = 0; k < r.count(); k++) {
    u32 i = r.start + k;
    st->state_next[k] = o.contains(i) ? st->state_bits[i - o.start] : p.row_state(i);
  }
  u32 sticky_bits = 0;
  if (sticky != kNoIndex) {
    if (r.contains(sticky)) sticky_bits = st->state_next[sticky - r.start];
    else if (same && st->state_sticky == sticky) sticky_bits = st->state_sticky_bits;
    else sticky_bits = p.row_state(sticky);
  }
  Array<u32> t = move(st->state_bits);
  st->state_bits = move(st->state_next);
  st->state_next = move(t);
  st->state_rows = r;
  st->state_fn = p.row_state;
  st->state_version = p.row_state_version;
  st->state_data = p.version;
  st->state_count = st->count;
  st->state_sticky = sticky;
  st->state_sticky_bits = sticky_bits;
  return sticky_bits;
}

static Node* ListImpl(const ListProps& lp) {
  const VirtualListProps& p = lp.p;
  VirtualListHandle h = p.handle;
  if (!h.ref.index) h = use_virtual_list();
  auto attachment = use_ref(ListAttachment{});
  ListBinding sref = attachment.get().bind(h.ref);
  use_layout_effect([attachment] { return [attachment] { attachment.get().bind({}); }; });
  Ref<RowLeases> leases = use_ref(RowLeases{});
  St* st = sref.ptr();
  // Another list took the handle: this one shows nothing and keeps no share of the row pool (the
  // column it mounts next registers again, even at the address of the column it had).
  if (!st) {
    leases.get().rows.release();
    leases.get().header.release();
    return nullptr;
  }
  StateHandle<u32> kick_state = use_state<u32>(0);
  Ref<Element*> own_scroller = use_ref<Element*>(nullptr);
  Ref<Element*> column = use_ref<Element*>(nullptr);
  Ref<Element*> sticky = use_ref<Element*>(nullptr);
  st->kick = kick_state;
  st->ui = &current_ui();
  st->doc = document();
  st->scroller_ref = p.scroller_ref.index ? p.scroller_ref : own_scroller;
  st->column_ref = column;
  st->sticky_ref = sticky;
  st->follow = lp.follow;
  configure(st, p);
  if (!st->started) {
    st->started = true;
    if (p.stick_to_bottom && st->count) {
      st->goto_index = st->count - 1;
      st->goto_align = ScrollAlign::End;
      st->goto_passes = 4;
      st->pinned = true;
    } else if (p.initial_index && p.initial_index < st->count) {
      st->goto_index = p.initial_index;
      st->goto_align = p.initial_align;
      st->goto_passes = 4;
    }
  }
  if (st->goto_index != kNoIndex && st->goto_index < st->count)
    st->offset = target(st, st->goto_index, st->goto_align, st->offset);
  st->offset = clamp(st->offset, 0.0, max_offset(st));
  if (!scaled(st)) st->offset = (f32)st->offset;
  IndexRange r = plan(st);
  st->dom_h = dom_height(st);
  st->sticky = sticky_header(st);

  const Selection* sel = p.selection.alive() ? &p.selection.get() : nullptr;
  if (IW_DEBUG && sel && p.row_state && detail::g_vlist_state_conflicts++ == 0)
    log_info("ui: a virtual list or table was given both a selection and row_state (row_state is ignored; later "
             "ones are not logged): pass one, the selection when the list owns it, row_state when the app does");
  if (IW_DEBUG && !p.keyboard && p.label && detail::g_vlist_keyboard_conflicts++ == 0)
    log_info("ui: a virtual list was given a label with keyboard = false (the label is ignored, typing is the app's; "
             "later ones are not logged): pass one, the label when the list takes the keys, keyboard = false when "
             "the app does");
  const bool state = !sel && p.row_state;
  u32 n = r.count();
  u32 sticky_bits = state ? row_states(st, p, r, st->sticky) : 0;
  Node** rows = alloc<Node*>(n ? n : 1);
  if (st->recycle) st->row_keys.resize(n);
  for (u32 k = 0; k < n; k++) {
    u32 i = r.start + k;
    VRowProps rp;
    rp.row = p.row;
    rp.version = p.version;
    rp.index = i;
    rp.flags = (sel ? row_flags(sel, i) : state ? state_flags(st->state_bits[k]) : 0) |
               (lp.mark_last && i + 1 == st->count ? kRowLast : 0);
    rp.item_key = p.key ? p.key(i) : i;
    if (st->recycle) st->row_keys[k] = rp.item_key;
    rows[k] = component(VRow, rp)->key(st->recycle ? st->slots[k] : rp.item_key);
  }
  // Rows that are not recycled sit in a fragment keyed by the epoch: another epoch remounts the row
  // instances, with the row callback's hooks, and leaves the roots the callback returns as they are.
  Node* body = st->recycle ? nullptr : detail::new_list_fragment(current_ui(), rows, n)->key(p.epoch);
  Node* col = (body ? div(lp.column_classes.len() ? lp.column_classes : kVlColumn, body)
                    : div(lp.column_classes.len() ? lp.column_classes : kVlColumn, Slice<Node*>(rows, n)))
                  ->ref(column);
  Node* pinned = nullptr;
  st->sticky_row = st->sticky != kNoIndex;
  st->sticky_row_key = st->sticky_row ? (p.key ? p.key(st->sticky) : st->sticky) : 0;
  if (st->sticky != kNoIndex) {
    VRowProps rp;
    rp.row = p.row;
    rp.version = p.version;
    rp.index = st->sticky;
    rp.item_key = p.key ? p.key(st->sticky) : st->sticky;
    rp.flags = (sel ? row_flags(sel, st->sticky) : state ? state_flags(sticky_bits) : 0) | kRowSticky;
    Node* row = component(VRow, rp);
    if (!st->recycle) row = fragment(row->key(rp.item_key))->key(p.epoch);
    pinned = row;
  }
  // A grouped list keeps the slot of its pinned header mounted, empty while no header is pinned, so
  // the header that comes takes the blocks of the one that went: the slot is a column of one row.
  Node* slot = nullptr;
  if (!st->group_header) leases.get().header.release();
  else slot = div(kVlSticky, pinned)->ref(sticky)->aria("hidden", "true")->data("slot", "virtual-list-sticky");
  Node* content = div(lp.content_classes.len() ? lp.content_classes : kVlContent, col, slot)
                      ->var("--vlist-h", fmt("%.4fpx", (f64)st->dom_h));
  Node* sc = div(merge_classes(kVlScroller, p.classes), content)
                 ->ref(st->scroller_ref)
                 ->tab_index(p.focusable ? 0 : -1)
                 ->data("slot", "virtual-list")
                 ->on(EventType::Scroll, [sref](Event& e) { on_scroll_event(sref.ptr(), e); })
                 ->on(EventType::Wheel, [sref](Event& e) { on_wheel(sref.ptr(), e); })
                 ->on(EventType::KeyDown, [sref](Event& e) { on_key(sref.ptr(), e); })
                 ->on(EventType::Text, [sref](Event& e) { on_text(sref.ptr(), e); })
                 ->on(EventType::PointerDown, [sref](Event& e) { on_press(sref.ptr(), e); })
                 ->on(EventType::PointerUp, [sref](Event& e) { on_release(sref.ptr(), e); })
                 ->on(EventType::DoubleClick, [sref](Event& e) { on_double(sref.ptr(), e); });
  Str role = p.role.len() ? p.role : sel || state ? Str("listbox") : Str();
  if (role.len()) sc->role(role);
  if (p.aria_label.len()) sc->aria("label", p.aria_label);
  if (role == Str("listbox") && (sel ? sel->multiple : state && p.multiple)) sc->aria("multiselectable", "true");
  u32 serial = ++st->renders;
  use_layout_effect(
      [sref, leases] {
        after_layout(sref.ptr());
        // The rows that leave keep their storage for the rows that come, and the pinned header that
        // leaves for the one that comes (ui/row_pool_internal.h).
        St* s = sref.ptr();
        RowLeases* l = leases.ptr();
        if (!s || !l) return;
        l->rows.update(s->doc, el_of(s->column_ref), s->rendered.count(), s->count);
        l->header.update(s->doc, el_of(s->sticky_ref), 1, 1);
      },
      sref.ref.index, sref.ref.gen, sref.generation, serial);
  return sc;
}

// ---------------------------------------------------------------------------------------------
// Input

static void on_scroll_event(St* st, Event& e) {
  if (!st || e.target != e.current) return;
  Element* sc = e.target;
  if (sc->scroll().y != st->dom) {  // the user (wheel, scrollbar), scroll_into_view, the router
    st->dom = sc->scroll().y;
    st->offset = clamp(real_of(st, st->dom), 0.0, max_offset(st));
    st->goto_index = kNoIndex;
    st->pinned = st->offset >= max_offset(st) - 1;
  }
  st->dom_x = sc->scroll().x;
  scrolled(st);
}

// A scroll container between the target and the list that scrolls that way takes the wheel.
static bool inner_scrolls(Element* el, f32 dy) {
  if (!el->style || !is_scroll_container(el->style) || !user_scrollable(el->style, 1)) return false;
  f32 mx = scroll_max(el).y;
  return dy > 0 ? el->scroll().y < mx - 0.01f : el->scroll().y > 0.01f;
}

// Lists taller than the DOM's range scroll by the wheel in real px: a notch is a notch everywhere.
static void on_wheel(St* st, Event& e) {
  if (!st || e.delta.y == 0 || !scaled(st)) return;
  Element* sc = e.current;
  for (Element* el = e.target; el && el != sc; el = el->parent)
    if (inner_scrolls(el, e.delta.y)) return;
  f64 mx = max_offset(st), real = st->offset;
  if ((e.delta.y < 0 && real <= 0) || (e.delta.y > 0 && real >= mx)) return;  // the wheel goes on to the containers above
  e.prevent_default();
  real = clamp(real + (f64)e.delta.y, 0.0, mx);
  st->goto_index = kNoIndex;
  st->offset = real;
  st->dom = dom_of(st, real);
  st->pinned = real >= mx - 1;
  V2 to = {sc->scroll().x, st->dom};
  if (e.delta.x != 0 && sc->style && user_scrollable(sc->style, 0)) to.x += e.delta.x;
  Document* doc = st->doc;
  if (!scroll_to(sc, to)) scrolled(st);  // the Scroll event runs scrolled() otherwise
  // The rows moved under a resting pointer: hover follows, as after the events module's scrolling.
  if (doc) events_update(doc);
}

// Brings row i into view (the nearest edge), in the state now and on screen in the next frame.
static void show_row(St* st, u32 i) {
  st->goto_index = i;
  st->goto_align = ScrollAlign::Nearest;
  st->goto_passes = 4;
  stop_motion(st);
  set_offset(st, target(st, i, ScrollAlign::Nearest, st->offset));
  kick(st);
}

static void user_scroll(St* st, f64 to) {
  st->goto_index = kNoIndex;
  Element* sc = el_of(st->scroller_ref);
  to = clamp(to, 0.0, max_offset(st));
  st->offset = scaled(st) ? to : (f64)(f32)to;
  st->dom = dom_of(st, st->offset);
  st->pinned = st->offset >= max_offset(st) - 1;
  if (!sc || !scroll_to(sc, {sc->scroll().x, st->dom})) scrolled(st);
}

// PageUp / PageDown from row cur: about a viewport away, at least a row.
static u32 page_from(const St* st, u32 cur, bool down) {
  f64 v = viewport(st), h = row_h(st, cur), d = max(v - h, h);
  u32 n = st->count;
  if (down) {
    u32 i = index_at(st, row_off(st, cur) + d);
    return i > cur ? i : min(cur + 1, n - 1);
  }
  u32 i = index_at(st, row_off(st, cur) - d + h * 0.5);
  return i < cur ? i : (cur ? cur - 1 : 0);
}

static bool typing(const St* st) {
  return st->typed_len && st->ui && st->ui->now() - st->typed_at <= kVlTypeAheadNs;
}

// The app removed rows without clamping the selection (Selection::splice without a count): the
// anchor, the cursor and the selected rows clamp to the list's rows before input edits them.
static void fit_selection(St* st) {
  const Selection& s = st->sel.get();
  u32 n = st->count;
  bool out = (s.anchor != kNoIndex && s.anchor >= n) || (s.cursor != kNoIndex && s.cursor >= n) ||
             (s.ranges.len && s.ranges.last().end > n);
  if (out) st->sel.update([n](Selection& x) { x.clamp(n); });
}

static void on_key(St* st, Event& e) {
  using platform::Key;
  if (!st || e.target != e.current || !st->count) return;
  u8 m = e.mods;
  if (m & platform::ModAlt) return;
  bool shift = (m & platform::ModShift) != 0, primary = (m & kVlPrimary) != 0;
  u32 n = st->count;
  if (st->controlled || !st->keyboard) return;  // the app's selection or keys
  if (!st->sel.alive()) {  // without a selection the keys scroll
    f64 v = viewport(st), page = max(kVlLine, v * 0.875), d = 0;
    switch (e.key) {
      case Key::Up: d = -kVlLine; break;
      case Key::Down: d = kVlLine; break;
      case Key::PageUp: d = -page; break;
      case Key::PageDown: d = page; break;
      case Key::Space: d = shift ? -page : page; break;
      case Key::Home: d = -content_h(st); break;
      case Key::End: d = content_h(st); break;
      default: return;
    }
    e.prevent_default();
    user_scroll(st, st->offset + d);
    return;
  }
  fit_selection(st);
  const Selection& s = st->sel.get();
  u32 cur = s.cursor < n ? s.cursor : kNoIndex;
  u32 to = 0;
  switch (e.key) {
    case Key::Up: to = cur == kNoIndex ? 0 : (cur ? cur - 1 : 0); break;
    case Key::Down: to = cur == kNoIndex ? 0 : min(cur + 1, n - 1); break;
    case Key::PageUp: to = cur == kNoIndex ? 0 : page_from(st, cur, false); break;
    case Key::PageDown: to = cur == kNoIndex ? 0 : page_from(st, cur, true); break;
    case Key::Home: to = 0; break;
    case Key::End: to = n - 1; break;
    case Key::Space: {
      if (typing(st) || cur == kNoIndex) return;  // a space inside a type-to-select search
      e.prevent_default();
      if (primary) st->sel.update([cur](Selection& x) { x.toggle(cur); });
      else if (shift) st->sel.update([cur](Selection& x) { x.extend(cur); });
      else st->sel.update([cur](Selection& x) { x.select(cur); });
      show_row(st, cur);
      return;
    }
    case Key::A: {
      if (!primary || shift) return;
      e.prevent_default();
      st->sel.update([n](Selection& x) { x.select_all(n); });
      kick(st);
      return;
    }
    case Key::Enter:
    case Key::KpEnter: {
      if (cur == kNoIndex || !st->on_activate) return;
      e.prevent_default();
      st->on_activate(cur);
      return;
    }
    default: return;
  }
  e.prevent_default();
  if (shift) st->sel.update([to, primary](Selection& x) { x.extend(to, primary); });
  else if (primary) st->sel.update([to](Selection& x) { x.set_cursor(to); });
  else st->sel.update([to](Selection& x) { x.select(to); });
  show_row(st, to);
}

static char lower_ascii(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static bool starts_with_ci(Str s, Str p) {
  if (s.len() < p.len()) return false;
  for (usize i = 0; i < p.len(); i++)
    if (lower_ascii(s[i]) != lower_ascii(p[i])) return false;
  return true;
}

// Type-to-select: the next row whose label starts with what was typed.
static void on_text(St* st, Event& e) {
  if (!st || e.target != e.current || !st->sel.alive() || !st->keyboard || !st->label || !st->count || !st->ui) return;
  if (e.mods & (platform::ModCtrl | platform::ModAlt | platform::ModSuper)) return;
  if (!typing(st)) st->typed_len = 0;
  if (!st->typed_len && e.text == Str(" ")) return;  // Space selects (KeyDown)
  st->typed_at = st->ui->now();
  for (char c : e.text)
    if (st->typed_len < sizeof st->typed) st->typed[st->typed_len++] = c;
  e.prevent_default();
  Str q(st->typed, st->typed_len);
  // One character typed again and again cycles through the rows starting with it.
  bool same = (u8)q[0] < 0x80;
  for (usize k = 1; k < q.len() && same; k++) same = lower_ascii(q[k]) == lower_ascii(q[0]);
  Str prefix = same ? Str(q.ptr, 1) : q;
  u32 n = st->count;
  fit_selection(st);
  const Selection& s = st->sel.get();
  u32 cur = s.cursor < n ? s.cursor : kNoIndex;
  u32 from = cur == kNoIndex ? 0 : (same ? cur + 1 : cur);
  for (u32 k = 0; k < n; k++) {
    u32 i = (u32)(((u64)from + k) % n);
    if (!starts_with_ci(st->label(i), prefix)) continue;
    st->sel.update([i](Selection& x) { x.select(i); });
    show_row(st, i);
    return;
  }
}

// The row an element belongs to (kNoIndex: not in a row).
static u32 row_of(const St* st, const Element* t) {
  Element* col = el_of(st->column_ref);
  Element* sk = el_of(st->sticky_ref);
  for (const Element* e = t; e && e->parent; e = e->parent) {
    if (col && e->parent == col) {
      u32 k = 0;
      for (const Element* c = col->first; c && c != e; c = c->next) k++;
      u32 i = st->rendered.start + k;
      return i < st->rendered.end && i < st->count ? i : kNoIndex;
    }
    if (sk && e->parent == sk) return st->sticky < st->count ? st->sticky : kNoIndex;
  }
  return kNoIndex;
}

static void on_press(St* st, Event& e) {
  using platform::MouseButton;
  if (!st || !st->sel.alive()) return;
  bool left = e.button == MouseButton::Left, right = e.button == MouseButton::Right;
  if (!left && !right) return;
  u32 i = row_of(st, e.target);
  bool shift = (e.mods & platform::ModShift) != 0, primary = (e.mods & kVlPrimary) != 0;
  st->press_single = kNoIndex;
  fit_selection(st);
  const Selection& s = st->sel.get();
  if (i == kNoIndex) {  // below the last row
    if (left && !shift && !primary && !s.empty()) {
      st->sel.update([](Selection& x) { x.clear(); });
      kick(st);
    }
    return;
  }
  if (right) {
    if (s.contains(i)) st->sel.update([i](Selection& x) { x.set_cursor(i); });
    else st->sel.update([i](Selection& x) { x.select(i); });
  } else if (shift) {
    st->sel.update([i, primary](Selection& x) { x.extend(i, primary); });
  } else if (primary) {
    st->sel.update([i](Selection& x) { x.toggle(i); });
  } else if (s.contains(i) && s.size() > 1) {
    st->sel.update([i](Selection& x) { x.set_cursor(i); });
    st->press_single = i;
  } else {
    st->sel.update([i](Selection& x) { x.select(i); });
  }
  kick(st);
}

static void on_release(St* st, Event& e) {
  if (!st || st->press_single == kNoIndex) return;
  u32 i = st->press_single;
  st->press_single = kNoIndex;
  if (!st->sel.alive() || e.button != platform::MouseButton::Left || row_of(st, e.target) != i) return;
  st->sel.update([i](Selection& x) { x.select(i); });
  kick(st);
}

static void on_double(St* st, Event& e) {
  if (!st || !st->on_activate || e.button != platform::MouseButton::Left) return;
  u32 i = row_of(st, e.target);
  if (i != kNoIndex) st->on_activate(i);
}

}  // namespace vl

// =============================================================================================
// Public API

u64 virtual_list_anchor_probes() { return vl::g_anchor_probes; }

bool VirtualListProps::operator==(const VirtualListProps& o) const {
  using vl::fn_eq;
  using vl::handle_eq;
  return count == o.count && fn_eq(row, o.row) && fn_eq(key, o.key) && epoch == o.epoch && row_height == o.row_height &&
         estimate == o.estimate && overscan == o.overscan && padding_top == o.padding_top &&
         padding_bottom == o.padding_bottom && recycle == o.recycle && version == o.version &&
         detail::same_view(classes, o.classes) && handle_eq(handle.ref, o.handle.ref) &&
         handle_eq(selection, o.selection) && stick_to_bottom == o.stick_to_bottom &&
         initial_index == o.initial_index && initial_align == o.initial_align && fn_eq(group_header, o.group_header) &&
         fn_eq(label, o.label) && fn_eq(on_activate, o.on_activate) && fn_eq(on_visible, o.on_visible) &&
         fn_eq(on_scroll, o.on_scroll) && handle_eq(scroller_ref, o.scroller_ref) && detail::same_view(role, o.role) &&
         detail::same_view(aria_label, o.aria_label) && focusable == o.focusable &&
         selection_version == o.selection_version &&
         fn_eq(row_state, o.row_state) && row_state_version == o.row_state_version && multiple == o.multiple &&
         keyboard == o.keyboard;
}

Node* VirtualList(const VirtualListProps& p) {
  vl::ListProps lp;
  lp.p = p;
  if (p.selection.alive()) lp.p.selection_version = p.selection.get().version;
  return component(vl::ListImpl, lp);
}

VirtualListHandle use_virtual_list(Site site) {
  HookScope scope(site);
  Ref<VirtualListState> r = use_ref(VirtualListState());
  if (VirtualListState* st = r.ptr()) st->self = r;
  return VirtualListHandle{r};
}

bool VirtualListHandle::alive() const { return ref.ptr() != nullptr; }

void VirtualListHandle::scroll_to_index(u32 index, ScrollAlign align) const {
  VirtualListState* st = ref.ptr();
  if (!st || !st->count) return;
  index = min(index, st->count - 1);
  st->goto_index = index;
  st->goto_align = align;
  st->goto_passes = 4;
  vl::stop_motion(st);
  vl::set_offset(st, vl::target(st, index, align, st->offset));
  vl::kick(st);
  vl::notify(st);
}

u32 VirtualListHandle::index_of(const Element* el) const {
  const VirtualListState* st = ref.ptr();
  return st && el ? vl::row_of(st, el) : kNoIndex;
}

void VirtualListHandle::scroll_to_offset(f64 y) const {
  VirtualListState* st = ref.ptr();
  if (!st) return;
  st->goto_index = kNoIndex;
  vl::stop_motion(st);
  vl::set_offset(st, y);
  if (!st->mounted) return;  // kept for the next mount: nothing settles, nothing is told meanwhile
  vl::settle(st);
  vl::notify(st);
}

void VirtualListHandle::scroll_by(f64 dy) const {
  if (VirtualListState* st = ref.ptr()) scroll_to_offset(st->offset + dy);
}

f64 VirtualListHandle::scroll_offset() const {
  VirtualListState* st = ref.ptr();
  return st ? st->offset : 0;
}

f64 VirtualListHandle::scroll_max() const {
  VirtualListState* st = ref.ptr();
  return st ? vl::max_offset(st) : 0;
}

f64 VirtualListHandle::content_height() const {
  VirtualListState* st = ref.ptr();
  return st ? vl::content_h(st) : 0;
}

f32 VirtualListHandle::viewport_height() const {
  VirtualListState* st = ref.ptr();
  return st ? st->view_h : 0;
}

bool VirtualListHandle::at_top() const {
  VirtualListState* st = ref.ptr();
  return !st || st->offset <= 0;
}

bool VirtualListHandle::at_bottom() const {
  VirtualListState* st = ref.ptr();
  return !st || st->offset >= vl::max_offset(st) - 1;
}

IndexRange VirtualListHandle::visible() const {
  VirtualListState* st = ref.ptr();
  return st ? st->visible : IndexRange{};
}

IndexRange VirtualListHandle::rendered() const {
  VirtualListState* st = ref.ptr();
  return st ? st->rendered : IndexRange{};
}

u32 VirtualListHandle::count() const {
  VirtualListState* st = ref.ptr();
  return st ? st->count : 0;
}

usize VirtualListHandle::state_bytes() const {
  VirtualListState* st = ref.ptr();
  if (!st) return 0;
  usize b = sizeof(VirtualListState);
  b += (usize)st->heights.h.cap * sizeof(f32) + (usize)st->heights.fen.cap * sizeof(f64);
  b += ((usize)st->slots.cap + st->slots_next.cap + st->slots_free.cap) * sizeof(u32);
  b += (usize)st->row_keys.cap * sizeof(u64) + (usize)st->slot_keys.cap * sizeof(VirtualListState::Shown);
  b += ((usize)st->state_bits.cap + st->state_next.cap) * sizeof(u32);
  return b;
}

f64 VirtualListHandle::row_offset(u32 index) const {
  VirtualListState* st = ref.ptr();
  return st ? vl::row_off(st, min(index, st->count)) : 0;
}

f32 VirtualListHandle::row_height(u32 index) const {
  VirtualListState* st = ref.ptr();
  return st && index < st->count ? vl::row_h(st, index) : 0;
}

u32 VirtualListHandle::index_at(f64 y) const {
  VirtualListState* st = ref.ptr();
  return st ? vl::index_at(st, y) : kNoIndex;
}

Element* VirtualListHandle::scroller() const {
  VirtualListState* st = ref.ptr();
  return st && st->mounted ? vl::el_of(st->scroller_ref) : nullptr;
}

Element* VirtualListHandle::row_element(u32 index) const {
  VirtualListState* st = ref.ptr();
  if (!st || !st->mounted || !st->rendered.contains(index)) return nullptr;
  Element* col = vl::el_of(st->column_ref);
  if (!col) return nullptr;
  Element* c = col->first;
  for (u32 k = st->rendered.start; k < index && c; k++) c = c->next;
  return c;
}

void VirtualListHandle::splice(u32 at, u32 removed, u32 inserted) const {
  VirtualListState* st = ref.ptr();
  if (!st) return;
  u32 n = st->count;
  at = min(at, n);
  removed = min(removed, n - at);
  if (!removed && !inserted) return;
  f64 real = st->offset;
  bool top = real <= 0, pinned = st->stick && st->pinned;
  u32 a = vl::index_at(st, real);
  f64 screen = a != kNoIndex ? vl::row_off(st, a) - real : 0;
  if (st->variable) st->heights.splice(at, removed, inserted);
  st->count = n - removed + inserted;
  // The rendered rows below the splice move with their items (their slots follow them).
  IndexRange& r = st->rendered;
  if (!st->key) {
    // Unkeyed items are their indices: the items each slot showed get their new indices, removed
    // ones stay removed through later splices.
    auto moved = [&](VirtualListState::Shown& was) {
      if (!was.shown || was.removed || was.key < at) return;
      if (was.key >= (u64)at + removed) was.key = was.key - removed + inserted;
      else was.removed = true;
    };
    for (VirtualListState::Shown& was : st->slot_keys) moved(was);
    moved(st->sticky_key);
  }
  if (at + removed <= r.start) {
    r.start = r.start - removed + inserted;
    r.end = r.end - removed + inserted;
  }
  if (!top && a != kNoIndex) {
    u32 na = a < at ? a : a < at + removed ? at : a - removed + inserted;
    if (na < st->count) real = vl::row_off(st, na) - screen;
  }
  if (pinned) real = vl::max_offset(st);
  st->offset = clamp(real, 0.0, vl::max_offset(st));
  if (st->goto_index != kNoIndex && st->goto_index >= st->count) st->goto_index = kNoIndex;
  vl::kick(st);
}

void VirtualListHandle::reset_heights() const {
  VirtualListState* st = ref.ptr();
  if (!st || !st->variable) return;
  st->heights.reset();
  vl::kick(st);
}

void VirtualListHandle::focus() const {
  VirtualListState* st = ref.ptr();
  Element* sc = scroller();
  if (st && st->ui && sc) st->ui->focus(sc);
}

// =============================================================================================
// VirtualTable

namespace vl {

// inkwell ui table.tsx (reference): TableRow, TableHead, TableCell. Rows are flex rows of cells as
// wide as their column (--vt-col), the table as wide as all of them (--vt-w).
constexpr Str kTableRow =
    "border-b border-border transition-colors hover:bg-accent/50 has-aria-expanded:bg-accent/50 "
    "data-[state=selected]:bg-muted flex w-full data-last:border-0";
constexpr Str kTableHead =
    "h-9 px-3 text-start align-middle text-xs font-semibold whitespace-nowrap text-muted-foreground "
    "[&:has([role=checkbox])]:pe-0 [&>[role=checkbox]]:translate-y-[2px] relative flex shrink-0 items-center gap-1 w-(--vt-col)";
constexpr Str kTableCell =
    "px-3 py-2 align-middle text-sm text-foreground whitespace-nowrap [&:has([role=checkbox])]:pe-0 "
    "[&>[role=checkbox]]:translate-y-[2px] shrink-0 truncate w-(--vt-col)";
constexpr Str kTableHeadAlign[] = {"", "justify-end text-end"};
constexpr Str kTableHeadSort[] = {"", "cursor-pointer select-none outline-none focus-visible:ring-1 "
                                      "focus-visible:ring-ring focus-visible:ring-inset"};
constexpr Str kTableCellAlign[] = {"", "text-end"};
constexpr Str kTableRowHeight[] = {"", "h-(--vt-rh)"};
constexpr Str kTableFill = "grow";  // a fill column takes the row's spare width
constexpr Str kTableHeadFill = class_literals::joined<kTableHead, kTableFill>;
constexpr Str kTableCellFill = class_literals::joined<kTableCell, kTableFill>;
constexpr auto kTableHeads = class_literals::variants<kTableHead, kTableHeadAlign, kTableHeadSort>();
constexpr auto kTableCells = class_literals::variants<kTableCell, kTableCellAlign>();
constexpr auto kTableHeadsFill = class_literals::variants<kTableHeadFill, kTableHeadAlign, kTableHeadSort>();
constexpr auto kTableCellsFill = class_literals::variants<kTableCellFill, kTableCellAlign>();
static Str table_cell_classes(bool fill, bool align_end) { return fill ? kTableCellsFill[align_end] : kTableCells[align_end]; }
static Str table_head_classes(bool fill, bool align_end, bool sortable) {
  return (fill ? kTableHeadsFill : kTableHeads)[align_end][sortable];
}
constexpr auto kTableRows = class_literals::variants<kTableRow, kTableRowHeight>();
constexpr Str kTableRoot = "relative flex w-full min-h-0 flex-col text-sm";
constexpr Str kTableHeader = "shrink-0 overflow-hidden";
constexpr Str kTableHeaderRow =
    "border-b transition-colors hover:bg-muted/50 has-aria-expanded:bg-muted/50 data-[state=selected]:bg-muted flex "
    "w-(--vt-w) min-w-full";
constexpr Str kTableList = "min-h-0 flex-1 outline-none";
constexpr Str kTableContent = "relative w-full shrink-0 h-(--vlist-h) min-w-(--vt-w)";
// A resizable column's grip on its end edge: a 1 px divider at rest (none after the last column),
// a 2 px line in muted-foreground (3:1 or more against the header) on hover and while dragging.
constexpr Str kTableResize =
    "absolute inset-y-0 end-0 z-10 w-1.5 cursor-col-resize touch-none select-none hover:border-e-2 "
    "hover:border-muted-foreground active:border-e-2 active:border-muted-foreground";
constexpr Str kTableResizeEdge[] = {"border-e", ""};  // [last column]
constexpr auto kTableResizes = class_literals::variants<kTableResize, kTableResizeEdge>();

// A column's width and limits as given, normalized: finite, min_width >= 0, max_width 0 (none) or
// at least min_width, a width that is not a number at min_width.
struct ColumnGiven {
  f32 width = 0, lo = 0, hi = 0;
  bool operator==(const ColumnGiven& o) const { return width == o.width && lo == o.lo && hi == o.hi; }
};

static ColumnGiven column_given(const TableColumn& col) {
  ColumnGiven g;
  g.lo = __builtin_isfinite(col.min_width) && col.min_width > 0 ? col.min_width : 0;
  g.hi = __builtin_isfinite(col.max_width) && col.max_width > 0 ? max(col.max_width, g.lo) : 0;
  g.width = __builtin_isfinite(col.width) ? col.width : g.lo;
  return g;
}

// A width within a column's limits.
static f32 column_width(const ColumnGiven& g, f32 w) {
  if (!__builtin_isfinite(w)) w = g.lo;
  if (g.hi > 0) w = min(w, g.hi);
  return max(g.lo, w);
}

struct TableState {
  Ref<TableState> self;
  Array<f32> widths;
  Array<ColumnGiven> given;  // each column's width and limits as last given: a different width is adopted
  // Fill columns a drag froze at the width they showed: they no longer take spare width (the
  // dragged edge follows the pointer), until the columns change. 2: frozen by the drag going on;
  // its release keeps them frozen (1), a cancel lets them fill again (0).
  Array<u8> frozen;
  // The widths before the press, up to the dragged column (a width the app gives during the drag
  // replaces its column's): a cancelled drag goes back to them.
  Array<f32> drag_from;
  const TableColumn* cols = nullptr;  // the columns the widths and classes belong to
  u32 ncols = 0;
  // Cells refer to inherited widths, so dragging an edge need not rerender their contents.
  struct ColumnVars { String name, reference, custom_classes, head_classes; };
  Array<ColumnVars> vars;
  String row_cls, row_extra;
  bool fixed_rows = false;  // rows are as tall as row_height (--vt-rh)
  u64 gen = 0;  // bumped when the classes change: rows render again
  VirtualTableProps props;  // the latest render's (rows render their cells from it)
  VirtualListHandle list;
  StateHandle<u32> kick;
  Ref<Element*> header;  // the header row: follows the rows' horizontal scroll
  u32 drag = kNoIndex;   // the column whose edge is dragged
  f32 drag_x = 0, drag_w = 0;  // the pointer and the width the drag measures from
  f32 drag_px = 0;       // the pointer's latest position
  f32 drag_floor = 0;    // a filling column dragged: its width while it fills the table
  f32 drag_sign = 1;  // -1 in right to left tables: the grip is on the left edge
  // The nearest fill column before the dragged one (kNoIndex: none), which gives it the width that
  // would take its edge past the rows' visible end, and that column's width the drag measures from.
  u32 drag_fill = kNoIndex;
  f32 drag_fill_w = 0;
  u32 renders = 0;
};

static bool column_fills(const TableState* t, u32 c) { return t->props.columns[c].fill && !t->frozen[c]; }

// Column c's classes beyond the constant sets: the app's cell and head classes, and a fill
// column's max_width (the spare width it takes stops there). Empty: the constant set.
static void column_classes(TableState* t, u32 c) {
  const TableColumn& col = t->props.columns[c];
  bool fill = column_fills(t, c);
  char cap[48];
  int caplen = fill && t->given[c].hi > 0 ? snprintf(cap, sizeof cap, " max-w-[%gpx]", (f64)t->given[c].hi) : 0;
  Str max_cls = caplen > 0 ? Str(cap, (usize)caplen) : Str();
  auto& var = t->vars[c];
  var.custom_classes.clear();
  if (col.cell_classes.len() || max_cls.len()) {
    var.custom_classes.append(table_cell_classes(fill, col.align_end));
    var.custom_classes.append(max_cls);
    if (col.cell_classes.len()) {
      var.custom_classes.append(' ');
      var.custom_classes.append(col.cell_classes);
    }
  }
  var.head_classes.clear();
  if (col.head_classes.len() || max_cls.len()) {
    var.head_classes.append(table_head_classes(fill, col.align_end, col.sortable));
    var.head_classes.append(max_cls);
    if (col.head_classes.len()) {
      var.head_classes.append(' ');
      var.head_classes.append(col.head_classes);
    }
  }
}

static void table_columns(TableState* t, const VirtualTableProps& p) {
  bool cols = p.columns.data != t->cols || p.columns.len != t->ncols;
  bool rows = t->row_extra.str() != p.row_classes || (p.row_height > 0) != t->fixed_rows;
  if (!cols) {
    // The app's width of a column (a saved width it accepted, a reset) replaces the table's; new
    // limits clamp the table's width.
    for (u32 c = 0; c < t->ncols; c++) {
      ColumnGiven g = column_given(p.columns[c]);
      ColumnGiven& old = t->given[c];
      if (g == old) continue;
      bool width = g.width != old.width, limits = g.lo != old.lo || g.hi != old.hi;
      old = g;
      t->widths[c] = column_width(g, width ? g.width : t->widths[c]);
      // A drag of this column, or one this column gives width to, goes on from the widths now given
      // or clamped to new limits, and the pointer where it is.
      if ((width || limits) && t->drag != kNoIndex && (t->drag == c || t->drag_fill == c)) {
        t->drag_w = t->widths[t->drag];
        if (t->drag_fill != kNoIndex) t->drag_fill_w = t->widths[t->drag_fill];
        t->drag_x = t->drag_px;
      }
      // A cancelled drag goes back to a width given now, and within new limits.
      if (t->drag != kNoIndex && c <= t->drag)
        t->drag_from[c] = width ? t->widths[c] : column_width(g, t->drag_from[c]);
      if (limits) {
        column_classes(t, c);
        rows = true;
      }
    }
  }
  if (!cols && !rows) return;
  t->gen++;
  if (cols) {
    u32 n = (u32)p.columns.len;
    t->cols = p.columns.data;
    t->ncols = n;
    t->widths.resize(n);
    t->given.resize(n);
    t->frozen.resize(n);
    t->drag_from.resize(n);
    t->vars.resize(n);
    t->drag = kNoIndex;
    for (u32 c = 0; c < n; c++) {
      t->given[c] = column_given(p.columns[c]);
      t->widths[c] = column_width(t->given[c], t->given[c].width);
      t->frozen[c] = 0;
      auto& var = t->vars[c];
      if (!var.name.len()) {
        var.name.appendf("--vt-c%u", c);
        var.reference.append("var(");
        var.reference.append(var.name.str());
        var.reference.append(')');
      }
      column_classes(t, c);
    }
  }
  t->row_extra.clear();
  t->row_extra.append(p.row_classes);
  t->row_cls.clear();
  // Exactly row_height tall: positions are multiples of it (text lines may round taller).
  t->fixed_rows = p.row_height > 0;
  if (p.row_classes.len()) {
    t->row_cls.append(kTableRows[t->fixed_rows]);
    t->row_cls.append(' ');
    t->row_cls.append(p.row_classes);
  }
}

static Node* table_row(TableState* t, u32 r) {
  if (!t) return nullptr;
  const VirtualTableProps& p = t->props;
  u32 n = t->ncols;
  Str role = p.selection.alive() || p.row_state ? Str("gridcell") : Str("cell");
  Node** cells = alloc<Node*>(n ? n : 1);
  for (u32 c = 0; c < n; c++) {
    const auto& var = t->vars[c];
    const TableColumn& col = p.columns[c];
    Str classes = var.custom_classes.len() ? var.custom_classes.str() : table_cell_classes(column_fills(t, c), col.align_end);
    cells[c] = div(classes, p.cell ? p.cell(r, c) : nullptr)->role(role)->data("slot", "table-cell")
                   ->var("--vt-col", var.reference.str());
  }
  Str classes = t->row_cls.len() ? t->row_cls.str() : kTableRows[t->fixed_rows];
  return div(classes, Slice<Node*>(cells, n))->role("row")->data("slot", "table-row");
}

// The header row follows the rows' horizontal scroll.
static void table_follow(TableState* t) {
  if (!t) return;
  Element* hr = el_of(t->header);
  Element* sc = t->list.scroller();
  if (hr && sc) hr->set_offset({-sc->scroll().x, 0});
}

// A drag of column c's edge starts. Fill columns up to c freeze at the width they show (they stop
// taking the spare width, so the edge follows the pointer instead of a fill column giving back
// what c takes or taking what it gives); the nearest one before c gives c the width that would take
// its edge past the rows' visible end (table_reach). Dragging a fill column with no fill column
// after it: it does not go below the width that fills the table (the edge cannot leave a gap; it
// shows that width).
static void table_drag_start(TableState* t, u32 c) {
  const VirtualTableProps& p = t->props;
  bool changed = false;
  for (u32 k = 0; k < t->ncols; k++) {
    if (t->frozen[k] == 2) t->frozen[k] = 1;  // a drag this press replaces (a second finger's) keeps them
    if (k <= c) t->drag_from[k] = t->widths[k];
  }
  if (Element* hr = el_of(t->header)) {
    u32 k = 0;
    for (Element* h = hr->first; h && k <= c && k < t->ncols; h = h->next, k++) {
      if (!column_fills(t, k)) continue;
      t->widths[k] = column_width(t->given[k], h->rect.w());
      t->frozen[k] = 2;
      column_classes(t, k);
      changed = true;
    }
  }
  if (changed) t->gen++;  // the rows' cells lose the fill class
  t->drag = c;
  t->drag_w = t->widths[c];
  t->drag_floor = 0;
  t->drag_fill = kNoIndex;
  for (u32 k = c; k-- > 0;)
    if (p.columns[k].fill) {
      t->drag_fill = k;
      t->drag_fill_w = t->widths[k];
      break;
    }
  bool fill_after = false;
  for (u32 k = c + 1; k < t->ncols; k++) fill_after |= column_fills(t, k);
  VirtualListState* st = t->list.ref.ptr();
  if (p.columns[c].fill && !fill_after && st) {
    f32 others = 0;
    for (u32 k = 0; k < t->ncols; k++)
      if (k != c) others += t->widths[k];
    t->drag_floor = st->view_w - others;
  }
  if (changed && t->kick.alive()) t->kick.set(t->kick.get() + 1);
}

// The drag of column c's edge was released: the fill columns it froze stay frozen, and on_resize
// runs for c and the fill columns before it (they took their shown widths). Each call runs from a
// copy and may unmount the table.
static void table_drag_end(Ref<TableState> tref, u32 c) {
  if (TableState* t = tref.ptr())
    for (u32 k = 0; k <= c && k < t->ncols; k++)
      if (t->frozen[k] == 2) t->frozen[k] = 1;
  for (u32 k = 0; k <= c; k++) {
    TableState* t = tref.ptr();
    if (!t || c >= t->ncols || !t->props.on_resize) return;
    if (k < c && !t->props.columns[k].fill) continue;
    Fn<void(u32, f32)> fn = t->props.on_resize;
    fn(k, t->widths[k]);
  }
}

// The press on column c's edge ended without its release (the window lost the mouse capture,
// another element took it, the grip unmounts): the user never let go, so the table goes back to
// how it was before the press. The columns up to c take their widths from before it (or a width
// the app gave since), the fill columns the press froze fill again, and on_resize does not run.
// Example: Name 200 dragged to 230, then the window loses the mouse: Name 200.
static void table_drag_cancel(TableState* t, u32 c) {
  bool refill = false;
  for (u32 k = 0; k <= c && k < t->ncols; k++) {
    t->widths[k] = t->drag_from[k];
    if (t->frozen[k] != 2) continue;
    t->frozen[k] = 0;
    column_classes(t, k);
    refill = true;
  }
  if (refill) t->gen++;  // the rows' cells take the fill class again
  if (t->kick.alive()) t->kick.set(t->kick.get() + 1);
}

// A drag of column c's edge to width w (its maximum applied): the edge (the end edge; the left one
// right to left) stops at the rows' visible end, so it stays on screen to grab again. The width
// that would take it further comes from the nearest fill column before c, down to that column's
// minimum: c goes on growing with its edge at the visible end (*fill_w: the fill column's width).
// Both are measured from their widths at the drag's start, so moving back gives the fill column its
// width back first. Left to right, the columns after c may go past the visible end and scroll
// sideways. Right to left, the edge stops as far before it as the columns after c are wide, so they
// stay on screen: a scroller does not scroll to content past its left edge. An edge already past
// its stop when the drag started goes no further.
static f32 table_reach(TableState* t, u32 c, f32 w, f32* fill_w) {
  u32 f = t->drag_fill;
  *fill_w = t->drag_fill_w;
  Element* hr = el_of(t->header);
  Element* sc = t->list.scroller();
  // From the fill column's start edge when there is one: neither its width nor c's moves it.
  u32 from = f != kNoIndex ? f : c;
  Element* h = hr ? hr->first : nullptr;
  for (u32 k = 0; h && k < from; k++) h = h->next;
  if (!h || !h->style || !sc || !sc->style) return w;
  ElementBox port = element_box(sc);
  Rect cell = element_box(h).border;
  f32 reach = t->drag_sign < 0 ? cell.x1 - max(port.padding.x0, port.clip.x0)
                               : min(port.padding.x1, port.clip.x1) - cell.x0;
  for (u32 k = from; k < c; k++) reach -= k == f ? t->drag_fill_w : t->widths[k];
  if (t->drag_sign < 0)
    for (u32 k = c + 1; k < t->ncols; k++) reach -= t->widths[k];
  f32 cap = max(reach, t->drag_w);
  if (w <= cap || f == kNoIndex) return min(w, cap);
  f32 give = min(w - cap, max(t->drag_fill_w - t->given[f].lo, 0.f));
  *fill_w = t->drag_fill_w - give;
  return cap + give;
}

// A header click or key: Shift adds a sort level when the app takes them.
static void table_sort(TableState* t, u32 c, bool add) {
  if (!t) return;
  if (add && t->props.on_sort_add) t->props.on_sort_add(c);
  else if (t->props.on_sort) t->props.on_sort(c);
}

static Node* table_head(TableState* t, Ref<TableState> tref, u32 c) {
  const VirtualTableProps& p = t->props;
  const TableColumn& col = p.columns[c];
  bool sorted = p.sort_column == c && p.sort_direction != SortDirection::None;
  bool asc = p.sort_direction == SortDirection::Ascending;
  u32 level = sorted ? 0 : kNoIndex;
  if (p.sorts.len) {
    sorted = false;
    level = kNoIndex;
    for (u32 k = 0; k < p.sorts.len; k++) {
      if (p.sorts[k].column != c || p.sorts[k].direction == SortDirection::None) continue;
      sorted = true;
      level = p.sorts[k].priority ? p.sorts[k].priority - 1u : k;
      asc = p.sorts[k].direction == SortDirection::Ascending;
      break;
    }
  }
  Node* content = p.header ? p.header(c) : txt("min-w-0 truncate", col.title);
  Node* sort_icon = nullptr;
  Node* priority = nullptr;
  if (col.sortable) {
    sort_icon = icon(sorted ? Str("size-4 shrink-0") : Str("size-4 shrink-0 text-muted-foreground"),
                   sorted ? (asc ? icons::ArrowUp : icons::ArrowDown) : icons::ArrowUpDown);
    if (sorted && (p.sorts.len > 1 || level > 0))
      priority = txt("text-xs text-muted-foreground", fmt("%u", level + 1))->aria("hidden", "true");
  }
  Node* grip = nullptr;
  if (col.resizable) {
    // The release ends the drag and reports the widths. A press that ends without one (the window
    // lost the mouse capture, another element took it, the grip unmounts: PointerCancel) undoes it.
    auto release = [tref, c](Event&) {
      TableState* t = tref.ptr();
      if (!t || t->drag != c) return;
      t->drag = kNoIndex;
      table_drag_end(tref, c);
    };
    auto cancel = [tref, c](Event&) {
      TableState* t = tref.ptr();
      if (!t || t->drag != c) return;
      t->drag = kNoIndex;
      table_drag_cancel(t, c);
    };
    grip = div(kTableResizes[c + 1 == p.columns.len])
               ->role("separator")
               ->aria("orientation", "vertical")
               ->aria("label", fmt("Resize %.*s", (int)col.title.len(), col.title.ptr))
               ->on(EventType::PointerDown,
                    [tref, c](Event& e) {
                      TableState* t = tref.ptr();
                      if (!t || e.button != platform::MouseButton::Left || c >= t->ncols) return;
                      table_drag_start(t, c);
                      t->drag_x = t->drag_px = e.pos.x;

                      t->drag_sign = e.current && e.current->style && e.current->style->text.direction == Direction::Rtl ? -1.f : 1.f;
                      e.stop_propagation();
                      e.prevent_default();  // the focus stays where it is
                    })
               ->on(EventType::PointerMove,
                    [tref, c](Event& e) {
                      TableState* t = tref.ptr();
                      if (!t || t->drag != c || c >= t->ncols) return;
                      t->drag_px = e.pos.x;
                      // The maximum, the visible end (and the fill column before c that gives
                      // width past it), then the floor (no gap after a fill column), then the
                      // limits, the fill column's too: max_width bounds what shows and what
                      // on_resize reports.
                      f32 w = t->drag_w + t->drag_sign * (e.pos.x - t->drag_x);
                      if (t->given[c].hi > 0) w = min(w, t->given[c].hi);
                      f32 fill_w = 0;
                      w = table_reach(t, c, w, &fill_w);
                      w = column_width(t->given[c], max(w, t->drag_floor));
                      u32 f = t->drag_fill;
                      if (f != kNoIndex) fill_w = column_width(t->given[f], fill_w);
                      bool fill = f != kNoIndex && fill_w != t->widths[f];
                      if (w == t->widths[c] && !fill) return;
                      t->widths[c] = w;
                      if (fill) t->widths[f] = fill_w;
                      if (t->kick.alive()) t->kick.set(t->kick.get() + 1);
                    })
               ->on(EventType::PointerUp, release)
               ->on(EventType::PointerCancel, cancel)
               ->on_click([](Event& e) { e.stop_propagation(); });  // releasing the edge does not sort
  }
  const auto& var = t->vars[c];
  Str head_classes = var.head_classes.len() ? var.head_classes.str()
                                             : table_head_classes(column_fills(t, c), col.align_end, col.sortable);
  Node* cell = div(head_classes, content, sort_icon, priority, grip)->role("columnheader")
                   ->data("slot", "table-head")->var("--vt-col", t->vars[c].reference.str());
  // Named from content, the header would take the grip's "Resize <title>" too: name it by its title.
  if (grip && col.title.len()) cell->aria("label", col.title);
  if (col.sortable) {
    // aria-sort on the primary sort's column only (one sorted header per table); the other levels
    // describe themselves.
    if (level == 0 || !sorted) cell->aria("sort", sorted ? (asc ? Str("ascending") : Str("descending")) : Str("none"));
    else
      cell->aria("description", fmt("Sort priority %u, %s", level + 1, asc ? "ascending" : "descending"));
    // In the tab order for the keyboard (Enter and Space sort, with Shift they add a level); a press
    // keeps the focus where it is (the rows keep their keyboard navigation after a sort by click).
    cell->tab_index(0)
        ->on(EventType::PointerDown,
             [](Event& e) {
               if (e.button == platform::MouseButton::Left) e.prevent_default();
             })
        ->on(EventType::KeyDown,
             [tref, c](Event& e) {
               if (e.target != e.current || (e.mods & ~platform::ModShift)) return;
               if (e.key != platform::Key::Enter && e.key != platform::Key::KpEnter && e.key != platform::Key::Space)
                 return;
               e.prevent_default();
               table_sort(tref.ptr(), c, (e.mods & platform::ModShift) != 0);
             })
        ->on_click([tref, c](Event& e) { table_sort(tref.ptr(), c, (e.mods & platform::ModShift) != 0); });
  }
  return cell;
}

static Node* TableImpl(const VirtualTableProps& p) {
  Ref<TableState> tref = use_ref(TableState());
  TableState* t = tref.ptr();
  StateHandle<u32> kick_state = use_state<u32>(0);
  Ref<Element*> header = use_ref<Element*>(nullptr);
  VirtualListHandle list = p.handle;
  if (!list.ref.index) list = use_virtual_list();
  t->self = tref;
  t->kick = kick_state;
  t->header = header;
  t->list = list;
  t->props = p;
  table_columns(t, p);
  u32 n = t->ncols;
  Node** heads = alloc<Node*>(n ? n : 1);
  f64 total = 0;
  for (u32 c = 0; c < n; c++) {
    heads[c] = table_head(t, tref, c);
    total += t->widths[c];
  }
  Node* hrow = div(kTableHeaderRow, Slice<Node*>(heads, n))->role("row")->data("slot", "table-row")->ref(header);
  Node* head = div(kTableHeader, hrow)->role("rowgroup")->data("slot", "table-header");

  ListProps lp;
  VirtualListProps& q = lp.p;
  q.count = p.count;
  q.row = [tref](u32 r) { return table_row(tref.ptr(), r); };
  q.key = p.key;
  q.epoch = p.epoch;
  q.row_height = p.row_height;
  q.estimate = p.row_height > 0 ? p.row_height : 37;
  q.version = hash_combine(hash_combine(hash_u64(p.version), hash_bytes(&p.cell, sizeof p.cell)), t->gen);
  q.recycle = p.recycle;
  q.classes = kTableList;
  q.handle = list;
  q.selection = p.selection;
  q.row_state = p.row_state;
  q.row_state_version = p.row_state_version;
  q.label = p.label;
  q.on_activate = p.on_activate;
  q.on_visible = p.on_visible;
  q.on_scroll = p.on_scroll;
  lp.follow = [tref] { table_follow(tref.ptr()); };
  q.role = "rowgroup";
  q.multiple = p.multiple;
  q.selection_version = p.selection_version;
  lp.content_classes = kTableContent;
  lp.mark_last = true;
  bool selectable = p.selection.alive() || p.row_state;
  Node* root = div(merge_classes(kTableRoot, p.classes), head, component(ListImpl, lp))
                   ->role(selectable ? Str("grid") : Str("table"))
                   ->data("slot", "table-container")
                   ->aria("rowcount", fmt("%u", p.count + 1))
                   ->aria("colcount", fmt("%u", n));
  bool multiple = p.selection.alive() ? p.selection.get().multiple : p.row_state && p.multiple;
  if (multiple) root->aria("multiselectable", "true");
  if (p.aria_label.len()) root->aria("label", p.aria_label);
  for (u32 c = 0; c < n; c++) root->var(t->vars[c].name.str(), fmt("%.3fpx", (f64)t->widths[c]));
  root->var("--vt-w", fmt("%.3fpx", total));
  if (p.row_height > 0) root->var("--vt-rh", fmt("%.3fpx", (f64)p.row_height));
  // After the layout of new widths: the header follows, and on_scroll will learn of a horizontal
  // offset the layout clamped (narrower columns).
  use_layout_effect(
      [tref] {
        TableState* t = tref.ptr();
        if (!t) return;
        table_follow(t);
        if (VirtualListState* st = t->list.ref.ptr()) notify(st);
      },
      ++t->renders);
  return root;
}

}  // namespace vl

static bool sorts_eq(Slice<const TableSort> a, Slice<const TableSort> b) {
  if (a.len != b.len) return false;
  for (usize i = 0; i < a.len; i++)
    if (!(a[i] == b[i])) return false;
  return true;
}

bool VirtualTableProps::operator==(const VirtualTableProps& o) const {
  using vl::fn_eq;
  using vl::handle_eq;
  return columns.data == o.columns.data && columns.len == o.columns.len && count == o.count && fn_eq(cell, o.cell) &&
         fn_eq(header, o.header) && fn_eq(key, o.key) && epoch == o.epoch && row_height == o.row_height &&
         version == o.version &&
         recycle == o.recycle && handle_eq(selection, o.selection) && handle_eq(handle.ref, o.handle.ref) &&
         sort_column == o.sort_column && sort_direction == o.sort_direction && fn_eq(on_sort, o.on_sort) &&
         sorts_eq(sorts, o.sorts) && fn_eq(on_sort_add, o.on_sort_add) &&
         fn_eq(on_resize, o.on_resize) && fn_eq(on_activate, o.on_activate) && fn_eq(label, o.label) &&
         fn_eq(on_visible, o.on_visible) && fn_eq(on_scroll, o.on_scroll) && detail::same_view(classes, o.classes) &&
         detail::same_view(row_classes, o.row_classes) && detail::same_view(aria_label, o.aria_label) &&
         selection_version == o.selection_version &&
         fn_eq(row_state, o.row_state) && row_state_version == o.row_state_version && multiple == o.multiple &&
         widths_version == o.widths_version;
}

Node* VirtualTable(const VirtualTableProps& p) {
  VirtualTableProps q = p;
  if (p.selection.alive()) q.selection_version = p.selection.get().version;
  u64 widths = 0;
  for (usize c = 0; c < p.columns.len; c++) {
    const TableColumn& col = p.columns[c];
    f32 w[3] = {col.width, col.min_width, col.max_width};
    widths = hash_combine(widths, hash_bytes(w, sizeof w));
  }
  q.widths_version = widths;
  return component(vl::TableImpl, q);
}
}  // namespace iw::ui
