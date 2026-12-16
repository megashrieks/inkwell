// Layout engine (ui/layout.h).
//
// Every layout request is an element plus constraints (Key): border-box sizes forced by the parent
// (kw, kh: stretched, flexed, grid areas), the width available to the margin box (aw: a definite
// size, kMinContent or kMaxContent), the percentage basis (pw, ph: the containing block, -1 when
// indefinite) and flags (whether an auto width fills the available space as in block flow or fits
// the content; whether the box is a formatting context root because of its parent; whether the
// height property behaves as auto). The answer (Result) is the border box size, the first and last
// baselines and the margins that collapse through the box's top and bottom edges.
//
// perform() lays an element out for a key, positioning everything inside (children's rects), and
// caches it as the element's `final` result. measure() returns the result for a key from `final` or
// from a few measure slots, and on a miss also performs: algorithms measure their children before
// positioning them, usually with the very key they then position them with, so the second request
// hits and a layout runs each algorithm once per element. Final keys omit sizes that equal what the
// child would compute itself (drop_height), unless its layout depends on a definite height. Keys
// are normalized first (a fixed width makes the available width irrelevant, a style without
// percentages ignores the basis). The min-content and max-content widths of the content box are
// cached separately (content_widths).
//
// layout() runs two phases:
// 1. invalidate(): along the dirty bits, clear the caches of changed elements and of the ancestors
//    whose results may depend on them, stopping at relayout boundaries (is_boundary).
// 2. perform(root): an element whose key and caches are unchanged is skipped. One with valid caches
//    but dirty descendants (above a boundary) refreshes those in place (refresh) and runs its own
//    algorithm again only if a refreshed child's result changed in a way the algorithm used.
// Absolutely positioned boxes are laid out by their containing block once its in-flow layout is
// done: their DOM parents record the static position and queue them (push_oof); the nearest
// positioned ancestor (the root for fixed boxes and for boxes without one) pops and places them.
//
// Temporaries live in the scratch arena; the only allocations are LayoutCache blocks (a pool,
// once per element). Single threaded: one layout() at a time, on the UI thread.

#include "ui/layout.h"
#include "ui/cascade.h"  // style_generation
#include "ui/table_span_internal.h"
#ifndef IW_TEST_TABLE_LAYOUT_PATH
#define IW_TEST_TABLE_LAYOUT_PATH() ((void)0)
#endif

namespace iw::ui {

struct LayoutCacheExt;

struct LayoutCache {
  struct Key {
    f32 kw = -1, kh = -1;  // border-box size forced by the parent, -1: none
    f32 aw = 0;            // available width for the margin box (>= 0) or kMinContent / kMaxContent
                           // (the available height is always unbounded: no fragmentation)
    f32 pw = -1, ph = -1;  // percentage basis, -1: indefinite
    u32 flags = 0;         // KeyFlags
  };
  struct Result {
    f32 w = 0, h = 0;          // border box
    f32 first = 0, last = 0;   // baselines from the top of the border box (kNoBaseline: none)
    f32 mt_pos = 0, mt_neg = 0;  // margins collapsing at the top edge (own margin included)
    f32 mb_pos = 0, mb_neg = 0;  // ... at the bottom edge
    u32 flags = 0;             // ResultFlags
    bool operator==(const Result&) const = default;
  };
  struct Entry {
    Key key;
    Result r;
  };
  // Hot: read by every request (the first two cache lines).
  const Style* style = nullptr;
  LayoutCacheExt* ext = nullptr;  // what few elements need, allocated on first use (cache_ext)
  u32 style_gen = 0;  // style_generation() then: after a sweep a new style can have a freed one's address
  u16 flags = 0;   // CacheFlags
  u16 sflags = 0;  // StyleFlags of `style`
  u8 nslot = 0, next_slot = 0;  // measure() results: `slot`, then ext->slot
  u8 box_auto = 0;  // auto margins of the style (box)
  u32 oof_below = 0;  // out of flow descendants whose containing block is above this element
  f32 fixed_w = -1, fixed_h = -1;  // border-box sizes fixed by the style alone, -1: not fixed
  f32 cmin = 0, cmax = 0;          // min-content and max-content widths of the content box
  Rect overflow;   // scrollable overflow of the descendants, relative to the border box
  Entry final;     // the last perform()
  f32 box[12];     // cached margins, padding and borders, or horizontal query inputs (refresh_style)
  Entry slot;      // the first measure() result (most elements are measured with one key)
  // Text leaves.
  f32 text_w = -1;     // width of the last measure_text call
  V2 text_sz;          // its content box
  // MeasuredText's order (size.y, then baseline): leaf_widths stores the max-content pair with one
  // 8 byte move, where the other order took a lane swap (shufps) first.
  f32 text_max_h = 0;  // height at max-content (CTextMax)
  f32 text_bl = 0;     // first baseline: the same at every width (the measure_text contract)
  // Lines shown, at most 65,535 (kMaxTextLines). text_max_lines is stored for trimmed text only, the
  // one reader of the count (its last baseline): "a\nb\nc" under whitespace-pre-line and
  // text-box-trim-both stores 3.
  u16 text_lines = 0, text_max_lines = 0;
};
static_assert(sizeof(LayoutCache) <= 256);

// LayoutScrollState::gutter_solve: a scroll container with optional (auto) scrollbar gutters.
enum GutterSolveFlags : u8 {
  GsSolving = 1u << 0,    // in this layout's solve (State::solving): its gutters are checked after each pass
  GsRemeasure = 1u << 1,  // placement resized it after it dropped gutters: it lays out again
  GsPinned = 1u << 2,     // its content overflowed only without a gutter: it solves from scratch
  GsPinNext = 1u << 3,    // the last check of this layout saw that again (GsPinned when it ends)
  GsDecided = 1u << 4,    // a gutter solve ended for it (its Element::gutters are its own)
};

struct LayoutScrollState {
  Rect last_port;  // last committed scrollport; gutter-only changes can resize a query or list
  V2 extent;       // how far the content reaches from the padding box's origin
  u8 gutter_solve = 0;   // GutterSolveFlags
  u8 gutters_added = 0;  // the optional gutters this layout added (Gutter bits)
};

// The rarely needed part of a LayoutCache: more measure() keys, out of flow boxes, scroll
// containers and the root.
struct LayoutCacheExt {
  LayoutCache::Entry slot[2];  // measure() results after LayoutCache::slot
  LayoutScrollState* scroll = nullptr;
  // Out of flow boxes.
  V2 static_pos;     // static position in the parent's border box coordinates
  u8 static_align[2] = {};  // 0: the box starts at static_pos, 1: is centered on it, 2: ends there
  u8 boxless_solve = 0;     // committed GsDecided/GsPinned while the box has no scroll slot
  Rect cb_area;      // containing block set by a grid parent (CCbArea), parent coordinates
  u32 query_solve = 0;  // root: active detail::layout_for_queries() solve epoch
  Element *next_oof = nullptr, *prev_oof = nullptr;  // pending out of flow list (CPending)
  u32 oof_seq = 0;   // when it was queued
  u32 oof_own = 0;   // out of flow descendants it is the containing block of (placed at its last layout)
  V2 viewport;       // root: the viewport of the last layout
};

namespace lay {

using Key = LayoutCache::Key;
using Result = LayoutCache::Result;
using Entry = LayoutCache::Entry;

constexpr f32 kInf = 1e30f;
// Ceiling for resolved flex/grid gaps (matches paint.cpp kInf) so summing thousands of gutters
// stays finite, below kInf, and preserves pixel-sized rects.
constexpr f32 kMaxGap = 1e7f;
constexpr f32 kNoBaseline = -1e30f;
// Slack for comparisons of accumulated sizes (line breaking, overflow tests).
constexpr f32 kSlack = 1.0f / 128.0f;
IW_INLINE bool has_bl(f32 b) { return b > -1e29f; }
IW_INLINE f32 clamp_gap(f32 v) { return !(v > 0) ? 0.0f : (v < kMaxGap ? v : kMaxGap); }
IW_INLINE f32 resolve_gap(Length l, f32 ref) { return clamp_gap(resolve(l, ref)); }

enum KeyFlags : u32 {
  KFill = 1u << 0,         // an auto width fills the available space (block flow), else fits the content
  KIndependent = 1u << 1,  // formatting context root because of the parent: no margin collapsing with children
  KAutoHeight = 1u << 2,   // measure the content height without the box's own height or min/max-height
  KCellBlock = 1u << 3,    // a table cell stretched to its row: the forced height leaves the content's indefinite
  KIndefiniteHeight = 1u << 4,  // kh is a used flex size, not a definite reference for percentages
  KIntrinsicGridRows = 1u << 5,  // kh carries the grid's content basis without a flex adjustment
  KAssignedBlockWidth = 1u
      << 6,  // hint: an ancestor's forced width guarantees GutterWidthProof rejects auto blocks; masked out of key_eq
};
enum ResultFlags : u32 {
  RThrough = 1u << 0,  // the box's top and bottom margins collapse through it (empty block)
  RGrid = 1u << 1,     // this layout placed an explicit or anonymous table grid
};
enum CacheFlags : u16 {
  CFinal = 1u << 0,       // final is valid
  CIntrinsic = 1u << 1,   // cmin and cmax are valid
  CIntrinsicWidth = 1u << 2,  // internal control with an intrinsic width contribution
  CBaselineRead = 1u << 3,  // the parent's layout used the baselines
  CWasOof = 1u << 4,      // last laid out out of flow
  CWasNone = 1u << 5,     // last seen with display: none
  CCbArea = 1u << 6,      // cb_area is valid
  CTextMax = 1u << 7,     // text_max_h and text_bl are valid (text_max_lines too for trimmed text)
  CStyled = 1u << 8,      // sflags, fixed_w and fixed_h describe `style`
  CPending = 1u << 9,     // queued for placement by its containing block
  CHeightSensitive = 1u << 10,  // the layout depends on whether the height is definite (percentage heights inside)
  CMultiKey = 1u << 11,   // requested with more than one key since the caches were cleared
  CScrollQueued = 1u << 12,  // in State::scrolls: its scroll offsets are clamped when the layout ends
  CCollapsed = 1u << 15,  // table_layout holds borders resolved by the table grid
  CObserved = 1u << 13,      // in State::observers (layout_observe)
  CResizeQueued = 1u << 14,  // in State::resized: its observer hears of it when the layout ends
};
enum StyleFlags : u16 {
  SfPctW = 1u << 0,    // percentages against the containing block width (sizes, margins, padding)
  SfPctH = 1u << 1,    // percentages against its height
  SfPctBox = 1u << 2,  // percentages in margins or padding (the box is not cached)
  SfGutters = 1u << 3,  // effective borders can change during the gutter solve
  SfQueryInsetsKnown = 1u << 4,  // the last placement accounted for the cached horizontal inputs
  SfFlowAssignsDef = 1u << 5,    // flow container whose definite kw assigns width to block children
  SfFlowAssignsInh = 1u << 6,    // flow container that propagates KAssignedBlockWidth when kw < 0 && KFill
  SfTrimmed = 1u << 7,           // text-box-trim is not none (leaf_widths counts the lines)
};

static constexpr u32 kWidthProofSlots = 1024;  // 512 two-way sets, zero heap allocations
static constexpr u32 kWidthProofSetMask = (kWidthProofSlots / 2) - 1;
enum WidthProofState : u8 {
  WpUnknown = 0,
  WpFail = 1,
  WpPass = 2,
  WpFrontier = 3,
};
enum WidthProofFlags : u8 {
  WpDirty = 1u << 0,        // wp state changed during a layout and must be reset before the next solve
  WpInvalidated = 1u << 1,  // deferred reset requested by layout_style_updated / invalidate / release
  WpHasEntries = 1u << 2,   // at least one entry was written in the current wp.gen
};
struct WidthProofEntry {
  const Element* el = nullptr;
  // WpFrontier: resume node (exclusive). WpFail/WpPass: last inspected node (inclusive, or root if null).
  const Element* next = nullptr;
  u64 chain_hash = 0;  // sum of style_term(p) over [el, next) for WpFrontier or [el, next] for WpFail/WpPass
  u32 gen = 0;
  u32 resized_seq = 0;
  u8 state = WpUnknown;
  u8 flags = 0;  // bit 0: entry definite, bit 1: frontier next definite
};
struct WidthProofTrailNode {
  const Element* el;
  u64 seg_hash;
  bool definite;
};
// Kept outside State so State stays at its compact base size, aligned to 64 bytes so following
// globals keep their cache-line alignment, and zero-initialized so the tables live in .bss.
//
// Reentrancy contract: layout is single-threaded. Reentrant layout() and
// detail::layout_for_queries() calls from a LayoutContext::resized callback (or another layout
// callback) on a distinct document are supported: layout_document_reentrant() saves and restores
// the outer solve's per-layout State fields and isolates wp by advancing wp.gen around the nested
// solve so neither solve can observe or corrupt the other's proofs, while
// detail::layout_for_queries() keeps each document root's active query_solve epoch in its
// LayoutCacheExt and saves/restores g.query_solve across each call. Reentering layout() on the
// same document or an overlapping element subtree is unsupported.
struct alignas(64) WidthProofStorage {
  u32 gen = 0;         // current proof epoch (entries store gen >= 1; 0 matches only empty slots)
  u32 start_gen = 0;   // gen when the active layout began (gates KAssignedBlockWidth fast reject)
  u32 resized_seq = 0; // incremented each time LayoutContext::resized runs in the active layout
  u8 flags = 0;        // WidthProofFlags
  alignas(64) WidthProofEntry entries[kWidthProofSlots] = {};
  WidthProofTrailNode trail[kMaxElementDepth + 1] = {};
};
static WidthProofStorage wp;

struct State {
  const LayoutContext* ctx = nullptr;
  LayoutStats st;
  Element* sizing_table_host = nullptr;  // an anonymous grid measured before its host has been placed
  // Out of flow boxes waiting for their containing block: absolute (0) and fixed (1), newest
  // first. Queuing a queued box moves it to the front with a new sequence number, so the boxes
  // queued while an element is laid out are the prefix of each list above its starting sequence.
  Element* oof[2] = {};
  u32 seq = 0;
  Arena* arena = nullptr;  // scratch(), looked up once per layout
  // Set by refresh() when the element ran again and had been requested with other keys too: the
  // results its parent saw for those may have changed (read by the parent's refresh_children).
  bool rekeyed = false;
  // Scroll containers laid out in this layout: their scroll sizes and offsets are settled when it
  // ends, from the boxes they end up with (finish_overflow, settle_scrolls).
  Array<Element*> scroll_queue;
  u32 solving = 0;  // containers in the current gutter solve (GsSolving, all in scroll_queue)
  // A width a container's queries consumed in the current solve, and the inputs it had then.
  struct QueryVisit {
    QueryVisit* next;
    u64 inputs;
    f32 width;
  };
  struct QueryWidth {
    f32 committed = -1;  // no width has been consumed or settled yet; zero is a real width
    bool queued = false;
    u8 visited = 0;           // widths consumed in `solve`
    u32 nested = 0;           // widths containers below this one consumed in `solve`
    u32 solve = 0;            // `visits`, `visited` and `nested` belong to this solve (stale otherwise)
    QueryVisit* visits = nullptr;  // in the solve's scratch scope
  };
  HashMap<Element*, QueryWidth> query_widths;
  Array<Element*> query_queue;
  u32 query_solve = 0;
  u32 query_solve_next = 0;
  // Resize observers (layout_observe), and the observed elements resized in this layout: they hear
  // of it when the layout ends (notify_resized).
  struct Observer {
    Element* el;
    V2 size;  // the border-box size when fn last ran (or when observation started)
    Rect port;
    f32 padding_basis;
    Fn<void(Element*)> fn;
  };
  Array<Observer> observers;
  HashMap<Element*, Fn<f32(Element*)>> intrinsic_widths;
  Array<Element*> resized;
  struct ResizeBatch {
    ResizeBatch* prev = nullptr;
    Element** els = nullptr;
    u32 len = 0;
  };
  ResizeBatch* notifying = nullptr;
  struct QueryChangeBatch {
    QueryChangeBatch* prev = nullptr;
    detail::QueryWidthChange* data = nullptr;
    usize len = 0;
  };
  QueryChangeBatch* query_changes = nullptr;
};
static State g;
static const Style kDefaultStyle = {};

static IW_NOINLINE void reset_width_proofs() {
  wp.flags = (u8)((wp.flags & (u8) ~(WpHasEntries | WpInvalidated)) | WpDirty);
  if (IW_UNLIKELY(++wp.gen == 0)) {
    memset(wp.entries, 0, sizeof wp.entries);
    wp.gen = 1;
    if (wp.start_gen == 1) wp.start_gen = 0;
  }
}

static IW_NOINLINE void wp_begin_layout() {
  if (wp.flags & WpHasEntries) reset_width_proofs();
  wp.start_gen = wp.gen;
  wp.resized_seq = 0;
  wp.flags = 0;
}

IW_INLINE const Style& style_of(const Element* e) { return e->style ? *e->style : kDefaultStyle; }
IW_INLINE const LayoutStyle& ls(const Element* e) { return style_of(e).layout; }

IW_INLINE ScrollbarGutter gutter_mode(const Element* e) {
  const ScrollbarStyle* sb = style_of(e).scrollbar;
  return sb ? sb->gutter : ScrollbarGutter::Overlay;
}

IW_INLINE bool optional_gutters(const Element* e) {
  const LayoutStyle& s = ls(e);
  return gutter_mode(e) == ScrollbarGutter::Auto && (s.overflow_x == Overflow::Auto || s.overflow_y == Overflow::Auto);
}

IW_INLINE bool is_leaf(const Element* e) {
  switch (e->tag) {
    case Tag::Text:
    case Tag::Icon:
    case Tag::Img:
    case Tag::Input:
    case Tag::TextArea: return true;
    default: return false;
  }
}
IW_INLINE bool is_replaced(const Element* e) { return is_leaf(e) && e->tag != Tag::Text; }
using detail::is_oof;
IW_INLINE bool is_positioned(const LayoutStyle& s) { return s.position != Position::Static; }
IW_INLINE bool is_inline_level(Display d) {
  return d == Display::Inline || d == Display::InlineBlock || d == Display::InlineFlex || d == Display::InlineGrid ||
         d == Display::InlineTable;
}
IW_INLINE bool is_flex(Display d) { return d == Display::Flex || d == Display::InlineFlex; }
IW_INLINE bool is_grid(Display d) { return d == Display::Grid || d == Display::InlineGrid; }
IW_INLINE bool is_table(Display d) { return d == Display::Table || d == Display::InlineTable; }
IW_INLINE bool is_flow_container(const Element* e, const LayoutStyle& s) {
  return !is_leaf(e) && s.display != Display::Contents && !is_flex(s.display) && !is_grid(s.display) && !is_table(s.display);
}
IW_INLINE bool is_row_group(Display d) {
  return d == Display::TableRowGroup || d == Display::TableHeaderGroup || d == Display::TableFooterGroup;
}
IW_INLINE bool is_table_column(Display d) { return d == Display::TableColumn || d == Display::TableColumnGroup; }
IW_INLINE bool scrolls(Overflow o) { return overflow_scrolls(o); }
IW_INLINE bool scroller(const LayoutStyle& s) { return scrolls(s.overflow_x) || scrolls(s.overflow_y); }
IW_INLINE bool pct(Length l) { return l.kind == LenKind::Fixed && l.pct != 0; }
IW_INLINE bool px(Length l) { return l.kind == LenKind::Fixed && l.pct == 0; }
IW_INLINE bool key_eq(const Key& a, const Key& b) {
  return a.kw == b.kw && a.kh == b.kh && a.aw == b.aw && a.pw == b.pw && a.ph == b.ph &&
         ((a.flags ^ b.flags) & ~KAssignedBlockWidth) == 0;
}

// A container's in-flow children, an inline element's children: display: contents children are
// replaced by their own children and display: none children are skipped. When `perf`, both get an
// empty rect at the parent's origin (a contents element's children are then relative to it).
static IW_INLINE Element* box_parent(const Element* e) {
  Element* p = e->parent;
  while (p && ls(p).display == Display::Contents) p = p->parent;
  return p;
}

// Queues a scroll container for settle_scrolls, once per layout.
static void queue_scroll(Element* e) {
  LayoutCache* c = e->layout_cache;
  if (!c || (c->flags & CScrollQueued)) return;
  c->flags |= CScrollQueued;
  g.scroll_queue.push(e);
}

static void queue_resize_observer(Element* e) {
  LayoutCache* c = e->layout_cache;
  if (c && (c->flags & CObserved) && !(c->flags & CResizeQueued)) {
    c->flags |= CResizeQueued;
    g.resized.push(e);
  }
}

static bool begin_auto(Element* e, LayoutCache* c, const Key* key = nullptr);

static IW_INLINE LayoutScrollState* existing_scroll(const LayoutCache* c) {
  return c->ext ? c->ext->scroll : nullptr;
}

static void observe_padding_basis(Element* e, LayoutCache* c, f32 pw) {
  if (!(c->flags & CObserved) || !(c->sflags & SfPctBox) || c->final.key.pw == pw) return;
  for (Length p : ls(e).padding) {
    if (pct(p)) {
      queue_resize_observer(e);
      break;
    }
  }
}

static void queue_query_width(Element* e) {
  if (!(e->style_track.flags & StyleFlagContainer)) return;
  auto& q = g.query_widths.get_or_add(e);
  if (!q.queued) {
    q.queued = true;
    g.query_queue.push(e);
  }
}

static void observe_query_inputs(Element* e, LayoutCache* c, f32 pw) {
  if (!(e->style_track.flags & StyleFlagContainer)) return;
  const auto& p = ls(e).padding;
  if (!(c->sflags & SfQueryInsetsKnown) ||
      (c->final.key.pw != pw && (pct(p[SideLeft]) || pct(p[SideRight]))))
    queue_query_width(e);
  c->sflags |= SfQueryInsetsKnown;
}

static IW_NOINLINE void fire_resized(Element* e) {
  u64 hit_rev = dom_detail::hit_revision;
  u32 style_gen = style_generation();
  g.ctx->resized(e);
  wp.flags |= WpDirty;
  if (IW_UNLIKELY(++wp.resized_seq == 0)) {
    wp.resized_seq = 1;
    reset_width_proofs();
  }
  if (IW_UNLIKELY((wp.flags & WpInvalidated) || dom_detail::hit_revision != hit_rev || style_generation() != style_gen))
    reset_width_proofs();
}

static IW_INLINE void set_rect(Element* e, Rect r) {
  if (!(e->rect == r)) {
    bool width_changed = e->rect.w() != r.w();
    bool resized = width_changed || e->rect.h() != r.h();
    e->rect = r;
    mark_dirty(e, DirtyPaint | detail::kPaintGeometry);
    if (IW_UNLIKELY(resized && g.ctx && g.ctx->resized)) fire_resized(e);
    if (width_changed) queue_query_width(e);
    // A scroll container's scroll size and offsets follow its box (settle_scrolls), also when its
    // parent only places it again (x1 - x0 rounds differently at another position).
    if (resized && scroller(ls(e))) {
      queue_scroll(e);
      LayoutCache* c = e->layout_cache;
      // A hidden one has no box to check its gutters against: it keeps its last visible decision.
      if (c && (c->sflags & SfGutters) && optional_gutters(e) && ls(e).display != Display::None &&
          !(existing_scroll(c) && (c->ext->scroll->gutter_solve & GsSolving))) {
        // Placement alone can resize a previously cached box: its gutters are checked against
        // the new size. One that starts without its gutters must lay out again.
        if (begin_auto(e, c)) c->ext->scroll->gutter_solve |= GsRemeasure;
      }
    }
    if (resized) queue_resize_observer(e);
  }
}

// ------------------------------------------------------------------------------------------
// Caches

// Extensions and their optional scroll state share chunks, but not free lists.
struct CacheChunks {
  u8* chunk = nullptr;  // current chunk; the first 16 bytes of each chunk link to the previous one
  usize left = 0;
  u32 chunks = 0;  // obtained from the heap (ui/footprint.h)

  void* carve(usize size) {
    constexpr usize kChunk = 64 * 1024;
    if (left < size) {
      u8* c = (u8*)heap_alloc(kChunk);
      chunks++;
      *(u8**)c = chunk ? chunk - (kChunk - left) : nullptr;
      chunk = c + 16;
      left = kChunk - 16;
    }
    void* p = chunk;
    chunk += size;
    left -= size;
    return p;
  }
};

template<typename T> struct CacheSlots {
  static constexpr usize stride = align_up(sizeof(T), 16);
  void* free = nullptr;
  T* alloc(CacheChunks& chunks) {
    void* p = free;
    if (p) free = *(void**)p;
    else p = chunks.carve(stride);
    return IW_NEW(p) T();
  }
  void release(T* p) {
    *(void**)p = free;
    free = p;
  }
};
static CacheChunks pool, ext_pool;
static CacheSlots<LayoutCache> cache_slots;
static CacheSlots<LayoutCacheExt> ext_slots;
static CacheSlots<LayoutScrollState> scroll_slots;

static LayoutCache* cache_alloc() {
  g.st.caches++;
  return cache_slots.alloc(pool);
}

static void cache_free(LayoutCache* c) {
  if (c->ext) {
    if (c->ext->scroll) scroll_slots.release(c->ext->scroll);
    ext_slots.release(c->ext);
  }
  cache_slots.release(c);
}

static IW_NOINLINE LayoutCacheExt* cache_ext_alloc(LayoutCache* c) {
  return c->ext = ext_slots.alloc(ext_pool);
}

static IW_INLINE LayoutCacheExt* cache_ext(LayoutCache* c) { return IW_LIKELY(c->ext) ? c->ext : cache_ext_alloc(c); }

static LayoutScrollState* cache_scroll(LayoutCache* c) {
  LayoutCacheExt* x = cache_ext(c);
  if (IW_UNLIKELY(!x->scroll)) {
    x->scroll = scroll_slots.alloc(ext_pool);
    x->scroll->gutter_solve = x->boxless_solve;
    x->boxless_solve = 0;
  }
  return x->scroll;
}

// measure() result i (0: slot, then ext->slot; i < nslot or the slot written next).
static IW_INLINE Entry& cache_slot(LayoutCache* c, u32 i) { return i == 0 ? c->slot : c->ext->slot[i - 1]; }
constexpr u32 kSlots = 3;

static IW_INLINE u8 gutter_sides(const Element* e, const LayoutStyle& s);

// Query widths use borders plus the reserved side gutters. With gutters the normal box
// cache is bypassed, so its horizontal border slots can retain these effective edges.
static bool update_query_edges(LayoutCache* c, const Element* e, u8 sides) {
  f32 edges[4];
  scrollport_insets(e, ls(e), sides, edges);
  bool changed = c->box[8 + SideLeft] != edges[SideLeft] || c->box[8 + SideRight] != edges[SideRight];
  c->box[8 + SideLeft] = edges[SideLeft];
  c->box[8 + SideRight] = edges[SideRight];
  return changed;
}

static void refresh_style(LayoutCache* c, const Element* e) {
  const LayoutStyle& s = ls(e);
  u16 f = 0;
  if (pct(s.width) || pct(s.min_width) || pct(s.max_width)) f |= SfPctW;
  for (u32 i = 0; i < 4; i++)
    if (pct(s.margin[i]) || pct(s.padding[i])) f |= SfPctW | SfPctBox;
  if (pct(s.height) || pct(s.min_height) || pct(s.max_height)) f |= SfPctH;
  if (scroller(s) && gutter_mode(e) != ScrollbarGutter::Overlay) f |= SfGutters;
  if (is_flow_container(e, s)) {
    if (s.display != Display::Block || e->tag == Tag::Button || s.width.kind == LenKind::Auto) f |= SfFlowAssignsDef;
    if (e->tag != Tag::Button && s.display == Display::Block && s.width.kind == LenKind::Auto) f |= SfFlowAssignsInh;
  }
  if (style_of(e).text_box_trim != TextBoxTrim::None) f |= SfTrimmed;
  if (e->style_track.flags & StyleFlagContainer) {
    // Animated styles change in place. Compare values, not the previous style pointer.
    bool changed = update_query_edges(c, e, (f & SfGutters) ? gutter_sides(e, s) : 0);
    constexpr u32 sides[] = {SideLeft, SideRight};
    for (u32 i : sides) {
      Length p = s.padding[i];
      f32 px_part = pct(p) ? p.px : max(0.f, p.px);
      changed |= c->box[4 + i] != px_part || ((c->sflags & SfPctBox) ? c->box[i] : 0.f) != p.pct;
      c->box[4 + i] = px_part;
      if (f & SfPctBox) c->box[i] = p.pct;  // percentage boxes do not cache resolved margins
    }
    if (!changed) f |= c->sflags & SfQueryInsetsKnown;
  }
  c->sflags = f;
  c->style = e->style;
  c->style_gen = style_generation();
  c->flags |= CStyled;
  c->fixed_w = c->fixed_h = -1;
  if (!(f & (SfPctBox | SfGutters))) {
    for (u32 i = 0; i < 4; i++) {
      c->box[i] = s.margin[i].kind == LenKind::Fixed ? s.margin[i].px : 0;
      c->box[4 + i] = max(0.0f, s.padding[i].px);
      c->box[8 + i] = s.border[i];
    }
    c->box_auto = 0;
    for (u32 i = 0; i < 4; i++)
      if (s.margin[i].kind == LenKind::Auto) c->box_auto |= (u8)(1u << i);
  }
  // Padding, effective borders or collapsed edges depend on the layout, not only on the style.
  if ((f & (SfPctW | SfGutters)) || (c->flags & CCollapsed)) return;
  // The grid resolves a collapsed table's border box, even on its first layout.
  if (is_table(s.display) && style_of(e).text.border_collapse) return;
  bool cb = s.box_sizing == BoxSizing::ContentBox;
  f32 pbx = s.padding[SideLeft].px + s.padding[SideRight].px + s.border[SideLeft] + s.border[SideRight];
  f32 pby = s.padding[SideTop].px + s.padding[SideBottom].px + s.border[SideTop] + s.border[SideBottom];
  auto fixed = [cb](Length v, Length mn, Length mx, f32 pb) -> f32 {
    if (!px(v) || !(mn.kind == LenKind::Auto || px(mn)) || !(mx.kind == LenKind::None || px(mx))) return -1;
    f32 r = v.px + (cb ? pb : 0);
    if (mx.kind != LenKind::None) r = min(r, mx.px + (cb ? pb : 0));
    if (mn.kind != LenKind::Auto) r = max(r, mn.px + (cb ? pb : 0));
    return max(r, pb);
  };
  c->fixed_w = fixed(s.width, s.min_width, s.max_width, pbx);
  if (!(f & SfPctH)) c->fixed_h = fixed(s.height, s.min_height, s.max_height, pby);
}

static bool validate_collapsed_box(LayoutCache* c, const Element* e) {
  IW_TEST_TABLE_LAYOUT_PATH();
  Display d = ls(e).display;
  if ((is_table(d) || d == Display::TableCell) && detail::in_collapsed_grid(e, style_of(e), g.sizing_table_host))
    return true;
  c->flags &= (u16)~(CCollapsed | CStyled | CFinal | CIntrinsic);
  c->nslot = c->next_slot = 0;
  return false;
}

static void check_cache_style(LayoutCache* c, Element* e) {
  if (IW_UNLIKELY(c->flags & CCollapsed)) validate_collapsed_box(c, e);
  if (IW_UNLIKELY(c->style != e->style || c->style_gen != style_generation() || !(c->flags & CStyled))) refresh_style(c, e);
}

static IW_INLINE LayoutCache* cache_for(Element* e) {
  LayoutCache* c = e->layout_cache;
  if (IW_UNLIKELY(!c)) e->layout_cache = c = cache_alloc();
  if (IW_UNLIKELY((c->flags & (CStyled | CCollapsed)) != CStyled || c->style != e->style ||
                  c->style_gen != style_generation())) check_cache_style(c, e);
  return c;
}

// Forgets every cached result (the final key is kept: refresh() lays the element out again with it).
static void cache_clear(LayoutCache* c) {
  c->flags &= (u16) ~(CFinal | CIntrinsic | CTextMax | CMultiKey);
  c->nslot = c->next_slot = 0;
  c->text_w = -1;
}

// The optional gutters of a scroll container (Gutter bits): the right one for overflow-y: auto,
// the bottom one for overflow-x: auto, when that scrollbar has a size.
static IW_INLINE u8 optional_sides(const Element* e, const LayoutStyle& s) {
  const ScrollbarStyle& bars = *e->style->scrollbar;
  u8 o = 0;
  if (s.overflow_y == Overflow::Auto && bars.gutter_size(1) > 0) o |= GutterRight;
  if (s.overflow_x == Overflow::Auto && bars.gutter_size(0) > 0) o |= GutterBottom;
  return o;
}

static IW_INLINE bool px_at_least(Length l, f32 v) { return px(l) && l.px >= v; }
static IW_INLINE f32 margin(Length m, f32 cw) { return m.kind == LenKind::Fixed ? resolve(m, max(0.f, cw)) : 0; }

// Per-layout cache of GutterWidthProof outcomes, keyed by (element, definite). Sibling scrollers
// sharing a deep ancestor chain reuse finished proofs and compress partial frontiers; invalidation
// hooks and mutating LayoutContext::resized callbacks advance width_proof_gen, and if a resized
// callback ran without bumping width_proof_gen, chain_hash detects raw el->style swaps anywhere
// along the proof path.
static IW_INLINE u32 width_proof_set(const Element* el, bool definite) {
  u64 h = (u64)(usize)el;
  h ^= h >> 16;
  h *= 0x9e3779b97f4a7c15ull;
  if (definite) h ^= 0x517cc1b727220a95ull;
  return ((u32)(h >> 55) & kWidthProofSetMask) * 2u;
}

static IW_INLINE u32 proof_style_bits(const Element* p) {
  const LayoutStyle& s = ls(p);
  u32 bits = (u32)s.display | ((u32)s.position << 8);
  bits |= ((u32)s.width.kind << 16) | (s.width.pct == 0 ? (1u << 19) : 0u);
  bits |= ((u32)s.min_width.kind << 20) | (s.min_width.pct == 0 ? (1u << 23) : 0u);
  bits |= ((u32)s.max_width.kind << 24) | (s.max_width.pct == 0 ? (1u << 27) : 0u);
  return bits;
}

static IW_INLINE u64 style_term(const Element* p) {
  u64 x = (u64)(usize)p * 0x9e3779b97f4a7c15ull;
  u64 y = (u64)proof_style_bits(p) * 0xbf58476d1ce4e5b9ull;
  x ^= y ^ (x >> 30) ^ (y >> 27);
  x *= 0x94d049bb133111ebull;
  return x ^ (x >> 31);
}

static IW_NOINLINE bool width_proof_revalidate(WidthProofEntry& e) {
  u64 h = 0;
  const Element* p = e.el;
  if (e.state == WpFrontier) {
    if ((e.flags & 2u) && (!e.next || ls(e.next).display != Display::Contents)) return false;
    for (; p && p != e.next; p = p->parent) h += style_term(p);
    if (p != e.next || h != e.chain_hash) return false;
  } else if (e.next) {
    for (; p && p != e.next; p = p->parent) h += style_term(p);
    if (p != e.next) return false;
    h += style_term(p);
    if (h != e.chain_hash) return false;
  } else {
    for (; p; p = p->parent) h += style_term(p);
    if (h != e.chain_hash) return false;
  }
  e.resized_seq = wp.resized_seq;
  return true;
}

static IW_INLINE bool width_proof_live(WidthProofEntry& e, u32 gen) {
  if (e.gen != gen) return false;
  if (IW_LIKELY(e.resized_seq == wp.resized_seq)) return true;
  return width_proof_revalidate(e);
}

static IW_INLINE const WidthProofEntry* width_proof_get(const Element* el, bool definite) {
  if (!(wp.flags & WpHasEntries)) return nullptr;
  u32 gen = wp.gen;
  u32 base = width_proof_set(el, definite);
  u8 def = (u8)definite;
  WidthProofEntry& a = wp.entries[base];
  if (a.gen == gen && a.el == el && (a.flags & 1u) == def &&
      (IW_LIKELY(a.resized_seq == wp.resized_seq) || width_proof_revalidate(a)))
    return &a;
  WidthProofEntry& b = wp.entries[base + 1];
  if (b.gen == gen && b.el == el && (b.flags & 1u) == def &&
      (IW_LIKELY(b.resized_seq == wp.resized_seq) || width_proof_revalidate(b)))
    return &b;
  return nullptr;
}

static IW_NOINLINE bool width_proof_parent_failed(const Element* parent) {
  const WidthProofEntry* hit = width_proof_get(parent, false);
  return hit && hit->state == WpFail;
}

static IW_INLINE void width_proof_put(const Element* el, bool definite, u8 state, const Element* next,
                                      u64 chain_hash, bool next_def) {
  if (IW_UNLIKELY(wp.gen == 0)) wp.gen = wp.start_gen = 1;
  u32 base = width_proof_set(el, definite);
  u32 gen = wp.gen;
  u32 rseq = wp.resized_seq;
  wp.flags |= (u8)(WpHasEntries | WpDirty);
  u8 def = (u8)definite;
  u8 fl = (u8)(def | (next_def ? 2u : 0u));
  WidthProofEntry& a = wp.entries[base];
  WidthProofEntry& b = wp.entries[base + 1];
  if (a.gen == gen && a.el == el && (a.flags & 1u) == def) {
    if (state == WpFrontier && (a.state == WpPass || a.state == WpFail) && width_proof_live(a, gen)) return;
    a = {el, next, chain_hash, gen, rseq, state, fl};
    return;
  }
  if (b.gen == gen && b.el == el && (b.flags & 1u) == def) {
    if (state == WpFrontier && (b.state == WpPass || b.state == WpFail) && width_proof_live(b, gen)) return;
    b = {el, next, chain_hash, gen, rseq, state, fl};
    return;
  }
  if (a.gen != gen) {
    a = {el, next, chain_hash, gen, rseq, state, fl};
  } else if (b.gen != gen) {
    b = {el, next, chain_hash, gen, rseq, state, fl};
  } else {
    b = a;
    a = {el, next, chain_hash, gen, rseq, state, fl};
  }
}

// Whether block children of flow container e inherit an assigned-width rejection guarantee
// (an ancestor's forced width makes GutterWidthProof reject auto-width block descendants).
static IW_INLINE bool flow_assigns_width(const LayoutStyle& s, const Key& k, bool button, bool synthetic) {
  if (synthetic) return false;
  if (k.kw >= 0) return s.display != Display::Block || button || s.width.kind == LenKind::Auto;
  return (k.flags & KAssignedBlockWidth) && !button && s.display == Display::Block && s.width.kind == LenKind::Auto &&
         (k.flags & KFill);
}

static IW_NOINLINE bool assigned_width_revalidate_slow(const Element* e) {
  if (wp.gen != wp.start_gen) return false;
  for (const Element* p = e->parent; p; p = p->parent) {
    const LayoutStyle& ps = ls(p);
    if (ps.display == Display::Contents) continue;
    if (ps.display != Display::Block || is_leaf(p) || p->tag == Tag::Button) return true;
    if (ps.position != Position::Static && ps.position != Position::Relative) return true;
    if (ps.width.kind != LenKind::Auto && ps.width.kind != LenKind::Fixed) return true;
    if (!(ps.min_width.kind == LenKind::Auto || ps.min_width.kind == LenKind::Fixed) ||
        !(ps.max_width.kind == LenKind::None || ps.max_width.kind == LenKind::Fixed))
      return true;
    bool def = px(ps.width) && (ps.min_width.kind == LenKind::Auto || px(ps.min_width)) &&
               (ps.max_width.kind == LenKind::None || px(ps.max_width));
    const Element* bp = box_parent(p);
    if (bp && ls(bp).display != Display::Block) return true;
    if (def) return false;
  }
  return false;
}

static IW_INLINE bool assigned_width_still_valid(const Element* e) {
  if (IW_LIKELY(wp.resized_seq == 0 && wp.gen == wp.start_gen)) return true;
  return assigned_width_revalidate_slow(e);
}

// Prove the width comes from outside: in-flow blocks in block parents up to a definite width or
// the root. One DOM node per step, including display:contents wrappers, so a row can reject early.
// Shared ancestors are cached per layout pass; skip_cache excludes the leaf scroller itself so
// sibling scrollers do not evict shared ancestors.
struct GutterWidthProof {
  static constexpr u32 kTrailCap = kMaxElementDepth + 1;
  const Element* next;
  const Element* skip_cache = nullptr;
  u32 trail_len = 0;
  bool definite = false;
  bool failed = false;
  bool committed = false;
  bool trail_overflow = false;

  IW_INLINE GutterWidthProof(const Element* start, const Element* skip = nullptr) : next(start), skip_cache(skip) {}

  IW_INLINE ~GutterWidthProof() {
    if (IW_UNLIKELY(trail_len > 0 && !committed && !failed && next && !trail_overflow)) commit_frontier();
  }

  void record_node(const Element* el, bool def, u64 seg_hash) {
    if (el == skip_cache) return;
    if (trail_len < kTrailCap) wp.trail[trail_len++] = {el, seg_hash, def};
    else
      trail_overflow = true;
  }

  IW_NOINLINE void commit_result(bool ok, const Element* end, u64 base_hash) {
    committed = true;
    if (trail_len == 0 || trail_overflow) return;
    u8 state = ok ? WpPass : WpFail;
    u64 h = base_hash;
    for (u32 i = trail_len; i > 0; --i) {
      const WidthProofTrailNode& n = wp.trail[i - 1];
      h += n.seg_hash;
      width_proof_put(n.el, n.definite, state, end, h, false);
    }
  }

  IW_NOINLINE void commit_frontier() {
    committed = true;
    u64 h = 0;
    for (u32 i = trail_len; i > 0; --i) h += wp.trail[i - 1].seg_hash;
    if (trail_len > 1) {
      const WidthProofTrailNode& last = wp.trail[trail_len - 1];
      width_proof_put(last.el, last.definite, WpFrontier, next, last.seg_hash, definite);
    }
    const WidthProofTrailNode& anchor = wp.trail[0];
    width_proof_put(anchor.el, anchor.definite, WpFrontier, next, h, definite);
  }

  IW_NOINLINE bool step() {
    while (next) {
      if (next == skip_cache) break;
      const WidthProofEntry* hit = width_proof_get(next, definite);
      if (!hit) break;
      if (hit->state == WpFail) {
        failed = true;
        commit_result(false, hit->next, hit->chain_hash);
        return false;
      }
      if (hit->state == WpPass) {
        next = nullptr;
        commit_result(true, hit->next, hit->chain_hash);
        return true;
      }
      record_node(next, definite, hit->chain_hash);
      next = hit->next;
      definite = (hit->flags & 2u) != 0;
    }
    if (!next) {
      commit_result(true, nullptr, 0);
      return true;
    }
#ifdef IW_TEST_GUTTER_WIDTH_CHECK
    IW_TEST_GUTTER_WIDTH_CHECK();
#endif
    const Element* a = next;
    bool entry_def = definite;
    record_node(a, entry_def, style_term(a));
    const LayoutStyle& as = ls(a);
    if (as.display != Display::Contents) {
      if (as.display != Display::Block || is_leaf(a) || a->tag == Tag::Button) {
        failed = true;
        commit_result(false, a, 0);
        return false;
      }
      if (as.position != Position::Static && as.position != Position::Relative) {
        failed = true;
        commit_result(false, a, 0);
        return false;
      }
      if (as.width.kind != LenKind::Auto && as.width.kind != LenKind::Fixed) {
        failed = true;
        commit_result(false, a, 0);
        return false;
      }
      if (!(as.min_width.kind == LenKind::Auto || as.min_width.kind == LenKind::Fixed) ||
          !(as.max_width.kind == LenKind::None || as.max_width.kind == LenKind::Fixed)) {
        failed = true;
        commit_result(false, a, 0);
        return false;
      }
      definite = px(as.width) && (as.min_width.kind == LenKind::Auto || px(as.min_width)) &&
                 (as.max_width.kind == LenKind::None || px(as.max_width));
    }
    next = a->parent;
    if (next && ls(next).display != Display::Contents) {
      // Even a definite width must belong to a block parent, past any boxless wrappers.
      if (ls(next).display != Display::Block) {
        failed = true;
        commit_result(false, next, style_term(next));
        return false;
      }
      if (definite) {
        const Element* stop = next;
        next = nullptr;
        commit_result(true, stop, style_term(stop));
        return true;
      }
    }
    if (!next) commit_result(true, nullptr, 0);
    return true;
  }
};

// The whole proof at once: no max-content, min-content or shrink-to-fit box can read e's content.
static IW_NOINLINE bool width_from_outside(const Element* e) {
  if (IW_UNLIKELY(wp.flags & WpInvalidated)) reset_width_proofs();
  GutterWidthProof proof{e, e};
  while (proof.next)
    if (!proof.step()) return false;
  return true;
}

// Whether a first gutter solve may start with the right gutter: a whitelist of one shape whose
// content overflows its scrollport vertically at any width and never horizontally, so a solve from
// scratch adds the right gutter alone after one pass. Anything else takes that general path.
// - The scroller: an in-flow (static or relative) block whose width does not depend on intrinsic
//   sizing, with auto or non-negative px margins, a px height (px or no min and max heights, px
//   padding). Its width fills a known available space or is a border-box px width
//   (px or no min and max widths); adding the gutter must not grow that border box.
// - Its children: display none, or empty static blocks without scrolling, aspect-ratio, width or
//   horizontal margins, padding and borders, with a px height (px or no min and max heights) and
//   non-negative px vertical margins and padding. Their heights alone pass the scrollport.
static bool proven_overflow_y(const Element* e, const LayoutStyle& s, const Key* key) {
  if (!px(s.height) || !e->first || s.display != Display::Block || is_leaf(e) || e->tag == Tag::Button || s.aspect_ratio != 0)
    return false;
  if (s.position != Position::Static && s.position != Position::Relative) return false;
  for (u32 i = 0; i < 4; i++)
    if (!(s.margin[i].kind == LenKind::Auto || px_at_least(s.margin[i], 0))) return false;
  if (!(s.min_height.kind == LenKind::Auto || px(s.min_height)) ||
      !(s.max_height.kind == LenKind::None || px(s.max_height)) || !px_at_least(s.padding[SideTop], 0) ||
      !px_at_least(s.padding[SideBottom], 0) || !px_at_least(s.padding[SideLeft], 0) || !px_at_least(s.padding[SideRight], 0))
    return false;
  f32 w;
  if (s.width.kind == LenKind::Auto) {
    if (!key || !(key->flags & KFill) || key->aw < 0 || s.min_width.kind != LenKind::Auto || s.max_width.kind != LenKind::None)
      return false;
    w = key->aw - (margin(s.margin[SideLeft], 0) + margin(s.margin[SideRight], 0));
  } else {
    if (!px(s.width) || s.box_sizing != BoxSizing::BorderBox || !(s.min_width.kind == LenKind::Auto || px(s.min_width)) ||
        !(s.max_width.kind == LenKind::None || px(s.max_width)))
      return false;
    w = s.width.px;
    if (px(s.max_width)) w = min(w, s.max_width.px);
    if (px(s.min_width)) w = max(w, s.min_width.px);
  }
  f32 in[4];
  scrollport_insets(e, s, GutterRight, in);
  if (w < (s.padding[SideLeft].px + in[SideLeft]) + (s.padding[SideRight].px + in[SideRight])) return false;
  if (IW_UNLIKELY(wp.flags & WpInvalidated)) reset_width_proofs();
  // Auto-width blocks below a forced-width rejection root (such as a stretched flex/grid block
  // or blockified inline item) cannot finish the width proof before reaching that ancestor.
  if (s.width.kind == LenKind::Auto) {
    if ((key->flags & KAssignedBlockWidth) && assigned_width_still_valid(e)) return false;
    // Also honor a current-generation WpFail cached directly on the immediate parent (for
    // example after a mid-layout invalidation inside a stretched scope or a prior sibling proof).
    if (IW_UNLIKELY(wp.flags & WpHasEntries) && e->parent && width_proof_parent_failed(e->parent)) return false;
  }
  f32 h = s.height.px;
  if (px(s.max_height)) h = min(h, s.max_height.px);
  if (px(s.min_height)) h = max(h, s.min_height.px);
  f32 pby = s.padding[SideTop].px + s.padding[SideBottom].px + s.border[SideTop] + s.border[SideBottom];
  if (s.box_sizing == BoxSizing::BorderBox) h -= pby;
  h = max(h, 0.0f);
  f32 sum = 0;
  const Style* checked = nullptr;
  GutterWidthProof width{e, e};
  // When the block fills available width and its intrinsic width wasn't queried, let the rows
  // overflow before walking shared ancestors. For other keys a cheap width rejection can stop
  // a long row scan. Neither hint proves eligibility: a seed still requires the whole chain.
  bool fills = key && (key->flags & KFill) && !(e->layout_cache->flags & CIntrinsic);
  f32 width_after = fills ? h + kSlack : -1.f;
  for (const Element* ch = e->first; ch; ch = ch->next) {
    for (u32 i = 0; width.next && ch != e->last && sum > width_after && i < 2; ++i)
      if (!width.step()) return false;
#ifdef IW_TEST_GUTTER_ROW_INSPECTION
    IW_TEST_GUTTER_ROW_INSPECTION();
#endif
    const LayoutStyle& cs = ls(ch);
    if (cs.display == Display::None) continue;
    if (ch->first || is_leaf(ch)) return false;
    if (ch->style != checked) {
      if (cs.display != Display::Block || ch->tag == Tag::Button || cs.position != Position::Static || scroller(cs) ||
          cs.aspect_ratio != 0 || cs.width.kind != LenKind::Auto || cs.min_width.kind != LenKind::Auto ||
          cs.max_width.kind != LenKind::None || !px(cs.height) || !(cs.min_height.kind == LenKind::Auto || px(cs.min_height)) ||
          !(cs.max_height.kind == LenKind::None || px(cs.max_height)) || cs.border[SideLeft] != 0 || cs.border[SideRight] != 0)
        return false;
      for (u32 i = 0; i < 4; i++) {
        if (!px_at_least(cs.margin[i], 0) || !px_at_least(cs.padding[i], 0)) return false;
        if ((i == SideLeft || i == SideRight) && (cs.margin[i].px != 0 || cs.padding[i].px != 0)) return false;
      }
      checked = ch->style;
    }
    f32 own = cs.height.px;
    if (px(cs.max_height)) own = min(own, cs.max_height.px);
    if (px(cs.min_height)) own = max(own, cs.min_height.px);
    sum += max(own, 0.0f);
  }
  if (!(sum > h + kSlack)) return false;
  while (width.next)
    if (!width.step()) return false;
  return true;
}

// A dirty or rekeyed container with optional gutters joins this layout's gutter solve, once. It
// speculates: it lays out with the gutters its last solve ended with, and solve_auto_gutters
// changes them only when the overflow state flips. Its first solve starts with the right gutter
// only when proven_overflow_y (a solve from scratch adds it after one pass), else without; a pinned
// one starts without them, like a layout from scratch. Returns true when its gutters changed (its
// cached results are dropped).
static bool begin_auto(Element* e, LayoutCache* c, const Key* key) {
  // Only a performed box acquires a slot. Placement and invalidation can revisit a flattened child.
  LayoutScrollState* x = key ? cache_scroll(c) : existing_scroll(c);
  if (!x || (x->gutter_solve & GsSolving)) return false;
  const LayoutStyle& s = ls(e);
  u8 opt = optional_sides(e, s), was = e->gutters;
  if ((x->gutter_solve & GsPinned) || !(x->gutter_solve & GsDecided)) e->gutters &= (u8)~opt;
  if (!(x->gutter_solve & GsDecided) && (opt & GutterRight) && proven_overflow_y(e, s, key)) e->gutters |= GutterRight;
  x->gutter_solve = (u8)((x->gutter_solve & (GsPinned | GsDecided)) | GsSolving);
  x->gutters_added = 0;
  g.solving++;
  queue_scroll(e);
  if (e->gutters == was) return false;
  cache_clear(c);
  return true;
}

// ------------------------------------------------------------------------------------------
// Box model

struct Box {
  f32 m[4] = {}, p[4] = {}, b[4] = {};
  u8 mauto = 0;  // 1 << Side for auto margins (their m is 0)
  f32 pbl() const { return p[SideLeft] + b[SideLeft]; }
  f32 pbr() const { return p[SideRight] + b[SideRight]; }
  f32 pbt() const { return p[SideTop] + b[SideTop]; }
  f32 pbb() const { return p[SideBottom] + b[SideBottom]; }
  f32 pbx() const { return pbl() + pbr(); }
  f32 pby() const { return pbt() + pbb(); }
  f32 mx() const { return m[SideLeft] + m[SideRight]; }
  f32 my() const { return m[SideTop] + m[SideBottom]; }
};

// Margins and padding resolve against the containing block's width (pw), 0 when indefinite.
static Box resolve_box(const LayoutStyle& s, f32 pw) {
  Box bx;
  f32 basis = pw > 0 ? pw : 0;
  for (u32 i = 0; i < 4; i++) {
    Length m = s.margin[i];
    if (m.kind == LenKind::Auto) bx.mauto |= (u8)(1u << i);
    else if (m.kind == LenKind::Fixed) bx.m[i] = resolve(m, basis);
    bx.p[i] = max(0.0f, resolve(s.padding[i], basis));
    bx.b[i] = s.border[i];
  }
  return bx;
}

// The sides where a scroll container reserves scrollbar gutters (Gutter bits): Stable and Both ones
// follow its style; Auto ones are those settle_scrolls chose (kept in Element::gutters), and always
// those of overflow: scroll axes. Right and left gutters hold the vertical scrollbar.
static IW_INLINE u8 gutter_sides(const Element* e, const LayoutStyle& s) {
  ScrollbarGutter m = gutter_mode(e);
  if (m == ScrollbarGutter::Overlay) return 0;
  bool y = e->style->scrollbar->gutter_size(1) > 0, x = e->style->scrollbar->gutter_size(0) > 0;
  u8 g = 0;
  if (m == ScrollbarGutter::Auto) {
    if (y && (s.overflow_y == Overflow::Scroll || (s.overflow_y == Overflow::Auto && (e->gutters & GutterRight))))
      g |= GutterRight;
    if (x && (s.overflow_x == Overflow::Scroll || (s.overflow_x == Overflow::Auto && (e->gutters & GutterBottom))))
      g |= GutterBottom;
    return g;
  }
  bool both = m == ScrollbarGutter::Both;
  if (y && scrolls(s.overflow_y)) g |= GutterRight | (both ? GutterLeft : 0);
  if (x && scrolls(s.overflow_x)) g |= GutterBottom | (both ? GutterTop : 0);
  return g;
}

// Borders plus reserved gutters per side: what lies between the border box and the scrollport.
static IW_INLINE void inner_edges(const Element* e, const LayoutStyle& s, f32 out[4]) {
  scrollport_insets(e, s, gutter_sides(e, s), out);
}

// Gutters lay out like borders inside the border.
static IW_NOINLINE void add_gutters(const Element* e, Box& bx) { inner_edges(e, ls(e), bx.b); }

// Keep grid membership validation out of every inlined cached-box read.
static IW_NOINLINE Box collapsed_box(const Element* e, LayoutCache* c, f32 pw) {
  Box bx = resolve_box(ls(e), pw);
  if (validate_collapsed_box(c, e)) {
    memcpy(bx.b, e->table_layout()->collapsed_widths, sizeof bx.b);
    if (is_table(ls(e).display)) memset(bx.p, 0, sizeof bx.p);
  }
  return bx;
}

// The style's box plus the gutters a scroll container reserves in this layout.
static IW_INLINE Box gutter_box(const Element* e, f32 pw) {
  Box bx = resolve_box(ls(e), pw);
  if (gutter_mode(e) != ScrollbarGutter::Overlay) add_gutters(e, bx);
  return bx;
}

// run() already validated the element's style and grid membership in cache_for(). Percentages,
// collapsed edges and reserved gutters can depend on this layout.
static IW_INLINE Box styled_box(const Element* e, LayoutCache* c, f32 pw) {
  if (!(c->flags & CCollapsed) && !(c->sflags & (SfPctBox | SfGutters))) {
    Box bx;
    memcpy(bx.m, c->box, sizeof bx.m);
    memcpy(bx.p, c->box + 4, sizeof bx.p);
    memcpy(bx.b, c->box + 8, sizeof bx.b);
    bx.mauto = c->box_auto;
    return bx;
  }
  if (IW_UNLIKELY(c->flags & CCollapsed)) return collapsed_box(e, c, pw);
  return gutter_box(e, pw);
}

static IW_INLINE Box box_of(const Element* e, f32 pw) {
  LayoutCache* c = e->layout_cache;
  if (c && c->style == e->style && c->style_gen == style_generation() && (c->flags & CStyled))
    return styled_box(e, c, pw);
  if (c && IW_UNLIKELY(c->flags & CCollapsed)) return collapsed_box(e, c, pw);
  return gutter_box(e, pw);
}

// Border-box size of a length property (box-sizing applied), -1 when it is not a definite length
// (auto, a keyword, or a percentage of an indefinite basis).
static IW_INLINE f32 fixed_size(Length l, f32 basis, BoxSizing bs, f32 pb) {
  if (l.kind != LenKind::Fixed || (l.pct != 0 && basis < 0)) return -1;
  f32 v = resolve(l, basis);
  if (bs == BoxSizing::ContentBox) v += pb;
  return max(v, pb);
}

struct MinMax {
  f32 min = 0, max = 0;
};
static MinMax content_widths(Element* e);

// min-width and max-width as border-box sizes. Percentages of an indefinite basis are cyclic: a
// min resolves against zero, a max is ignored.
static f32 min_width_of(Element* e, const LayoutStyle& s, f32 basis, f32 pb) {
  Length l = s.min_width;
  switch (l.kind) {
    case LenKind::Fixed: {
      f32 v = resolve(l, basis < 0 ? 0 : basis);
      return max(v + (s.box_sizing == BoxSizing::ContentBox ? pb : 0), 0.0f);
    }
    case LenKind::MinContent: return content_widths(e).min + pb;
    case LenKind::MaxContent: return content_widths(e).max + pb;
    case LenKind::FitContent: return content_widths(e).min + pb;
    default: return 0;
  }
}
static f32 max_width_of(Element* e, const LayoutStyle& s, f32 basis, f32 pb) {
  Length l = s.max_width;
  switch (l.kind) {
    case LenKind::Fixed: return l.pct != 0 && basis < 0 ? kInf : fixed_size(l, basis, s.box_sizing, pb);
    case LenKind::MinContent: return content_widths(e).min + pb;
    case LenKind::MaxContent:
    case LenKind::FitContent: return content_widths(e).max + pb;
    default: return kInf;
  }
}
static IW_INLINE f32 clamp_width(Element* e, const LayoutStyle& s, f32 basis, f32 pb, f32 w) {
  if (s.max_width.kind != LenKind::None) w = min(w, max_width_of(e, s, basis, pb));
  if (s.min_width.kind != LenKind::Auto) w = max(w, min_width_of(e, s, basis, pb));
  return max(w, pb);
}
// Heights: content keywords in min-height and max-height behave as auto and none.
static IW_INLINE f32 min_height_of(const LayoutStyle& s, f32 basis, f32 pb) {
  Length l = s.min_height;
  if (l.kind != LenKind::Fixed) return 0;
  f32 v = resolve(l, basis < 0 ? 0 : basis);
  return max(v + (s.box_sizing == BoxSizing::ContentBox ? pb : 0), 0.0f);
}
static IW_INLINE f32 max_height_of(const LayoutStyle& s, f32 basis, f32 pb) {
  Length l = s.max_height;
  if (l.kind != LenKind::Fixed || (l.pct != 0 && basis < 0)) return kInf;
  return fixed_size(l, basis, s.box_sizing, pb);
}
static IW_INLINE f32 clamp_height(const LayoutStyle& s, f32 basis, f32 pb, f32 h) {
  if (s.max_height.kind == LenKind::Fixed) h = min(h, max_height_of(s, basis, pb));
  if (s.min_height.kind == LenKind::Fixed) h = max(h, min_height_of(s, basis, pb));
  return max(h, pb);
}

static IW_INLINE f32 clamp_height(const LayoutStyle& s, const Key& k, f32 pb, f32 h) {
  return k.flags & KAutoHeight ? max(h, pb) : clamp_height(s, k.ph, pb, h);
}

// aspect-ratio applies to the box-sizing box.
static IW_INLINE f32 ratio_h(const LayoutStyle& s, const Box& bx, f32 w) {
  if (s.box_sizing == BoxSizing::BorderBox) return max(w / s.aspect_ratio, bx.pby());
  return max(w - bx.pbx(), 0.0f) / s.aspect_ratio + bx.pby();
}
static IW_INLINE f32 ratio_w(const LayoutStyle& s, const Box& bx, f32 h) {
  if (s.box_sizing == BoxSizing::BorderBox) return max(h * s.aspect_ratio, bx.pbx());
  return max(h - bx.pby(), 0.0f) * s.aspect_ratio + bx.pbx();
}

// Fit-content: the available size clamped between the min-content and max-content sizes.
static IW_INLINE f32 fit(MinMax c, f32 avail) { return min(c.max, max(c.min, avail)); }

static f32 height_spec(const LayoutStyle& s, const Key& k, const Box& bx) {
  if (k.flags & KAutoHeight) return -1;
  return fixed_size(s.height, k.ph, s.box_sizing, bx.pby());
}

// The used border-box width of a box for a key: forced by the parent, from width (or the
// aspect-ratio and a definite height), else auto: filling the available space or fitting the
// content (sizing under min-content / max-content constraints takes those sizes). Clamped by
// min-width and max-width.
static f32 used_width(Element* e, const LayoutStyle& s, const Key& k, const Box& bx) {
  if (k.kw >= 0) return k.kw;
  f32 pb = bx.pbx();
  f32 w = fixed_size(s.width, k.pw, s.box_sizing, pb);
  if (w < 0) {
    switch (s.width.kind) {
      case LenKind::MinContent: w = content_widths(e).min + pb; break;
      case LenKind::MaxContent: w = content_widths(e).max + pb; break;
      default: break;
    }
  }
  if (w < 0 && s.aspect_ratio > 0) {
    f32 h = k.kh >= 0 ? k.kh : height_spec(s, k, bx);
    if (h >= 0) w = ratio_w(s, bx, clamp_height(s, k.ph, bx.pby(), h));
  }
  if (w < 0) {
    if (k.aw >= 0) {
      f32 avail = k.aw - bx.mx();
      if ((k.flags & KFill) && s.width.kind != LenKind::FitContent) {
        w = avail;
      } else {
        MinMax c = content_widths(e);
        w = fit({c.min + pb, c.max + pb}, avail);
      }
    } else {
      MinMax c = content_widths(e);
      w = (k.aw == kMinContent ? c.min : c.max) + pb;
    }
  }
  return clamp_width(e, s, k.pw, pb, w);
}

// The border-box height when it does not depend on the content: forced, a definite height, or
// derived from the width through aspect-ratio. -1 otherwise.
static f32 definite_height(const LayoutStyle& s, const Key& k, const Box& bx, f32 w) {
  if (k.kh >= 0) return k.kh;
  f32 h = height_spec(s, k, bx);
  if (h < 0 && s.aspect_ratio > 0 && s.height.kind == LenKind::Auto && !(k.flags & KAutoHeight)) h = ratio_h(s, bx, w);
  if (h < 0) return -1;
  return clamp_height(s, k.ph, bx.pby(), h);
}

// The final border-box height from the content height (content box).
static f32 final_height(const LayoutStyle& s, const Key& k, const Box& bx, f32 w, f32 content_h) {
  f32 pb = bx.pby();
  f32 hd = definite_height(s, k, bx, w);
  if (k.flags & KAutoHeight && k.kh < 0) return content_h + pb;
  if (hd < 0) return clamp_height(s, k.ph, pb, content_h + pb);
  // A box sized by aspect-ratio grows to fit its content (automatic minimum size), unless it scrolls.
  if (k.kh < 0 && s.height.kind == LenKind::Auto && s.aspect_ratio > 0 && s.min_height.kind == LenKind::Auto &&
      !scroller(s))
    hd = max(hd, min(content_h + pb, max_height_of(s, k.ph, pb)));
  return hd;
}

// Relative positioning offset: left wins over right, top over bottom. Percentages of an
// indefinite height count as auto.
static V2 relative_offset(const LayoutStyle& s, f32 cbw, f32 cbh) {
  if (s.position != Position::Relative) return {};
  V2 o;
  Length l = s.inset[SideLeft], r = s.inset[SideRight], t = s.inset[SideTop], b = s.inset[SideBottom];
  f32 bw = cbw < 0 ? 0 : cbw;
  if (l.kind == LenKind::Fixed) o.x = resolve(l, bw);
  else if (r.kind == LenKind::Fixed) o.x = -resolve(r, bw);
  if (t.kind == LenKind::Fixed && (t.pct == 0 || cbh >= 0)) o.y = resolve(t, cbh < 0 ? 0 : cbh);
  else if (b.kind == LenKind::Fixed && (b.pct == 0 || cbh >= 0)) o.y = -resolve(b, cbh < 0 ? 0 : cbh);
  return o;
}

// Collapsible margins: the largest positive and the most negative margin of a set.
struct MarginSet {
  f32 pos = 0, neg = 0;
  void add(f32 m) {
    if (m > pos) pos = m;
    if (m < neg) neg = m;
  }
  void add(MarginSet o) {
    pos = max(pos, o.pos);
    neg = min(neg, o.neg);
  }
  f32 value() const { return pos + neg; }
};

// ------------------------------------------------------------------------------------------
// Layout entry points (defined below)

static Result measure(Element* e, Key k);
static Result perform(Element* e, Key k);
static Result run(Element* e, const Key& k);
static void push_oof(Element* e);

static Result refresh(Element* e, LayoutCache* c);
static void number_items(Element* e, Element* const* kids, u32 n);
static void hide_marker(Element* e);
static Rect text_extent(Element* e, LayoutCache* c, const Key& k, const Result& r);
static Rect textarea_extent(Element* e, LayoutCache* c, const Key& k, const Result& r);
static void finish(Element* e, LayoutCache* c, const Result& r, u32 since, Rect own, bool scan = true);
static void collect_oof(Element* e, bool fixed_only);
static void finish_overflow(Element* e, LayoutCache* c, const LayoutStyle& s, const Result& r, Rect ov);
static Result leaf_layout(Element* e, const LayoutStyle& s, const Key& k);
struct Kids;
template<bool Button> static IW_INLINE Result flow_layout(Element* e, const LayoutStyle& s, const Key& k);
static Result flex_layout(Element* e, const LayoutStyle& s, const Key& k);
static Result grid_layout(Element* e, const LayoutStyle& s, const Key& k);
static Result table_layout(Element* e, const LayoutStyle& s, const Key& k);
static MinMax leaf_widths(Element* e, LayoutCache* c);
static MinMax flow_widths(Element* e, const Kids* run = nullptr);
static MinMax flex_widths(Element* e);
static MinMax grid_widths(Element* e);
static MinMax table_widths(Element* e, const Kids* run = nullptr);

// The most lines LayoutCache counts (16 bits): a text of 70,000 lines counts as 65,535 (the
// measure_text contract, layout.h).
constexpr u32 kMaxTextLines = 65535;

// Content box of a text leaf, measured once per distinct width (and never again for widths that fit
// the max-content width, where the text is a single line). The lines of a max-content hit are only
// counted for trimmed text (leaf_widths), the one reader.
static MeasuredText text_size(Element* e, LayoutCache* c, f32 w) {
  if (w >= 0 && (c->flags & CTextMax) && w + kSlack >= c->cmax)
    return {{c->cmax, c->text_max_h}, c->text_bl, c->text_max_lines};
  if (w >= 0 && w == c->text_w) return {c->text_sz, c->text_bl, c->text_lines};
  if (!g.ctx->measure_text) return {};
  g.st.text_measures++;
  MeasuredText m = g.ctx->measure_text(e, w);
  m.lines = min(m.lines, kMaxTextLines);  // as the cache answers later: 70,000 lines give 65,535 both times
  if (w >= 0) {
    IW_ASSERT((c->text_w < 0 && !(c->flags & CTextMax)) || m.baseline == c->text_bl);
    c->text_w = w;
    c->text_sz = m.size;
    c->text_bl = m.baseline;
    c->text_lines = (u16)m.lines;
  }
  // A copy: m itself (the memory measure_text writes) made the result memory on every path, so
  // leaf_layout's cache hits (20,002 a frame in layout_full_list_10k) stored the width, height and
  // baseline to the stack and read 8 bytes of them back.
  return {m.size, m.baseline, m.lines};
}

// Normalizes a key so that constraints the element cannot observe do not split its caches.
static IW_INLINE void normalize(const Element* e, const LayoutCache* c, Key& k) {
  const LayoutStyle& s = ls(e);
  if (!(c->sflags & SfPctW)) k.pw = 0;
  if (!(c->sflags & SfPctH)) k.ph = 0;
  if (k.kw < 0 && c->fixed_w >= 0) k.kw = c->fixed_w;
  if (k.kh < 0 && c->fixed_h >= 0 && !(k.flags & KAutoHeight)) k.kh = c->fixed_h;
  if (k.kw >= 0) {
    k.aw = 0;
    k.flags &= ~(u32)KFill;
  }
  if (is_leaf(e) || is_flex(s.display) || is_grid(s.display)) k.flags &= ~(u32)KIndependent;
}

static Result perform_key(Element* e, LayoutCache* c, const Key& k);

static IW_INLINE LayoutCache* visit(Element* e) {
#ifdef IW_TEST_LAYOUT_VISIT
  IW_TEST_LAYOUT_VISIT(e);
#endif
  g.st.visits++;
  return cache_for(e);
}

// The element's size and baselines for a key. A miss lays the element out for real (positions
// included): most measured keys are also the final ones, which then hit.
static Result measure(Element* e, Key k) {
  LayoutCache* c = visit(e);
  normalize(e, c, k);
  if ((c->flags & CFinal) && !key_eq(c->final.key, k)) c->flags |= CMultiKey;
  if (!(e->dirty & (DirtyLayout | DirtyLayoutBelow))) {
    if ((c->flags & CFinal) && key_eq(c->final.key, k)) {
      g.st.hits++;
      return c->final.r;
    }
    for (u32 i = 0; i < c->nslot; i++) {
      const Entry& en = cache_slot(c, i);
      if (key_eq(en.key, k)) {
        g.st.hits++;
        return en.r;
      }
    }
  }
  // Dirty descendants (above a boundary) are brought up to date by laying the element out.
  Result r = perform_key(e, c, k);
  if (c->nslot < kSlots) c->nslot++;
  if (c->next_slot) cache_ext(c);
  cache_slot(c, c->next_slot) = {k, r};
  c->next_slot = (u8)((c->next_slot + 1) % kSlots);
  return r;
}

// Lays the element out for a key: sizes and the positions of everything inside.
static Result perform(Element* e, Key k) {
  LayoutCache* c = visit(e);
  normalize(e, c, k);
  return perform_key(e, c, k);
}

static Result perform_key(Element* e, LayoutCache* c, const Key& k) {
  u16 d = e->dirty & (DirtyLayout | DirtyLayoutBelow);
  if ((c->flags & CFinal) && !key_eq(c->final.key, k)) c->flags |= CMultiKey;
  if ((c->sflags & SfGutters) && optional_gutters(e) && (d || !(c->flags & CFinal) || !key_eq(c->final.key, k))) {
    // With results cached, its parents may have measured it with the old gutters: they lay out again.
    bool cached = (c->flags & (CFinal | CIntrinsic | CTextMax)) || c->nslot;
    if (begin_auto(e, c, &k) && cached) c->ext->scroll->gutter_solve |= GsRemeasure;
  }
  if ((c->flags & CFinal) && key_eq(c->final.key, k)) {
    if (!d) {
      g.st.hits++;
      if (c->oof_below) collect_oof(e, is_positioned(ls(e)));
      return c->final.r;
    }
    if (!(d & DirtyLayout)) {
      if (IW_UNLIKELY(c->final.key.flags != k.flags)) c->final.key.flags = k.flags;
      return refresh(e, c);
    }
  }
  u32 since = g.seq;
  Result r;
  bool done = false;
  if (!e->first && !d) {
    // Nothing to position: a measured result for the same key is final.
    for (u32 i = 0; i < c->nslot; i++) {
      if (key_eq(cache_slot(c, i).key, k)) {
        g.st.hits++;
        r = cache_slot(c, i).r;
        done = true;
        break;
      }
    }
  }
  Rect own = {};
  if (!done) {
    // Results measured before a change behind a relayout boundary can be stale (collapsing margins,
    // baselines and auto heights can still move): only this run's results are kept.
    if (d) c->nslot = c->next_slot = 0;
    r = run(e, k);
    g.rekeyed = false;
    if (is_leaf(e)) own = c->overflow;
  } else if (e->tag == Tag::Text) {
    own = text_extent(e, c, k, r);
  } else if (e->tag == Tag::TextArea && g.ctx->measure_text) {
    own = textarea_extent(e, c, k, r);
  }
  observe_padding_basis(e, c, k.pw);
  observe_query_inputs(e, c, k.pw);
  c->final.key = k;
  finish(e, c, r, since, own);
  return r;
}

static Result run(Element* e, const Key& k) {
  g.st.runs++;
  if (IW_UNLIKELY(e->anonymous_grid)) {
    IW_TEST_TABLE_LAYOUT_PATH();
    e->anonymous_grid = false;
    auto* data = e->table_layout();
    if (data && data->runs && data->runs->active) {
      data->runs->active = 0;
      data->runs->path.clear();
      if (data->runs->scopes.len) data->runs->scopes.clear();
      mark_dirty(e, DirtyPaint | detail::kPaintInk);
    }
  }
  const LayoutStyle& s = ls(e);
  if (IW_UNLIKELY(e->owns_list_marker) && !s.list_item) hide_marker(e);  // no longer a list item
  switch (e->tag) {
    case Tag::Text:
    case Tag::Icon:
    case Tag::Img:
    case Tag::Input:
    case Tag::TextArea: return leaf_layout(e, s, k);
    case Tag::Button:
      if (!is_flex(s.display) && !is_grid(s.display)) return flow_layout<true>(e, s, k);
      break;
    default: break;
  }
  if (is_table(s.display)) return table_layout(e, s, k);
  if (is_flex(s.display)) return flex_layout(e, s, k);
  if (is_grid(s.display)) return grid_layout(e, s, k);
  return flow_layout<false>(e, s, k);
}
static IW_INLINE void own_margins(Result& r, const Box& bx) {
  MarginSet t, b;
  t.add(bx.m[SideTop]);
  b.add(bx.m[SideBottom]);
  r.mt_pos = t.pos, r.mt_neg = t.neg, r.mb_pos = b.pos, r.mb_neg = b.neg;
}

static IW_INLINE void mark_baseline_read(Element* e) {
  if (e->layout_cache) e->layout_cache->flags |= CBaselineRead;
}

// ------------------------------------------------------------------------------------------
// Children

struct Kids {
  Element** v = nullptr;
  u32 n = 0;
  bool table_parts = false;
};

static u32 count_boxes(const Element* e) {
  u32 n = 0;
  for (const Element* c = e->first; c; c = c->next) {
    Display d = ls(c).display;
    if (d == Display::Contents) n += count_boxes(c);
    else if (d != Display::None) n++;
  }
  return n;
}

// Children whose layout depends on their parent's height being definite.
static IW_INLINE bool pct_height(const LayoutStyle& s) {
  return pct(s.height) || pct(s.min_height) || pct(s.max_height) ||
         (s.position == Position::Relative && (pct(s.inset[SideTop]) || pct(s.inset[SideBottom])));
}

static void fill_boxes(Element* e, Kids& out, bool perf, bool* pct_h) {
  for (Element* c = e->first; c; c = c->next) {
    const LayoutStyle& cs = ls(c);
    Display d = cs.display;
    if (d == Display::Contents) {
      if (perf) {
        set_rect(c, {});
        if (c->wraps_grid_run) {
          c->wraps_grid_run = false;
          mark_dirty(c, DirtyPaint | detail::kPaintInk);
        }
        c->dirty &= (u16) ~(DirtyLayout | DirtyLayoutBelow);
      }
      fill_boxes(c, out, perf, pct_h);
    } else if (d == Display::None) {
      if (perf) {
        set_rect(c, {});
        c->dirty &= (u16)~DirtyLayout;  // the subtree keeps its bits until it is shown
        cache_for(c)->flags |= CWasNone;
      }
    } else {
      if (perf && c->layout_cache) c->layout_cache->flags &= (u16)~CBaselineRead;
      if (pct_height(cs)) *pct_h = true;
      if (d >= Display::TableRowGroup && !is_oof(cs)) out.table_parts = true;
      out.v[out.n++] = c;
    }
  }
}

// The box children of e in tree order (display: contents flattened, display: none skipped), in
// the scratch arena.
// When laying out (perf), also records whether a child's size depends on e's height being
// definite (CHeightSensitive), and gives display: none and contents children empty rects.
// One pass over the children unless one is display: contents.
static Kids collect(Element* e, bool perf) {
#ifdef IW_TEST_BOX_COLLECTION
  if (perf) IW_TEST_BOX_COLLECTION(e);
#endif
  Kids k;
  k.v = e->child_count ? arena_array<Element*>(*g.arena, e->child_count) : nullptr;
  bool pct_h = false, flat = false, items = false;
  for (Element* c = e->first; c; c = c->next) {
    const LayoutStyle& cs = ls(c);
    // Ordinary box children never enter the contents/hidden/table-part classification.
    if (IW_UNLIKELY(cs.display >= Display::Contents)) {
      if (cs.display == Display::Contents) {
        flat = true;
        break;
      }
      if (cs.display == Display::None) {
        if (perf) {
          set_rect(c, {});
          c->dirty &= (u16)~DirtyLayout;  // the subtree keeps its bits until it is shown
          cache_for(c)->flags |= CWasNone;
        }
        continue;
      }
      if (cs.display >= Display::TableRowGroup && !is_oof(cs)) k.table_parts = true;
    }
    if (perf && c->layout_cache) c->layout_cache->flags &= (u16)~CBaselineRead;
    if (pct_height(cs)) pct_h = true;
    items |= cs.list_item;
    k.v[k.n++] = c;
  }
  if (flat) {
    u32 n = count_boxes(e);
    k.v = n ? arena_array<Element*>(*g.arena, n) : nullptr;
    k.n = 0;
    pct_h = false;
    fill_boxes(e, k, perf, &pct_h);
    IW_ASSERT(k.n == n);
    items = false;
    for (u32 i = 0; i < k.n; i++) items |= ls(k.v[i]).list_item;
  }
  if (perf) {
    LayoutCache* c = e->layout_cache;
    c->flags = (u16)(pct_h ? c->flags | CHeightSensitive : c->flags & ~CHeightSensitive);
  }
  // Only parents of list items number them: other layouts pay the one OR above. Measuring passes
  // number too, so intrinsic sizes see the current marker texts (an item's number is derived from
  // the tree alone: numbering twice changes nothing).
  if (IW_UNLIKELY(items)) number_items(e, k.v, k.n);
  return k;
}
// A forced height equal to the content height changes nothing for an element whose layout does
// not depend on its height being definite: the key without it is the measured one (a cache hit).
static IW_INLINE f32 drop_height(const Element* e, f32 kh, f32 measured, bool definite = true) {
  return kh == measured && (!definite || !(e->layout_cache->flags & CHeightSensitive)) ? -1 : kh;
}

// Records the static position of an out of flow box (parent's border box coordinates) and queues
// it for its containing block. align: 0 start, 1 center, 2 end, per axis.
static void set_static(Element* e, f32 x, f32 y, u8 ax = 0, u8 ay = 0) {
  LayoutCache* c = cache_for(e);
  LayoutCacheExt* ex = cache_ext(c);
  ex->static_pos = {x, y};
  ex->static_align[0] = ax;
  ex->static_align[1] = ay;
  c->flags &= (u16)~CCbArea;
  push_oof(e);
}

// ------------------------------------------------------------------------------------------
// Leaves: text and replaced elements

static V2 natural_size(Element* e) {
  V2 n = g.ctx->natural_size ? g.ctx->natural_size(e) : V2{};
  const Style& st = style_of(e);
  switch (e->tag) {
    case Tag::Icon:
      if (n.x <= 0) n.x = 24;
      if (n.y <= 0) n.y = 24;
      break;
    case Tag::Input:
    case Tag::TextArea:
      if (st.field_sizing_content && g.ctx->measure_text && n.x <= 0) {
        g.st.text_measures++;
        n.x = g.ctx->measure_text(e, kMaxContent).size.x;
      }
      if (n.x <= 0) n.x = 10 * st.text.size;
      if (n.y <= 0) n.y = st.text.line_height * (e->tag == Tag::TextArea ? 2 : 1);
      break;
    default: break;
  }
  return n;
}

// A text area with field-sizing: content is as tall as its text wrapped at its content width.
static bool grows_with_text(const Element* e) {
  return e->tag == Tag::TextArea && style_of(e).field_sizing_content && g.ctx->measure_text;
}

static f32 text_height_at(Element* e, f32 content_w) {
  g.st.text_measures++;
  return g.ctx->measure_text(e, max(0.0f, content_w)).size.y;
}

// Border-box size of a replaced element: specified sizes win, a single specified size scales the
// other one by the aspect ratio (aspect-ratio, else the natural one; text controls have none), else
// the natural size.
static V2 replaced_size(Element* e, const LayoutStyle& s, const Key& k, const Box& bx) {
  f32 pbx = bx.pbx(), pby = bx.pby();
  f32 w = k.kw >= 0 ? k.kw : fixed_size(s.width, k.pw, s.box_sizing, pbx);
  f32 h = k.kh >= 0 ? k.kh : height_spec(s, k, bx);
  if (w >= 0 && h >= 0) return {w, h};
  V2 n = natural_size(e);
  bool text_control = e->tag == Tag::Input || e->tag == Tag::TextArea;
  f32 ratio = s.aspect_ratio > 0 ? s.aspect_ratio : (!text_control && n.x > 0 && n.y > 0 ? n.x / n.y : 0);
  bool grows = grows_with_text(e);
  if (w < 0 && h < 0) {
    w = n.x + pbx;
    h = n.y + pby;
    if (k.kw < 0) w = clamp_width(e, s, k.pw, pbx, w);
    if (grows) h = text_height_at(e, w - pbx) + pby;
    if (k.kh < 0) h = clamp_height(s, k, pby, h);
    // A clamped width carries the ratio over to the height.
    if (ratio > 0 && w != n.x + pbx) h = clamp_height(s, k, pby, (w - pbx) / ratio + pby);
  } else if (w < 0) {
    w = ratio > 0 ? (h - pby) * ratio + pbx : n.x + pbx;
    if (k.kw < 0) w = clamp_width(e, s, k.pw, pbx, w);
  } else {
    h = grows ? text_height_at(e, w - pbx) + pby : ratio > 0 ? (w - pbx) / ratio + pby : n.y + pby;
    if (k.kh < 0) h = clamp_height(s, k, pby, h);
  }
  return {w, h};
}

// The text of a laid out Text leaf (its content may overflow the box), in its border box coordinates.
static Rect text_extent(Element* e, LayoutCache* c, const Key& k, const Result& r) {
  Box bx = box_of(e, k.pw);
  MeasuredText m = text_size(e, c, max(0.0f, r.w - bx.pbx()));
  return rect_xywh(bx.pbl(), bx.pbt(), m.size.x, m.size.y);
}

// A text area's scrollable overflow: its text wrapped at its content width, and the padding below.
static Rect textarea_extent(Element* e, LayoutCache* c, const Key& k, const Result& r) {
  Box bx = box_of(e, k.pw);
  f32 cw = max(0.0f, r.w - bx.pbx());
  MeasuredText m = text_size(e, c, cw);
  return {bx.pbl(), bx.pbt(), bx.pbl() + cw, bx.pbt() + m.size.y + bx.p[SideBottom]};
}

static MinMax leaf_widths(Element* e, LayoutCache* c) {
  if (e->tag == Tag::Text) {
    MinMax m;
    if (g.ctx->measure_text) {
      g.st.text_measures += 2;
      m.min = g.ctx->measure_text(e, kMinContent).size.x;
      MeasuredText mx = g.ctx->measure_text(e, kMaxContent);
      m.max = mx.size.x;
      IW_ASSERT((c->text_w < 0 && !(c->flags & CTextMax)) || mx.baseline == c->text_bl);
      c->text_max_h = mx.size.y;
      c->text_bl = mx.baseline;
      // The count is read for trimmed text only (trimmed_last), and a text-box-trim change clears
      // CTextMax (layout_inputs_changed): the 20,002 labels of layout_full_list_10k skip it. A style
      // flag, as content_widths has checked the cache's style: reading the style's trim took 5
      // instructions (2 dependent loads), as many as the load, clamp and store it guards, where the
      // flag takes a test and a branch.
      if (IW_UNLIKELY(c->sflags & SfTrimmed)) c->text_max_lines = (u16)min(mx.lines, kMaxTextLines);
      c->flags |= CTextMax;
    }
    return m;
  }
  f32 w = natural_size(e).x;
  return {w, w};
}

// The last baseline of a trimmed text (text-box-trim) at content width cw, first its first: a whole
// number of line heights below the first, one per line shown after it (3 lines of line-height 20px:
// 40px). Where the box ends does not tell how many: at line heights below the glyphs it can end above
// the last baseline or more than a line height below it. Out of line with its count: inline, the
// branch was 44 bytes of cold code (the call takes 22, both with a jump back) in lay::run between
// leaf_layout and the 5 hot loops of flex_layout (layout_full_list_10k), and moved them 48 bytes off
// their 64-byte boundaries.
static IW_NOINLINE f32 trimmed_last(Element* e, LayoutCache* c, f32 cw, f32 first) {
  f32 lh = style_of(e).text.line_height;
  MeasuredText m = text_size(e, c, cw);  // a cache hit: leaf_layout's call had the same width
  if (lh <= 0) return first + max(0.0f, m.size.y - lh);  // line-height normal (0): as untrimmed
  return first + (f32)(m.lines > 1 ? m.lines - 1 : 0) * lh;
}

static Result leaf_layout(Element* e, const LayoutStyle& s, const Key& k) {
  LayoutCache* c = e->layout_cache;
  Box bx = styled_box(e, c, k.pw);
  Result r;
  own_margins(r, bx);
  if (e->tag == Tag::Text) {
    f32 w = used_width(e, s, k, bx);
    f32 cw = max(0.0f, w - bx.pbx());
    MeasuredText m = text_size(e, c, cw);
    // A text run that fits its content (not filling, no width) is as wide as its longest line. Flex
    // rows give their items a width (kw), as to the 2 labels of each row of layout_full_list_10k.
    if (IW_UNLIKELY(k.kw < 0) && !(k.flags & KFill) && s.width.kind == LenKind::Auto && m.size.x < cw)
      w = clamp_width(e, s, k.pw, bx.pbx(), m.size.x + bx.pbx());
    r.w = w;
    // Text wider or taller than its box overflows it.
    c->overflow = rect_xywh(bx.pbl(), bx.pbt(), m.size.x, m.size.y);
    r.first = bx.pbt() + m.baseline;
    if (IW_LIKELY(style_of(e).text_box_trim == TextBoxTrim::None))
      r.last = r.first + max(0.0f, m.size.y - style_of(e).text.line_height);
    else
      r.last = trimmed_last(e, c, cw, r.first);
    // Last, so the text's size and baseline are dead at the call: in lay::run, one store (r.h)
    // follows it.
    r.h = final_height(s, k, bx, w, m.size.y);
    return r;
  }
  V2 sz = replaced_size(e, s, k, bx);
  r.w = sz.x;
  r.h = sz.y;
  r.first = r.last = kNoBaseline;
  if ((e->tag == Tag::Input || e->tag == Tag::TextArea) && g.ctx->font_metrics) {
    // Inputs align by their text's baseline (one line at the top of the content box).
    const TextStyle& ts = style_of(e).text;
    StrutMetrics fm = g.ctx->font_metrics(ts);
    r.first = r.last = bx.pbt() + fm.ascent + (ts.line_height - fm.ascent - fm.descent) * 0.5f;
  }
  c->overflow = e->tag == Tag::TextArea && g.ctx->measure_text ? textarea_extent(e, c, k, r) : Rect{};
  return r;
}

// ------------------------------------------------------------------------------------------
// Intrinsic widths

static MinMax content_widths(Element* e) {
  LayoutCache* c = cache_for(e);
  if (c->flags & CIntrinsic) {
    g.st.intrinsic_hits++;
    return {c->cmin, c->cmax};
  }
  g.st.intrinsic_misses++;
  const LayoutStyle& s = ls(e);
  MinMax m;
  if (is_leaf(e)) m = leaf_widths(e, c);
  else if (is_table(s.display)) m = table_widths(e);
  else if (is_flex(s.display)) m = flex_widths(e);
  else if (is_grid(s.display)) m = grid_widths(e);
  else m = flow_widths(e);
  if (IW_UNLIKELY(c->flags & CIntrinsicWidth)) m.max = max(m.max, (*g.intrinsic_widths.find(e))(e));
  c->cmin = max(0.0f, m.min);
  c->cmax = max(c->cmin, m.max);
  c->flags |= CIntrinsic;
  return {c->cmin, c->cmax};
}

// Outer (margin box) min-content or max-content contribution of a box to its parent's intrinsic
// width. pw is the parent's content width when known; -1 makes percentages cyclic: percentage
// widths and max-widths behave as auto and none, percentage margins, padding and min-widths
// resolve against zero.
static f32 contribution(Element* e, bool want_min, f32 pw) {
  const LayoutStyle& s = ls(e);
  LayoutCache* c = cache_for(e);
  if (is_table(s.display)) content_widths(e);  // a collapsed table's box comes with its grid
  Box bx = box_of(e, pw);
  f32 pb = bx.pbx();
  f32 w;
  if (c->fixed_w >= 0) {
    w = c->fixed_w;
  } else if (is_replaced(e)) {
    Key k{.kw = -1, .kh = -1, .aw = want_min ? kMinContent : kMaxContent, .pw = pw, .ph = -1, .flags = 0};
    w = replaced_size(e, s, k, bx).x;
  } else {
    w = fixed_size(s.width, pw, s.box_sizing, pb);
    if (w < 0) {
      switch (s.width.kind) {
        case LenKind::MinContent: w = content_widths(e).min + pb; break;
        case LenKind::MaxContent: w = content_widths(e).max + pb; break;
        case LenKind::FitContent: w = (want_min ? content_widths(e).min : content_widths(e).max) + pb; break;
        default: break;
      }
    }
    if (w < 0 && s.aspect_ratio > 0) {
      f32 h = fixed_size(s.height, -1, s.box_sizing, bx.pby());
      if (h >= 0) w = ratio_w(s, bx, clamp_height(s, -1, bx.pby(), h));
    }
    if (w < 0) {
      MinMax m = content_widths(e);
      w = (want_min ? m.min : m.max) + pb;
    }
    w = clamp_width(e, s, pw, pb, w);
  }
  return w + bx.mx();
}

// ------------------------------------------------------------------------------------------
// List markers (ListMarker in ui/dom.h)
//
// Like Chrome: disc, circle and square are painted as shapes and are (A * 2/3 + 1) / 2 + 2 px wide
// (A: the marker font's ascent, rounded); outside the item, a symbol starts A * 2/3 + 8 px before
// the item's border box and a text marker ends at it. Inside, the marker is the first inline box of
// the item's first line (symbols with inline margins of -1 px and 1em), on a line of its own when
// the item starts with a block. An outside marker sits on the baseline of the item's first line
// (pushing that line down when the marker's ascent is larger), or at the top of an item without
// lines, which is then at least as tall as the marker. Example: <ol start="3" reversed> with three
// li children gives the markers "3. ", "2. " and "1. ".

struct MarkerSlot {
  ListMarker m;
  i32 ordinal = 1;
  bool text_changed = true;
  char buf[64] = {};
};

// One layout's marker geometry.
struct MarkerBox {
  MarkerSlot* slot = nullptr;
  bool inside = false;
  f32 w = 0, h = 0, asc = 0;  // the marker box, its baseline from its top
  f32 m0 = 0, m1 = 0;         // inline start and end margins (outside: m0 is the offset from the item's start edge)
  MarkerShape shape = MarkerShape::None;
  Rect symbol;                // shapes: relative to the marker box
};

static bool shows_marker(const Element* e) {
  const Style& st = style_of(e);
  const PseudoStyles* ps = e->pseudo();
  if (!st.layout.list_item || !ps || !ps->marker) return false;
  // The marker shares the cold control slot: never on elements whose module owns it.
  if ((e->cold->control && !e->owns_list_marker) || !e->parent || e->tag == Tag::Input || e->tag == Tag::TextArea ||
      e->tag == Tag::Img || e->tag == Tag::Icon || e->tag == Tag::Text)
    return false;
  return st.text.list_type != ListStyleType::None || !ps->marker_content.empty();
}

// HTML's rules for parsing integers (leading whitespace, a sign, digits).
static bool int_attr(const Element* e, Str name, i32* out) {
  const Attr* a = find_attr(e, name);
  if (!a) return false;
  Str v = a->value;
  usize i = 0, len = v.len();
  while (i < len && (v[i] == ' ' || v[i] == '\t' || v[i] == '\n')) i++;
  bool neg = false;
  if (i < len && (v[i] == '-' || v[i] == '+')) neg = v[i++] == '-';
  usize d = i;
  i64 n = 0;
  for (; i < len && v[i] >= '0' && v[i] <= '9'; i++) n = min<i64>(n * 10 + (v[i] - '0'), 1000000000);
  if (i == d) return false;
  *out = (i32)(neg ? -n : n);
  return true;
}

// The list-item counter over the box children of e (scoped to e): up from an ol's start attribute
// (1 by default), or down from it with reversed (by default from the number of items); an item's
// value attribute sets its number and the following ones. f(item, number) for each list item.
template<typename F> static void each_ordinal(const Element* e, Element* const* kids, u32 n, F&& f) {
  bool ol = e->tag == Tag::Ol;
  bool reversed = ol && find_attr(e, "reversed");
  g.st.list_item_scans += reversed ? 2 * n : n;
  i32 next = 1;
  if (reversed) {
    next = 0;
    for (u32 i = 0; i < n; i++) next += ls(kids[i]).list_item ? 1 : 0;
  }
  i32 start;
  if (ol && int_attr(e, "start", &start)) next = start;
  for (u32 i = 0; i < n; i++) {
    Element* c = kids[i];
    if (!ls(c).list_item) continue;
    i32 v;
    if (int_attr(c, "value", &v)) next = v;
    f(c, next);
    next += reversed ? -1 : 1;
  }
}

static MarkerSlot* new_marker_slot(Element* e) {
  MarkerSlot* s = IW_NEW(heap_alloc(sizeof(MarkerSlot))) MarkerSlot();
  s->m.box.tag = Tag::Text;
  s->m.box.parent = e;
  e->set_list_marker(&s->m);
  return s;
}

static void hide_marker(Element* e) {
  ListMarker* lm = e->list_marker();
  if (!lm || !lm->shown) return;
  lm->shown = false;
  mark_dirty(e, DirtyPaint | detail::kPaintInk);
}

// e's list items take their numbers (collect(), measuring or laying e out), in one pass that also
// creates the markers of items new to it: an item whose number changes lays out again (its marker
// text, and so its size, can change).
static void number_items(Element* e, Element* const* kids, u32 n) {
  g.st.list_numberings++;
  each_ordinal(e, kids, n, [](Element* c, i32 num) {
    MarkerSlot* s = (MarkerSlot*)c->list_marker();
    if (s ? s->ordinal == num : !shows_marker(c)) return;
    if (!s) s = new_marker_slot(c);
    s->ordinal = num;
    if (c->layout_cache) cache_clear(c->layout_cache);
    c->dirty |= DirtyLayout;  // laid out next by its parent, which is measuring or running now
  });
}

static void append_int(char* buf, u32* len, i64 v) {
  char tmp[24];
  u32 n = 0;
  bool neg = v < 0;
  u64 u = neg ? (u64)(-v) : (u64)v;
  do tmp[n++] = (char)('0' + u % 10), u /= 10;
  while (u);
  if (neg) tmp[n++] = '-';
  while (n) buf[(*len)++] = tmp[--n];
}

// The marker's text: the counter in the item's list-style-type with its suffix ("3. ", "iv. ",
// "c. ", or U+2022 and a space). Roman numerals cover 1 to 3999, alphabetic styles 1 and up; other numbers fall
// back to decimal, like CSS counter styles.
static u32 counter_text(char* buf, ListStyleType t, i32 n) {
  u32 len = 0;
  auto put = [&](const char* s) {
    while (*s) buf[len++] = *s++;
  };
  switch (t) {
    case ListStyleType::None: return 0;
    case ListStyleType::Disc: put("\xE2\x80\xA2 "); return len;
    case ListStyleType::Circle: put("\xE2\x97\xA6 "); return len;
    case ListStyleType::Square: put("\xE2\x96\xAA "); return len;
    case ListStyleType::DisclosureOpen: put("\xE2\x96\xBE "); return len;
    case ListStyleType::DisclosureClosed: put("\xE2\x96\xB8 "); return len;
    case ListStyleType::LowerRoman:
    case ListStyleType::UpperRoman:
      if (n >= 1 && n <= 3999) {
        static const i32 kValues[] = {1000, 900, 500, 400, 100, 90, 50, 40, 10, 9, 5, 4, 1};
        static const char* const kLower[] = {"m", "cm", "d", "cd", "c", "xc", "l", "xl", "x", "ix", "v", "iv", "i"};
        static const char* const kUpper[] = {"M", "CM", "D", "CD", "C", "XC", "L", "XL", "X", "IX", "V", "IV", "I"};
        for (u32 i = 0; i < IW_COUNT(kValues); i++)
          for (; n >= kValues[i]; n -= kValues[i]) put(t == ListStyleType::LowerRoman ? kLower[i] : kUpper[i]);
        put(". ");
        return len;
      }
      break;
    case ListStyleType::LowerAlpha:
    case ListStyleType::UpperAlpha:
    case ListStyleType::LowerGreek:
      if (n >= 1) {
        // Bijective base-k: a..z, aa, ab... (Greek: alpha to omega without the final sigma).
        bool greek = t == ListStyleType::LowerGreek;
        u32 k = greek ? 24 : 26;
        u32 digits[16];
        u32 nd = 0;
        for (u32 v = (u32)n; v > 0 && nd < IW_COUNT(digits); v = (v - 1) / k) digits[nd++] = (v - 1) % k;
        while (nd) {
          u32 d = digits[--nd];
          if (!greek) {
            buf[len++] = (char)((t == ListStyleType::LowerAlpha ? 'a' : 'A') + d);
          } else {
            u32 cp = 0x3B1 + d + (d >= 17 ? 1 : 0);  // skips U+03C2 (final sigma)
            buf[len++] = (char)(0xC0 | (cp >> 6));
            buf[len++] = (char)(0x80 | (cp & 0x3F));
          }
        }
        put(". ");
        return len;
      }
      break;
    case ListStyleType::DecimalLeadingZero:
      if (n >= 0 && n < 10) buf[len++] = '0';
      if (n < 0 && n > -10) {
        put("-0");
        append_int(buf, &len, -(i64)n);
        put(". ");
        return len;
      }
      break;
    default: break;
  }
  append_int(buf, &len, n);
  put(". ");
  return len;
}

// The item's marker box for this layout (none when it shows no marker): its text, style and size.
static MarkerBox marker_box(Element* e) {
  MarkerBox mb;
  ListMarker* lm = e->list_marker();
  if (!shows_marker(e)) {
    hide_marker(e);
    return mb;
  }
  MarkerSlot* s = (MarkerSlot*)lm;
  if (!s) {
    // Laid out apart from its parent's run (which creates the markers of its items): the
    // parent numbers its items now, this one included.
    if (Element* p = box_parent(e)) {
      ArenaScope scope(*g.arena);
      collect(p, false);
    }
    s = (MarkerSlot*)e->list_marker();
    if (!s) s = new_marker_slot(e);
  }
  g.st.markers++;
  const PseudoStyles* ps = e->pseudo();
  const Style& st = style_of(e);
  const TextStyle& ts = ps->marker->text;
  s->m.box.style = ps->marker;
  ListStyleType t = st.text.list_type;
  char tmp[sizeof s->buf];
  u32 len;
  if (!ps->marker_content.empty()) {
    // ::marker content (cut at a character boundary to fit).
    usize cl = ps->marker_content.len();
    len = (u32)min<usize>(cl, sizeof tmp - 1);
    while (len < cl && len > 0 && ((u8)ps->marker_content[len] & 0xC0) == 0x80) len--;
    memcpy(tmp, ps->marker_content.ptr, len);
    t = ListStyleType::None;
  } else {
    len = counter_text(tmp, t, s->ordinal);
  }
  if (len != s->m.box.text.len() || memcmp(tmp, s->buf, len) != 0) {
    memcpy(s->buf, tmp, len);
    s->m.box.text = Str(s->buf, len);
    s->text_changed = true;
  }
  mb.slot = s;
  mb.inside = st.text.list_inside;
  mb.shape = t == ListStyleType::Disc     ? MarkerShape::Disc
             : t == ListStyleType::Circle ? MarkerShape::Circle
             : t == ListStyleType::Square ? MarkerShape::Square
                                          : MarkerShape::None;
  if (mb.shape != MarkerShape::None) {
    StrutMetrics fm = {ts.size * 0.8f, ts.size * 0.2f};
    if (g.ctx->font_metrics) fm = g.ctx->font_metrics(ts);
    i32 a = (i32)floorf(fm.ascent + 0.5f);
    i32 off = a * 2 / 3, bullet = (off + 1) / 2;
    mb.w = ts.size > 0 ? (f32)(bullet + 2) : 0;  // Chrome: no width at font-size 0
    mb.h = ts.line_height;
    mb.asc = (ts.line_height - (fm.ascent + fm.descent)) * 0.5f + fm.ascent;
    mb.symbol = rect_xywh(1, mb.asc - fm.ascent + (f32)(3 * (a - off) / 2), (f32)bullet, (f32)bullet);
    if (mb.inside) mb.m0 = -1, mb.m1 = ts.size;
    else mb.m0 = -(f32)off - 8, mb.m1 = (f32)off + 8 - mb.w;
  } else {
    // One line of text: line-height tall, on the baseline of the marker font's strut.
    if (g.ctx->measure_text) {
      g.st.text_measures++;
      MeasuredText mt = g.ctx->measure_text(&s->m.box, kMaxContent);
      mb.w = mt.size.x;
      mb.h = mt.size.y;
      mb.asc = mt.baseline;
    }
    if (g.ctx->font_metrics) {
      StrutMetrics fm = g.ctx->font_metrics(ts);
      mb.h = ts.line_height;
      mb.asc = (ts.line_height - (fm.ascent + fm.descent)) * 0.5f + fm.ascent;
    }
    if (!mb.inside) mb.m0 = -mb.w;
  }
  return mb;
}

// Puts the marker box at r (the item's border box coordinates).
static void place_marker(Element* e, const MarkerBox& mb, Rect r) {
  MarkerSlot* s = mb.slot;
  ListMarker& m = s->m;
  if (m.shown && !s->text_changed && m.box.rect == r && m.shape == mb.shape && m.symbol == mb.symbol) return;
  m.shown = true;
  m.box.rect = r;
  m.shape = mb.shape;
  m.symbol = mb.symbol;
  s->text_changed = false;
  mark_dirty(e, DirtyPaint | detail::kPaintInk);
}

// The inline width an inside marker adds to the item's first line (intrinsic sizes; a negative
// margin does not shrink them, like in Chrome).
static f32 inside_marker_width(Element* e) {
  if (!style_of(e).text.list_inside) return 0;
  MarkerBox mb = marker_box(e);
  return mb.slot ? max(0.0f, mb.m0 + mb.w + mb.m1) : 0;
}

static IW_INLINE bool is_rtl(const Element* e) { return e->style_scope && e->style_scope->rtl; }

// ------------------------------------------------------------------------------------------
// Inline formatting context (simplified, see layout.h)

enum IfcKind : u8 { IfcAtomic, IfcOpen, IfcClose, IfcOof };

struct IfcItem {
  Element* el;  // null: the list item's inside marker (an atomic box)
  IfcKind kind;
  i32 parent;  // open item of the enclosing inline element, -1: the block
  u32 match;   // open: its close item
  u32 line;
  f32 w, h;    // atomic: border box; open, close: the inline edge (margin + border + padding)
  f32 asc;     // atomic: margin box extent above the baseline
  f32 x;       // atomic: margin box start in the line; open, close, oof: edge start in the line
  bool wrapped;  // a text run that wrapped: ends its line
  bool block_oof;  // a block-level out of flow box: its static position is below the line
  Box bx;
  Key key;
  Rect rect;   // atomic, open: border box in the block's coordinates
};

struct IfcLine {
  f32 top, height, base, width, shift;
  bool content;
};

struct IfcResult {
  f32 height = 0;
  f32 first = kNoBaseline, last = kNoBaseline;
  u32 lines = 0;  // lines with content
};

// An inline box: a display: inline element with children, laid out in its parent's inline
// formatting context. Flex and grid items are blockified (CSS Display 3): an inline span in a flex
// row is a block box, laid out on its own (and, when positioned, the containing block of its
// absolutely positioned descendants).
IW_INLINE bool is_inline_box(const Element* e) {
  if (ls(e).display != Display::Inline || is_leaf(e)) return false;
  const Element* p = box_parent(e);
  return !p || !(is_flex(ls(p).display) || is_grid(ls(p).display));
}

static u32 ifc_count(Element* e) {
  u32 n = 0;
  for (Element* c = e->first; c; c = c->next) {
    Display d = ls(c).display;
    if (d == Display::None) continue;
    if (d == Display::Contents) n += ifc_count(c);
    else n += is_inline_box(c) && !is_oof(ls(c)) ? 2 + ifc_count(c) : 1;
  }
  return n;
}

static void ifc_add(Element* el, i32 parent, IfcItem* out, u32* n, bool perf);

static void ifc_add_children(Element* e, i32 parent, IfcItem* out, u32* n, bool perf) {
  for (Element* c = e->first; c; c = c->next) {
    Display d = ls(c).display;
    if (d == Display::None || d == Display::Contents) {
      if (perf) {
        set_rect(c, {});
        c->dirty &= (u16)(d == Display::None ? ~DirtyLayout : ~(DirtyLayout | DirtyLayoutBelow));
      }
      if (d == Display::Contents) ifc_add_children(c, parent, out, n, perf);
      continue;
    }
    ifc_add(c, parent, out, n, perf);
  }
}

static void ifc_add(Element* el, i32 parent, IfcItem* out, u32* n, bool perf) {
  IfcItem& it = out[*n];
  it = {};
  it.el = el;
  it.parent = parent;
  if (is_oof(ls(el))) {
    it.kind = IfcOof;
    (*n)++;
    return;
  }
  if (is_inline_box(el)) {
    u32 open = (*n)++;
    it.kind = IfcOpen;
    ifc_add_children(el, (i32)open, out, n, perf);
    IfcItem& close = out[*n];
    close = {};
    close.el = el;
    close.kind = IfcClose;
    close.parent = parent;
    out[open].match = (*n)++;
    return;
  }
  it.kind = IfcAtomic;
  (*n)++;
}

static f32 align_factor(TextAlign a) {
  switch (a) {
    case TextAlign::Center: return 0.5f;
    case TextAlign::Right:
    case TextAlign::End: return 1;
    default: return 0;
  }
}

// The element's direction is right to left (dir="rtl", inherited): rows, grid columns and lines
// start at the right.
static IW_INLINE bool rtl_dir(const Element* e) { return style_of(e).text.direction == Direction::Rtl; }

// Lays out a run of inline-level children of block e in lines of width cw. The lines start at
// (ox, oy) in e's border box coordinates. chd: e's definite content height or -1. mk: e's list
// marker when this run holds e's first line: an inside marker is its first box (*mk_rect: where it
// went, in e's border box coordinates), an outside one can push the first line down.
static IfcResult ifc_layout(Element* e, Element** kids, u32 nkids, f32 cw, f32 chd, f32 ox, f32 oy,
                            const MarkerBox* mk = nullptr, Rect* mk_rect = nullptr) {
  ArenaScope scope(*g.arena);
  u32 cap = 0;
  for (u32 i = 0; i < nkids; i++) cap += is_inline_box(kids[i]) && !is_oof(ls(kids[i])) ? 2 + ifc_count(kids[i]) : 1;
  bool inside = mk && mk->inside;
  if (inside) cap++;
  IfcItem* items = arena_array<IfcItem>(*g.arena, cap);
  u32 n = 0;
  if (inside) {
    IfcItem& it = items[n++];
    it = {};
    it.kind = IfcAtomic;
    it.parent = -1;
  }
  for (u32 i = 0; i < nkids; i++) ifc_add(kids[i], -1, items, &n, true);
  IW_ASSERT(n == cap);

  const TextStyle& ts = style_of(e).text;
  bool wrap = ts.white_space != WhiteSpace::NoWrap && ts.white_space != WhiteSpace::Pre;
  bool metrics = (bool)g.ctx->font_metrics;
  // Right to left: lines are built left to right in a mirrored frame (the start edge on the left,
  // the sides of boxes swapped), then reflected into place.
  bool rtl = ts.direction == Direction::Rtl;
  Side s0 = rtl ? SideRight : SideLeft, s1 = rtl ? SideLeft : SideRight;

  for (u32 i = 0; i < n; i++) {
    IfcItem& it = items[i];
    if (IW_UNLIKELY(!it.el)) {
      it.w = mk->w;
      it.h = mk->h;
      it.asc = mk->asc;
      it.bx.m[SideLeft] = mk->m0;
      it.bx.m[SideRight] = mk->m1;
      continue;
    }
    const LayoutStyle& cs = ls(it.el);
    if (it.kind == IfcOof) continue;
    it.bx = box_of(it.el, cw);
    if (it.kind == IfcOpen) {
      it.w = it.bx.m[s0] + (rtl ? it.bx.pbr() : it.bx.pbl());
      continue;
    }
    if (it.kind == IfcClose) {
      it.bx = box_of(it.el, cw);
      it.w = (rtl ? it.bx.pbl() : it.bx.pbr()) + it.bx.m[s1];
      continue;
    }
    it.key = {.kw = -1, .kh = -1, .aw = cw, .pw = cw, .ph = chd, .flags = KIndependent};
    if (it.parent >= 0 && pct_height(cs)) e->layout_cache->flags |= CHeightSensitive;
    Result r = measure(it.el, it.key);
    it.w = r.w;
    it.h = r.h;
    f32 bl = kNoBaseline;
    if (it.el->tag == Tag::Text || it.el->tag == Tag::Input || it.el->tag == Tag::TextArea) bl = r.first;
    else if (is_replaced(it.el)) bl = kNoBaseline;
    else if (is_flex(cs.display) || is_grid(cs.display)) bl = r.first;
    else bl = scroller(cs) ? kNoBaseline : r.last;  // inline-block: its last line box
    mark_baseline_read(it.el);  // whether it has one positions it on the line
    it.asc = it.bx.m[SideTop] + (has_bl(bl) ? bl : r.h + it.bx.m[SideBottom]);
    if (it.el->tag == Tag::Text) it.wrapped = content_widths(it.el).max + it.bx.pbx() > r.w + kSlack;
  }

  // Line breaking. Opening edges stick to the item after them, closing edges to the item before.
  IfcLine* lines = arena_array<IfcLine>(*g.arena, n + 1);
  u32 nl = 1;
  lines[0] = {};
  f32 x = 0, qw = 0;  // position in the line, width of the queued opening edges
  i32 qs = -1;        // first queued opening edge
  u32 atoms = 0;
  bool force = false;
  auto flush = [&](u32 upto) {
    if (qs < 0) return;
    for (u32 j = (u32)qs; j < upto; j++) {
      if (items[j].kind != IfcOpen) continue;
      items[j].x = x;
      items[j].line = nl - 1;
      x += items[j].w;
      if (items[j].w != 0) lines[nl - 1].content = true;
    }
    qs = -1;
    qw = 0;
    lines[nl - 1].width = max(lines[nl - 1].width, x);
  };
  for (u32 i = 0; i < n; i++) {
    IfcItem& it = items[i];
    switch (it.kind) {
      case IfcOpen:
        if (qs < 0) qs = (i32)i;
        qw += it.w;
        break;
      case IfcOof:
        it.x = x + qw;
        it.line = nl - 1;
        it.block_oof = !is_inline_level(ls(it.el).display);
        break;
      case IfcClose:
        flush(i);
        it.x = x;
        it.line = nl - 1;
        x += it.w;
        if (it.w != 0) lines[nl - 1].content = true;
        lines[nl - 1].width = max(lines[nl - 1].width, x);
        break;
      case IfcAtomic: {
        f32 ow = it.bx.m[SideLeft] + it.w + it.bx.m[SideRight];
        bool adds = qw + ow > 0;
        if (atoms > 0 && adds && (force || (wrap && x + qw + ow > cw + kSlack))) {
          lines[nl++] = {};
          x = 0;
          atoms = 0;
        }
        flush(i);
        it.x = x;
        it.line = nl - 1;
        x += ow;
        if (adds) {
          atoms++;
          force = it.wrapped;
        }
        lines[nl - 1].content = true;
        lines[nl - 1].width = max(lines[nl - 1].width, x);
        break;
      }
    }
  }
  flush(n);

  // Line boxes: the tallest ascent and descent around a shared baseline, plus the block's strut.
  f32 sa = 0, sd = 0;
  if (metrics) {
    StrutMetrics m = g.ctx->font_metrics(ts);
    f32 half = (ts.line_height - (m.ascent + m.descent)) * 0.5f;
    sa = m.ascent + half;
    sd = m.descent + half;
  }
  f32* asc = arena_array<f32>(*g.arena, nl);
  f32* desc = arena_array<f32>(*g.arena, nl);
  for (u32 l = 0; l < nl; l++) {
    asc[l] = lines[l].content ? sa : 0;
    desc[l] = lines[l].content ? sd : 0;
  }
  // An outside marker that reaches higher above its baseline than the first line pushes it down.
  if (mk && !inside)
    for (u32 l = 0; l < nl; l++)
      if (lines[l].content) {
        asc[l] = max(asc[l], mk->asc);
        break;
      }
  for (u32 i = 0; i < n; i++) {
    IfcItem& it = items[i];
    if (it.kind == IfcAtomic) {
      asc[it.line] = max(asc[it.line], it.asc);
      desc[it.line] = max(desc[it.line], it.bx.m[SideTop] + it.h + it.bx.m[SideBottom] - it.asc);
    } else if (it.kind == IfcOpen && metrics) {
      const TextStyle& its = style_of(it.el).text;
      StrutMetrics m = g.ctx->font_metrics(its);
      f32 half = (its.line_height - (m.ascent + m.descent)) * 0.5f;
      for (u32 l = it.line; l <= items[it.match].line; l++) {
        asc[l] = max(asc[l], m.ascent + half);
        desc[l] = max(desc[l], m.descent + half);
      }
    }
  }
  IfcResult res;
  TextAlign align = ts.align;
  if (rtl && (align == TextAlign::Left || align == TextAlign::Right))  // the mirrored frame
    align = align == TextAlign::Left ? TextAlign::Right : TextAlign::Left;
  f32 factor = align_factor(align);
  f32 y = 0;
  for (u32 l = 0; l < nl; l++) {
    IfcLine& ln = lines[l];
    ln.top = y;
    ln.height = ln.content ? asc[l] + desc[l] : 0;
    ln.base = y + asc[l];
    ln.shift = max(0.0f, (cw - ln.width) * factor);
    y += ln.height;
    if (ln.content) {
      if (!has_bl(res.first)) res.first = ln.base;
      res.last = ln.base;
      res.lines++;
    }
  }
  res.height = y;

  // Border boxes in the block's coordinates, then relative to each element's parent.
  f32 reflect = 2 * ox + cw;  // rtl: x maps to reflect - x
  for (u32 i = 0; i < n; i++) {
    IfcItem& it = items[i];
    if (it.kind == IfcAtomic) {
      const IfcLine& ln = lines[it.line];
      f32 bx0 = ox + ln.shift + it.x + it.bx.m[s0];
      f32 by0 = oy + ln.base - it.asc + it.bx.m[SideTop];
      it.rect = rect_xywh(bx0, by0, it.w, it.h);
    } else if (it.kind == IfcOpen) {
      const IfcItem& cl = items[it.match];
      f32 x0 = ox + lines[it.line].shift + it.x + it.bx.m[s0];
      f32 x1 = ox + lines[cl.line].shift + cl.x + cl.w - cl.bx.m[s1];
      for (u32 l = it.line; l < cl.line; l++) {
        x1 = max(x1, ox + lines[l].shift + lines[l].width);
        x0 = min(x0, ox + lines[l + 1].shift);
      }
      f32 a = 0, d = 0;
      if (metrics) {
        StrutMetrics m = g.ctx->font_metrics(style_of(it.el).text);
        a = m.ascent;
        d = m.descent;
      }
      f32 y0 = kInf, y1 = -kInf;
      for (u32 l = it.line; l <= cl.line; l++) {
        y0 = min(y0, oy + lines[l].base - a - it.bx.pbt());
        y1 = max(y1, oy + lines[l].base + d + it.bx.pbb());
      }
      it.rect = {x0, y0, max(x0, x1), y1};
    }
    if (rtl && (it.kind == IfcAtomic || it.kind == IfcOpen))
      it.rect = {reflect - it.rect.x1, it.rect.y0, reflect - it.rect.x0, it.rect.y1};
  }
  {
    for (u32 i = 0; i < n; i++) {
      IfcItem& it = items[i];
      V2 o = it.parent >= 0 ? V2{items[it.parent].rect.x0, items[it.parent].rect.y0} : V2{};
      switch (it.kind) {
        case IfcAtomic: {
          if (IW_UNLIKELY(!it.el)) {
            *mk_rect = it.rect;
            break;
          }
          perform(it.el, it.key);
          V2 rel = relative_offset(ls(it.el), cw, chd);
          set_rect(it.el, translate(it.rect, V2{rel.x - o.x, rel.y - o.y}));
          break;
        }
        case IfcOpen: {
          Element* el = it.el;
          set_rect(el, translate(it.rect, V2{-o.x, -o.y}));
          el->baseline = oy + lines[it.line].base - it.rect.y0;
          el->dirty &= (u16) ~(DirtyLayout | DirtyLayoutBelow);
          break;
        }
        case IfcOof: {
          const IfcLine& ln = lines[it.line];
          f32 sx = it.block_oof ? ox : ox + ln.shift + it.x;
          f32 sy = it.block_oof ? oy + ln.top + ln.height : oy + ln.top;
          if (rtl) set_static(it.el, reflect - sx - o.x, sy - o.y, 2);
          else set_static(it.el, sx - o.x, sy - o.y);
          break;
        }
        case IfcClose: break;
      }
    }
    // Overflow of inline elements (innermost first): their children's boxes and overflow.
    for (u32 i = n; i-- > 0;) {
      IfcItem& it = items[i];
      if (it.kind != IfcOpen) continue;
      Rect ov = {};
      for (u32 j = i + 1; j < it.match; j++) {
        IfcItem& ch = items[j];
        if (ch.parent != (i32)i || (ch.kind != IfcAtomic && ch.kind != IfcOpen)) continue;
        Rect r = ch.el->rect;
        LayoutCache* cc = ch.el->layout_cache;
        ov = unite(ov, r);
        if (cc && !cc->overflow.empty()) {
          const LayoutStyle& chs = ls(ch.el);
          Rect co = translate(cc->overflow, V2{r.x0, r.y0});
          if (chs.overflow_x != Overflow::Visible) co.x0 = r.x0, co.x1 = r.x1;
          if (chs.overflow_y != Overflow::Visible) co.y0 = r.y0, co.y1 = r.y1;
          ov = unite(ov, co);
        }
      }
      LayoutCache* c = cache_for(it.el);
      c->overflow = ov;
      // Initial or equal-size inline placement can change the reserved sides without a resize.
      if (((c->sflags & SfGutters) ? gutter_sides(it.el, ls(it.el)) : 0) != it.el->gutters) queue_scroll(it.el);
      // Inline placement has no perform() result. Keep its actual padding basis in the same
      // key field, without making a standalone layout result valid for this inline.
      c->flags &= (u16)~CFinal;
      observe_query_inputs(it.el, c, cw);
      if (c->sflags & SfPctBox) {
        observe_padding_basis(it.el, c, cw);
        c->final.key.pw = cw;
      }
    }
  }
  return res;
}

// ------------------------------------------------------------------------------------------
// Block flow

// Block placement only needs margins, not the child's padding, borders or scrollbar gutters. In a
// right to left container an over-constrained box keeps its right margin (sits at the right).
static f32 block_x(const LayoutStyle& s, f32 w, f32 cw, bool rtl) {
  Length l = s.margin[SideLeft], r = s.margin[SideRight];
  bool la = l.kind == LenKind::Auto, ra = r.kind == LenKind::Auto;
  if (la && ra) return max(0.f, (cw - w) * 0.5f);
  if (la) return max(0.f, cw - w - margin(r, cw));
  if (rtl && !ra) return cw - w - margin(r, cw);
  return margin(l, cw);
}

static bool table_internal(Display d) {
  IW_TEST_TABLE_LAYOUT_PATH();
  return is_row_group(d) || is_table_column(d) || d == Display::TableCaption || d == Display::TableRow || d == Display::TableCell;
}

static Kids table_run(Kids kids, u32& i) {
  u32 start = i++;
  while (i < kids.n && table_internal(ls(kids.v[i]).display) && !is_oof(ls(kids.v[i]))) i++;
  return {kids.v + start, i - start};
}

static Result anonymous_table(Element* parent, Kids kids, f32 available, V2 origin);

template<bool Button, bool TableParts>
static Result flow_children(Element* e, const LayoutStyle& s, const Key& k, const Box& bx, f32 w,
                            f32 hd, Kids kids, V2 origin, bool synthetic) {
  f32 cw = max(0.0f, w - bx.pbx());
  // A table cell's forced height leaves its content's height indefinite (percentages).
  f32 chd = hd >= 0 && !(TableParts && (k.flags & KCellBlock)) && !(k.flags & KIndefiniteHeight) ? max(0.0f, hd - bx.pby()) : -1;
  bool indep = Button || (k.flags & KIndependent) || scroller(s) || s.display == Display::InlineBlock;
  bool auto_h = k.kh < 0 && height_spec(s, k, bx) < 0 && !(s.aspect_ratio > 0 && s.height.kind == LenKind::Auto);
  bool ctop = !indep && bx.pbt() == 0;
  bool cbot = !indep && bx.pbb() == 0 && auto_h;
  bool rtl = rtl_dir(e);

  MarginSet top, pend;  // the box's top margin set, margins pending below the last content
  top.add(bx.m[SideTop]);
  bool at_start = true;
  f32 y = 0;
  f32 first = kNoBaseline, last = kNoBaseline;
  f32 ox = bx.pbl(), oy = bx.pbt();
  if constexpr (TableParts) {
    IW_TEST_TABLE_LAYOUT_PATH();
    ox += origin.x;
    oy += origin.y;
  }
  if (TableParts && !synthetic && (k.flags & KCellBlock))
    if (const auto* t = e->table_layout()) oy += t->cell_offset;
  // A list item's marker: inside, the first box of the first line; outside, beside that line.
  MarkerBox mk;
  if (IW_UNLIKELY(s.list_item)) mk = marker_box(e);
  bool mk_line = mk.slot && mk.inside;  // the inside marker still needs its line
  Rect mk_rect = {};
  // An inside marker before a block (or alone) gets a line of its own.
  auto marker_line = [&]() {
    if (at_start && ctop) top.add(pend);
    else y += pend.value();
    pend = {};
    at_start = false;
    IfcResult ir = ifc_layout(e, nullptr, 0, cw, chd, ox, oy + y, &mk, &mk_rect);
    if (ir.lines) {
      if (!has_bl(first)) first = oy + y + ir.first;
      last = oy + y + ir.last;
    }
    y += ir.height;
    mk_line = false;
  };
  u32 child_flags = KFill | (flow_assigns_width(s, k, Button, synthetic) ? KAssignedBlockWidth : 0u);
  for (u32 i = 0; i < kids.n;) {
    Element* ch = kids.v[i];
    const LayoutStyle& cs = ls(ch);
    if (is_oof(cs)) {
      f32 sy = oy + y + (at_start && ctop ? 0 : pend.value());
      if (rtl) set_static(ch, ox + cw, sy, 2);
      else set_static(ch, ox, sy);
      i++;
      continue;
    }
    if (TableParts && table_internal(cs.display)) {
      if (IW_UNLIKELY(mk_line)) marker_line();
      if (at_start && ctop) top.add(pend);
      else y += pend.value();
      pend = {};
      at_start = false;
      Result r = anonymous_table(e, table_run(kids, i), cw, {ox, oy + y});
      if (!has_bl(first) && has_bl(r.first)) first = oy + y + r.first;
      if (has_bl(r.last)) last = oy + y + r.last;
      y += r.h;
      continue;
    }
    if (is_inline_level(cs.display)) {
      u32 j = i;
      bool content = mk_line;
      for (; j < kids.n; j++) {
        const LayoutStyle& js = ls(kids.v[j]);
        if (!is_oof(js) && !is_inline_level(js.display)) break;
        if (!is_oof(js)) content = true;
      }
      if (content) {
        if (at_start && ctop) top.add(pend);
        else y += pend.value();
        pend = {};
        at_start = false;
      }
      // The run holding the item's first line takes its marker.
      const MarkerBox* m = mk.slot && (mk_line || (!mk.inside && !has_bl(first))) ? &mk : nullptr;
      IfcResult ir = ifc_layout(e, kids.v + i, j - i, cw, chd, ox, oy + y, m, &mk_rect);
      if (m && mk.inside) mk_line = false;
      if (ir.lines) {
        if (!has_bl(first)) first = oy + y + ir.first;
        last = oy + y + ir.last;
      }
      y += ir.height;
      i = j;
      continue;
    }
    if (IW_UNLIKELY(mk_line)) marker_line();
    Key ck{.kw = -1, .kh = -1, .aw = cw, .pw = cw, .ph = chd, .flags = child_flags};
    Result r = perform(ch, ck);
    if (r.flags & RThrough) {
      // Empty block: its margins join the pending ones; its top edge sits where it would with a
      // bottom border (after the margins above it).
      MarginSet ms = pend;
      ms.add(MarginSet{r.mt_pos, r.mt_neg});
      f32 cy = at_start && ctop ? y : y + ms.value();
      V2 rel = relative_offset(cs, cw, chd);
      set_rect(ch, rect_xywh(ox + block_x(cs, r.w, cw, rtl) + rel.x, oy + cy + rel.y, r.w, r.h));
      ms.add(MarginSet{r.mb_pos, r.mb_neg});
      pend = ms;
      i++;
      continue;
    }
    pend.add(MarginSet{r.mt_pos, r.mt_neg});
    if (at_start && ctop) top.add(pend);
    else y += pend.value();
    pend = MarginSet{r.mb_pos, r.mb_neg};
    at_start = false;
    V2 rel = relative_offset(cs, cw, chd);
    set_rect(ch, rect_xywh(ox + block_x(cs, r.w, cw, rtl) + rel.x, oy + y + rel.y, r.w, r.h));
    // Every block child is examined for the first and last baselines (whether it has one counts).
    mark_baseline_read(ch);
    if (!has_bl(first) && has_bl(r.first)) first = oy + y + r.first;
    if (has_bl(r.last)) last = oy + y + r.last;
    y += r.h;
    i++;
  }
  if (IW_UNLIKELY(mk_line)) marker_line();
  // An outside marker without a line to sit on: at the top of the item, which grows to hold it.
  bool mk_alone = mk.slot && !mk.inside && !has_bl(first);
  if (IW_UNLIKELY(mk_alone)) {
    if (at_start && ctop) {
      top.add(pend);
      pend = {};
    }
    at_start = false;
  }

  Result r;
  MarginSet bottom;
  bottom.add(bx.m[SideBottom]);
  f32 content_h = y;
  bool through = false;
  if (at_start && ctop && cbot && min_height_of(s, k.ph, bx.pby()) <= 0) {
    through = true;
    top.add(pend);
    top.add(bottom);
    bottom = {};
  } else {
    if (at_start && ctop) {
      top.add(pend);
      pend = {};
    }
    if (cbot) bottom.add(pend);
    else content_h += pend.value();
  }
  r.w = w;
  if (IW_UNLIKELY(mk_alone)) content_h = max(content_h, mk.h);
  r.h = final_height(s, k, bx, w, content_h);
  if (IW_UNLIKELY(mk.slot)) {
    Rect mr = mk_rect;
    if (!mk.inside) {
      // The start side: the left edge, or the right one in a right-to-left scope.
      f32 x = is_rtl(e) ? w - mk.m0 - mk.w : mk.m0;
      mr = rect_xywh(x, mk_alone ? 0 : first - mk.asc, mk.w, mk.h);
    }
    place_marker(e, mk, mr);
  }
  if constexpr (Button) {
    // The anonymous button content box centers as a unit when it fits, and starts at the
    // padding edge when it overflows. Explicit flex/grid buttons use their own alignment.
    f32 dy = (r.h - bx.pby() - content_h) * 0.5f;
    if (dy > 0) {
      for (u32 i = 0; i < kids.n; i++) {
        Element* ch = kids.v[i];
        if (is_oof(ls(ch))) cache_ext(ch->layout_cache)->static_pos.y += dy;
        else set_rect(ch, translate(ch->rect, {0, dy}));
      }
      if (has_bl(first)) first += dy;
      if (has_bl(last)) last += dy;
      if constexpr (TableParts)
        if (e->anonymous_grid) {
          auto* data = e->table_layout();
          if (data && data->runs) {
            for (u32 i = 0; i < data->runs->active; ++i) data->runs->grids[i].origin.y += dy;
            if (data->runs->scopes.len)
              data->runs->scopes.each([&](const Element*, auto& scope) { scope.ink = translate(scope.ink, {0, dy}); });
          }
        }
    }
  }
  // Margins below the last child leave with the box's own only while its height fits the content
  // (min-height or max-height drops them, as browsers do).
  if (cbot && !through && r.h != content_h + bx.pby()) {
    bottom = {};
    bottom.add(bx.m[SideBottom]);
  }
  r.first = first;
  r.last = last;
  r.mt_pos = top.pos, r.mt_neg = top.neg;
  r.mb_pos = bottom.pos, r.mb_neg = bottom.neg;
  if (through) r.flags |= RThrough;
  if constexpr (TableParts)
    if (!synthetic && kids.table_parts) r.flags |= RGrid;
  return r;
}

template<bool Button> static IW_NOINLINE Result table_flow_children(Element* e, const LayoutStyle& s, const Key& k,
    const Box& bx, f32 w, f32 hd, Kids kids, V2 origin = {}, bool synthetic = false) {
  return flow_children<Button, true>(e, s, k, bx, w, hd, kids, origin, synthetic);
}

static Result anonymous_cell_flow(Element* e, const Key& k, Kids kids, V2 origin = {}) {
  ArenaScope scope(*g.arena);
  const LayoutStyle s{};
  Box bx{};
  f32 w = used_width(e, s, k, bx);
  return table_flow_children<false>(e, s, k, bx, w, definite_height(s, k, bx, w), kids, origin, true);
}

template<bool Button> static IW_INLINE Result flow_layout(Element* e, const LayoutStyle& s, const Key& k) {
  ArenaScope scope(*g.arena);
  Box bx = styled_box(e, e->layout_cache, k.pw);
  f32 w = used_width(e, s, k, bx);
  f32 hd = definite_height(s, k, bx, w);
  Kids kids;
  bool table_flow = (k.flags & KCellBlock) != 0;
  if (e->first) {
    kids = collect(e, true);
    table_flow |= kids.table_parts;
  } else {
    // The last child may have depended on a definite height before it was removed.
    e->layout_cache->flags &= (u16)~CHeightSensitive;
  }
  if (IW_UNLIKELY(table_flow))
    return table_flow_children<Button>(e, s, k, bx, w, hd, kids);
  return flow_children<Button, false>(e, s, k, bx, w, hd, kids, {}, false);
}

// Intrinsic widths of inline content: `line` accumulates the max-content width of the run,
// `seg` the unbreakable segment being built (opening edges and the next item), `last` the last
// segment (closing edges attach to it).
struct IfcWidths {
  f32 line = 0, seg = 0, last = 0;
};

static void ifc_widths(Element* c, bool nowrap, MinMax* m, IfcWidths* w) {
  const LayoutStyle& cs = ls(c);
  if (is_oof(cs)) return;
  if (is_inline_box(c)) {
    Box bx = box_of(c, -1);
    f32 open = bx.m[SideLeft] + bx.pbl(), close = bx.pbr() + bx.m[SideRight];
    w->line += open;
    w->seg += open;
    for (Element* ch = c->first; ch; ch = ch->next) {
      Display d = ls(ch).display;
      if (d == Display::None) continue;
      if (d == Display::Contents) {
        for (Element* g2 = ch->first; g2; g2 = g2->next)
          if (ls(g2).display != Display::None) ifc_widths(g2, nowrap, m, w);
        continue;
      }
      ifc_widths(ch, nowrap, m, w);
    }
    w->line += close;
    w->last += close;
    m->min = max(m->min, w->last);
    return;
  }
  f32 mn = contribution(c, true, -1), mx = contribution(c, false, -1);
  w->line += mx;
  w->seg += mn;
  w->last = w->seg;
  m->min = max(m->min, w->seg);
  w->seg = 0;
  if (nowrap) m->min = max(m->min, w->line);
}

#include "ui/layout_table.inc"

template<bool TableParts> static MinMax flow_child_widths(Element* e, Kids kids, bool own = true) {
  if constexpr (TableParts) IW_TEST_TABLE_LAYOUT_PATH();
  const TextStyle& ts = style_of(e).text;
  bool nowrap = ts.white_space == WhiteSpace::NoWrap || ts.white_space == WhiteSpace::Pre;
  MinMax m;
  IfcWidths w;
  // An inside marker is the first box of the first line (own: e's children, not an anonymous run).
  if (IW_UNLIKELY(own && ls(e).list_item)) {
    f32 mw = inside_marker_width(e);
    if (mw > 0) {
      w.line = w.last = mw;
      m.min = mw;
    }
  }
  for (u32 i = 0; i < kids.n; i++) {
    Element* c = kids.v[i];
    const LayoutStyle& cs = ls(c);
    if (is_oof(cs)) continue;
    if (is_inline_level(cs.display)) {
      ifc_widths(c, nowrap, &m, &w);
      continue;
    }
    m.max = max(m.max, w.line);
    w = {};
    if (TableParts && table_internal(cs.display)) {
      u32 j = i;
      Kids group = table_run(kids, j);
      MinMax tm = table_widths(e, &group);
      m.min = max(m.min, tm.min);
      m.max = max(m.max, tm.max);
      i = j - 1;
      continue;
    }
    m.min = max(m.min, contribution(c, true, -1));
    m.max = max(m.max, contribution(c, false, -1));
  }
  m.max = max(m.max, w.line);
  return m;
}

static MinMax flow_widths(Element* e, const Kids* run) {
  ArenaScope scope(*g.arena);
  Kids kids = run ? *run : collect(e, false);
  if (IW_UNLIKELY(kids.table_parts || run)) return flow_child_widths<true>(e, kids, !run);
  return flow_child_widths<false>(e, kids);
}

// ------------------------------------------------------------------------------------------
// Flexbox (CSS Flexible Box Layout 1, section 9). Sizes are border boxes; main/cross positions are
// flex-relative (from main-start and cross-start) until they are mapped to x and y.

struct FlexItem {
  Element* el;
  const LayoutStyle* s;
  Box bx;
  f32 m0, m1, c0, c1;       // margins at main-start, main-end, cross-start, cross-end (auto: 0)
  bool am0, am1, ac0, ac1;  // auto margins
  f32 pbm, pbc;             // padding + border along the main and cross axes
  f32 minm, maxm, minc, maxc;
  f32 base, hypo, target;   // flex base size, hypothetical and used main size
  f32 hcross, cross;        // hypothetical and used cross size
  f32 bl;                   // first baseline from the border box top, kNoBaseline: none
  f32 mw, mh;               // column measurement width; reusable normally-sized height (-1: none)
  f32 spec;                 // definite main size property (border box), -1: none
  f32 viol;
  f32 posm, posc;           // border box start along the main and cross axes
  f32 grow, shrink;
  bool frozen, stretch, baseline;
  bool definite_basis;      // resolved length or a ratio transferred from a definite cross size
  bool measured_gap_grid;   // measured the column flex basis of a grid with a percentage row gap
  bool auto_min;            // the automatic minimum size is still to be resolved (resolve_auto_min)
  Align align;
  i32 order;
};

struct FlexLine {
  u32 first, n;
  f32 cross, pos, asc;
};

// Flex-relative alignment factor: 0 at the start edge, 0.5 centered, 1 at the end edge. `flip`:
// the flex start is the writing mode's end (row-reverse, column-reverse, wrap-reverse).
static f32 flex_factor(Align a, bool flip) {
  switch (a) {
    case Align::FlexEnd: return 1;
    case Align::Center: return 0.5f;
    case Align::Start: return flip ? 1 : 0;
    case Align::End: return flip ? 0 : 1;
    default: return 0;
  }
}

static IW_INLINE bool cross_size_auto(const Element* c, const LayoutStyle& cs, bool row) {
  // Icons carry their size like the set's width and height attributes: they never stretch.
  return (row ? cs.height : cs.width).kind == LenKind::Auto && c->tag != Tag::Icon;
}

static Result flex_layout(Element* e, const LayoutStyle& s, const Key& k) {
  ArenaScope scope(*g.arena);
  Box bx = styled_box(e, e->layout_cache, k.pw);
  bool row = s.flex_direction == FlexDirection::Row || s.flex_direction == FlexDirection::RowReverse;
  bool rev = s.flex_direction == FlexDirection::RowReverse || s.flex_direction == FlexDirection::ColumnReverse;
  bool wrap = s.flex_wrap != FlexWrap::NoWrap;
  bool wrev = s.flex_wrap == FlexWrap::WrapReverse;
  // On screen: right to left, a row's main axis and a column's cross axis run from the right
  // (rev and wrev stay the flex-relative directions alignment reads).
  bool rtl = rtl_dir(e);
  bool prev = rev != (row && rtl), pwrev = wrev != (!row && rtl);
  f32 w = used_width(e, s, k, bx);
  f32 cw = max(0.0f, w - bx.pbx());
  f32 hd = definite_height(s, k, bx, w);
  f32 used_ch = hd >= 0 ? max(0.0f, hd - bx.pby()) : -1;
  f32 chd = k.flags & KIndefiniteHeight ? -1 : used_ch;
  f32 inner_main = row ? cw : used_ch;
  f32 inner_cross = row ? used_ch : cw;
  f32 main_ref = row ? cw : chd;
  f32 gap_col = resolve_gap(s.gap_column, cw);
  f32 gap_row = resolve_gap(s.gap_row, chd < 0 ? 0 : chd);
  f32 gm = row ? gap_col : gap_row, gc = row ? gap_row : gap_col;
  Kids kids = collect(e, true);
  if (pct(s.gap_row)) e->layout_cache->flags |= CHeightSensitive;

  FlexItem* items = arena_array<FlexItem>(*g.arena, kids.n ? kids.n : 1);
  u32 n = 0;
  bool ordered = false;
  for (u32 i = 0; i < kids.n; i++) {
    Element* c = kids.v[i];
    const LayoutStyle& cs = ls(c);
    if (is_oof(cs)) continue;
    FlexItem& it = items[n++];
    it = {};
    it.el = c;
    it.s = &cs;
    it.order = cs.order;
    if (cs.order != 0) ordered = true;
    it.bx = box_of(c, cw);
    Side sm0 = row ? (prev ? SideRight : SideLeft) : (prev ? SideBottom : SideTop);
    Side sm1 = row ? (prev ? SideLeft : SideRight) : (prev ? SideTop : SideBottom);
    Side sc0 = row ? (pwrev ? SideBottom : SideTop) : (pwrev ? SideRight : SideLeft);
    Side sc1 = row ? (pwrev ? SideTop : SideBottom) : (pwrev ? SideLeft : SideRight);
    it.m0 = it.bx.m[sm0], it.m1 = it.bx.m[sm1], it.c0 = it.bx.m[sc0], it.c1 = it.bx.m[sc1];
    it.am0 = it.bx.mauto & (1u << sm0), it.am1 = it.bx.mauto & (1u << sm1);
    it.ac0 = it.bx.mauto & (1u << sc0), it.ac1 = it.bx.mauto & (1u << sc1);
    it.pbm = row ? it.bx.pbx() : it.bx.pby();
    it.pbc = row ? it.bx.pby() : it.bx.pbx();
    if (row) {
      it.maxm = max_width_of(c, cs, cw, it.pbm);
      it.minm = min_width_of(c, cs, cw, it.pbm);
      it.maxc = max_height_of(cs, chd, it.pbc);
      it.minc = min_height_of(cs, chd, it.pbc);
    } else {
      it.maxm = max_height_of(cs, chd, it.pbm);
      it.minm = min_height_of(cs, chd, it.pbm);
      it.maxc = max_width_of(c, cs, cw, it.pbc);
      it.minc = min_width_of(c, cs, cw, it.pbc);
    }
    it.minm = max(it.minm, it.pbm);
    it.minc = max(it.minc, it.pbc);
    it.grow = cs.flex_grow;
    it.shrink = cs.flex_shrink;
    it.align = cs.align_self == Align::Auto ? s.align_items : cs.align_self;
    it.bl = kNoBaseline;
    it.mw = it.mh = -1;
  }
  if (ordered) {  // stable: insertion sort (orders are rare and lists short)
    for (u32 i = 1; i < n; i++) {
      FlexItem t = items[i];
      u32 j = i;
      for (; j > 0 && items[j - 1].order > t.order; j--) items[j] = items[j - 1];
      items[j] = t;
    }
  }
  // A fieldset's rendered legend (its first child legend) sits outside the fieldset's flex content
  // in browsers: the gap does not follow it. Here a column fieldset's first legend item drops the
  // gap after it (a row fieldset lays its legend out as an item).
  bool legend_skip =
      e->tag == Tag::Fieldset && !row && !wrap && n > 1 && kids.n && kids.v[0] == items[0].el && items[0].el->tag == Tag::Legend;
  auto line_gap = [&](u32 count) -> f32 {
    u32 gaps = count > 1 ? count - 1 - (legend_skip ? 1u : 0u) : 0u;
    return gaps ? gm * (f32)gaps : 0;
  };

  // Column items are measured at their cross size (width): stretched in a single-line container,
  // else fit-content in the container's width.
  auto column_width = [&](FlexItem& it, bool for_stretch) -> f32 {
    const LayoutStyle& cs = *it.s;
    f32 wd = fixed_size(cs.width, cw, cs.box_sizing, it.pbc);
    if (wd < 0 && is_replaced(it.el)) {
      Key rk{.kw = -1, .kh = -1, .aw = 0, .pw = cw, .ph = chd, .flags = 0};
      wd = replaced_size(it.el, cs, rk, it.bx).x;
    }
    if (wd >= 0) return clamp_width(it.el, cs, cw, it.pbc, wd);
    f32 avail = cw - it.c0 - it.c1;
    if (for_stretch && !wrap && (it.align == Align::Stretch || it.align == Align::Normal) && !it.ac0 && !it.ac1 &&
        cross_size_auto(it.el, cs, false))
      return max(min(max(avail, it.minc), it.maxc), it.minc);
    MinMax c = content_widths(it.el);
    return clamp_width(it.el, cs, cw, it.pbc, fit({c.min + it.pbc, c.max + it.pbc}, avail));
  };
  auto column_key = [&](f32 width) {
    return Key{.kw = width, .kh = -1, .aw = 0, .pw = cw, .ph = chd, .flags = KIndependent};
  };

  // Automatic minimum size (4.5): the content size suggestion, capped by a definite main size.
  auto resolve_auto_min = [&](FlexItem& it) {
    it.auto_min = false;
    const LayoutStyle& cs = *it.s;
    f32 content;
    if (row) {
      if (is_replaced(it.el)) {
        Key rk{.kw = -1, .kh = -1, .aw = 0, .pw = cw, .ph = chd, .flags = 0};
        content = replaced_size(it.el, cs, rk, it.bx).x;
      } else {
        content = content_widths(it.el).min + it.pbm;
      }
    } else {
      f32 col_w = column_width(it, true);
      Key ck = column_key(col_w);
      // The minimum is auto here. Only suppress normal height sizing when it would differ.
      if (!is_replaced(it.el) && (cs.height.kind != LenKind::Auto || it.maxm < kInf || cs.aspect_ratio > 0))
        ck.flags |= KAutoHeight;
      Result r = measure(it.el, ck);
      content = r.h;
      if (!(ck.flags & KAutoHeight)) it.mw = col_w, it.mh = r.h;
    }
    if (it.spec >= 0) content = min(content, it.spec);
    it.minm = max(it.minm, min(content, it.maxm));
  };

  // Flex base size and hypothetical main size (9.2.3).
  for (u32 i = 0; i < n; i++) {
    FlexItem& it = items[i];
    const LayoutStyle& cs = *it.s;
    Length basis = cs.flex_basis.kind == LenKind::Auto ? (row ? cs.width : cs.height) : cs.flex_basis;
    bool percent_basis = basis.has_pct();
    bool content_basis = main_ref < 0 && percent_basis;
    f32 base = content_basis ? -1 : fixed_size(basis, main_ref, cs.box_sizing, it.pbm);
    it.definite_basis = base >= 0;
    // Sensitivity describes the children, not which measurement is currently cached.
    if (!row && percent_basis) e->layout_cache->flags |= CHeightSensitive;
    f32 col_w = row ? 0 : column_width(it, true);
    if (base < 0 && cs.aspect_ratio > 0) {
      f32 cross = row ? fixed_size(cs.height, chd, cs.box_sizing, it.pbc) : col_w;
      if (row && cross < 0 && !wrap && chd >= 0 && (it.align == Align::Stretch || it.align == Align::Normal) &&
          cross_size_auto(it.el, cs, true) && !it.ac0 && !it.ac1)
        cross = max(min(chd - it.c0 - it.c1, it.maxc), it.minc);
      if (cross >= 0) {
        base = row ? ratio_w(cs, it.bx, cross) : ratio_h(cs, it.bx, cross);
        // Fixed width limits can pin the cross size independently of content (min wins over max).
        if (!row && (cs.width.kind == LenKind::Fixed ||
                     (cs.min_width.kind == LenKind::Fixed && cs.max_width.kind == LenKind::Fixed && it.minc >= it.maxc) ||
                     (cross_size_auto(it.el, cs, false) && !wrap && !it.ac0 && !it.ac1 &&
                      (it.align == Align::Stretch || it.align == Align::Normal) && !is_replaced(it.el))))
          it.definite_basis = true;
      }
    }
    if (base < 0) {
      if (row) {
        if (is_replaced(it.el)) {
          Key rk{.kw = -1, .kh = -1, .aw = 0, .pw = cw, .ph = chd, .flags = 0};
          base = replaced_size(it.el, cs, rk, it.bx).x;
        } else {
          MinMax c = content_widths(it.el);
          if (basis.kind == LenKind::MinContent) base = c.min;
          else if (basis.kind == LenKind::FitContent) base = fit(c, inner_main - it.m0 - it.m1 - it.pbm);
          else base = c.max;
          base += it.pbm;
        }
      } else {
        Key ck = column_key(col_w);
        // Measure the base before clamping to the item's own min/max (9.2.3).
        if ((content_basis && cs.height.kind != LenKind::Auto) || it.minm > it.pbm || it.maxm < kInf)
          ck.flags |= KAutoHeight;
        Result r = measure(it.el, ck);
        base = r.h;
        it.measured_gap_grid = is_grid(cs.display) && pct(cs.gap_row);
        it.mw = col_w;
        if (!(ck.flags & KAutoHeight)) it.mh = r.h;
      }
    }
    it.base = max(base, it.pbm);
    it.spec = fixed_size(row ? cs.width : cs.height, main_ref, cs.box_sizing, it.pbm);
    it.auto_min = (row ? cs.min_width : cs.min_height).kind == LenKind::Auto && !scroller(cs);
    // The automatic minimum is capped by the specified size: it cannot raise the hypothetical size
    // of an item whose base size is at least that, and then only matters when shrinking.
    if (it.auto_min && !(it.spec >= 0 && it.base >= it.spec)) resolve_auto_min(it);
    it.hypo = max(min(it.base, it.maxm), it.minm);
  }

  // Lines (9.3).
  f32 limit = inner_main;
  if (limit < 0) {
    f32 mx = k.flags & KAutoHeight ? kInf : max_height_of(s, k.ph, bx.pby());
    limit = mx < kInf ? max(0.0f, mx - bx.pby()) : kInf;
  }
  FlexLine* lines = arena_array<FlexLine>(*g.arena, n ? n : 1);
  u32 nl = 0;
  {
    f32 used = 0;
    for (u32 i = 0; i < n; i++) {
      FlexItem& it = items[i];
      f32 outer = it.hypo + it.m0 + it.m1;
      if (nl == 0 || (wrap && lines[nl - 1].n > 0 && used + gm + outer > limit + kSlack)) {
        lines[nl++] = {i, 0, 0, 0, 0};
        used = outer;
      } else {
        used += gm + outer;
      }
      lines[nl - 1].n++;
    }
  }
  // An indefinite main size (a column container with auto height) is the largest line.
  if (inner_main < 0) {
    f32 content = 0;
    for (u32 l = 0; l < nl; l++) {
      f32 sum = line_gap(lines[l].n);
      for (u32 i = lines[l].first; i < lines[l].first + lines[l].n; i++) sum += items[i].hypo + items[i].m0 + items[i].m1;
      content = max(content, sum);
    }
    inner_main = clamp_height(s, k, bx.pby(), content + bx.pby()) - bx.pby();
  }

  // Resolving flexible lengths (9.7).
  for (u32 l = 0; l < nl; l++) {
    FlexItem* li = items + lines[l].first;
    u32 ln = lines[l].n;
    f32 fixed_space = line_gap(ln);
    f32 sum_hypo = fixed_space;
    for (u32 i = 0; i < ln; i++) sum_hypo += li[i].hypo + li[i].m0 + li[i].m1;
    bool growing = sum_hypo < inner_main;
    if (!growing)
      for (u32 i = 0; i < ln; i++)
        if (li[i].auto_min && li[i].shrink > 0) resolve_auto_min(li[i]);
    for (u32 i = 0; i < ln; i++) {
      FlexItem& it = li[i];
      f32 factor = growing ? it.grow : it.shrink;
      it.target = it.hypo;
      it.frozen = factor == 0 || (growing && it.base > it.hypo) || (!growing && it.base < it.hypo);
    }
    auto free_space = [&]() {
      f32 used = fixed_space;
      for (u32 i = 0; i < ln; i++) used += (li[i].frozen ? li[i].target : li[i].base) + li[i].m0 + li[i].m1;
      f32 f = inner_main - used;
      return __builtin_isfinite(f) ? f : 0.0f;
    };
    f32 initial_free = free_space();
    for (u32 iter = 0; iter <= ln; iter++) {
      bool any = false;
      f32 sum_f = 0, sum_scaled = 0;
      for (u32 i = 0; i < ln; i++) {
        if (li[i].frozen) continue;
        any = true;
        sum_f += growing ? li[i].grow : li[i].shrink;
        sum_scaled += li[i].shrink * (li[i].base - li[i].pbm);
      }
      if (!any) break;
      f32 free = free_space();
      if (sum_f < 1) {
        f32 scaled = initial_free * sum_f;
        if (abs(scaled) < abs(free)) free = scaled;
      }
      f32 total = 0;
      for (u32 i = 0; i < ln; i++) {
        FlexItem& it = li[i];
        if (it.frozen) continue;
        f32 t = it.base;
        if (growing) t = it.base + free * (it.grow / sum_f);
        else if (sum_scaled > 0) t = it.base + free * (it.shrink * (it.base - it.pbm) / sum_scaled);
        if (!__builtin_isfinite(t)) t = it.base;
        f32 c = max(min(t, it.maxm), it.minm);
        f32 v = c - t;
        it.viol = __builtin_isfinite(v) ? v : 0.0f;
        it.target = c;
        total += it.viol;
      }
      for (u32 i = 0; i < ln; i++) {
        FlexItem& it = li[i];
        if (it.frozen) continue;
        if (total == 0 || (total > 0 && it.viol > 0) || (total < 0 && it.viol < 0)) it.frozen = true;
      }
    }
  }

  // Hypothetical cross sizes (9.4) and baselines.
  for (u32 i = 0; i < n; i++) {
    FlexItem& it = items[i];
    if (row) {
      Key kk{.kw = it.target, .kh = -1, .aw = 0, .pw = cw, .ph = chd, .flags = KIndependent};
      Result r = measure(it.el, kk);
      it.hcross = r.h;
      it.bl = r.first;
    } else {
      // Stretched items of a single line take the line's size: no fit-content size needed.
      bool stretched = !wrap && (it.align == Align::Stretch || it.align == Align::Normal) && !it.ac0 && !it.ac1 &&
                       cross_size_auto(it.el, *it.s, false);
      it.hcross = column_width(it, stretched);
    }
    it.baseline = row && (it.align == Align::Baseline || it.align == Align::LastBaseline) && !it.ac0 && !it.ac1;
    if (it.baseline) mark_baseline_read(it.el);
  }
  // Cross size of each line: the largest outer hypothetical cross size, with baseline-aligned
  // items sharing a baseline. In wrap-reverse the baseline is measured from the cross-start (bottom).
  auto item_asc = [&](const FlexItem& it) {
    f32 b = has_bl(it.bl) ? it.bl : it.hcross;
    return wrev ? it.c0 + it.hcross - b : it.c0 + b;
  };
  for (u32 l = 0; l < nl; l++) {
    FlexLine& ln = lines[l];
    f32 mx = 0, asc = 0, desc = 0;
    for (u32 i = ln.first; i < ln.first + ln.n; i++) {
      FlexItem& it = items[i];
      f32 outer = it.hcross + it.c0 + it.c1;
      if (it.baseline) {
        f32 a = item_asc(it);
        asc = max(asc, a);
        desc = max(desc, outer - a);
      } else {
        mx = max(mx, outer);
      }
    }
    ln.asc = asc;
    ln.cross = max(mx, asc + desc);
  }
  if (!wrap && inner_cross >= 0) {
    lines[0].cross = inner_cross;
  } else if (!wrap && nl == 1 && !(k.flags & KAutoHeight)) {
    f32 pbc = row ? bx.pby() : bx.pbx();
    f32 mn = row ? min_height_of(s, k.ph, pbc) : min_width_of(e, s, k.pw, pbc);
    f32 mx = row ? max_height_of(s, k.ph, pbc) : max_width_of(e, s, k.pw, pbc);
    lines[0].cross = max(min(lines[0].cross + pbc, mx), mn) - pbc;
    lines[0].cross = max(lines[0].cross, 0.0f);
  }
  f32 cross_content = nl > 1 ? gc * (f32)(nl - 1) : 0;
  for (u32 l = 0; l < nl; l++) cross_content += lines[l].cross;
  if (inner_cross < 0) inner_cross = clamp_height(s, k, bx.pby(), cross_content + bx.pby()) - bx.pby();

  // align-content (9.4.15): distribute free cross space among the lines.
  if (wrap && nl > 0) {
    f32 free = inner_cross - cross_content;
    if (!__builtin_isfinite(free)) free = 0;
    Align ac = s.align_content;
    f32 off = 0, between = 0;
    if ((ac == Align::Normal || ac == Align::Stretch) && free > 0) {
      for (u32 l = 0; l < nl; l++) lines[l].cross += free / (f32)nl;
    } else if (ac == Align::SpaceBetween) {
      if (nl > 1 && free > 0) between = free / (f32)(nl - 1);
    } else if (ac == Align::SpaceAround) {
      if (free > 0) between = free / (f32)nl, off = between * 0.5f;  // else safe center: start
    } else if (ac == Align::SpaceEvenly) {
      if (free > 0) between = free / (f32)(nl + 1), off = between;
    } else {
      off = free * flex_factor(ac, wrev);
    }
    f32 pos = off;
    for (u32 l = 0; l < nl; l++) {
      lines[l].pos = pos;
      pos += lines[l].cross + gc + between;
    }
  }

  // Used cross sizes (stretch) and cross-axis alignment (9.4.11, 9.6).
  for (u32 l = 0; l < nl; l++) {
    FlexLine& ln = lines[l];
    for (u32 i = ln.first; i < ln.first + ln.n; i++) {
      FlexItem& it = items[i];
      it.stretch =
          (it.align == Align::Stretch || it.align == Align::Normal) && !it.ac0 && !it.ac1 && cross_size_auto(it.el, *it.s, row);
      it.cross = it.stretch ? max(min(ln.cross - it.c0 - it.c1, it.maxc), it.minc) : it.hcross;
      f32 free = ln.cross - it.cross - it.c0 - it.c1;
      if (!__builtin_isfinite(free)) free = 0;
      f32 off;
      if (it.ac0 || it.ac1) {
        if (it.ac0 && it.ac1) off = free > 0 ? free * 0.5f : 0;
        else if (it.ac0) off = free > 0 ? free : 0;
        else off = 0;
      } else if (it.baseline) {
        off = ln.asc - item_asc(it);
      } else {
        off = free * flex_factor(it.align, wrev);
      }
      it.posc = ln.pos + off + it.c0;
    }
  }

  // Main-axis alignment (9.5): auto margins take positive free space, else justify-content.
  for (u32 l = 0; l < nl; l++) {
    FlexLine& ln = lines[l];
    f32 used = line_gap(ln.n);
    u32 autos = 0;
    for (u32 i = ln.first; i < ln.first + ln.n; i++) {
      used += items[i].target + items[i].m0 + items[i].m1;
      autos += (u32)items[i].am0 + (u32)items[i].am1;
    }
    f32 free = inner_main - used;
    if (!__builtin_isfinite(free)) free = 0;
    f32 off = 0, between = 0, share = 0;
    if (free > 0 && autos) {
      share = free / (f32)autos;
    } else {
      Align jc = s.justify_content;
      if (jc == Align::SpaceBetween) {
        if (ln.n > 1 && free > 0) between = free / (f32)(ln.n - 1);
      } else if (jc == Align::SpaceAround) {
        if (free > 0) between = free / (f32)ln.n, off = between * 0.5f;  // else safe center: start
      } else if (jc == Align::SpaceEvenly) {
        if (free > 0) between = free / (f32)(ln.n + 1), off = between;
      } else {
        off = free * flex_factor(jc, rev);
      }
    }
    f32 pos = off;
    for (u32 i = ln.first; i < ln.first + ln.n; i++) {
      FlexItem& it = items[i];
      pos += it.m0 + (it.am0 ? share : 0);
      it.posm = pos;
      pos += it.target + it.m1 + (it.am1 ? share : 0) + (i == 0 && legend_skip ? 0 : gm) + between;
    }
  }

  // Container size and baselines.
  f32 content_h = row ? cross_content : inner_main;
  if (row && wrap) content_h = inner_cross;
  Result r;
  own_margins(r, bx);
  r.w = w;
  r.h = final_height(s, k, bx, w, row ? (hd >= 0 ? used_ch : content_h) : inner_main);
  f32 ch = max(0.0f, r.h - bx.pby());
  if (row) inner_cross = ch;
  else inner_main = ch;
  auto phys = [&](const FlexItem& it, f32* x, f32* y) {
    f32 m = prev && __builtin_isfinite(inner_main) ? inner_main - it.posm - it.target : it.posm;
    f32 c = pwrev && __builtin_isfinite(inner_cross) ? inner_cross - it.posc - it.cross : it.posc;
    *x = bx.pbl() + (row ? m : c);
    *y = bx.pbt() + (row ? c : m);
  };
  {
    for (u32 i = 0; i < n; i++) {
      FlexItem& it = items[i];
      // A definite container main size or a definite flex basis makes the target definite (9.8).
      bool definite = main_ref >= 0 || it.definite_basis;
      f32 kh = row ? (it.stretch ? drop_height(it.el, it.cross, it.hcross) : -1)
                   : (it.cross == it.mw ? drop_height(it.el, it.target, it.mh, definite) : it.target);
      Key kk{.kw = row ? it.target : it.cross, .kh = kh, .aw = 0, .pw = cw, .ph = chd, .flags = KIndependent};
      if (!definite && it.measured_gap_grid) {
        // A clamp can return a flexed proposal to its original basis. The target then matches
        // the measurement, but the grid must still distribute rows within the imposed height.
        if (it.spec >= 0 || it.cross != it.mw || it.target != it.base || it.viol != 0) kk.kh = it.target;
        else if (kk.kh >= 0) kk.flags |= KIntrinsicGridRows;
      }
      if (!definite && kk.kh >= 0) kk.flags |= KIndefiniteHeight;
      Result ir = perform(it.el, kk);
      if (!row) it.bl = ir.first;
      if (!row && !it.definite_basis) e->layout_cache->flags |= it.el->layout_cache->flags & CHeightSensitive;
      f32 x, y;
      phys(it, &x, &y);
      V2 rel = relative_offset(*it.s, cw, ch);
      set_rect(it.el, rect_xywh(x + rel.x, y + rel.y, ir.w, ir.h));
    }
    // Out of flow children: as if each were the sole item (4.1).
    f32 fm = s.justify_content == Align::SpaceAround || s.justify_content == Align::SpaceEvenly
                 ? 0.5f
                 : flex_factor(s.justify_content, rev);
    if (prev) fm = 1 - fm;
    for (u32 i = 0; i < kids.n; i++) {
      Element* c = kids.v[i];
      const LayoutStyle& cs = ls(c);
      if (!is_oof(cs)) continue;
      Align a = cs.align_self == Align::Auto ? s.align_items : cs.align_self;
      f32 fc = flex_factor(a, wrev);
      if (pwrev) fc = 1 - fc;
      f32 fx = row ? fm : fc, fy = row ? fc : fm;
      auto code = [](f32 f) { return (u8)(f == 0 ? 0 : f == 1 ? 2 : 1); };
      f32 mx = row ? inner_main : inner_cross, my = row ? inner_cross : inner_main;
      set_static(c, bx.pbl() + (fx != 0 && __builtin_isfinite(mx) ? fx * mx : 0),
                 bx.pbt() + (fy != 0 && __builtin_isfinite(my) ? fy * my : 0), code(fx), code(fy));
    }
  }
  r.first = r.last = kNoBaseline;
  if (n > 0) {
    // A row shares the aligned baseline, else use its first (last) item. A column exports the
    // baseline of its placed item, not the measurement before shrinking or clamping.
    for (u32 pass = 0; pass < 2; pass++) {
      const FlexLine& ln = lines[pass == 0 ? 0 : nl - 1];
      const FlexItem* src = nullptr;
      if (row)
        for (u32 i = ln.first; i < ln.first + ln.n && !src; i++)
          if (items[i].baseline) src = &items[i];
      if (!src) src = &items[pass == 0 ? ln.first : ln.first + ln.n - 1];
      f32 x, y;
      phys(*src, &x, &y);
      f32 b = has_bl(src->bl) ? src->bl : (row ? src->cross : src->target);
      (pass == 0 ? r.first : r.last) = y + b;
      mark_baseline_read(src->el);
    }
  }
  return r;
}

// Intrinsic widths of a flex container: a row adds its items' contributions (a wrapping row's
// min-content is its largest item), a column takes the largest (what browsers do; the flex
// fraction algorithm of 9.9.1 is not used).
static MinMax flex_widths(Element* e) {
  ArenaScope scope(*g.arena);
  const LayoutStyle& s = ls(e);
  bool row = s.flex_direction == FlexDirection::Row || s.flex_direction == FlexDirection::RowReverse;
  bool wrap = s.flex_wrap != FlexWrap::NoWrap;
  Kids kids = collect(e, false);
  MinMax m;
  u32 n = 0;
  for (u32 i = 0; i < kids.n; i++) {
    Element* c = kids.v[i];
    if (is_oof(ls(c))) continue;
    n++;
    f32 mn = contribution(c, true, -1), mx = contribution(c, false, -1);
    if (row) {
      m.max += mx;
      m.min = wrap ? max(m.min, mn) : m.min + mn;
    } else {
      m.min = max(m.min, mn);
      m.max = max(m.max, mx);
    }
  }
  if (row && n > 1) {
    f32 gap = clamp_gap(s.gap_column.px) * (f32)(n - 1);
    m.max += gap;
    if (!wrap) m.min += gap;
  }
  return m;
}

// ------------------------------------------------------------------------------------------
// Grid (CSS Grid Layout 1 and 2: explicit grid 7, placement 8.5, track sizing 12, alignment 10).
// Axis 0 is the columns (x), axis 1 the rows (y). Track and line indices are 0-based in the final
// grid, which starts with the implicit tracks created before the explicit grid.

struct GridTrack {
  Breadth mn, mx;
  f32 base, limit, planned, incurred, pos, size;
  bool growable;   // infinitely growable (12.5, between the intrinsic and max-content maximum steps)
  bool frozen;
  bool collapsed;  // an empty auto-fit track
};

struct GridItem {
  Element* el;
  const LayoutStyle* s;
  Box bx;
  i32 a0[2], a1[2];  // tracks [a0, a1) per axis
  f32 cmin[2], cmax[2], cminimum[2];  // outer min-content, max-content and minimum contributions
  f32 w, h, x, y;    // border box
  f32 area_w;
  f32 mh;            // content height measured at width w
  f32 bl;
  bool stretch_w, stretch_h, baseline;
  u32 index;
};

struct Grid {
  GridItem* items = nullptr;
  u32 n = 0;
  GridTrack* t[2] = {};
  u32 count[2] = {};
  i32 offset[2] = {};    // index of explicit line 1
  u32 explicit_n[2] = {};
  f32 gap[2] = {};
};

enum GridContrib : u8 { GcMinimum, GcMinContent, GcMaxContent };

static const Track kAutoTrack = {{BreadthKind::Auto, 0, {}}, {BreadthKind::Auto, 0, {}}};

constexpr i32 kMaxGridLine = 1000;
constexpr i32 kMaxGridTracks = 2048;
constexpr usize kMaxGridOccupancy = 8u * 1024u * 1024u;

// Number of auto-fill / auto-fit repetitions (7.2.3.2): as many as fit the definite size (or max
// size); the fewest reaching a definite min size; else one.
static u32 auto_repeats(const TrackList* tl, f32 size, f32 max_size, f32 min_size, f32 gap) {
  f32 space = size >= 0 ? size : (max_size < kInf ? max_size : min_size);
  if (space <= 0 && !(size >= 0 || max_size < kInf)) return 1;
  bool at_least = size < 0 && max_size >= kInf;
  auto fixed = [space](const Track& t) -> f32 {
    if (t.max.kind == BreadthKind::Length) return resolve(t.max.len, space);
    if (t.min.kind == BreadthKind::Length) return resolve(t.min.len, space);
    return 0;
  };
  f32 other = 0, rep = 0;
  u32 rc = tl->repeat_count, nother = tl->count - rc;
  for (u32 i = 0; i < tl->count; i++) {
    f32 v = fixed(tl->tracks[i]);
    if (i >= tl->repeat_at && i < (u32)tl->repeat_at + rc) rep += v;
    else other += v;
  }
  f32 per = rep + gap * (f32)rc;
  if (!__builtin_isfinite(per) || per <= 0) return 1;
  u32 max_reps = max<u32>(1u, (u32)max(kMaxGridLine - (i32)nother, 1) / max(rc, 1u));
  f32 r = (space - other - gap * (f32)nother + gap) / per;
  r = at_least ? ceilf(r - 1e-4f) : floorf(r + 1e-4f);
  if (!(r > 1.0f)) return 1;
  if (!__builtin_isfinite(r) || r >= (f32)max_reps) return max_reps;
  return (u32)r;
}

// One axis of a placement (8.3, 8.4). Definite: sets [*s, *e) as explicit-grid track indices (may
// be negative or past the explicit grid). Otherwise sets *span for auto-placement.
static bool place_axis(GridLine a, GridLine b, i32 E, i32* s, i32* e, i32* span) {
  i32 al = clamp((i32)a.line, -kMaxGridLine, kMaxGridLine);
  i32 bl = clamp((i32)b.line, -kMaxGridLine, kMaxGridLine);
  i32 as = a.span > 0 ? min((i32)a.span, kMaxGridLine) : 0;
  i32 bs = b.span > 0 ? min((i32)b.span, kMaxGridLine) : 0;
  i32 lim = max(kMaxGridLine, E + 1);
  auto idx = [E](i32 line) { return line > 0 ? line - 1 : E + 1 + line; };
  auto finish = [&](i32 x, i32 y) {
    x = clamp(x, -kMaxGridLine, lim - 1);
    y = clamp(y, x + 1, lim);
    *s = x, *e = y;
    return true;
  };
  if (as && bs) bl = bs = 0;
  if (al && bl) {
    i32 x = idx(al), y = idx(bl);
    if (x > y) swap(x, y);
    if (x == y) y = x + 1;
    return finish(x, y);
  }
  if (al) {
    i32 x = idx(al);
    return finish(x, x + (bs ? bs : 1));
  }
  if (bl) {
    i32 y = idx(bl);
    return finish(y - (as ? as : 1), y);
  }
  *span = as ? as : (bs ? bs : 1);
  return false;
}

// Explicit tracks of one axis with auto repetitions expanded. repeat_first/repeat_n: the repeated
// range in the expansion (auto-fit collapses its empty tracks).
static Track* explicit_tracks(const TrackList* tl, u32 reps, u32* n, u32* repeat_first, u32* repeat_n) {
  *n = 0;
  *repeat_first = *repeat_n = 0;
  if (!tl || !tl->count) return nullptr;
  bool has_rep = tl->repeat_at != 0xFFFF;
  u32 total = has_rep ? tl->count - tl->repeat_count + reps * tl->repeat_count : tl->count;
  Track* out = arena_array<Track>(*g.arena, total);
  for (u32 i = 0; i < tl->count; i++) {
    if (has_rep && i == tl->repeat_at) {
      *repeat_first = *n;
      for (u32 r = 0; r < reps; r++)
        for (u32 j = 0; j < tl->repeat_count; j++) out[(*n)++] = tl->tracks[tl->repeat_at + j];
      *repeat_n = *n - *repeat_first;
      i += tl->repeat_count - 1;
      continue;
    }
    out[(*n)++] = tl->tracks[i];
  }
  return out;
}

// Places the items (8.5) and creates the tracks. cw, chd: the content box (-1: indefinite) for
// auto repetitions.
static Grid grid_place(const LayoutStyle& s, Kids kids, f32 cw, f32 chd, f32 maxw, f32 maxh, f32 minw, f32 minh) {
  Grid g2;
  g2.gap[0] = resolve_gap(s.gap_column, cw < 0 ? 0 : cw);
  g2.gap[1] = resolve_gap(s.gap_row, chd < 0 ? 0 : chd);
  const TrackList* tl[2] = {s.grid_template_columns, s.grid_template_rows};
  const TrackList* al[2] = {s.grid_auto_columns, s.grid_auto_rows};
  Track* ex[2];
  u32 rep_first[2], rep_n[2];
  f32 sizes[2] = {cw, chd}, maxs[2] = {maxw, maxh}, mins[2] = {minw, minh};
  for (u32 a = 0; a < 2; a++) {
    u32 reps = tl[a] && tl[a]->repeat_at != 0xFFFF ? auto_repeats(tl[a], sizes[a], maxs[a], mins[a], g2.gap[a]) : 0;
    ex[a] = explicit_tracks(tl[a], reps, &g2.explicit_n[a], &rep_first[a], &rep_n[a]);
  }
  // Items in order-modified document order.
  g2.items = arena_array<GridItem>(*g.arena, kids.n ? kids.n : 1);
  for (u32 i = 0; i < kids.n; i++) {
    Element* c = kids.v[i];
    const LayoutStyle& cs = ls(c);
    if (is_oof(cs)) continue;
    GridItem& it = g2.items[g2.n++];
    it = {};
    it.el = c;
    it.s = &cs;
    it.index = i;
    it.bl = kNoBaseline;
  }
  for (u32 i = 1; i < g2.n; i++) {
    GridItem t = g2.items[i];
    u32 j = i;
    for (; j > 0 && g2.items[j - 1].s->order > t.s->order; j--) g2.items[j] = g2.items[j - 1];
    g2.items[j] = t;
  }
  bool col_flow = s.grid_auto_flow == GridFlow::Column || s.grid_auto_flow == GridFlow::ColumnDense;
  bool dense = s.grid_auto_flow == GridFlow::RowDense || s.grid_auto_flow == GridFlow::ColumnDense;
  u32 mi = col_flow ? 1 : 0, ma = 1 - mi;  // minor axis (filled first), major axis (grows)
  // Resolve definite positions and the implicit tracks before the explicit grid.
  u8* def = arena_array<u8>(*g.arena, g2.n ? g2.n : 1);  // bit per axis
  i32* span = arena_array<i32>(*g.arena, 2 * (g2.n ? g2.n : 1));
  i32 lo[2] = {0, 0};
  for (u32 i = 0; i < g2.n; i++) {
    GridItem& it = g2.items[i];
    def[i] = 0;
    GridLine st[2] = {it.s->grid_column_start, it.s->grid_row_start};
    GridLine en[2] = {it.s->grid_column_end, it.s->grid_row_end};
    for (u32 a = 0; a < 2; a++) {
      if (place_axis(st[a], en[a], (i32)g2.explicit_n[a], &it.a0[a], &it.a1[a], &span[2 * i + a])) {
        def[i] |= (u8)(1u << a);
        lo[a] = min(lo[a], it.a0[a]);
        span[2 * i + a] = it.a1[a] - it.a0[a];
      }
    }
  }
  i32 cnt[2];
  for (u32 a = 0; a < 2; a++) {
    g2.offset[a] = -lo[a];
    cnt[a] = (i32)g2.explicit_n[a] + g2.offset[a];
  }
  for (u32 i = 0; i < g2.n; i++) {
    GridItem& it = g2.items[i];
    for (u32 a = 0; a < 2; a++) {
      if (!(def[i] & (1u << a))) continue;
      it.a0[a] += g2.offset[a];
      it.a1[a] += g2.offset[a];
      cnt[a] = max(cnt[a], it.a1[a]);
    }
  }
  // Occupancy: rows along the major axis, `stride` cells along the minor axis.
  i64 stride64 = cnt[mi];
  i32 max_span_mi = 1;
  for (u32 i = 0; i < g2.n; i++) {
    if (def[i] & (1u << mi)) continue;
    i32 sp = span[2 * i + mi];
    max_span_mi = max(max_span_mi, sp);
    if (def[i] == (1u << ma)) stride64 += sp;
  }
  i32 stride_floor = max(cnt[mi], max_span_mi);
  i32 stride_cap = max(stride_floor, kMaxGridTracks);
  i32 stride = (i32)clamp<i64>(stride64, stride_floor, stride_cap);
  i32 max_occ_rows = max(cnt[ma], (i32)min<usize>((usize)INT32_MAX, kMaxGridOccupancy / (usize)stride));
  i32 rows_cap = min(max_occ_rows, max(cnt[ma], 8));
  u8* occ = (u8*)arena_alloc_zero(*g.arena, (usize)rows_cap * (usize)stride, 1);
  auto ensure = [&](i32 rows) {
    if (rows <= rows_cap) return;
    i32 doubled = rows_cap <= max_occ_rows / 2 ? rows_cap * 2 : max_occ_rows;
    i32 nc = min(max_occ_rows, max(rows, doubled));
    if (nc <= rows_cap) return;
    u8* o = (u8*)arena_alloc_zero(*g.arena, (usize)nc * (usize)stride, 1);
    memcpy(o, occ, (usize)rows_cap * (usize)stride);
    occ = o;
    rows_cap = nc;
  };
  auto fits = [&](i32 maj, i32 majn, i32 min0, i32 minn) {
    if (maj < 0 || min0 < 0 || majn <= 0 || minn <= 0 || min0 + minn > stride) return false;
    if (maj >= max_occ_rows || majn > max_occ_rows - maj) return true;
    ensure(maj + majn);
    for (i32 r = maj; r < maj + majn; r++)
      for (i32 c = min0; c < min0 + minn; c++)
        if (occ[(usize)r * (usize)stride + (usize)c]) return false;
    return true;
  };
  auto mark = [&](GridItem& it) {
    if (it.a1[ma] > max_occ_rows) {
      i32 sp = clamp(it.a1[ma] - it.a0[ma], 1, max_occ_rows);
      it.a1[ma] = max_occ_rows;
      it.a0[ma] = max_occ_rows - sp;
    }
    ensure(it.a1[ma]);
    for (i32 r = it.a0[ma]; r < it.a1[ma]; r++)
      for (i32 c = it.a0[mi]; c < it.a1[mi]; c++) occ[(usize)r * (usize)stride + (usize)c] = 1;
    cnt[ma] = max(cnt[ma], it.a1[ma]);
    cnt[mi] = max(cnt[mi], it.a1[mi]);
  };
  for (u32 i = 0; i < g2.n; i++)
    if (def[i] == 3) mark(g2.items[i]);
  // Items locked to a major-axis line (8.5 step 2).
  {
    i32* cursor = arena_array<i32>(*g.arena, (usize)max(cnt[ma], 1));
    i32 ncur = max(cnt[ma], 1);
    for (i32 r = 0; r < ncur; r++) cursor[r] = 0;
    for (u32 i = 0; i < g2.n; i++) {
      if (def[i] != (1u << ma)) continue;
      GridItem& it = g2.items[i];
      i32 sp = span[2 * i + mi];
      i32 c = dense || it.a0[ma] >= ncur ? 0 : cursor[it.a0[ma]];
      while (c + sp > stride || !fits(it.a0[ma], it.a1[ma] - it.a0[ma], c, sp)) {
        if (c + sp > stride) break;
        c++;
      }
      it.a0[mi] = c;
      it.a1[mi] = c + sp;
      if (it.a1[mi] > stride) it.a1[mi] = stride, it.a0[mi] = stride - sp;
      if (!dense && it.a0[ma] < ncur) cursor[it.a0[ma]] = it.a1[mi];
      mark(it);
    }
  }
  // The minor axis count (step 3), then the remaining items (step 4).
  for (u32 i = 0; i < g2.n; i++)
    if (!(def[i] & (1u << mi))) cnt[mi] = max(cnt[mi], span[2 * i + mi]);
  i32 cur_ma = 0, cur_mi = 0;
  for (u32 i = 0; i < g2.n; i++) {
    if (def[i] == 3 || def[i] == (1u << ma)) continue;
    GridItem& it = g2.items[i];
    i32 sma = span[2 * i + ma];
    if (def[i] & (1u << mi)) {
      i32 sm = it.a1[mi] - it.a0[mi];
      if (dense) cur_ma = 0;
      else if (it.a0[mi] < cur_mi) cur_ma++;
      cur_mi = it.a0[mi];
      while (!fits(cur_ma, sma, it.a0[mi], sm)) cur_ma++;
      it.a0[ma] = cur_ma;
      it.a1[ma] = cur_ma + sma;
    } else {
      i32 smi = span[2 * i + mi];
      if (dense) cur_ma = cur_mi = 0;
      for (;;) {
        bool found = false;
        for (; cur_mi + smi <= cnt[mi]; cur_mi++) {
          if (fits(cur_ma, sma, cur_mi, smi)) {
            found = true;
            break;
          }
        }
        if (found) break;
        cur_ma++;
        cur_mi = 0;
      }
      it.a0[ma] = cur_ma, it.a1[ma] = cur_ma + sma;
      it.a0[mi] = cur_mi, it.a1[mi] = cur_mi + smi;
    }
    mark(it);
  }
  // Tracks: explicit ones from the template, implicit ones cycling through grid-auto-*.
  for (u32 a = 0; a < 2; a++) {
    g2.count[a] = (u32)max(cnt[a], 0);
    g2.t[a] = arena_array<GridTrack>(*g.arena, g2.count[a] ? g2.count[a] : 1);
    u32 an = al[a] && al[a]->count ? al[a]->count : 0;
    for (u32 i = 0; i < g2.count[a]; i++) {
      i32 x = (i32)i - g2.offset[a];
      const Track* tr = &kAutoTrack;
      if (x >= 0 && x < (i32)g2.explicit_n[a]) tr = &ex[a][x];
      else if (an && x >= (i32)g2.explicit_n[a]) tr = &al[a]->tracks[(u32)(x - (i32)g2.explicit_n[a]) % an];
      else if (an) tr = &al[a]->tracks[an - 1 - (u32)(-x - 1) % an];
      GridTrack& t = g2.t[a][i];
      t = {};
      t.mn = tr->min;
      t.mx = tr->max;
      // A flexible minimum is invalid; it behaves as auto.
      if (t.mn.kind == BreadthKind::Fr) t.mn.kind = BreadthKind::Auto;
    }
    // auto-fit: repeated tracks without items collapse.
    if (tl[a] && tl[a]->repeat_fit && rep_n[a]) {
      for (u32 j = rep_first[a]; j < rep_first[a] + rep_n[a]; j++) {
        u32 ti = j + (u32)g2.offset[a];
        bool used = false;
        for (u32 i = 0; i < g2.n && !used; i++) used = g2.items[i].a0[a] <= (i32)ti && (i32)ti < g2.items[i].a1[a];
        if (!used) g2.t[a][ti].collapsed = true;
      }
    }
  }
  return g2;
}

static bool pct_tracks(const TrackList* tl) {
  if (!tl) return false;
  for (u32 i = 0; i < tl->count; i++)
    if (pct(tl->tracks[i].min.len) || pct(tl->tracks[i].max.len)) return true;
  return false;
}

static bool placed_pct_rows(const Grid& gr) {
  for (u32 i = 0; i < gr.count[1]; i++) {
    const GridTrack& row = gr.t[1][i];
    if (!row.collapsed && (pct(row.mn.len) || pct(row.mx.len))) return true;
  }
  return false;
}

IW_INLINE bool intrinsic_kind(BreadthKind k);

// Whether track sizing reads the items' contributions along axis a: some track is sized by its
// content, or flexible tracks are sized against an indefinite space.
static bool grid_needs_contributions(const Grid& gr, u32 a, bool definite) {
  for (u32 i = 0; i < gr.count[a]; i++) {
    const GridTrack& t = gr.t[a][i];
    if (intrinsic_kind(t.mn.kind) || intrinsic_kind(t.mx.kind) || (t.mx.kind == BreadthKind::Fr && !definite) ||
        (t.mn.kind == BreadthKind::Length && t.mn.len.pct != 0 && !definite))
      return true;
  }
  return false;
}

IW_INLINE bool intrinsic_kind(BreadthKind k) {
  return k == BreadthKind::Auto || k == BreadthKind::MinContent || k == BreadthKind::MaxContent ||
         k == BreadthKind::FitContent;
}

// Contributions of every item along one axis. Rows use the items' widths from the column sizes.
static void grid_contributions(Grid& gr, const LayoutStyle& gs, u32 a, f32 basis) {
  for (u32 i = 0; i < gr.n; i++) {
    GridItem& it = gr.items[i];
    const LayoutStyle& cs = *it.s;
    if (a == 0) {
      Box bx = box_of(it.el, -1);
      it.cmin[0] = contribution(it.el, true, -1);
      it.cmax[0] = contribution(it.el, false, -1);
      LayoutCache* c = cache_for(it.el);
      if (c->fixed_w >= 0 || (cs.width.kind == LenKind::Fixed && cs.width.pct == 0)) {
        it.cminimum[0] = it.cmin[0];
        continue;
      }
      f32 pb = bx.pbx(), mn;
      if (cs.min_width.kind == LenKind::Auto) {
        // Automatic minimum (6.6): spanning an auto minimum, and no flexible track when spanning several.
        bool auto_track = false, all_fixed = true, flex = false;
        f32 fixed_sum = it.a1[0] - it.a0[0] > 1 ? gr.gap[0] * (f32)(it.a1[0] - it.a0[0] - 1) : 0;
        for (i32 t = it.a0[0]; t < it.a1[0]; t++) {
          const GridTrack& tr = gr.t[0][t];
          auto_track |= tr.mn.kind == BreadthKind::Auto;
          flex |= tr.mx.kind == BreadthKind::Fr;
          if (tr.mx.kind == BreadthKind::Length) fixed_sum += resolve(tr.mx.len, basis < 0 ? 0 : basis);
          else all_fixed = false;
        }
        mn = pb;
        if (auto_track && !(flex && it.a1[0] - it.a0[0] > 1) && !scroller(cs)) {
          f32 content = is_replaced(it.el) ? it.cmin[0] - bx.mx() : content_widths(it.el).min + pb;
          content = min(content, max_width_of(it.el, cs, -1, pb));
          if (all_fixed) content = min(content, fixed_sum - bx.mx());
          mn = max(content, pb);
        }
      } else {
        mn = max(min_width_of(it.el, cs, -1, pb), pb);
      }
      it.cminimum[0] = min(mn + bx.mx(), it.cmin[0]);
    } else {
      // The width the item gets in its columns: stretched or fit-content.
      f32 aw = it.a1[0] - it.a0[0] > 1 ? gr.gap[0] * (f32)(it.a1[0] - it.a0[0] - 1) : 0;
      for (i32 t = it.a0[0]; t < it.a1[0]; t++) aw += gr.t[0][t].collapsed ? 0 : gr.t[0][t].size;
      it.area_w = aw;
      it.bx = box_of(it.el, aw);
      Align js = cs.justify_self == Align::Auto ? gs.justify_items : cs.justify_self;
      f32 avail = aw - it.bx.mx();
      f32 wd = fixed_size(cs.width, aw, cs.box_sizing, it.bx.pbx());
      it.stretch_w = wd < 0 && (js == Align::Normal || js == Align::Stretch) && !(it.bx.mauto & (1u << SideLeft)) &&
                     !(it.bx.mauto & (1u << SideRight)) && !is_replaced(it.el) &&
                     (cs.aspect_ratio == 0 || cs.height.kind == LenKind::Auto) && cs.width.kind == LenKind::Auto;
      if (it.stretch_w) {
        it.w = clamp_width(it.el, cs, aw, it.bx.pbx(), avail);
      } else {
        Key fk{.kw = -1, .kh = -1, .aw = aw, .pw = aw, .ph = -1, .flags = 0};
        it.w = is_replaced(it.el) ? replaced_size(it.el, cs, fk, it.bx).x : used_width(it.el, cs, fk, it.bx);
      }
      Key k{.kw = it.w, .kh = -1, .aw = 0, .pw = aw, .ph = -1, .flags = KIndependent};
      Result r = measure(it.el, k);
      it.bl = r.first;
      it.mh = r.h;
      it.cmin[1] = it.cmax[1] = r.h + it.bx.my();
      f32 hd = fixed_size(cs.height, -1, cs.box_sizing, it.bx.pby());
      if (hd >= 0 || cs.min_height.kind != LenKind::Auto || scroller(cs)) {
        f32 mn = cs.min_height.kind == LenKind::Fixed ? min_height_of(cs, -1, it.bx.pby()) : it.bx.pby();
        it.cminimum[1] = hd >= 0 ? it.cmin[1] : min(max(mn, it.bx.pby()) + it.bx.my(), it.cmin[1]);
      } else {
        it.cminimum[1] = it.cmin[1];
      }
    }
  }
}

// 12.5.1: distributes the extra space an item needs over the affected tracks it spans.
template<typename Affected>
static void grid_distribute(GridTrack* t, const GridItem& it, u32 a, f32 contrib, f32 gap, bool to_limits, GridContrib kind,
                            bool by_flex, Affected affected) {
  i32 s0 = it.a0[a], s1 = it.a1[a];
  f32 sum = s1 - s0 > 1 ? gap * (f32)(s1 - s0 - 1) : 0;
  u32 na = 0;
  for (i32 i = s0; i < s1; i++) {
    sum += to_limits ? (t[i].limit >= kInf ? t[i].base : t[i].limit) : t[i].base;
    if (affected(t[i])) na++;
  }
  f32 space = contrib - sum;
  if (space <= 0 || na == 0) return;
  for (i32 i = s0; i < s1; i++) {
    t[i].incurred = 0;
    t[i].frozen = !affected(t[i]);
  }
  auto size_of = [&](const GridTrack& x) { return to_limits ? (x.limit >= kInf ? x.base : x.limit) : x.base; };
  auto limit_of = [&](const GridTrack& x) -> f32 {
    if (to_limits) return x.growable ? kInf : x.limit;
    f32 l = x.limit;
    if (x.mx.kind == BreadthKind::FitContent) l = min(l, max(x.base, resolve(x.mx.len, 0)));
    return l;
  };
  auto spread = [&](auto eligible, bool capped) {
    for (u32 iter = 0; iter < 64 && space > 1e-6f; iter++) {
      f32 wsum = 0;
      for (i32 i = s0; i < s1; i++)
        if (!t[i].frozen && eligible(t[i])) wsum += by_flex ? t[i].mx.fr : 1;
      if (wsum <= 0) break;
      f32 used = 0;
      for (i32 i = s0; i < s1; i++) {
        GridTrack& x = t[i];
        if (x.frozen || !eligible(x)) continue;
        f32 share = space * (by_flex ? x.mx.fr : 1) / wsum;
        f32 room = capped ? limit_of(x) - size_of(x) - x.incurred : kInf;
        if (!capped && x.mx.kind == BreadthKind::FitContent && kind == GcMaxContent)
          room = max(0.0f, resolve(x.mx.len, 0) - size_of(x) - x.incurred);
        f32 give = min(share, max(room, 0.0f));
        x.incurred += give;
        used += give;
        if (give < share || room <= give) x.frozen = true;
      }
      space -= used;
      if (used <= 0) break;
    }
  };
  spread([](const GridTrack&) { return true; }, true);
  if (space > 1e-6f) {
    // Beyond the limits: tracks whose maximum can still grow, else every affected track.
    auto pick = [&](const GridTrack& x) {
      if (!affected(x)) return false;
      if (to_limits) return true;
      if (kind == GcMaxContent) return x.mx.kind == BreadthKind::MaxContent || x.mx.kind == BreadthKind::Auto || x.mx.kind == BreadthKind::FitContent;
      return intrinsic_kind(x.mx.kind);
    };
    bool any = false;
    for (i32 i = s0; i < s1; i++) {
      t[i].frozen = false;
      any |= pick(t[i]);
    }
    if (any) spread(pick, false);
    else spread([&](const GridTrack& x) { return affected(x); }, false);
  }
  for (i32 i = s0; i < s1; i++)
    if (affected(t[i])) t[i].planned = max(t[i].planned, t[i].incurred);
}

// Track sizing algorithm (12.3 - 12.8) for axis a. avail: the content size, or kMinContent /
// kMaxContent when the grid is sized under that constraint, or kInf when it is indefinite (rows of
// an auto-height grid). min_size, max_size: the content box limits (12.7 flexible track rule).
static void grid_size_tracks(Grid& gr, u32 a, f32 avail, f32 min_size, f32 max_size, Align content_align) {
  GridTrack* t = gr.t[a];
  u32 n = gr.count[a];
  f32 gap = gr.gap[a];
  bool definite = avail >= 0 && avail < kInf;
  bool under_min = avail == kMinContent, under_max = avail == kMaxContent || avail >= kInf;
  f32 basis = definite ? avail : -1;
  auto is_flex = [](const GridTrack& x) { return x.mx.kind == BreadthKind::Fr; };
  // 12.4: initial base sizes and growth limits. Percentages of an indefinite size behave as auto.
  for (u32 i = 0; i < n; i++) {
    GridTrack& x = t[i];
    if (x.mn.kind == BreadthKind::Length && x.mn.len.pct != 0 && basis < 0) x.mn.kind = BreadthKind::Auto;
    if (x.mx.kind == BreadthKind::Length && x.mx.len.pct != 0 && basis < 0) x.mx.kind = BreadthKind::Auto;
    x.base = x.mn.kind == BreadthKind::Length ? max(0.0f, resolve(x.mn.len, basis)) : 0;
    x.limit = x.mx.kind == BreadthKind::Length ? max(0.0f, resolve(x.mx.len, basis)) : kInf;
    if (x.limit < x.base) x.limit = x.base;
    x.growable = false;
    x.planned = 0;
    if (x.collapsed) x.base = x.limit = 0;
  }
  auto crosses_flex = [&](const GridItem& it) {
    for (i32 i = it.a0[a]; i < it.a1[a]; i++)
      if (is_flex(t[i])) return true;
    return false;
  };
  // Contribution used for intrinsic minimums: the minimum contribution, or under a min/max-content
  // constraint the limited min/max-content contribution (capped by fixed maximums).
  auto min_contrib = [&](const GridItem& it) -> f32 {
    if (!under_min && !(avail == kMaxContent)) return it.cminimum[a];
    f32 c = under_min ? it.cmin[a] : it.cmax[a];
    f32 cap = it.a1[a] - it.a0[a] > 1 ? gap * (f32)(it.a1[a] - it.a0[a] - 1) : 0;
    bool fixed = true;
    for (i32 i = it.a0[a]; i < it.a1[a]; i++) {
      if (t[i].mx.kind == BreadthKind::Length) cap += t[i].limit;
      else if (t[i].mx.kind == BreadthKind::FitContent) cap += resolve(t[i].mx.len, 0);
      else fixed = false;
    }
    if (fixed) c = min(c, cap);
    return max(c, it.cminimum[a]);
  };
  // 12.5 step 2: items spanning one non-flexible track.
  for (u32 ii = 0; ii < gr.n; ii++) {
    const GridItem& it = gr.items[ii];
    if (it.a1[a] - it.a0[a] != 1) continue;
    GridTrack& x = t[it.a0[a]];
    if (is_flex(x) || x.collapsed) continue;
    switch (x.mn.kind) {
      case BreadthKind::MinContent: x.base = max(x.base, it.cmin[a]); break;
      case BreadthKind::MaxContent: x.base = max(x.base, it.cmax[a]); break;
      case BreadthKind::Auto: x.base = max(x.base, min_contrib(it)); break;
      default: break;
    }
    f32 lim = -1;
    switch (x.mx.kind) {
      case BreadthKind::MinContent: lim = it.cmin[a]; break;
      case BreadthKind::MaxContent:
      case BreadthKind::Auto: lim = it.cmax[a]; break;
      case BreadthKind::FitContent: lim = min(it.cmax[a], max(resolve(x.mx.len, 0), it.cmin[a])); break;
      default: break;
    }
    if (lim >= 0) x.limit = x.limit >= kInf ? lim : max(x.limit, lim);
  }
  for (u32 i = 0; i < n; i++)
    if (t[i].limit < kInf && t[i].limit < t[i].base) t[i].limit = t[i].base;
  // Steps 3 and 4: spanning items by span size, then items crossing flexible tracks.
  i32 max_span = 1;
  for (u32 ii = 0; ii < gr.n; ii++) max_span = max(max_span, gr.items[ii].a1[a] - gr.items[ii].a0[a]);
  auto run_group = [&](auto in_group, bool flex_step) {
    auto aff_ok = [&](const GridTrack& x) { return flex_step ? is_flex(x) : !is_flex(x); };
    auto pass = [&](bool to_limits, GridContrib kind, auto pred) {
      for (u32 i = 0; i < n; i++) t[i].planned = 0;
      for (u32 ii = 0; ii < gr.n; ii++) {
        const GridItem& it = gr.items[ii];
        if (!in_group(it)) continue;
        f32 c = kind == GcMinimum ? min_contrib(it) : kind == GcMinContent ? it.cmin[a] : it.cmax[a];
        grid_distribute(t, it, a, c, gap, to_limits, kind, flex_step,
                        [&](const GridTrack& x) { return !x.collapsed && aff_ok(x) && pred(x); });
      }
      for (u32 i = 0; i < n; i++) {
        GridTrack& x = t[i];
        if (x.planned <= 0) continue;
        if (!to_limits) {
          x.base += x.planned;
        } else if (x.limit >= kInf) {
          x.limit = x.base + x.planned;
          x.growable = true;
        } else {
          x.limit += x.planned;
        }
      }
      for (u32 i = 0; i < n; i++)
        if (t[i].limit < kInf && t[i].limit < t[i].base) t[i].limit = t[i].base;
    };
    pass(false, GcMinimum, [](const GridTrack& x) { return intrinsic_kind(x.mn.kind) && x.mn.kind != BreadthKind::FitContent; });
    pass(false, GcMinContent, [](const GridTrack& x) { return x.mn.kind == BreadthKind::MinContent || x.mn.kind == BreadthKind::MaxContent; });
    pass(false, GcMaxContent, [&](const GridTrack& x) {
      return x.mn.kind == BreadthKind::MaxContent || (x.mn.kind == BreadthKind::Auto && avail == kMaxContent);
    });
    if (flex_step) return;
    pass(true, GcMinContent, [](const GridTrack& x) { return intrinsic_kind(x.mx.kind); });
    pass(true, GcMaxContent, [](const GridTrack& x) {
      return x.mx.kind == BreadthKind::MaxContent || x.mx.kind == BreadthKind::Auto || x.mx.kind == BreadthKind::FitContent;
    });
    for (u32 i = 0; i < n; i++) t[i].growable = false;
  };
  for (i32 sp = 2; sp <= max_span; sp++) {
    bool any = false;
    for (u32 ii = 0; ii < gr.n && !any; ii++) any = gr.items[ii].a1[a] - gr.items[ii].a0[a] == sp && !crosses_flex(gr.items[ii]);
    if (any) run_group([&](const GridItem& it) { return it.a1[a] - it.a0[a] == sp && !crosses_flex(it); }, false);
  }
  run_group([&](const GridItem& it) { return crosses_flex(it); }, true);
  // Step 5: tracks still without a growth limit take their base size.
  for (u32 i = 0; i < n; i++)
    if (t[i].limit >= kInf) t[i].limit = t[i].base;

  auto gaps_total = [&]() {
    u32 live = 0;
    for (u32 i = 0; i < n; i++) live += t[i].collapsed ? 0 : 1;
    return live > 1 ? gap * (f32)(live - 1) : 0;
  };
  auto sum_base = [&]() {
    f32 s = gaps_total();
    for (u32 i = 0; i < n; i++) s += t[i].base;
    return s;
  };
  // 12.6 maximize tracks.
  if (under_max) {
    for (u32 i = 0; i < n; i++) t[i].base = t[i].limit;
  } else if (definite) {
    f32 free = avail - sum_base();
    for (u32 iter = 0; iter < 64 && free > 1e-6f; iter++) {
      u32 open = 0;
      for (u32 i = 0; i < n; i++) open += t[i].base < t[i].limit ? 1 : 0;
      if (!open) break;
      f32 share = free / (f32)open, used = 0;
      for (u32 i = 0; i < n; i++) {
        GridTrack& x = t[i];
        if (x.base >= x.limit) continue;
        f32 give = min(share, x.limit - x.base);
        x.base += give;
        used += give;
      }
      free -= used;
    }
  }
  // 12.7 expand flexible tracks.
  bool any_flex = false;
  for (u32 i = 0; i < n; i++) any_flex |= is_flex(t[i]) && !t[i].collapsed;
  if (any_flex && !under_min) {
    // Finds the size of an fr filling `space` over the tracks [s0, s1) (12.7.1).
    auto find_fr = [&](i32 s0, i32 s1, f32 space) {
      u8* inflex = arena_array<u8>(*g.arena, (usize)(s1 - s0));
      i32 live = 0;
      for (i32 i = s0; i < s1; i++) {
        inflex[i - s0] = is_flex(t[i]) && !t[i].collapsed ? 0 : 1;
        live += t[i].collapsed ? 0 : 1;
      }
      for (;;) {
        f32 left = space - (live > 1 ? gap * (f32)(live - 1) : 0), flex = 0;
        for (i32 i = s0; i < s1; i++) {
          if (inflex[i - s0]) left -= t[i].base;
          else flex += t[i].mx.fr;
        }
        f32 fr = left / max(flex, 1.0f);
        bool again = false;
        for (i32 i = s0; i < s1; i++) {
          if (!inflex[i - s0] && t[i].mx.fr * fr < t[i].base) {
            inflex[i - s0] = 1;
            again = true;
          }
        }
        if (!again) return __builtin_isfinite(fr) ? max(0.0f, fr) : 0.0f;
      }
    };
    auto expand = [&](f32 fr) {
      for (u32 i = 0; i < n; i++)
        if (is_flex(t[i]) && !t[i].collapsed && t[i].mx.fr * fr > t[i].base) t[i].base = t[i].mx.fr * fr;
    };
    if (definite) {
      expand(find_fr(0, (i32)n, avail));
    } else {
      f32 fr = 0;
      for (u32 i = 0; i < n; i++)
        if (is_flex(t[i])) fr = max(fr, t[i].mx.fr > 1 ? t[i].base / t[i].mx.fr : t[i].base);
      for (u32 ii = 0; ii < gr.n; ii++) {
        const GridItem& it = gr.items[ii];
        if (crosses_flex(it)) fr = max(fr, find_fr(it.a0[a], it.a1[a], it.cmax[a]));
      }
      // Base sizes before expanding, to redo the step against the min or max size.
      f32* saved = arena_array<f32>(*g.arena, n ? n : 1);
      for (u32 i = 0; i < n; i++) saved[i] = t[i].base;
      expand(fr);
      f32 total = sum_base();
      f32 target = total < min_size ? min_size : (total > max_size ? max_size : -1);
      if (target >= 0) {
        for (u32 i = 0; i < n; i++) t[i].base = saved[i];
        expand(find_fr(0, (i32)n, target));
      }
    }
  }
  // 12.8 stretch auto tracks.
  if (definite && (content_align == Align::Normal || content_align == Align::Stretch)) {
    f32 free = avail - sum_base();
    u32 autos = 0;
    for (u32 i = 0; i < n; i++) autos += t[i].mx.kind == BreadthKind::Auto && !t[i].collapsed ? 1 : 0;
    if (free > 0 && autos)
      for (u32 i = 0; i < n; i++)
        if (t[i].mx.kind == BreadthKind::Auto && !t[i].collapsed) t[i].base += free / (f32)autos;
  }
  for (u32 i = 0; i < n; i++) t[i].size = t[i].collapsed ? 0 : t[i].base;
}

// Track positions from content alignment (10.5). size: the content box size along the axis.
static void grid_position_tracks(Grid& gr, u32 a, f32 size, Align al) {
  GridTrack* t = gr.t[a];
  u32 n = gr.count[a], live = 0;
  f32 used = 0;
  for (u32 i = 0; i < n; i++) {
    used += t[i].size;
    live += t[i].collapsed ? 0 : 1;
  }
  f32 gap = gr.gap[a];
  used += live > 1 ? gap * (f32)(live - 1) : 0;
  f32 free = size - used, off = 0, between = 0;
  if (!__builtin_isfinite(free)) free = 0;
  switch (al) {
    case Align::End:
    case Align::FlexEnd: off = free; break;
    case Align::Center: off = free * 0.5f; break;
    case Align::SpaceBetween:
      if (live > 1 && free > 0) between = free / (f32)(live - 1);
      break;
    case Align::SpaceAround:  // overflowing: safe center, i.e. start
      if (free > 0 && live) between = free / (f32)live, off = between * 0.5f;
      break;
    case Align::SpaceEvenly:
      if (free > 0) between = free / (f32)(live + 1), off = between;
      break;
    default: break;
  }
  f32 pos = off;
  bool first = true;
  for (u32 i = 0; i < n; i++) {
    if (t[i].collapsed) {
      t[i].pos = pos;
      continue;
    }
    if (!first) pos += gap + between;
    first = false;
    t[i].pos = pos;
    pos += t[i].size;
  }
}

static Result grid_layout(Element* e, const LayoutStyle& s, const Key& k) {
  ArenaScope scope(*g.arena);
  Box bx = styled_box(e, e->layout_cache, k.pw);
  f32 w = used_width(e, s, k, bx);
  f32 cw = max(0.0f, w - bx.pbx());
  f32 hd = definite_height(s, k, bx, w);
  f32 chd = hd >= 0 ? max(0.0f, hd - bx.pby()) : -1;
  f32 pby = bx.pby();
  f32 maxh = k.flags & KAutoHeight ? kInf : max_height_of(s, k.ph, pby);
  f32 minh = k.flags & KAutoHeight ? 0 : min_height_of(s, k.ph, pby);
  Kids kids = collect(e, true);
  if (pct(s.gap_row) || pct_tracks(s.grid_template_rows) || pct_tracks(s.grid_auto_rows))
    e->layout_cache->flags |= CHeightSensitive;
  Grid gr = grid_place(s, kids, cw, chd, kInf, maxh < kInf ? maxh - pby : kInf, 0, max(0.0f, minh - pby));
  if (grid_needs_contributions(gr, 0, cw >= 0)) grid_contributions(gr, s, 0, cw);
  grid_size_tracks(gr, 0, cw, 0, kInf, s.justify_content);
  grid_contributions(gr, s, 1, chd);
  // Baseline-aligned items in a row share a baseline: their contributions include the shim.
  for (u32 i = 0; i < gr.n; i++) {
    GridItem& it = gr.items[i];
    Align as = it.s->align_self == Align::Auto ? s.align_items : it.s->align_self;
    it.baseline = (as == Align::Baseline || as == Align::LastBaseline) && it.a1[1] - it.a0[1] == 1;
    if (it.baseline) mark_baseline_read(it.el);
  }
  f32* row_asc = arena_array<f32>(*g.arena, gr.count[1] ? gr.count[1] : 1);
  for (u32 r = 0; r < gr.count[1]; r++) row_asc[r] = 0;
  for (u32 i = 0; i < gr.n; i++) {
    GridItem& it = gr.items[i];
    if (!it.baseline) continue;
    f32 b = it.bx.m[SideTop] + (has_bl(it.bl) ? it.bl : it.cmin[1] - it.bx.my());
    row_asc[it.a0[1]] = max(row_asc[it.a0[1]], b);
  }
  for (u32 i = 0; i < gr.n; i++) {
    GridItem& it = gr.items[i];
    if (!it.baseline) continue;
    f32 b = it.bx.m[SideTop] + (has_bl(it.bl) ? it.bl : it.cmin[1] - it.bx.my());
    f32 shim = row_asc[it.a0[1]] - b;
    it.cmin[1] += shim, it.cmax[1] += shim, it.cminimum[1] += shim;
  }
  f32 minc = max(0.0f, minh - pby), maxc = maxh < kInf ? max(0.0f, maxh - pby) : kInf;
  u32 live_rows = 0;
  for (u32 i = 0; i < gr.count[1]; i++) live_rows += gr.t[1][i].collapsed ? 0 : 1;
  // Intrinsic sizing treats percentage tracks as auto. Keep their definitions if the resolved
  // gap will need a final track distribution; the item contributions do not change.
  bool cyclic_gap = live_rows > 1 && pct(s.gap_row) && (chd < 0 || (k.flags & KIntrinsicGridRows));
  bool percent_rows = cyclic_gap && placed_pct_rows(gr);
  bool redistribute = cyclic_gap && (percent_rows || grid_needs_contributions(gr, 1, false));
  if (cyclic_gap && chd >= 0) {
    // Flex kept the measured content basis. Rows that need the final gutter can use chd
    // directly; otherwise maximize with the intrinsic gap before placing the rows.
    f32 intrinsic_gap = resolve_gap(s.gap_row, 0);
    cyclic_gap = !redistribute && intrinsic_gap != gr.gap[1];
    if (cyclic_gap) gr.gap[1] = intrinsic_gap;
  }
  GridTrack* final_rows = nullptr;
  if (cyclic_gap && percent_rows) {
    final_rows = arena_array<GridTrack>(*g.arena, gr.count[1]);
    memcpy(final_rows, gr.t[1], gr.count[1] * sizeof(GridTrack));
  }
  grid_size_tracks(gr, 1, chd >= 0 && !cyclic_gap ? chd : kInf, minc, maxc, s.align_content);
  f32 rows = 0;
  for (u32 i = 0; i < gr.count[1]; i++) rows += gr.t[1][i].size;
  rows += live_rows > 1 ? gr.gap[1] * (f32)(live_rows - 1) : 0;

  Result r;
  own_margins(r, bx);
  r.w = w;
  r.h = final_height(s, k, bx, w, rows);
  f32 ch = r.h - pby;
  if (cyclic_gap) {
    f32 gap = resolve_gap(s.gap_row, ch);
    if (gap != gr.gap[1]) {
      gr.gap[1] = gap;
      if (final_rows) gr.t[1] = final_rows;
      if (redistribute) grid_size_tracks(gr, 1, ch, minc, maxc, s.align_content);
    }
  }
  grid_position_tracks(gr, 0, cw, s.justify_content);
  grid_position_tracks(gr, 1, ch, s.align_content);

  // Items in their areas (10.3, 10.4). Right to left, column lines count from the right.
  bool rtl = rtl_dir(e);
  auto span_size = [&](u32 a, i32 s0, i32 s1) -> f32 {
    const GridTrack& t0 = gr.t[a][s0];
    const GridTrack& t1 = gr.t[a][s1 - 1];
    f32 d = t1.pos + t1.size - t0.pos;
    if (__builtin_isfinite(d)) return max(0.0f, d);
    f32 sum = s1 - s0 > 1 ? gr.gap[a] * (f32)(s1 - s0 - 1) : 0;
    for (i32 j = s0; j < s1; j++) sum += gr.t[a][j].collapsed ? 0 : gr.t[a][j].size;
    return __builtin_isfinite(sum) ? max(0.0f, sum) : 0.0f;
  };
  r.first = r.last = kNoBaseline;
  const GridItem* first_item = nullptr;
  for (u32 i = 0; i < gr.n; i++) {
    GridItem& it = gr.items[i];
    const LayoutStyle& cs = *it.s;
    GridTrack *c0 = &gr.t[0][it.a0[0]], *c1 = &gr.t[0][it.a1[0] - 1];
    GridTrack* r0 = &gr.t[1][it.a0[1]];
    f32 aw = span_size(0, it.a0[0], it.a1[0]), ah = span_size(1, it.a0[1], it.a1[1]);
    f32 ax0 = rtl && __builtin_isfinite(cw) ? cw - (c1->pos + c1->size) : c0->pos;
    f32 ay0 = r0->pos;
    Align js = cs.justify_self == Align::Auto ? s.justify_items : cs.justify_self;
    Align as = cs.align_self == Align::Auto ? s.align_items : cs.align_self;
    bool mt_auto = it.bx.mauto & (1u << SideTop), mb_auto = it.bx.mauto & (1u << SideBottom);
    it.stretch_h = (as == Align::Normal || as == Align::Stretch) && cs.height.kind == LenKind::Auto && !mt_auto && !mb_auto &&
                   !is_replaced(it.el) && cs.aspect_ratio == 0;
    f32 hgt;
    if (it.stretch_h) {
      hgt = max(min(ah - it.bx.my(), max_height_of(cs, ah, it.bx.pby())), min_height_of(cs, ah, it.bx.pby()));
      hgt = max(hgt, it.bx.pby());
    } else {
      Key mk{.kw = it.w, .kh = -1, .aw = 0, .pw = aw, .ph = ah, .flags = KIndependent};
      Result mr = measure(it.el, mk);
      hgt = mr.h;
      it.bl = mr.first;
    }
    it.h = hgt;
    // Horizontal.
    f32 ml = it.bx.m[SideLeft], mr = it.bx.m[SideRight];
    bool la = it.bx.mauto & (1u << SideLeft), ra = it.bx.mauto & (1u << SideRight);
    f32 free = aw - it.w - ml - mr;
    if (!__builtin_isfinite(free)) free = 0;
    f32 x;
    bool center = js == Align::Center, end = js == Align::End || js == Align::FlexEnd;
    if (la || ra) x = ax0 + ml + (la && ra ? (free > 0 ? free * 0.5f : 0) : la ? (free > 0 ? free : 0) : 0);
    else if (center) x = ax0 + ml + free * 0.5f;
    else if (end != rtl) x = ax0 + ml + free;  // the area's right edge: the end, or the start right to left
    else x = ax0 + ml;
    // Vertical.
    f32 mt = it.bx.m[SideTop], mb = it.bx.m[SideBottom];
    f32 vfree = ah - hgt - mt - mb;
    if (!__builtin_isfinite(vfree)) vfree = 0;
    f32 y;
    if (mt_auto || mb_auto)
      y = ay0 + mt + (mt_auto && mb_auto ? (vfree > 0 ? vfree * 0.5f : 0) : mt_auto ? (vfree > 0 ? vfree : 0) : 0);
    else if (as == Align::End || as == Align::FlexEnd) y = ay0 + mt + vfree;
    else if (as == Align::Center) y = ay0 + mt + vfree * 0.5f;
    else if (it.baseline) y = ay0 + row_asc[it.a0[1]] - (has_bl(it.bl) ? it.bl : hgt);
    else y = ay0 + mt;
    it.x = bx.pbl() + x;
    it.y = bx.pbt() + y;
    if (!first_item || it.a0[1] < first_item->a0[1] || (it.a0[1] == first_item->a0[1] && it.a0[0] < first_item->a0[0]))
      first_item = &it;
  }
  // Baseline: shared by the baseline-aligned items of the first row, else the first item's.
  if (first_item) {
    const GridItem* src = nullptr;
    for (u32 i = 0; i < gr.n && !src; i++)
      if (gr.items[i].baseline && gr.items[i].a0[1] == first_item->a0[1]) src = &gr.items[i];
    if (!src) src = first_item;
    // Without a baseline of its own, the item's border box bottom stands in for it.
    r.first = r.last = src->y + (has_bl(src->bl) ? src->bl : src->h);
    mark_baseline_read(src->el);
  }
  {
    for (u32 i = 0; i < gr.n; i++) {
      GridItem& it = gr.items[i];
      f32 aw = span_size(0, it.a0[0], it.a1[0]), ah = span_size(1, it.a0[1], it.a1[1]);
      Key kk{.kw = it.w,
             .kh = it.stretch_h ? drop_height(it.el, it.h, it.mh) : -1,
             .aw = 0,
             .pw = aw,
             .ph = ah,
             .flags = KIndependent};
      Result ir = perform(it.el, kk);
      V2 rel = relative_offset(*it.s, aw, ah);
      set_rect(it.el, rect_xywh(it.x + rel.x, it.y + rel.y, ir.w, ir.h));
    }
    // Out of flow children: a grid that is their containing block gives them the area of their
    // lines (auto lines: the padding edges); otherwise their static position is the content box.
    for (u32 i = 0; i < kids.n; i++) {
      Element* c = kids.v[i];
      const LayoutStyle& cs = ls(c);
      if (!is_oof(cs)) continue;
      Align js = cs.justify_self == Align::Auto ? s.justify_items : cs.justify_self;
      Align as = cs.align_self == Align::Auto ? s.align_items : cs.align_self;
      auto f = [](Align al) -> u8 { return al == Align::Center ? 1 : (al == Align::End || al == Align::FlexEnd) ? 2 : 0; };
      u8 fx = f(js), fy = f(as);
      if (rtl) fx = (u8)(2 - fx);
      set_static(c, bx.pbl() + (fx && __builtin_isfinite(cw) ? cw * 0.5f * fx : 0),
                 bx.pbt() + (fy && __builtin_isfinite(ch) ? ch * 0.5f * fy : 0), fx, fy);
      if (cs.position != Position::Absolute || !is_positioned(s)) continue;
      Rect area = {bx.b[SideLeft], bx.b[SideTop], w - bx.b[SideRight], r.h - bx.b[SideBottom]};
      GridLine st[2] = {cs.grid_column_start, cs.grid_row_start}, en[2] = {cs.grid_column_end, cs.grid_row_end};
      f32* lo[2] = {&area.x0, &area.y0};
      f32* hi[2] = {&area.x1, &area.y1};
      f32 org[2] = {bx.pbl(), bx.pbt()};
      for (u32 a = 0; a < 2; a++) {
        i32 E = (i32)gr.explicit_n[a];
        auto line_pos = [&](i32 line) -> f32 {
          line = clamp(line, -kMaxGridLine, kMaxGridLine);
          i32 li = (line > 0 ? line - 1 : E + 1 + line) + gr.offset[a];
          if (li <= 0) return gr.count[a] ? gr.t[a][0].pos : 0;
          if (li >= (i32)gr.count[a]) return gr.count[a] ? gr.t[a][gr.count[a] - 1].pos + gr.t[a][gr.count[a] - 1].size : 0;
          return gr.t[a][li].pos;
        };
        // Right to left, column lines count from the right: the start line is the area's right edge.
        bool flip = rtl && a == 0 && __builtin_isfinite(cw);
        auto at = [&](f32 pos) { return flip ? org[a] + cw - pos : org[a] + pos; };
        f32* start_edge = flip ? hi[a] : lo[a];
        f32* end_edge = flip ? lo[a] : hi[a];
        if (st[a].line) *start_edge = at(line_pos(st[a].line));
        if (en[a].line) *end_edge = at(line_pos(en[a].line));
        else if (st[a].line && st[a].span == 0 && en[a].span > 0) {
          i32 sl = clamp((i32)st[a].line, -kMaxGridLine, kMaxGridLine);
          i32 sp = min((i32)en[a].span, kMaxGridLine);
          i32 li = (sl > 0 ? sl - 1 : E + 1 + sl) + gr.offset[a] + sp;
          if (li >= 0 && li < (i32)gr.count[a]) *end_edge = at(gr.t[a][li].pos);
        }
      }
      LayoutCache* cc = cache_for(c);
      cache_ext(cc)->cb_area = area;
      cc->flags |= CCbArea;
    }
  }
  return r;
}

// Intrinsic widths of a grid: its columns sized under min-content and max-content constraints.
static MinMax grid_widths(Element* e) {
  ArenaScope scope(*g.arena);
  const LayoutStyle& s = ls(e);
  Kids kids = collect(e, false);
  MinMax m;
  for (u32 pass = 0; pass < 2; pass++) {
    Grid gr = grid_place(s, kids, -1, -1, kInf, kInf, 0, 0);
    grid_contributions(gr, s, 0, -1);
    grid_size_tracks(gr, 0, pass == 0 ? kMinContent : kMaxContent, 0, kInf, s.justify_content);
    f32 sum = 0;
    u32 live = 0;
    for (u32 i = 0; i < gr.count[0]; i++) {
      sum += gr.t[0][i].size;
      live += gr.t[0][i].collapsed ? 0 : 1;
    }
    sum += live > 1 ? gr.gap[0] * (f32)(live - 1) : 0;
    (pass == 0 ? m.min : m.max) = sum;
  }
  return m;
}

// ------------------------------------------------------------------------------------------
// Out of flow boxes (CSS Position 3)

static IW_INLINE u32 oof_list(const Element* e) { return ls(e).position == Position::Fixed ? 1 : 0; }

// The boxes in the pending lists (CPending) have a LayoutCacheExt.
static IW_INLINE LayoutCacheExt* oof_ext(const Element* e) { return e->layout_cache->ext; }

static void oof_unlink(Element* e, LayoutCache* c) {
  u32 l = oof_list(e);
  LayoutCacheExt* x = c->ext;
  if (x->prev_oof) oof_ext(x->prev_oof)->next_oof = x->next_oof;
  else g.oof[l] = x->next_oof;
  if (x->next_oof) oof_ext(x->next_oof)->prev_oof = x->prev_oof;
  x->next_oof = x->prev_oof = nullptr;
  c->flags &= (u16)~CPending;
}

static void push_oof(Element* e) {
  LayoutCache* c = cache_for(e);
  if (c->flags & CPending) oof_unlink(e, c);
  LayoutCacheExt* x = cache_ext(c);
  u32 l = oof_list(e);
  x->next_oof = g.oof[l];
  if (g.oof[l]) oof_ext(g.oof[l])->prev_oof = e;
  g.oof[l] = e;
  x->oof_seq = ++g.seq;
  c->flags |= CPending;
}

// The newest box of list l if it was queued after sequence `since` (unlinked), else null.
static Element* pop_oof(u32 l, u32 since) {
  Element* e = g.oof[l];
  if (!e || oof_ext(e)->oof_seq <= since) return nullptr;
  oof_unlink(e, e->layout_cache);
  return e;
}

static u32 count_oof(u32 since) {
  u32 n = 0;
  for (u32 l = 0; l < 2; l++)
    for (Element* e = g.oof[l]; e && oof_ext(e)->oof_seq > since; e = oof_ext(e)->next_oof) n++;
  return n;
}

// Queues the out of flow descendants of an unchanged subtree whose containing block is above it.
static void collect_oof(Element* e, bool fixed_only) {
  for (Element* c = e->first; c; c = c->next) {
    const LayoutStyle& cs = ls(c);
    if (cs.display == Display::None) continue;
    if (is_oof(cs)) {
      if (!fixed_only || cs.position == Position::Fixed) push_oof(c);
      // Its containing block moves with it, the fixed boxes inside it do not.
      else if (c->layout_cache && c->layout_cache->oof_below) collect_oof(c, true);
      continue;
    }
    LayoutCache* cc = c->layout_cache;
    if (cs.display == Display::Contents || is_inline_box(c)) collect_oof(c, fixed_only);
    else if (cc && cc->oof_below) collect_oof(c, fixed_only || is_positioned(cs));
  }
}

// Position of from's border box in an ancestor's border box (null: the document).
static V2 offset_to(const Element* from, const Element* ancestor) {
  V2 o;
  for (const Element* p = from; p && p != ancestor; p = p->parent) o += V2{p->rect.x0, p->rect.y0};
  return o;
}

// Border box plus the descendants' overflow, unless clipped (per axis), in the parent's coordinates.
static Rect overflow_contribution(const Element* c) {
  Rect r = c->rect;
  const LayoutCache* cc = c->layout_cache;
  if (!cc || cc->overflow.empty()) return r;
  const LayoutStyle& s = ls(c);
  Rect o = translate(cc->overflow, V2{r.x0, r.y0});
  if (s.overflow_x != Overflow::Visible) o.x0 = r.x0, o.x1 = r.x1;
  if (s.overflow_y != Overflow::Visible) o.y0 = r.y0, o.y1 = r.y1;
  return unite(r, o);
}

// Lays out an absolutely positioned box in its containing block cb (padding box, in the box's
// parent's coordinates): the inset-modified containing block, auto sizes (stretch with both
// insets, else fit-content), auto margins, and the static position for auto insets.
static void place_oof(Element* a, Rect cb) {
  LayoutCache* c = cache_for(a);
  const LayoutStyle& s = ls(a);
  f32 cbw = max(0.0f, cb.w()), cbh = max(0.0f, cb.h());
  Box bx = box_of(a, cbw);
  const LayoutCacheExt* ox = cache_ext(c);
  V2 sp = ox->static_pos;
  const Length* in = s.inset;
  bool la = in[SideLeft].kind != LenKind::Fixed, ra = in[SideRight].kind != LenKind::Fixed;
  bool ta = in[SideTop].kind != LenKind::Fixed, ba = in[SideBottom].kind != LenKind::Fixed;
  f32 l = la ? 0 : resolve(in[SideLeft], cbw), r = ra ? 0 : resolve(in[SideRight], cbw);
  f32 t = ta ? 0 : resolve(in[SideTop], cbh), b = ba ? 0 : resolve(in[SideBottom], cbh);
  auto avail = [](bool sa, bool ea, f32 s0, f32 e0, f32 size, f32 lo, f32 hi, f32 st, u8 al) {
    if (!sa && !ea) return size - s0 - e0;
    if (!sa) return size - s0;
    if (!ea) return size - e0;
    return al == 0 ? hi - st : al == 2 ? st - lo : size;
  };
  f32 aw = max(0.0f, avail(la, ra, l, r, cbw, cb.x0, cb.x1, sp.x, ox->static_align[0]));
  f32 ah = max(0.0f, avail(ta, ba, t, b, cbh, cb.y0, cb.y1, sp.y, ox->static_align[1]));
  bool replaced = is_replaced(a);
  f32 kh = -1;
  if (!ta && !ba && s.height.kind == LenKind::Auto && !replaced && s.aspect_ratio == 0)
    kh = clamp_height(s, cbh, bx.pby(), ah - bx.my());
  Key wk{.kw = -1, .kh = kh, .aw = aw, .pw = cbw, .ph = cbh, .flags = (!la && !ra && !replaced) ? KFill : 0u};
  f32 kw = replaced ? replaced_size(a, s, wk, bx).x : used_width(a, s, wk, bx);
  if (replaced && kh < 0) kh = replaced_size(a, s, Key{.kw = kw, .kh = -1, .aw = 0, .pw = cbw, .ph = cbh, .flags = 0}, bx).y;
  Key k{.kw = kw, .kh = kh, .aw = 0, .pw = cbw, .ph = cbh, .flags = KIndependent};
  Result res = perform(a, k);
  auto pos = [](bool sa, bool ea, f32 s0, f32 e0, f32 lo, f32 hi, f32 m0, f32 m1, bool am0, bool am1, f32 size, f32 st,
                u8 al) -> f32 {
    if (!sa && !ea) {
      f32 free = hi - lo - s0 - e0 - size - m0 - m1;
      if (am0 && am1) return lo + s0 + (free > 0 ? free * 0.5f : 0);
      if (am0) return lo + s0 + free;
      return lo + s0 + m0;
    }
    if (!sa) return lo + s0 + m0;
    if (!ea) return hi - e0 - m1 - size;
    if (al == 1) return st - (size + m0 + m1) * 0.5f + m0;
    if (al == 2) return st - size - m1;
    return st + m0;
  };
  bool aml = bx.mauto & (1u << SideLeft), amr = bx.mauto & (1u << SideRight);
  bool amt = bx.mauto & (1u << SideTop), amb = bx.mauto & (1u << SideBottom);
  f32 x = pos(la, ra, l, r, cb.x0, cb.x1, bx.m[SideLeft], bx.m[SideRight], aml, amr, res.w, sp.x, ox->static_align[0]);
  f32 y = pos(ta, ba, t, b, cb.y0, cb.y1, bx.m[SideTop], bx.m[SideBottom], amt, amb, res.h, sp.y, ox->static_align[1]);
  set_rect(a, rect_xywh(x, y, res.w, res.h));
}

// Places the absolutely positioned boxes queued after sequence `since`, whose containing block is
// cb (size w x h). Returns their overflow contribution in cb's coordinates.
static Rect place_pending(Element* cb, u32 since, f32 w, f32 h, u32* placed) {
  Rect acc = {};
  const LayoutStyle& s = ls(cb);
  f32 in[4];  // the padding box: scrollbar gutters excluded
  inner_edges(cb, s, in);
  while (Element* a = pop_oof(0, since)) {
    (*placed)++;
    LayoutCache* c = a->layout_cache;
    V2 o = offset_to(a->parent, cb);
    Rect r = (c->flags & CCbArea) && box_parent(a) == cb
                 ? c->ext->cb_area
                 : Rect{in[SideLeft] - o.x, in[SideTop] - o.y, w - in[SideRight] - o.x, h - in[SideBottom] - o.y};
    place_oof(a, r);
    acc = unite(acc, translate(overflow_contribution(a), o));
  }
  return acc;
}

// ------------------------------------------------------------------------------------------
// Finishing an element: out of flow boxes, overflow, scrolling, outputs

static void inflow_overflow(const Element* e, f32 cw, bool want_end, Rect* ov, V2* end) {
  for (const Element* c = e->first; c; c = c->next) {
    const LayoutStyle& cs = ls(c);
    if (cs.display == Display::None || is_oof(cs)) continue;
    if (cs.display == Display::Contents) {
      inflow_overflow(c, cw, want_end, ov, end);
      continue;
    }
    *ov = unite(*ov, overflow_contribution(c));
    if (want_end) {
      end->x = max(end->x, c->rect.x1 + margin(cs.margin[SideRight], cw));
      end->y = max(end->y, c->rect.y1 + margin(cs.margin[SideBottom], cw));
    }
  }
}

// Outputs of a laid out element: its out of flow boxes placed, overflow and scroll size (unless
// `scan` is false: nothing inside moved), baseline, cleared layout bits.
static void finish(Element* e, LayoutCache* c, const Result& r, u32 since, Rect own, bool scan) {
  c->final.r = r;
  c->flags |= CFinal;
  const LayoutStyle& s = ls(e);
  Rect ov = own;
  u32 placed = 0;
  if (is_positioned(s)) ov = unite(ov, place_pending(e, since, r.w, r.h, &placed));
  // `placed` counts all of them: with `scan` every out of flow descendant was queued again (runs,
  // and refreshes of elements that contain some); without it there were none before, so every one
  // queued now is new (a change marks it or its parent for layout).
  if (placed) cache_ext(c)->oof_own = placed;
  else if (c->ext) c->ext->oof_own = 0;
  c->oof_below = count_oof(since);
  if (scan || placed) finish_overflow(e, c, s, r, ov);
  e->baseline = has_bl(r.first) ? r.first : r.h;
  e->dirty &= (u16) ~(DirtyLayout | DirtyLayoutBelow);
  if (is_oof(s)) c->flags |= CWasOof;
  else c->flags &= (u16)~CWasOof;
  c->flags &= (u16)~CWasNone;
}

static void clear_scroll_state(Element* e) {
  if (!e->gutters && e->scroll_size() == V2{} && e->scroll() == V2{}) return;
  e->set_scroll_size({});
  e->set_scroll({});
  if (e->gutters) {
    queue_resize_observer(e);
    if ((e->style_track.flags & StyleFlagContainer) && g.ctx->resized) fire_resized(e);
  }
  e->gutters = 0;
  mark_dirty(e, DirtyPaint | detail::kPaintGeometry);
}

static void finish_overflow(Element* e, LayoutCache* c, const LayoutStyle& s, const Result& r, Rect ov) {
  bool sc = scroller(s);
  Box bx;
  if (sc || e->first) bx = box_of(e, c->final.key.pw);
  V2 end = {};
  if (e->first) inflow_overflow(e, max(0.0f, r.w - bx.pbx()), sc, &ov, &end);
  c->overflow = ov;
  if (sc) {
    // How far the content reaches from the padding box's origin: the overflow, and the end of the
    // in-flow content plus the end padding. The scroll size (this extent or the padding box,
    // whichever is larger) and the clamped offsets are settled when the layout ends, from the box
    // the element ends up with: a parent measuring it at another size first (a flex row measures
    // its items at their content height before stretching them) must not move its scroll offsets.
    Rect content = ov;
    if (e->first)
      content = unite(content, Rect{bx.b[SideLeft], bx.b[SideTop], end.x + bx.p[SideRight], end.y + bx.p[SideBottom]});
    cache_scroll(c)->extent = {max(0.0f, content.x1 - bx.b[SideLeft]), max(0.0f, content.y1 - bx.b[SideTop])};
    queue_scroll(e);
  } else clear_scroll_state(e);
}

// The optional sides (of `opt`) whose axis the content overflows, with `sides` reserved.
static u8 overflowing(const Element* e, const LayoutStyle& s, u8 opt, u8 sides, V2 ext) {
  f32 in[4];
  scrollport_insets(e, s, sides, in);
  f32 w = max(0.f, e->rect.w() - in[SideLeft] - in[SideRight]);
  f32 h = max(0.f, e->rect.h() - in[SideTop] - in[SideBottom]);
  u8 over = 0;
  if ((opt & GutterRight) && ext.y > h + kSlack) over |= GutterRight;
  if ((opt & GutterBottom) && ext.x > w + kSlack) over |= GutterBottom;
  return over;
}

// A chain of ordinary flow placements: no ancestor can have used a different
// measured result that a local retry at the final key would not reproduce.
static bool local_gutter_key(const Element* e, const Element* root) {
  const LayoutCache* c = e->layout_cache;
  if (!(c->final.key.flags & KFill) || c->oof_below || !width_from_outside(e)) return false;
  for (const Element* a = e; a; a = a->parent) {
    const LayoutStyle& s = ls(a);
    if (s.display != Display::Block || is_leaf(a) || a->tag == Tag::Button ||
        (s.position != Position::Static && s.position != Position::Relative) ||
        !a->layout_cache || a->layout_cache->nslot || (a->layout_cache->flags & CIntrinsic))
      return false;
    if (a == root) return true;
  }
  return false;
}

// After each pass, from its final boxes: every container in the solve checks its content against
// the gutters it was laid out with. An overflowing axis adds its gutter. Otherwise it drops the
// gutters its content no longer needs: those a layout from scratch would not add, judged by the
// current extent (a 1k-row list keeps its right gutter at any width; 12 rows that fit drop it).
// A gutter this layout added is kept instead, and pins the container: its content overflows only
// without that gutter, so its next layouts solve it from scratch (a stable result, one extra pass,
// like the first layout). A new overflow beside a speculated gutter that a solve from scratch
// would not add starts the solve again from no optional gutters, adding only: that gutter may be
// what overflows the other axis. Each side changes at most twice per layout (dropped, then added
// again), so the passes end. Returns the root of the next pass, or null when settled.
static Element* solve_auto_gutters(Element* root) {
  bool changed = false;
  for (Element* e : g.scroll_queue) {
    LayoutScrollState* x = existing_scroll(e->layout_cache);
    if (x && (x->gutter_solve & GsRemeasure)) {
      x->gutter_solve &= (u8)~GsRemeasure;
      mark_dirty(e, DirtyLayout);
      changed = true;
    }
  }
  if (changed) return root;
  Element* local = nullptr;
  for (Element* e : g.scroll_queue) {
    LayoutScrollState* x = existing_scroll(e->layout_cache);
    if (!x || !(x->gutter_solve & GsSolving)) continue;
    const LayoutStyle& s = ls(e);
    u8 opt = optional_sides(e, s), sides = gutter_sides(e, s);
    u8 used = sides & opt, fixed = sides & (u8)~opt, want = used;
    V2 ext = x->extent;
    x->gutter_solve &= (u8)~GsPinNext;
    u8 need = 0;  // the gutters a solve from scratch adds at this extent (at most two additions)
    while (u8 more = overflowing(e, s, opt, fixed | need, ext) & (u8)~need) need |= more;
    if (u8 add = overflowing(e, s, opt, sides, ext) & (u8)~used) {
      if (used & (u8)~x->gutters_added & (u8)~need) {
        // A speculated gutter that the content no longer needs may cause the new overflow (its
        // port is narrower): solve again from no optional gutters, adding only.
        want = 0;
        x->gutters_added = 0;
      } else {
        want |= add;
        x->gutters_added |= add;
      }
    } else {
      u8 drop = used & (u8)~need;
      if (drop & x->gutters_added) x->gutter_solve |= GsPinNext;
      want &= (u8)~(drop & (u8)~x->gutters_added);
    }
    if (want != used) {
      e->gutters = (u8)(fixed | want);
      // Defer a single clipped block. Simultaneous changes still solve together.
      if (!changed && e != root && opt == GutterBottom && !used && s.overflow_y == Overflow::Hidden &&
          s.width.kind == LenKind::Auto && local_gutter_key(e, root))
        local = e;
      else
        mark_dirty(e, DirtyLayout);
      if (changed && local) {
        mark_dirty(local, DirtyLayout);
        local = nullptr;
      }
      changed = true;
    }
  }
  return local ? local : (changed ? root : nullptr);
}

// The parent already placed this clipped block. Keep that placement only if the
// new layout reports exactly the same size, baselines and collapsing margins.
static bool retry_local_gutter(Element* e, Element*& retry_parent) {
  LayoutCache* c = e->layout_cache;
  Result old = c->final.r;
  Key k = c->final.key;
  const LayoutStyle& s = ls(e);
  Box bx = box_of(e, k.pw);
  f32 h = definite_height(s, k, bx, old.w);
  if (h < 0 && !(k.flags & KAutoHeight) && s.max_height.kind == LenKind::Fixed) {
    // At the same width, adding a bottom inset cannot shrink auto-height content.
    // If its cap still holds it at the old height (including equal min/max),
    // it cannot grow either. Its descendants still have an indefinite height basis.
    f32 pb = bx.pby();
    f32 cap = fixed_size(s.max_height, k.ph, s.box_sizing, pb);
    if (cap == old.h && min_height_of(s, k.ph, pb) <= cap) h = cap;
  }
  if (h != old.h) {
    mark_dirty(e, DirtyLayout);
    return false;
  }
  cache_clear(c);
  if (perform(e, k) == old) return true;
  // The parent must consume a changed child result, not invalidate the completed retry.
  retry_parent = e->parent;
  mark_dirty(retry_parent, DirtyLayoutBelow);
  return false;
}

static void settle_scrolls() {
  for (Element* e : g.scroll_queue) {
    LayoutCache* c = e->layout_cache;
    c->flags &= (u16)~CScrollQueued;
    const LayoutStyle& s = ls(e);
    LayoutScrollState* x = existing_scroll(c);
    // Hidden and display:contents boxes keep their last visible gutter decision. An inline
    // has placed edges even without a boxed scroll-state slot.
    if (!x && s.display != Display::Inline) continue;
    if (!scroller(s)) {
      clear_scroll_state(e);
      continue;
    }
    e->gutters = gutter_sides(e, s);
    if ((e->style_track.flags & StyleFlagContainer) && (c->sflags & SfGutters) && update_query_edges(c, e, e->gutters))
      queue_query_width(e);
    if (!x) continue;
    Rect port = scrollport_local(e, s);
    if (x->gutter_solve & GsSolving)
      x->gutter_solve = (u8)(GsDecided | ((x->gutter_solve & GsPinNext) ? GsPinned : 0));
    if (!(port == x->last_port)) {
      x->last_port = port;
      mark_dirty(e, DirtyPaint | detail::kPaintGeometry);
      queue_resize_observer(e);
      if ((e->style_track.flags & StyleFlagContainer) && g.ctx->resized) fire_resized(e);
    }
    V2 size = {max(x->extent.x, port.w()), max(x->extent.y, port.h())};
    V2 scroll = {scrolls(s.overflow_x) ? clamp(e->scroll().x, 0.f, size.x - port.w()) : 0.f,
                 scrolls(s.overflow_y) ? clamp(e->scroll().y, 0.f, size.y - port.h()) : 0.f};
    if (!(size == e->scroll_size()) || !(scroll == e->scroll())) {
      e->set_scroll_size(size);
      e->set_scroll(scroll);
      mark_dirty(e, DirtyPaint);
    }
  }
  g.scroll_queue.clear();
  g.solving = 0;
}

// The observed elements resized in this layout tell their observers, when their size differs from
// the one the observer saw last. Observers may observe or stop observing meanwhile (the list is
// looked up again for each element, and each fn is copied before it runs).
static void notify_resized() {
  u32 n = g.resized.len;
  if (!n) return;
  ArenaScope scope(scratch());
  Element** els = arena_array<Element*>(scratch(), n);
  for (u32 q = 0; q < n; q++) {
    Element* e = g.resized[q];
    els[q] = e;
    if (e)
      if (LayoutCache* c = e->layout_cache) c->flags &= (u16)~CResizeQueued;
  }
  g.resized.clear();
  State::ResizeBatch active{g.notifying, els, n};
  g.notifying = &active;
  for (u32 q = 0; q < n; q++) {
    Element* e = els[q];
    if (!e) continue;
    V2 size = {e->rect.w(), e->rect.h()};
    for (u32 i = 0; i < g.observers.len; i++) {
      State::Observer& o = g.observers[i];
      if (o.el != e) continue;
      Rect port = scrollport_local(e, ls(e));
      f32 basis = detail::layout_padding_basis(e);
      if (o.size == size && o.port == port && o.padding_basis == basis) break;
      o.padding_basis = basis;
      o.port = port;
      o.size = size;
      Fn<void(Element*)> fn = o.fn;
      fn(e);
      break;
    }
  }
  g.notifying = active.prev;
}

// ------------------------------------------------------------------------------------------
// Incremental layout

// A relayout boundary: nothing inside can change the box's size or its intrinsic contributions to
// its parent (out of flow boxes, or fixed px sizes without content-based minimums). Its baseline
// and collapsing margins can still change: refresh() compares them.
static bool is_boundary(const Element* e) {
  const LayoutStyle& s = ls(e);
  if (s.display == Display::None || is_oof(s)) return true;
  if (s.display == Display::Contents || is_inline_box(e)) return false;
  if (!px(s.width) || !px(s.height)) return false;
  if (!(s.min_width.kind == LenKind::Auto || px(s.min_width)) || !(s.min_height.kind == LenKind::Auto || px(s.min_height)))
    return false;
  if (!(s.max_width.kind == LenKind::None || px(s.max_width)) || !(s.max_height.kind == LenKind::None || px(s.max_height)))
    return false;
  const Element* p = box_parent(e);
  if (p && is_flex(ls(p).display)) {
    const LayoutStyle& ps = ls(p);
    bool row = ps.flex_direction == FlexDirection::Row || ps.flex_direction == FlexDirection::RowReverse;
    // The automatic minimum size of a flex item depends on its content.
    if ((row ? s.min_width : s.min_height).kind == LenKind::Auto && !scroller(s) && s.flex_shrink > 0) return false;
    if (!(s.flex_basis.kind == LenKind::Auto || (px(s.flex_basis) && !s.flex_basis.zero_pct))) return false;
  }
  return true;
}

// An auto width filling the available space of a block flow parent: the parent's space decides it,
// not the content (a size keyword, an intrinsic min or max width, a table or a replaced element
// would make it depend on the content).
static bool fills(const Element* e, const Key& k) {
  const LayoutStyle& s = ls(e);
  if (!(k.flags & KFill) || k.aw < 0 || k.kw >= 0 || is_leaf(e) || s.width.kind != LenKind::Auto) return false;
  if (s.display != Display::Block && s.display != Display::Flex && s.display != Display::Grid) return false;
  return (s.min_width.kind == LenKind::Auto || s.min_width.kind == LenKind::Fixed) &&
         (s.max_width.kind == LenKind::None || s.max_width.kind == LenKind::Fixed);
}

static bool fixed_table_refreshable(Element* e) {
  IW_TEST_TABLE_LAYOUT_PATH();
  if (!e || !is_table(ls(e).display) || !ls(e).table_fixed) return false;
  LayoutCache* c = e->layout_cache;
  if (!c || !(c->flags & CFinal) || (c->flags & CMultiKey)) return false;
  Length w = ls(e).width;
  // A percentage table queried for intrinsic width used its cells under indefinite constraints.
  return px(w) || (pct(w) && c->final.key.pw >= 0 && !(c->flags & CIntrinsic));
}

// Sized from outside: a forced or fixed height, a forced or fixed width or one filling a block
// flow parent (fixed-height rows of a list), and its parent only ever saw the result for that one
// key. Nothing inside can change what the parent saw but baselines and collapsing margins, which
// refresh() compares. Requested with several keys, it is never a boundary: the parent compares
// only the final key's result.
static bool sized_from_outside(Element* e, const LayoutCache* c) {
  return c && (c->flags & CFinal) && c->final.key.kh >= 0 && c->nslot == 0 && !(c->flags & (CIntrinsic | CMultiKey)) &&
         (c->final.key.kw >= 0 || fills(e, c->final.key));
}

// Phase 1: clears the caches of changed elements and of the ancestors their change can reach.
// Returns true when e's parent must lay out again.
static bool invalidate(Element* e, const Element* retry_parent, bool layout_root = false) {
  u16 d = e->dirty & (DirtyLayout | DirtyLayoutBelow);
  if (!d) return false;
  LayoutCache* c = e->layout_cache;
  const LayoutStyle& s = ls(e);
  // Hidden and flattened children can lose their box without another cache_for() visit.
  if ((d & DirtyLayout) && c && c->ext) {
    LayoutCacheExt* x = c->ext;
    bool boxless = s.display == Display::None || (!layout_root && s.display == Display::Contents);
    if (x->scroll && (boxless || !scroller(s))) {
      if (boxless) x->boxless_solve = x->scroll->gutter_solve & (GsDecided | GsPinned);
      scroll_slots.release(x->scroll);
      x->scroll = nullptr;
    } else if (x->boxless_solve && !boxless && !scroller(s)) {
      x->boxless_solve = 0;
    }
  }
  if (s.display == Display::None) {
    // Changes inside a hidden subtree wait until it is shown (showing it changes its style).
    return (d & DirtyLayout) && !(c && (c->flags & CWasNone));
  }
  bool flat = s.display == Display::Contents || is_inline_box(e);
  bool changed = (d & DirtyLayout) || (!c && !flat);
  bool child = e == retry_parent;
  if (c && e->gutters && optional_gutters(e)) {
    // New gutters reach the parent like a change inside, unless e is sized from outside.
    bool sized = sized_from_outside(e, c);
    child |= begin_auto(e, c) && !sized;
  }
  // The dirty children only (Element::dirty_first), Below bits or not: inserting a child that
  // carries dirty bits lists it in its new parent.
  each_dirty_child(e, DirtyLayout | DirtyLayoutBelow, [&](Element* ch) { child |= invalidate(ch, retry_parent); });
  if (!changed && !child) return false;
  if (!changed && s.display == Display::TableCell && c && (c->flags & CFinal) && (c->final.key.flags & KCellBlock)) {
    Element* p = e->parent;
    if (p && ls(p).display == Display::TableRow) p = p->parent;
    if (p && is_row_group(ls(p).display)) p = p->parent;
    if (fixed_table_refreshable(p)) {
      // The grid needs the previous natural result to detect changes to row heights/baselines.
      // Size requests bypass the slots while the cell is dirty.
      c->flags &= (u16)~(CIntrinsic | CTextMax);
      return false;
    }
  }
  bool multi = c && (c->flags & CMultiKey);
  bool sized = sized_from_outside(e, c);
  if (c) cache_clear(c);
  if (flat) return true;
  // An out of flow box that stays out of flow does not affect its parent's layout.
  if (c && (c->flags & CWasOof) && is_oof(s)) return false;
  return changed || multi || !(sized || is_boundary(e));
}

enum RefreshFlags : u32 {
  RfCollect = 1u << 0,
  RfAssigned = 1u << 1,
};

static IW_NOINLINE void refresh_children_rec(Element* e, u32 flags, bool* rerun, bool* moved);

// Lays out the changed children of e again in place. Sets *rerun when a child's result changed in a
// way e's layout used, *moved when a child's overflow contribution changed. Clean children are
// only looked at when out of flow descendants must be queued for a containing block above e;
// otherwise only the dirty children are visited (Element::dirty_first).
static IW_INLINE void refresh_children(Element* e, u32 flags, bool* rerun, bool* moved) {
  auto visit = [flags, rerun, moved](Element* ch) {
    u16 d = ch->dirty & (DirtyLayout | DirtyLayoutBelow);
    if (!d && !(flags & RfCollect)) return;
    const LayoutStyle& cs = ls(ch);
    if (cs.display == Display::None) return;
    if (cs.display == Display::Contents || is_inline_box(ch)) {
      u32 sub = cs.display == Display::Contents ? flags : (flags & ~RfAssigned);
      refresh_children_rec(ch, sub, rerun, moved);
      ch->dirty &= (u16) ~(DirtyLayout | DirtyLayoutBelow);
      return;
    }
    LayoutCache* cc = ch->layout_cache;
    if (is_oof(cs)) {
      // Its containing block places it again (unchanged boxes hit their caches).
      if (cc) push_oof(ch);
      return;
    }
    if (!d) {
      if (cc && cc->oof_below) collect_oof(ch, is_positioned(cs));
      return;
    }
    if (!cc) {
      *rerun = true;
      return;
    }
    Result old = cc->final.r;
    Rect before = overflow_contribution(ch);
    bool read = cc->flags & CBaselineRead;
    g.rekeyed = false;
    Key ck = cc->final.key;
    u32 want = (flags & RfAssigned) && !is_inline_level(cs.display) ? KAssignedBlockWidth : 0u;
    ck.flags = (ck.flags & ~KAssignedBlockWidth) | want;
    Result r = perform(ch, ck);
    if (g.rekeyed || r.w != old.w || r.h != old.h || r.flags != old.flags || r.mt_pos != old.mt_pos ||
        r.mt_neg != old.mt_neg || r.mb_pos != old.mb_pos || r.mb_neg != old.mb_neg ||
        (read && (r.first != old.first || r.last != old.last)))
      *rerun = true;
    g.rekeyed = false;
    if (!(overflow_contribution(ch) == before)) *moved = true;
  };
  if (flags & RfCollect) {
    for (Element* ch = e->first; ch; ch = ch->next) visit(ch);
  } else {
    each_dirty_child(e, DirtyLayout | DirtyLayoutBelow, visit);
  }
}

static IW_NOINLINE void refresh_children_rec(Element* e, u32 flags, bool* rerun, bool* moved) {
  refresh_children(e, flags, rerun, moved);
}

// The grid owns row/group geometry. Refresh dirty cells at their existing track widths; only
// their natural height and baseline feed row sizing. Any other input needs the full algorithm.
static bool refresh_table_parts(Element* e) {
  bool ok = true;
  each_dirty_child(e, DirtyLayout | DirtyLayoutBelow, [&](Element* ch) {
    LayoutCache* c = ch->layout_cache;
    if (!ok || (ch->dirty & DirtyLayout) || !c || !(c->flags & CFinal) ||
        c->oof_below || (c->ext && c->ext->oof_own)) {
      ok = false;
      return;
    }
    Display d = ls(ch).display;
    if (d == Display::TableRow || is_row_group(d)) {
      ok = refresh_table_parts(ch);
      if (ok) ch->dirty &= (u16)~DirtyLayoutBelow;
      return;
    }
    Key stretched = c->final.key;
    if (d == Display::TableCell && (stretched.flags & KCellBlock)) {
      Key natural = stretched;
      natural.flags &= ~KCellBlock;
      natural.flags |= KAutoHeight;
      natural.kh = -1;
      normalize(ch, c, natural);
      for (u32 i = 0; i < c->nslot; i++) {
        Entry old = cache_slot(c, i);
        if (!key_eq(old.key, natural)) continue;
        Rect before = overflow_contribution(ch);
        u32 seq = g.seq;
        cache_clear(c);
        Result r = measure(ch, natural);
        if (r.h == old.r.h && r.first == old.r.first) {
          perform(ch, stretched);
          if (g.seq == seq && overflow_contribution(ch) == before) return;
        }
        break;
      }
    }
    ok = false;
  });
  return ok;
}

// Phase 2 for an element whose layout is still valid but has changed descendants: they are laid
// out again in place (same keys, since this element does not move them); if one of them changed
// in a way this element's layout used, the element runs again.
static Result refresh(Element* e, LayoutCache* c) {
  u32 since = g.seq;
  bool rerun = false, moved = false;
  // Out of flow descendants are queued again when a containing block above may move them, or when
  // this element contains some (its overflow is rebuilt from all of them).
  bool collect = c->oof_below > 0 || (c->ext && c->ext->oof_own > 0);
  if (IW_UNLIKELY(c->final.r.flags & RGrid))
    rerun = collect || e->anonymous_grid || !fixed_table_refreshable(e) || !refresh_table_parts(e);
  else {
    u32 flags = collect ? RfCollect : 0u;
    if (c->final.key.kw >= 0 ? (c->sflags & SfFlowAssignsDef) != 0
                             : ((c->sflags & SfFlowAssignsInh) != 0 &&
                                (c->final.key.flags & (KAssignedBlockWidth | KFill)) == (KAssignedBlockWidth | KFill)))
      flags |= RfAssigned;
    refresh_children(e, flags, &rerun, &moved);
  }
  if (rerun) {
    bool multi = c->flags & CMultiKey;
    // The run queues the out of flow descendants again.
    for (u32 l = 0; l < 2; l++)
      while (pop_oof(l, since)) {}
    cache_clear(c);
    Result r = run(e, c->final.key);
    finish(e, c, r, since, {});
    g.rekeyed = multi;
    return r;
  }
  finish(e, c, c->final.r, since, {}, moved || collect);
  return c->final.r;
}

// Marks root and its subtree DirtyLayout, pre-order without recursion (any depth).
static void dirty_tree(Element* root) {
  for (Element* e = root; e;) {
    mark_dirty(e, DirtyLayout);  // lists e in its parent's dirty children (walks follow those)
    if (e->first) {
      e = e->first;
      continue;
    }
    while (e != root && !e->next) e = e->parent;
    e = e == root ? nullptr : e->next;
  }
}

static f32 query_content_width(const Element* el) {
  if (!el->style) return max(0.f, el->rect.w());
  const LayoutStyle& l = el->style->layout;
  f32 basis = detail::layout_padding_basis(el);
  f32 padding = max(0.f, resolve(l.padding[SideLeft], basis)) + max(0.f, resolve(l.padding[SideRight], basis));
  return max(0.f, scrollport_local(el, l).w() - padding);
}

static IW_INLINE u64 hash_f32(u64 h, f32 v) {
  u32 bits;
  memcpy(&bits, &v, sizeof(bits));
  return hash_u64(h ^ bits);
}

static State::QueryWidth& query_this_solve(State::QueryWidth& q) {
  if (q.solve != g.query_solve) {
    q.solve = g.query_solve;
    q.visited = 0;
    q.nested = 0;
    q.visits = nullptr;
  }
  return q;
}

// What a container's width depends on: the key its parent laid it out with, the widths its
// ancestors' queries (and so its own styles) see, and how far the containers below it have moved.
static u64 query_inputs(const Element* el, const State::QueryWidth& q) {
  u64 h = hash_u64(q.nested);
  if (const LayoutCache* c = el->layout_cache) {
    const LayoutCache::Key& k = c->final.key;
    h = hash_f32(hash_f32(hash_f32(hash_f32(hash_f32(hash_u64(h ^ (k.flags & ~KAssignedBlockWidth)), k.kw), k.kh), k.aw), k.pw),
                 k.ph);
  }
  for (const Element* p = el->parent; p; p = p->parent)
    if (p->style_track.flags & StyleFlagContainer)
      if (const auto* a = g.query_widths.find(const_cast<Element*>(p))) h = hash_f32(h, a->committed);
  return h;
}

// Consume a width unless this container already consumed it in this solve with the same inputs:
// then its own subtree fed the width back (a cycle such as 100px, 40px, 100px). The inputs count
// the widths containers below it consumed, so a return to an earlier width after those moved is
// progress. Independent containers keep their own histories, so a chain settling beside a cycle
// cannot change where the cycle stops. kQueryVisits bounds the solve when the inputs never repeat.
constexpr u8 kQueryVisits = 8;

static bool query_consume(Element* e, State::QueryWidth& q, f32 width) {
  query_this_solve(q);
  if (q.visited >= kQueryVisits) return false;
  u64 inputs = query_inputs(e, q);
  for (const State::QueryVisit* v = q.visits; v; v = v->next)
    if (v->width == width && v->inputs == inputs) return false;
  q.visits = arena_new<State::QueryVisit>(scratch(), State::QueryVisit{q.visits, inputs, width});
  q.visited++;
  return true;
}

}  // namespace lay

f32 detail::layout_padding_basis(const Element* el) {
  return el->layout_cache ? max(0.f, el->layout_cache->final.key.pw) : 0.f;
}

f32 detail::layout_query_width(Element* el) {
  if (const auto* q = lay::g.query_widths.find(el); q && q->committed >= 0) return q->committed;
  return lay::query_content_width(el);  // no recorded layout (including manually placed elements)
}

void detail::layout_query_role_changed(Element* el, bool active) {
  if (!active) lay::g.query_widths.remove(el);
  else if (LayoutCache* c = el->layout_cache) {
    c->sflags &= (u16)~lay::SfQueryInsetsKnown;
    c->flags &= (u16)~lay::CStyled;
    lay::g.query_widths.get_or_add(el).committed = lay::query_content_width(el);
  }
}

bool is_scroll_container(const LayoutStyle& s) { return lay::scroller(s); }

static void layout_document(Document* doc, const LayoutContext& ctx, Slice<detail::QueryWidthChange>* changes);

// Cold path for reentrant layout() calls from a LayoutContext::resized (or other) callback on a
// distinct document: saves/restores per-layout State fields and isolates wp around the nested solve.
static IW_NOINLINE void layout_document_reentrant(Document* doc, const LayoutContext& ctx,
                                                  Slice<detail::QueryWidthChange>* changes) {
  using namespace lay;
  const LayoutContext* saved_ctx = g.ctx;
  Arena* saved_arena = g.arena;
  LayoutStats saved_st = g.st;
  Element* saved_sizing_table_host = g.sizing_table_host;
  Element* saved_oof0 = g.oof[0];
  Element* saved_oof1 = g.oof[1];
  u32 saved_seq = g.seq;
  bool saved_rekeyed = g.rekeyed;
  u32 saved_solving = g.solving;
  Array<Element*> saved_scroll_queue = static_cast<Array<Element*>&&>(g.scroll_queue);
  Array<Element*> saved_query_queue = static_cast<Array<Element*>&&>(g.query_queue);
  Array<Element*> saved_resized = static_cast<Array<Element*>&&>(g.resized);

  u32 saved_start_gen = wp.start_gen;
  u32 saved_resized_seq = wp.resized_seq;
  u8 saved_invalidated = (u8)(wp.flags & WpInvalidated);

  g.ctx = nullptr;
  g.arena = nullptr;
  g.st = {};
  g.sizing_table_host = nullptr;
  g.oof[0] = g.oof[1] = nullptr;
  g.seq = 0;
  g.rekeyed = false;
  g.solving = 0;
  reset_width_proofs();
  wp.start_gen = wp.gen;
  wp.resized_seq = 0;
  wp.flags = 0;

  lay::State::ResizeBatch saved_batch{g.notifying, saved_resized.data, saved_resized.len};
  if (saved_resized.len) g.notifying = &saved_batch;
  layout_document(doc, ctx, changes);
  if (saved_resized.len) g.notifying = saved_batch.prev;

  u8 nested_invalidated = (u8)(wp.flags & WpInvalidated);
  reset_width_proofs();
  wp.start_gen = saved_start_gen == wp.gen ? wp.gen - 1u : saved_start_gen;
  wp.resized_seq = saved_resized_seq;
  wp.flags = (u8)(WpDirty | saved_invalidated | nested_invalidated);

  g.scroll_queue = static_cast<Array<Element*>&&>(saved_scroll_queue);
  g.query_queue = static_cast<Array<Element*>&&>(saved_query_queue);
  g.resized = static_cast<Array<Element*>&&>(saved_resized);
  g.solving = saved_solving;
  g.rekeyed = saved_rekeyed;
  g.seq = saved_seq;
  g.oof[0] = saved_oof0;
  g.oof[1] = saved_oof1;
  g.sizing_table_host = saved_sizing_table_host;
  g.st = saved_st;
  g.arena = saved_arena;
  g.ctx = saved_ctx;
}

static void layout_document(Document* doc, const LayoutContext& ctx, Slice<detail::QueryWidthChange>* changes) {
  IW_ZONE("layout");
  using namespace lay;
  Element* root = doc->root;
  if (!root) return;
  if (IW_UNLIKELY(g.ctx != nullptr)) {
    layout_document_reentrant(doc, ctx, changes);
    return;
  }
  LayoutStats before = g.st;
  f32 vw = doc->viewport.x, vh = doc->viewport.y;
  const LayoutStyle& s = ls(root);
  LayoutCache* rc = cache_for(root);
  LayoutCacheExt* rx = cache_ext(rc);
  if (changes) rx->query_solve = g.query_solve;
  bool same_viewport = rx->viewport == doc->viewport;
  if (same_viewport && (rc->flags & CFinal) && !(root->dirty & (DirtyLayout | DirtyLayoutBelow))) return;
  g.ctx = &ctx;
  g.arena = &scratch();
  rx->viewport = doc->viewport;
  if (IW_UNLIKELY(wp.flags)) wp_begin_layout();
  Element* retry_parent = nullptr;
  for (;;) {
    g.oof[0] = g.oof[1] = nullptr;
    g.seq = 0;
    invalidate(root, retry_parent, true);
    retry_parent = nullptr;
    if (s.display == Display::None) {
      set_rect(root, {});
      root->dirty &= (u16)~DirtyLayout;
    } else {
      Key k{.kw = -1, .kh = -1, .aw = vw, .pw = vw, .ph = vh, .flags = KFill | KIndependent};
      Result r = perform(root, k);
      V2 rel = relative_offset(s, vw, vh);
      set_rect(root, rect_xywh(block_x(s, r.w, vw, rtl_dir(root)) + rel.x, margin(s.margin[SideTop], vw) + rel.y, r.w, r.h));
      // Boxes without a positioned ancestor and fixed boxes: the viewport is their containing block.
      for (;;) {
        Element* a = pop_oof(0, 0);
        if (!a) a = pop_oof(1, 0);
        if (!a) break;
        V2 o = offset_to(a->parent, nullptr);
        place_oof(a, Rect{-o.x, -o.y, vw - o.x, vh - o.y});
      }
    }
    if (!g.solving) break;
    Element* next;
    while ((next = solve_auto_gutters(root)) && next != root && retry_local_gutter(next, retry_parent)) {}
    if (!next) break;
  }
  settle_scrolls();
  for (u32 i = 0; i < g.query_queue.len; ++i) {
    Element* e = g.query_queue[i];
    auto& q = *g.query_widths.find(e);
    q.queued = false;
#ifdef IW_TEST_QUERY_WIDTH_SETTLED
    IW_TEST_QUERY_WIDTH_SETTLED();
#endif
    f32 width = query_content_width(e);
    if (q.committed != width) {
      if (changes && (e->style_track.flags & StyleFlagSubtreeMedia)) {
        if (!changes->data) changes->data = arena_array<detail::QueryWidthChange>(scratch(), g.query_queue.len - i);
        changes->data[changes->len++] = {e, width};
      }
      q.committed = width;
      if (ctx.stats) ctx.stats->query_width_changes++;
    }
  }
  g.query_queue.clear();
  // After every commit: the ancestor widths in a container's inputs must not depend on queue order.
  if (changes) {
    u32 kept = 0;
    for (auto c : *changes)
      if (query_consume(c.el, *g.query_widths.find(c.el), c.width)) changes->data[kept++] = c;
    changes->len = kept;
    // Counted once every container in the round has been checked, so queue order cannot matter.
    for (auto c : *changes)
      for (Element* p = c.el->parent; p; p = p->parent)
        if (p->style_track.flags & StyleFlagContainer)
          if (auto* a = g.query_widths.find(p)) query_this_solve(*a).nested++;
  }
  if (ctx.stats) {
    LayoutStats& out = *ctx.stats;
    out.visits += g.st.visits - before.visits;
    out.runs += g.st.runs - before.runs;
    out.hits += g.st.hits - before.hits;
    out.intrinsic_hits += g.st.intrinsic_hits - before.intrinsic_hits;
    out.intrinsic_misses += g.st.intrinsic_misses - before.intrinsic_misses;
    out.text_measures += g.st.text_measures - before.text_measures;
    out.table_models += g.st.table_models - before.table_models;
    out.caches += g.st.caches - before.caches;
    out.markers += g.st.markers - before.markers;
    out.list_numberings += g.st.list_numberings - before.list_numberings;
    out.list_item_scans += g.st.list_item_scans - before.list_item_scans;
  }
  g.ctx = nullptr;
  if (changes && changes->len) {
    lay::State::QueryChangeBatch batch{g.query_changes, changes->data, changes->len};
    g.query_changes = &batch;
    notify_resized();
    g.query_changes = batch.prev;
    u32 kept = 0;
    for (auto c : *changes)
      if (c.el) changes->data[kept++] = c;
    changes->len = kept;
  } else {
    notify_resized();
  }
}

void layout(Document* doc, const LayoutContext& ctx) { layout_document(doc, ctx, nullptr); }

Slice<const detail::QueryWidthChange> detail::layout_for_queries(Document* doc, const LayoutContext& ctx, bool new_solve) {
  using namespace lay;
  Element* root = doc ? doc->root : nullptr;
  if (!root) return {};
  u32 solve_id = 0;
  if (!new_solve && root->layout_cache && root->layout_cache->ext) solve_id = root->layout_cache->ext->query_solve;
  if (solve_id == 0) {
    if (++g.query_solve_next == 0) g.query_solve_next = 1;
    solve_id = g.query_solve_next;
  }
  u32 saved_solve = g.query_solve;
  g.query_solve = solve_id;
  Slice<QueryWidthChange> changes;
  layout_document(doc, ctx, &changes);
  g.query_solve = saved_solve;
  return changes;
}

void layout_release(Element* el) {
  if (IW_UNLIKELY(lay::g.ctx != nullptr)) lay::wp.flags |= lay::WpInvalidated;
  el->anonymous_grid = false;
  el->wraps_grid_run = false;
  el->release_table_layout();
  lay::g.query_widths.remove(el);
  if (LayoutCache* c = el->layout_cache) {
    if (c->flags & lay::CResizeQueued) {
      for (Element*& r : lay::g.resized)
        if (r == el) r = nullptr;
    }
    if (c->flags & lay::CObserved) layout_observe(el, nullptr);
    if (c->flags & lay::CIntrinsicWidth) lay::g.intrinsic_widths.remove(el);
    lay::cache_free(c);
    el->layout_cache = nullptr;
  }
  for (auto* b = lay::g.notifying; b; b = b->prev)
    for (u32 i = 0; i < b->len; i++)
      if (b->els[i] == el) b->els[i] = nullptr;
  for (auto* b = lay::g.query_changes; b; b = b->prev)
    for (usize i = 0; i < b->len; i++)
      if (b->data[i].el == el) b->data[i].el = nullptr;
  if (ListMarker* m = el->list_marker()) {
    heap_free((lay::MarkerSlot*)m);
    el->set_list_marker(nullptr);
  }
}

void detail::layout_intrinsic_width(Element* el, Fn<f32(Element*)> measure) {
  if (!el->layout_cache) el->layout_cache = lay::cache_alloc();
  lay::g.intrinsic_widths.set(el, measure);
  el->layout_cache->flags |= lay::CIntrinsicWidth;
  mark_dirty(el, DirtyLayout);
}

void layout_observe(Element* el, Fn<void(Element*)> fn) {
  using namespace lay;
  Array<lay::State::Observer>& obs = g.observers;
  u32 i = 0;
  while (i < obs.len && obs[i].el != el) i++;
  LayoutCache* c = el->layout_cache;
  if (!fn) {
    if (i < obs.len) obs.remove_swap(i);
    if (c) c->flags &= (u16)~CObserved;
    return;
  }
  if (i < obs.len) {
    obs[i].fn = fn;
    return;
  }
  if (!c) el->layout_cache = c = cache_alloc();  // styles are refreshed when layout first visits it
  c->flags |= CObserved;
  obs.push(lay::State::Observer{el, V2{el->rect.w(), el->rect.h()}, scrollport_local(el, ls(el)),
                                detail::layout_padding_basis(el), fn});
}

void layout_release_tree(Element* root) {
  for (Element* e = root; e;) {  // pre-order without recursion (any depth)
    layout_release(e);
    if (e->first) {
      e = e->first;
      continue;
    }
    while (e != root && !e->next) e = e->parent;
    e = e == root ? nullptr : e->next;
  }
}

void layout_invalidate(Element* root) {
  if (IW_UNLIKELY(lay::g.ctx != nullptr)) lay::wp.flags |= lay::WpInvalidated;
  lay::dirty_tree(root);
  mark_dirty(root, DirtyLayout);
}

void layout_style_updated(Element* el) {
  if (LayoutCache* c = el->layout_cache) c->flags &= (u16)~lay::CStyled;
  if (IW_UNLIKELY(lay::g.ctx != nullptr)) lay::wp.flags |= lay::WpInvalidated;
}

V2 layout_sticky_offset(const Element* el) {
  using namespace lay;
  const LayoutStyle& s = ls(el);
  if (s.position != Position::Sticky || !el->parent) return {};
  // The nearest scroll container, and the element's border box in its coordinates.
  V2 pos = {};
  const Element* p = el;
  for (; p->parent && !scroller(ls(p->parent)); p = p->parent) pos += V2{p->rect.x0, p->rect.y0};
  const Element* sc = p->parent;
  if (!sc) return {};
  pos += V2{p->rect.x0, p->rect.y0};
  Rect box = rect_xywh(pos.x, pos.y, el->rect.w(), el->rect.h());
  const LayoutStyle& ss = ls(sc);
  f32 in[4];  // the scrollport: borders and scrollbar gutters excluded
  inner_edges(sc, ss, in);
  Rect view = {in[SideLeft], in[SideTop], sc->rect.w() - in[SideRight], sc->rect.h() - in[SideBottom]};
  view = translate(view, sc->scroll());
  // The containing block: the parent's content box.
  const Element* par = el->parent;
  V2 ppos = pos - V2{el->rect.x0, el->rect.y0};
  const LayoutStyle& ps = ls(par);
  Box pbx = resolve_box(ps, -1);
  if (gutter_mode(par) != ScrollbarGutter::Overlay) add_gutters(par, pbx);
  Rect cb = {ppos.x + pbx.pbl(), ppos.y + pbx.pbt(), ppos.x + par->rect.w() - pbx.pbr(), ppos.y + par->rect.h() - pbx.pbb()};
  // A scroll container containing block: its whole scrollable content area.
  if (par == sc) cb = {pbx.pbl(), pbx.pbt(), in[SideLeft] + sc->scroll_size().x - pbx.p[SideRight], in[SideTop] + sc->scroll_size().y - pbx.p[SideBottom]};
  Box bx = resolve_box(s, cb.w());
  V2 off = {};
  f32 vw = view.w(), vh = view.h();
  if (s.inset[SideTop].kind == LenKind::Fixed) {
    f32 lim = view.y0 + resolve(s.inset[SideTop], vh);
    if (box.y0 < lim) off.y = min(lim - box.y0, max(0.0f, cb.y1 - bx.m[SideBottom] - box.y1));
  }
  if (s.inset[SideBottom].kind == LenKind::Fixed && off.y == 0) {
    f32 lim = view.y1 - resolve(s.inset[SideBottom], vh);
    if (box.y1 > lim) off.y = -min(box.y1 - lim, max(0.0f, box.y0 - bx.m[SideTop] - cb.y0));
  }
  if (s.inset[SideLeft].kind == LenKind::Fixed) {
    f32 lim = view.x0 + resolve(s.inset[SideLeft], vw);
    if (box.x0 < lim) off.x = min(lim - box.x0, max(0.0f, cb.x1 - bx.m[SideRight] - box.x1));
  }
  if (s.inset[SideRight].kind == LenKind::Fixed && off.x == 0) {
    f32 lim = view.x1 - resolve(s.inset[SideRight], vw);
    if (box.x1 > lim) off.x = -min(box.x1 - lim, max(0.0f, box.x0 - bx.m[SideLeft] - cb.x0));
  }
  return off;
}

}  // namespace iw::ui
