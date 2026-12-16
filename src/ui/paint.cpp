// Paint: draw list emission, damage and hit testing (see paint.h).
#include "ui/paint.h"
#include "ui/gesture_internal.h"
#include "ui/row_pool_internal.h"
#include "ui/pointer_hit_internal.h"
#include "ui/paint_px_internal.h"
#include "ui/anim.h"
#include "ui/theme.h"
#include "gpu/contour.h"
#include "ui/cascade.h"  // style_generation
#include <stdlib.h>

namespace iw::ui {

namespace paint_detail {

constexpr f32 kInf = 1e7f;
constexpr Rect kUnbounded = {-kInf, -kInf, kInf, kInf};
constexpr u16 kNoClip = 0xFFFF;
constexpr ScrollbarStyle kDefaultBars{};

bool timed_bars(const ScrollbarStyle& bars) {
  return bars.show == ScrollbarShow::Scroll || bars.show == ScrollbarShow::Hover;
}

bool part_looks_different(const ScrollbarStyle& bars, u32 axis, u8 before, u8 after, Color default_thumb) {
  auto thumb = [&](u8 i) { return (bars.thumb_set & (1u << i)) ? bars.thumb[i] : default_thumb; };
  return bars.size[before][axis] != bars.size[after][axis] ||
         !(bars.track[before] == bars.track[after]) || !(thumb(before) == thumb(after));
}

struct ScrollbarParts {
  ScrollbarGeometry axes[2]{};
  Rect corner{};
};

V2 part_weights(const Element* el, u32 axis) {
  const PaintCache* pc = el->paint_cache;
  return pc && pc->scrolled && pc->scrolled->has_parts ?
      static_cast<const ScrollbarPainted*>(pc->scrolled)->part_weights[axis] : V2{};
}

ScrollbarParts scrollbar_parts(const Element* el, Rect pb, const ScrollbarStyle& bars) {
#ifdef IW_TEST_SCROLLBAR_PARTS
  IW_TEST_SCROLLBAR_PARTS();
#endif
  ScrollbarParts parts;
  const Style* s = el->style;
  V2 mx = scroll_max(el);
  Rect physical = pb;
  if (el->gutters) {
    Rect client = scrollport_local(el, s->layout);
    const f32* b = s->layout.border;
    physical = translate({b[SideLeft], b[SideTop], el->rect.w() - b[SideRight], el->rect.h() - b[SideBottom]},
                         {pb.x0 - client.x0, pb.y0 - client.y0});
  }
  const f32* m = bars.margin;
  f32 size[2] = {};
  for (u32 a = 0; a < 2; ++a) {
    if (!user_scrollable(s, a) || (bars.hidden & (1u << a)) ||
        ((a ? mx.y : mx.x) < 0.5f && bars.show != ScrollbarShow::Always)) continue;
    V2 w = part_weights(el, a);
    size[a] = bars.size[0][a] + (bars.size[1][a] - bars.size[0][a]) * w.x +
              (bars.size[2][a] - bars.size[0][a]) * w.y;
  }
  f32 right = physical.x1 - m[SideRight], bottom = physical.y1 - m[SideRight];
  if (size[0] > 0 && size[1] > 0)
    parts.corner = intersect(physical, {right - size[1], bottom - size[0], right, bottom});
  for (u32 a = 0; a < 2; ++a) {
    if (size[a] <= 0) continue;
    f32 edge = a ? right : bottom;
    f32 start = (a ? physical.y0 : physical.x0) + m[SideTop];
    f32 end = (a ? physical.y1 : physical.x1) - m[SideBottom];
    if (size[1-a] > 0) end -= m[SideRight] + size[1-a] + m[SideLeft];
    f32 inner = max(edge - size[a], a ? physical.x0 : physical.y0);
    ScrollbarGeometry& g = parts.axes[a];
    g.track = a ? Rect{inner, start, edge, end} : Rect{start, inner, end, edge};
    f32 maxv = a ? mx.y : mx.x;
    if (g.track.empty() || maxv < 0.5f) continue;
    const f32* p = bars.padding;
    g.start = start + p[SideTop];
    f32 len = end - p[SideBottom] - g.start;
    f32 view = a ? pb.h() : pb.w();
    if (len <= 0 || view <= 0) continue;
    f32 thumb = min(len, max(bars.min_thumb, len * (view / (view + maxv))));
    g.range = len - thumb;
    f32 pos = g.start + g.range * clamp((a ? el->scroll().y : el->scroll().x) / maxv, 0.f, 1.f);
    inner += p[SideLeft];
    edge -= p[SideRight];
    g.thumb = a ? Rect{inner, pos, edge, pos + thumb} : Rect{pos, inner, pos + thumb, edge};
  }
  return parts;
}

// A marker's band on a track n device px long: [first, end) px from the track's start. offset and
// length map from content px (extent: the content size along the axis); the end of the content
// is the last pixel. A band is at least min_px long and stays inside the track.
struct MarkerBand {
  i64 first = 0, end = 0;
};
MarkerBand marker_band(i64 n, const ScrollbarMarker& m, f64 extent, i64 min_px) {
  if (n < 1 || !(extent > 0)) return {};
  auto fraction = [extent](f64 v) {
    f64 k = v / extent;
    return k > 0 ? (k < 1 ? k : 1.0) : 0.0;  // NaN: the start
  };
  f64 a = fraction(m.offset), b = fraction((f64)m.offset + (m.length > 0 ? (f64)m.length : 0.0));
  i64 first = a >= 1 ? n - 1 : (i64)(a * (f64)n);
  i64 end = b >= 1 ? n : (i64)ceil(b * (f64)n);
  i64 k = min_px < 1 ? 1 : min_px > n ? n : min_px;
  if (end < first + k) end = first + k;
  if (end > n) {
    end = n;
    if (first > n - k) first = n - k;
  }
  return {first, end};
}
IW_INLINE i64 marker_min_px(f32 scale) { return max((i64)1, (i64)floorf(2 * scale + 0.5f)); }
IW_INLINE f64 marker_extent(const Element* el, Rect pb, u32 axis) {
  V2 mx = scroll_max(el);
  return axis ? (f64)mx.y + pb.h() : (f64)mx.x + pb.w();
}
// The last visible marker (alpha after opacity) whose band holds pixel px (from the track's start),
// or markers.len: later markers draw on top.
u32 marker_at(Slice<const ScrollbarMarker> markers, i64 n, i64 px, f64 extent, i64 min_px, f32 opacity) {
  if (px < 0 || px >= n) return (u32)markers.len;
  for (u32 i = (u32)markers.len; i--;) {
    Color c = markers[i].color;
    if (opacity < 1) c.a = (u8)((f32)c.a * opacity + 0.5f);
    if (!c.a) continue;
    MarkerBand b = marker_band(n, markers[i], extent, min_px);
    if (px >= b.first && px < b.end) return i;
  }
  return (u32)markers.len;
}
constexpr u8 kCacheLayers = 1;  // the subtree holds positioned elements or contexts of the enclosing context
constexpr u8 kCacheExact = 2;   // recompute the children bounds exactly next time (it did not render)
constexpr u8 kCacheGrouped = 4;  // last resolved opacity group decision, including ancestor clip changes at paint
constexpr u8 kCacheCbAbs = 8;   // its children bounds were computed with it containing absolute descendants...
constexpr u8 kCacheCbFixed = 16;  // ... and fixed ones (a transform)
// Off screen when its subtree changed (Updater::defer): the subtree's paint data is out of date, and
// is recomputed when a walk reaches it (Painter::visit) or it changes again.
constexpr u8 kCacheStale = 32;
constexpr u8 kCacheStaleBelow = 64;  // a descendant is stale: the layer walk (collect) goes through it
constexpr u8 kCacheStaleAll = 128;   // deferred during a forced walk: even unmarked children need refresh
// Group opacity nests at most this deep in layers; deeper groups multiply into their colors.
constexpr u32 kMaxLayerDepth = 8;
constexpr u32 kIndexMin = 32;  // children before a container gets an index
// Keep a band around the viewport up to date; this is not a bound on new ink or movement.
constexpr f32 kDeferMargin = 256;

struct PaddingMask {
  Rect box;  // local device px for a paint walk; logical px for hit testing
  gpu::CornerRadii radii;
  u32 space, parent;
  u16 dl = 0;
};

struct ClipNode {
  Rect rect;      // window logical px: the bounds of the clip when a transform rotates or skews it
  f32 radius[4];  // logical px
  u32 space;      // the Space of the quads it clips (their DrawList clip entry carries its transform)
  u16 dl;         // DrawList clip index, kNoClip until a quad uses the clip
  u32 mask = 0;   // one plus the innermost affine elliptical padding mask
};

// The coordinates of a scaled, rotated or skewed element's subtree. They are the layout's (window
// logical px with scroll, sticky and translate offsets, as if the transforms did not exist): frames
// stay as cheap as without transforms, and m maps them to the window. Space 0 is the window itself.
// Translations alone move frames instead (pixel snapped, no transformed quads).
struct Space {
  gfx::Xform m;      // the space's coordinates to window logical px
  gfx::Xform inv;    // window logical px to the space's coordinates
  bool collapsed = false;  // a scale of zero here or above: descendants cannot recover that axis
  bool inverse_ok = true;  // inv is usable in this space; a small determinant need not persist below
};
static_assert(sizeof(Space) == 52, "clipped text must not grow ordinary transform spaces");

// Clip nodes and spaces of a walk: growable for paint and hit testing, fixed for element_box.
struct Clips {
  f32 paint_scale = 0;
  u32 index_epoch = 0;
  V2 viewport;
  Array<PaddingMask>* masks = nullptr;
  Array<ClipNode>* arr = nullptr;
  Array<Space>* spaces = nullptr;
  ClipNode* fixed = nullptr;
  Space* fixed_spaces = nullptr;
  u32 n = 0, nspaces = 0;
  ClipNode& at(u32 i) { return arr ? (*arr)[i] : fixed[i]; }
  const Space& space(u32 i) const { return spaces ? (*spaces)[i] : fixed_spaces[i]; }
  u32 push(const ClipNode& c) {
    if (arr) {
      arr->push(c);
      return arr->len - 1;
    }
    fixed[n] = c;
    return n++;
  }
  u32 push_space(const Space& s) {
    if (spaces) {
      spaces->push(s);
      return spaces->len - 1;
    }
    fixed_spaces[nspaces] = s;
    return nspaces++;
  }
  // The window bounds of r, a rect in the coordinates of space i.
  Rect window(u32 i, Rect r) const;
  // The window bounds of ink r (coordinates of space i): under a transform its bounds grown by
  // the antialiased fringe, which the renderer draws in device px around the transformed edges.
  Rect ink(u32 i, Rect r) const;
  // ink() of r as drawn snapped to device px at scale s in its own coordinates (snap_rect), before
  // the transform: under scale(4), local 98.5 snaps to 99 and ends at window x=396, not 394.
  Rect snapped_ink(u32 i, Rect r, f32 s) const;
  // A window rect in the coordinates of space i (bounds). False without a usable inverse.
  bool local(u32 i, Rect r, Rect* out) const;
};

// Where an element is and what applies to it, computed top-down during walks. Positions are in the
// coordinates of the frame's space (window logical px without transforms).
struct Frame {
  V2 org;          // border box origin (scroll, translate and sticky applied)
  V2 u;            // layout position: the sum of rect origins (no scroll, no transforms)
  V2 content;      // in-flow children's rects are relative to this: org - scroll
  V2 abs_shift;    // absolutely positioned descendants: org = abs_shift + u + translate
  V2 fixed_shift;  // fixed descendants, likewise
  Rect scrollport; // padding box of the nearest scroll container (sticky positioning)
  u32 clip;        // clip node the element paints in
  u32 inner;       // clip node of its in-flow children (its overflow clip applied)
  u32 abs_clip;    // clip node of absolutely positioned descendants
  u32 fixed_clip;  // clip node of fixed descendants
  u32 space;       // Space of the element and its descendants (its own transform included)
  f32 opacity;     // the element's opacity times its ancestors'
};
static_assert(sizeof(Frame) == 80, "clipped text must not grow ordinary paint frames");

struct LayerEntry {
  Element* el;
  Frame f;
  i32 z;
  bool context;  // a stacking context (else a positioned element with z-index auto)
};

struct ScrollHitClips {
  HashMap<const Element*, Frame> frames;
  Array<const Element*> keys;
  Array<PaddingMask> masks;
  Array<u8> inside;

  void finish() {
    // Drop borrowed keys. A small query after a large one need not clear the high-water capacity.
    for (const Element* key : keys) frames.remove(key);
    keys.clear();
    masks.clear();
    inside.clear();
  }
};

struct ScrollbarTimer {
  Element* el;
  u64 at;
};

// A scroll container whose paint changed by its scroll offset alone (the dirty walk finds it):
// paint() moves its content's pixels instead of drawing them again when it can (scroll_move).
struct Scrolled {
  Element* el = nullptr;
  Frame f;
  V2 from;                  // the scroll offset the canvas shows
  u32 first = 0, end = 0;  // PaintState::damage its subtree pushed
};

u32 fresh_chunk_size(const Element* el, bool full);

}  // namespace paint_detail

// Sorted rendered-child slots for opacity walks. Each upper bit denotes a
// nonempty word below it: at most six levels for a 32-bit child slot.
struct GroupSlots {
  Array<u64> bits;
  u32 start[7], levels = 0;
  bool valid = false;

  void reset(u32 count) {
    levels = start[0] = 0;
    do {
      count = count / 64 + (count % 64 != 0);
      start[levels + 1] = start[levels] + count;
      ++levels;
    } while (count > 1);
    bits.resize(start[levels]);
    memset(bits.data, 0, bits.len * sizeof(u64));
    valid = true;
  }
  void set(u32 slot, bool on) {
    for (u32 level = 0; level < levels; ++level) {
      u64 bit = 1ull << (slot % 64);
      slot /= 64;
      u64& word = bits[start[level] + slot];
      bool was = word != 0;
      word = on ? word | bit : word & ~bit;
      on = word != 0;
      if (on == was) break;
    }
  }
  u32 next(u32 slot, u32 level = 0) const {
    u32 i = slot / 64;
    if (i >= start[level + 1] - start[level]) return 0xffffffff;
    u64 word = bits[start[level] + i] & (~0ull << (slot % 64));
    if (!word) {
      if (level + 1 == levels) return 0xffffffff;
      i = next(i + 1, level + 1);
      if (i == 0xffffffff) return i;
      word = bits[start[level] + i];
    }
    return i * 64 + ctz64(word);
  }
};

// Children of a large container in tree order, and the ones placed in its content along one axis
// sorted by their bounds there (relative to the container's scrolled origin): starts non-decreasing,
// ends replaced by their prefix maxima, so a walk binary-searches the children that can touch a
// range (the damage, a hit point) instead of testing thousands. Usable when the children are laid
// out along an axis (block flow, flex rows and columns, row-major grids). Children that move on
// their own (sticky), escape the container (absolute or fixed with a containing block above it, or
// with such descendants) or sit out of order go to a short side list that walks always visit.
struct ChildIndex {
  u32 count = 0;   // children when built (with first and last: a cheap validity check)
  u32 cap = 0;     // children the arrays hold
  u32 side_cap = 0;
  u32 axis = 0;    // 0: x, 1: y
  u32 epoch = 0;   // PaintState::index_epoch when built
  u32 n = 0;       // indexed children
  u32 nside = 0;   // side children
  u32 changes = 0; // children changed since the build (an unusable index retries after a few)
  bool valid = false;
  bool usable = false;
  const Style* style = nullptr;  // the container's style when built (position decides placements)...
  u32 style_gen = 0;             // ... and style_generation() then (a freed style's address is reused)
  Element** kids = nullptr;  // every child in tree order: PaintCache::slot is the position here
  u32* ord = nullptr;        // indexed children: positions in kids, ascending
  f32* lo = nullptr;         // their bounds start along the axis, non-decreasing
  f32* hi = nullptr;         // prefix maxima of their bounds end
  u32* side = nullptr;       // side children: positions in kids, ascending
  GroupSlots* group_slots = nullptr;  // only for large sibling lists inside opacity groups

  bool matches_children(const Element* el, u32 current_epoch) const {
    return epoch == current_epoch && count && count == el->child_count &&
           kids[0] == el->first && kids[count - 1] == el->last;
  }
  u32 slot_of(const Element* c) const {
    u32 k = c->paint_cache ? c->paint_cache->slot : count;
    if (k >= count || kids[k] != c || c->prev != (k ? kids[k - 1] : nullptr) ||
        c->next != (k + 1 < count ? kids[k + 1] : nullptr)) return count;
    return k;
  }
};

// Stable document-local slots. Ordinary documents grow to the next multiple of 256.
struct PaintCaches {
  struct Free { Free* next; };
  struct Chunk { Chunk* prev; };
  static_assert(sizeof(PaintCache) >= sizeof(Free) && alignof(PaintCache) == alignof(Free));
  Free* free = nullptr;
  Chunk* chunk = nullptr;
  u8* at = nullptr;
  u32 remaining = 0;
  u32 capacity = 0;
  usize bytes = 0;

  void grow(u32 count) {
    // Reservation may precede exhaustion. Keep the old chunk's uncarved tail usable.
    while (remaining) {
      free = IW_NEW(at) Free{free};
      at += sizeof(PaintCache);
      --remaining;
    }
    usize size = sizeof(Chunk) + count * sizeof(PaintCache);
    chunk = IW_NEW(heap_alloc(size)) Chunk{chunk};
    at = (u8*)(chunk + 1);
    remaining = count;
    capacity += count;
    bytes += size;
  }
  // compact_start: the fresh host of a compact pool (full: on a full paint). An ordinary pool fills
  // up to the next multiple of 256, counting any menu reservation that grew it in 64s.
  PaintCache* take(const Element* compact_start, bool full) {
    if (free) {
      Free* p = free;
      free = p->next;
      return IW_NEW(p) PaintCache();
    }
    if (!remaining) {
#ifdef IW_TEST_PAINT_SLOT_GROW
      IW_TEST_PAINT_SLOT_GROW();
#endif
      grow(compact_start ? paint_detail::fresh_chunk_size(compact_start, full) : 256 - capacity % 256);
    }
    u8* p = at;
    at += sizeof(PaintCache);
    --remaining;
    return IW_NEW(p) PaintCache();
  }
  void put(PaintCache* p) {
    p->~PaintCache();
    free = IW_NEW(p) Free{free};
  }
  ~PaintCaches() {
    static_assert(IW_TRIVIAL_DTOR(PaintCache));
    while (chunk) {
      Chunk* prev = chunk->prev;
      heap_free(chunk);
      chunk = prev;
    }
  }
};

namespace paint_detail {
// scrollbar_markers and scrollbar_painters of one element; ScrollPainted::hooks caches which are set.
struct ScrollHooks {
  Array<ScrollbarMarker> markers[2];
  ScrollbarMarkerPress press[2]{};
  ScrollbarPainters painters;
};
enum : u8 { kHookMarkersX = 1, kHookMarkersY = 2, kHookPainters = 4 };
IW_INLINE u8 scroll_hook_bits(const ScrollHooks* h) {
  if (!h) return 0;
  return (u8)((h->markers[0].len ? kHookMarkersX : 0) | (h->markers[1].len ? kHookMarkersY : 0) |
              (h->painters.track || h->painters.thumb ? kHookPainters : 0));
}
}  // namespace paint_detail

struct PaintState {
  u64 last_paint = 0;
  Color default_thumb{};
  // Only scrollers given markers or painters; empty (no allocation, no lookups) otherwise.
  HashMap<const Element*, paint_detail::ScrollHooks> scroll_hooks;
  bool painting_part = false;  // a ScrollbarPainters callback is running
  bool full = true;  // recompute every cache and damage everything
  bool grid_ink_seen = false;  // since the last full cache rebuild
  bool compact_caches = false;  // the first chunk was a menu reservation
  u32 hit_style_gen = 0;  // a style sweep can rebuild child indexes used by the saved walks
  u64 hit_frame = 0;  // completed runtime paint; zero for hand-built, unframed documents
  u64 hit_revision = 0;
  Element* hit_root = nullptr;
  bool anchored = false;
  V2 keys[2];
  HitResult hits[2];
  u32 index_epoch = 1;  // bumped to rebuild every child index (paint_invalidate, detached releases)
  V2 viewport;
  f32 scale = 0;
  Array<Rect> pending;  // window logical px: released elements, paint_damage
  Array<paint_detail::ScrollbarTimer> timers;  // overlay scrollbars that hide later
  PaintCaches caches;
  ScrollPainted* spare_scroll = nullptr;  // at most one for a menu reopen, none for ordinary documents
  // Per paint, reused.
  Array<paint_detail::ClipNode> clips;
  Array<paint_detail::PaddingMask> masks;
  Array<paint_detail::Space> spaces;
  paint_detail::ScrollHitClips* scroll_hits = nullptr;  // allocated only for masked track candidates
  Array<Rect> damage;
  Array<u8> damage_old;  // per damage rect: 1 for old painted bounds (the pixels a move carries along)
  Array<RectI> damage_px;
  Array<Array<paint_detail::LayerEntry>> layers;  // per stacking context nesting depth
  paint_detail::Scrolled scrolled;
};

namespace paint_detail {

// ---------------------------------------------------------------------------------------------
// Style and geometry helpers

IW_INLINE Rect grow(Rect r, f32 d) { return {r.x0 - d, r.y0 - d, r.x1 + d, r.y1 + d}; }
IW_INLINE bool encloses(Rect a, Rect b) { return a.x0 <= b.x0 && a.y0 <= b.y0 && a.x1 >= b.x1 && a.y1 >= b.y1; }
IW_INLINE Rect local_box(const Element* el) { return {0, 0, el->rect.w(), el->rect.h()}; }
IW_INLINE const TableBorders* explicit_grid(const Element* el) {
  Display d = el->style->layout.display;
  return d == Display::Table || d == Display::InlineTable ? el->table_borders() : nullptr;
}
IW_INLINE const TableBoxLayout::Runs* anonymous_grids(const Element* el) {
  if (!el->anonymous_grid) return nullptr;
  const auto* t = el->table_layout();
  return t ? t->runs : nullptr;
}
IW_INLINE Rect decoration_box(const Element* el) {
  Rect r = local_box(el);
  if (const TableBorders* grid = explicit_grid(el)) {
    r.y0 += grid->caption_top;
    r.y1 -= grid->caption_bottom;
  }
  return r;
}
// The viewport (window logical px), unbounded before it has a size.
IW_INLINE Rect view_rect(V2 v) { return v.x > 0 && v.y > 0 ? Rect{0, 0, v.x, v.y} : kUnbounded; }
IW_INLINE bool renders(const Element* el) {
  const Style* s = el->style;
  return s && s->layout.display != Display::None && !s->clip_all;
}
IW_INLINE bool flex_or_grid(Display d) {
  return d == Display::Flex || d == Display::Grid || d == Display::InlineFlex || d == Display::InlineGrid;
}
IW_INLINE bool atomic_inline(Display d) {
  return d == Display::InlineBlock || d == Display::InlineFlex || d == Display::InlineGrid || d == Display::InlineTable;
}
// A list item's marker when it paints: layout hides it when the element stops being a list item,
// and a new style that layout has not reached yet must not paint it either.
static IW_INLINE const ListMarker* shown_marker(const Element* el) {
  const ListMarker* m = el->list_marker();
  return IW_UNLIKELY(m != nullptr) && m->shown && el->style->layout.list_item ? m : nullptr;
}
static bool collapsed_part(const Element* e) {
  return detail::in_collapsed_grid(e, *e->style);
}
static bool row_group(Display d) {
  return d == Display::TableRowGroup || d == Display::TableHeaderGroup || d == Display::TableFooterGroup;
}
static bool column_part(Display d) { return d == Display::TableColumn || d == Display::TableColumnGroup; }
static const Element* box_ancestor(const Element* el) {
  const Element* p = el->parent;
  while (p && p->style && p->style->layout.display == Display::Contents) p = p->parent;
  return p && p->style ? p : nullptr;
}
using GridRuns = TableBoxLayout::Runs;
static const GridRuns::Scope* wrapper_scope(const Element* el, const GridRuns*& cache) {
  if (cache)
    if (const auto* scope = cache->scopes.find(el)) return scope;
  const Element* host = el->parent;
  while (host && host->style && host->style->layout.display == Display::Contents) {
#ifdef IW_TEST_RUN_ANCHOR_STEP
    IW_TEST_RUN_ANCHOR_STEP();
#endif
    host = host->parent;
  }
  cache = host ? anonymous_grids(host) : nullptr;
  return cache ? cache->scopes.find(el) : nullptr;
}
static const Element* layer_table(const Element* el) {
  Display d = el->style->layout.display;
  if (!row_group(d) && !column_part(d) && d != Display::TableRow) return nullptr;
  const Element* p = detail::table_grid_owner(el, *el->style);
  if (!p || (p->style->layout.display != Display::Table && p->style->layout.display != Display::InlineTable))
    return nullptr;
  return p;
}
IW_INLINE bool clips_x(const Style* s) { return s->layout.overflow_x != Overflow::Visible; }
IW_INLINE bool clips_y(const Style* s) { return s->layout.overflow_y != Overflow::Visible; }
IW_INLINE bool clips_any(const Style* s) { return clips_x(s) || clips_y(s); }
IW_INLINE bool positioned(const Style* s) { return s->layout.position != Position::Static; }
// Both registrations share one byte. Plain boxes take the old no-outline exit.
IW_INLINE bool has_decoration(const Style* s) { return s->outline_style != LineStyle::None || s->scroll_fade; }
// item: the element is a flex or grid item (z-index creates a context without positioning).
IW_INLINE bool is_context(const Style* s, bool item) {
  Position p = s->layout.position;
  if (p == Position::Fixed || p == Position::Sticky) return true;
  if (!s->z_auto && (p != Position::Static || item)) return true;
  return s->opacity < 1 || s->has_transform || s->isolate || s->blur > 0 || s->backdrop_blur > 0;
}
IW_INLINE bool is_layer(const Style* s, bool item) { return positioned(s) || is_context(s, item); }
IW_INLINE i32 z_of(const Style* s) { return s->z_auto ? 0 : s->z_index; }
IW_INLINE bool text_like(Tag t) { return t == Tag::Text || t == Tag::Input || t == Tag::TextArea; }
IW_INLINE bool scroll_move_tag(Tag t) { return !text_like(t) && t != Tag::Icon && t != Tag::Img; }
IW_INLINE Color fade(Color c, f32 k) {
  if (k < 1) c.a = (u8)((f32)c.a * k + 0.5f);
  return c;
}
IW_INLINE f32 snap(f32 v) { return floorf(v + 0.5f); }
IW_INLINE Rect snap_rect(Rect r, f32 s) { return {snap(r.x0 * s), snap(r.y0 * s), snap(r.x1 * s), snap(r.y1 * s)}; }
// Device px covering window rect r (logical px), with a pixel to spare: damage and layer bounds.
IW_INLINE RectI device_cover(Rect r, f32 s) {
  RectI d = {clamp_px(floorf(r.x0 * s)), clamp_px(floorf(r.y0 * s)), clamp_px(ceilf(r.x1 * s)), clamp_px(ceilf(r.y1 * s))};
  return {d.x0 - 1, d.y0 - 1, d.x1 + 1, d.y1 + 1};
}
// CSS "snap as a border width" (device px): below one pixel rounds up to one, above rounds down.
IW_INLINE f32 snap_width(f32 w) { return w <= 0 ? 0 : (w < 1 ? 1 : floorf(w + 1e-3f)); }
// The renderer's pattern for a border or outline style (double and wavy paint solid bands).
IW_INLINE gpu::BorderStyle border_pattern(LineStyle s) {
  return s == LineStyle::Dashed ? gpu::BorderDashed : s == LineStyle::Dotted ? gpu::BorderDotted : gpu::BorderSolid;
}

// Padding box relative to the border box origin, logical px.
IW_INLINE Rect padding_local(const Element* el) {
  return scrollport_local(el, el->style->layout);
}

// Whether the element may paint scrollbar parts (Painter::scrollbar), whatever its state.
IW_INLINE bool paints_bars(const Style* s) { return user_scrollable(s, 0) || user_scrollable(s, 1); }

// Local bounds of what a scroller's scrollbar parts may cover as painted at scale s: the parts lie
// in its border box and snap_rect moves each edge by at most half a device px. PaintCache::sub
// includes them, so paint culling, damage and the hit walk bound the same snapped pixels: under
// scale(4) a track ending at local 98.5 snaps to 99 and paints up to window x=396, not 394.
// A zero-area box has only zero-area parts, which snap to nothing.
IW_INLINE Rect bar_reach(const Element* el, f32 s) {
  Rect b = local_box(el);
  return b.empty() ? Rect{} : grow(b, 0.5f / s);
}

// The padding edge is an integer device coordinate. Keep its half-pixel tie:
// a half pixel inward from the left/top rounds in, from the right/bottom out.
IW_INLINE f32 snapped_fade_depth(u32 side, f32 depth) {
  return side == SideRight || side == SideBottom ? -snap(-depth) : snap(depth);
}

void fade_depths(const Element* el, f32 scale, V2 from, V2 to, f32 (&depth)[4]) {
  V2 mx = scroll_max(el);
  const f32 hidden[] = {max(from.y, to.y), mx.x - min(from.x, to.x),
                        mx.y - min(from.y, to.y), max(from.x, to.x)};
  for (u32 i = 0; i < 4; ++i)
    depth[i] = (el->style->scroll_fade & (1 << i)) ? min(16.f, hidden[i]) * scale : 0;
}

struct FadeBands {
  Rect box, pad;
  f32 bw[4], depth[4];
  gpu::CornerRadii radii(const Style* st, f32 scale) const;
  Rect drawable_ink(const Element* el, Clips& clips, const Frame& f, Rect pixels) const;

  Rect band(u32 side) const {
    Rect b = pad;
    if (depth[side] <= 0 || b.empty()) return {};
    f32 d = snapped_fade_depth(side, min(depth[side], .5f * ((side & 1) ? pad.w() : pad.h())));
    if (d <= 0) return {};
    if (side == SideTop) b.y1 = b.y0 + d;
    else if (side == SideRight) b.x0 = b.x1 - d;
    else if (side == SideBottom) b.y0 = b.y1 - d;
    else b.x1 = b.x0 + d;
    return b;
  }
};

// Anchor each band to the padding edge box() actually paints, in device pixels.
// For a pixel move keep both the old and new bands fixed; otherwise the offsets are identical.
FadeBands fade_bands(const Element* el, Rect box, f32 k, V2 from, V2 to) {
  FadeBands bands;
  bands.box = box;
  for (u32 i = 0; i < 4; ++i) bands.bw[i] = snap_width(el->style->layout.border[i] * k);
  bands.pad = {box.x0 + bands.bw[SideLeft], box.y0 + bands.bw[SideTop],
               box.x1 - bands.bw[SideRight], box.y1 - bands.bw[SideBottom]};
  fade_depths(el, k, from, to, bands.depth);
  return bands;
}

IW_INLINE FadeBands fade_bands(const Element* el, const Frame& f, f32 k, V2 from, V2 to) {
  return fade_bands(el, snap_rect(translate(local_box(el), f.org), k), k, from, to);
}

// Reject only when the nearest point of the whole candidate is beyond the AA fringe.
// For an axis-aligned ellipse, (normalized radius - 1) * min(rx, ry) is a lower
// bound on the shader's signed distance outside the corner.
bool outside_fade_corner(f32 x, f32 y, V2 r, f32 aa) {
  f32 dx = r.x - x, dy = r.y - y;
  if (dx <= 0 || dy <= 0 || r.x <= 0 || r.y <= 0) return false;
  if (r.x == r.y) return dx * dx + dy * dy > (r.x + aa) * (r.x + aa);
  dx /= r.x;
  dy /= r.y;
  f32 fringe = 1 + aa / min(r.x, r.y);
  return dx * dx + dy * dy > fringe * fringe;
}

bool outside_fade_contour(Rect b, Rect clip, const gpu::CornerRadii& r, f32 aa = .5f) {
  f32 l = b.x1 - clip.x0, t = b.y1 - clip.y0, e = clip.x1 - b.x0, s = clip.y1 - b.y0;
  return outside_fade_corner(l, t, r.tl, aa) || outside_fade_corner(e, t, r.tr, aa) ||
         outside_fade_corner(e, s, r.br, aa) || outside_fade_corner(l, s, r.bl, aa);
}

gpu::CornerRadii clip_radii(Rect box, const f32 r[4], f32 k) {
  f32 cap = .5f * min(box.w(), box.h());
  return gpu::CornerRadii::circular(min(r[0] * k, cap), min(r[1] * k, cap), min(r[2] * k, cap), min(r[3] * k, cap));
}

// The border is the same on every side and opaque: box() draws it and the background as one quad
// (the border hides the background under it; the fill shows between dashes).
IW_INLINE bool uniform_opaque_border(const Style* s) {
  const f32* w = s->layout.border;
  const Color* c = s->border_color;
  return w[0] == w[1] && w[1] == w[2] && w[2] == w[3] && c[0] == c[1] && c[1] == c[2] && c[2] == c[3] && c[0].a == 255;
}

// CSS overlapping-corner rule: when adjacent radii exceed a side, all radii scale down by the same
// factor. Radii are first capped at the larger box side, so huge values (rounded-full) stay finite.
void clamp_radii(f32 r[4], f32 w, f32 h) {
  f32 cap = max(max(w, h), 0.0f);
  for (u32 i = 0; i < 4; i++) r[i] = clamp(r[i], 0.0f, cap);
  f32 f = 1;
  if (r[0] + r[1] > w) f = min(f, w / (r[0] + r[1]));
  if (r[3] + r[2] > w) f = min(f, w / (r[3] + r[2]));
  if (r[0] + r[3] > h) f = min(f, h / (r[0] + r[3]));
  if (r[1] + r[2] > h) f = min(f, h / (r[1] + r[2]));
  if (f < 1)
    for (u32 i = 0; i < 4; i++) r[i] *= f;
}

// Border radii of a w x h box (the style's radii times k), CSS clamped.
IW_INLINE void box_radii(const Style* s, f32 w, f32 h, f32 k, f32 out[4]) {
  for (u32 i = 0; i < 4; i++) out[i] = s->radius[i] * k;
  clamp_radii(out, w, h);
}
IW_INLINE bool any_radius(const f32 r[4]) { return r[0] > 0 || r[1] > 0 || r[2] > 0 || r[3] > 0; }

gpu::CornerRadii padding_radii(const f32 r[4], const f32 bw[4], f32 outer_limit) {
  auto corner = [&](u32 k, u32 x, u32 y) -> V2 {
    f32 rad = min(r[k], outer_limit);
    return {max(0.0f, rad - bw[x]), max(0.0f, rad - bw[y])};
  };
  return {corner(0, SideLeft, SideTop), corner(1, SideRight, SideTop),
          corner(2, SideRight, SideBottom), corner(3, SideLeft, SideBottom)};
}

// Corner radius of an outline, a shape grown by d: CSS adds d, but below a radius / d ratio of 1 the
// added amount fades by 1 + (ratio - 1)^3, so sharp corners stay sharp (the renderer grows shadow
// radii by their spread the same way).
IW_INLINE f32 spread_radius(f32 r, f32 d) {
  if (r <= 0) return 0;
  if (d <= 0) return max(0.0f, r + d);
  f32 ratio = r / d;
  if (ratio >= 1) return r + d;
  f32 t = ratio - 1;
  return r + d * (1 + t * t * t);
}

// Intersection of two rounded clips. Each corner of the result keeps the radius of the clip whose
// corner it is (the larger when both are), else it is square: exact when one clip lies inside the
// other's straight edges, approximate when rounded corners cross.
void clip_intersect(Rect a, const f32* ra, Rect b, const f32* rb, Rect* out, f32 ro[4]) {
  Rect r = intersect(a, b);
  *out = r;
  const f32 cx[4] = {r.x0, r.x1, r.x1, r.x0}, cy[4] = {r.y0, r.y0, r.y1, r.y1};
  const f32 ax[4] = {a.x0, a.x1, a.x1, a.x0}, ay[4] = {a.y0, a.y0, a.y1, a.y1};
  const f32 bx[4] = {b.x0, b.x1, b.x1, b.x0}, by[4] = {b.y0, b.y0, b.y1, b.y1};
  for (u32 k = 0; k < 4; k++) {
    f32 v = 0;
    if (ra && cx[k] == ax[k] && cy[k] == ay[k]) v = ra[k];
    if (rb && cx[k] == bx[k] && cy[k] == by[k]) v = max(v, rb[k]);
    ro[k] = v;
  }
}

// Point inside a rect with circular corners.
bool in_rounded(V2 p, Rect r, const f32 rad[4]) {
  if (!r.contains(p)) return false;
  const f32 cx[4] = {r.x0 + rad[0], r.x1 - rad[1], r.x1 - rad[2], r.x0 + rad[3]};
  const f32 cy[4] = {r.y0 + rad[0], r.y0 + rad[1], r.y1 - rad[2], r.y1 - rad[3]};
  for (u32 k = 0; k < 4; k++) {
    if (rad[k] <= 0) continue;
    bool left = k == 0 || k == 3, top = k == 0 || k == 1;
    if ((left ? p.x < cx[k] : p.x > cx[k]) && (top ? p.y < cy[k] : p.y > cy[k])) {
      f32 dx = p.x - cx[k], dy = p.y - cy[k];
      return dx * dx + dy * dy <= rad[k] * rad[k];
    }
  }
  return true;
}

IW_INLINE bool translation_only(const gfx::Xform& m) { return m.a == 1 && m.b == 0 && m.c == 0 && m.d == 1; }

// Bounds of r through m.
Rect map_bounds(const gfx::Xform& m, Rect r) {
  if (translation_only(m)) return translate(r, {m.e, m.f});
  V2 a = gfx::apply(m, {r.x0, r.y0}), b = gfx::apply(m, {r.x1, r.y0}), c = gfx::apply(m, {r.x0, r.y1}),
     d = gfx::apply(m, {r.x1, r.y1});
  return {min(min(a.x, b.x), min(c.x, d.x)), min(min(a.y, b.y), min(c.y, d.y)), max(max(a.x, b.x), max(c.x, d.x)),
          max(max(a.y, b.y), max(c.y, d.y))};
}

// False when the determinant is too small for a usable inverse.
bool invert(const gfx::Xform& m, gfx::Xform* out) {
  f32 det = m.a * m.d - m.b * m.c;
  if (!(fabsf(det) > 1e-12f)) return false;
  f32 k = 1 / det;
  gfx::Xform r = {m.d * k, -m.b * k, -m.c * k, m.a * k, 0, 0};
  r.e = -(r.a * m.e + r.c * m.f);
  r.f = -(r.b * m.e + r.d * m.f);
  *out = r;
  return true;
}

// The fringe a transformed edge's antialiasing adds (one device px across the edge, up to sqrt(2)
// at a diagonal corner), in logical px with room to spare.
constexpr f32 kTransformedFringe = 1;

IW_INLINE Rect Clips::window(u32 i, Rect r) const { return i ? map_bounds(space(i).m, r) : r; }

IW_INLINE Rect Clips::ink(u32 i, Rect r) const {
  if (!i || r.empty()) return r;
  Rect b = map_bounds(space(i).m, r);
  return b.empty() ? Rect{} : grow(b, kTransformedFringe);  // empty: flattened to a line
}

IW_INLINE Rect Clips::snapped_ink(u32 i, Rect r, f32 s) const {
  Rect t = snap_rect(r, s);
  return ink(i, {t.x0 / s, t.y0 / s, t.x1 / s, t.y1 / s});
}

gpu::CornerRadii FadeBands::radii(const Style* st, f32 scale) const {
  f32 r[4];
  box_radii(st, box.w(), box.h(), scale, r);
  return padding_radii(r, bw, .5f * min(box.w(), box.h()));
}

Rect FadeBands::drawable_ink(const Element* el, Clips& clips, const Frame& f, Rect pixels) const {
  if (pixels.empty()) return {};
  f32 k = clips.paint_scale;
  const ClipNode& clip = clips.at(f.clip);
  Rect scissor = snap_rect(clip.rect, k);
  Rect viewport = {0, 0, ceilf(clips.viewport.x * k), ceilf(clips.viewport.y * k)};
  if (f.space) {
    auto m = clips.space(f.space).m;
    m.e *= k; m.f *= k;
    pixels = map_bounds(m, pixels);
    if (pixels.empty()) return {};
    pixels = grow(pixels, kTransformedFringe);  // device pixels
  }
  Rect ink = intersect(intersect(pixels, scissor), viewport);
  if (ink.empty()) return {};
  // An untransformed band and scissor have integer edges. Only their pixel
  // centers sample the contour (a one-pixel span is one point, not empty).
  // Transformed quads retain their conservative device-space AA fringe.
  Rect samples = f.space ? ink : grow(ink, -.5f);
  if (any_radius(clip.radius) && outside_fade_contour(samples, scissor, clip_radii(scissor, clip.radius, k)))
    return {};
  for (u32 i = clip.mask; i;) {
    const PaddingMask& mask = (*clips.masks)[i - 1];
    // Affine masks have a direction-dependent fringe; leave uncertain coverage to the renderer.
    if (!mask.space && outside_fade_contour(samples, mask.box, mask.radii)) return {};
    i = mask.parent;
  }
  if (any_radius(el->style->radius) && (!f.space || clips.space(f.space).inverse_ok)) {
    Rect local = samples;
    f32 aa = .5f;
    if (f.space) {
      const Space& sp = clips.space(f.space);
      auto inv = sp.inv;
      inv.e = inv.f = 0;
      local = map_bounds(inv, translate(ink, {-sp.m.e * k, -sp.m.f * k}));
      // The inverse linear map's Frobenius norm bounds the AA fringe in every direction.
      aa *= sqrtf(inv.a * inv.a + inv.b * inv.b + inv.c * inv.c + inv.d * inv.d);
    }
    if (outside_fade_contour(local, pad, radii(el->style, k), aa)) return {};
  }
  return {ink.x0 / k, ink.y0 / k, ink.x1 / k, ink.y1 / k};
}

bool Clips::local(u32 i, Rect r, Rect* out) const {
  if (!i) {
    *out = r;
    return true;
  }
  const Space& sp = space(i);
  if (!sp.inverse_ok) return false;
  *out = map_bounds(sp.inv, r);
  return true;
}

// The element's transform relative to its border box origin (logical px): the compiler's translate,
// rotate and scale properties, then the skews of its transform property, around the transform
// origin (CSS Transforms 2 order): x' = origin + translate + rotate(scale(skew(x - origin))). One
// place composes them; frames, bounds, damage and hit testing all go through it.
gfx::Xform element_transform(const Element* el) {
  const Transform& t = el->style->transform;
  f32 w = el->rect.w(), h = el->rect.h();
  V2 tr = {resolve(t.translate_x, w), resolve(t.translate_y, h)};
  gfx::Xform m = {1, 0, 0, 1, tr.x, tr.y};
  if (t.scale_x == 1 && t.scale_y == 1 && t.rotate == 0 && t.skew_x == 0 && t.skew_y == 0) return m;
  constexpr f32 kRad = 3.14159265f / 180.0f;
  // scale(sx, sy) skewX(ax) skewY(ay) = [sx (1 + kx ky), sx kx; sy ky, sy] with k = tan(angle).
  f32 kx = t.skew_x != 0 ? tanf(t.skew_x * kRad) : 0, ky = t.skew_y != 0 ? tanf(t.skew_y * kRad) : 0;
  f32 a = t.scale_x * (1 + kx * ky), c = t.scale_x * kx, b = t.scale_y * ky, d = t.scale_y;
  if (t.rotate != 0) {
    f32 cs = cosf(t.rotate * kRad), sn = sinf(t.rotate * kRad);
    if (fabsf(cs) < 1e-6f) cs = 0;  // quarter turns stay axis aligned
    if (fabsf(sn) < 1e-6f) sn = 0;
    f32 ra = cs * a - sn * b, rb = sn * a + cs * b, rc = cs * c - sn * d, rd = sn * c + cs * d;
    a = ra, b = rb, c = rc, d = rd;
  }
  V2 o = {resolve(t.origin_x, w), resolve(t.origin_y, h)};
  return {a, b, c, d, o.x + tr.x - (a * o.x + c * o.y), o.y + tr.y - (b * o.x + d * o.y)};
}

// Bounds of ink r (relative to el's border box origin) after el's transform, relative to that
// origin: moved by a translation, else the transformed bounds with the antialiased fringe.
IW_INLINE Rect transformed(const Element* el, Rect r) {
  if (!el->style->has_transform || r.empty()) return r;
  gfx::Xform m = element_transform(el);
  if (translation_only(m)) return translate(r, {m.e, m.f});
  Rect b = map_bounds(m, r);
  return b.empty() ? Rect{} : grow(b, kTransformedFringe);
}

// Content box of el in window px, its border box at org (percent paddings resolve against the
// parent's width, the containing block of in-flow boxes).
Rect content_window(const Element* el, V2 org) {
  const LayoutStyle& L = el->style->layout;
  f32 ref = el->parent ? el->parent->rect.w() : el->rect.w();
  Rect port = translate(padding_local(el), org);
  return {port.x0 + resolve(L.padding[SideLeft], ref),
          port.y0 + resolve(L.padding[SideTop], ref),
          port.x1 - resolve(L.padding[SideRight], ref),
          port.y1 - resolve(L.padding[SideBottom], ref)};
}

// Sticky positioning: the shift keeping the box inside its scrollport by its insets, without leaving
// its containing block (the parent's content box).
V2 sticky_offset(const Element* c, V2 org, const Frame& p, const Element* parent) {
  const LayoutStyle& L = c->style->layout;
  Rect port = p.scrollport;
  Rect cb = parent && parent->style ? content_window(parent, p.org) : port;
  f32 w = c->rect.w(), h = c->rect.h();
  V2 d;
  if (L.inset[SideTop].kind == LenKind::Fixed) {
    f32 lim = port.y0 + resolve(L.inset[SideTop], port.h());
    if (org.y < lim) d.y = max(0.0f, min(lim - org.y, cb.y1 - (org.y + h)));
  }
  if (d.y == 0 && L.inset[SideBottom].kind == LenKind::Fixed) {
    f32 lim = port.y1 - resolve(L.inset[SideBottom], port.h());
    if (org.y + h > lim) d.y = -max(0.0f, min(org.y + h - lim, org.y - cb.y0));
  }
  if (L.inset[SideLeft].kind == LenKind::Fixed) {
    f32 lim = port.x0 + resolve(L.inset[SideLeft], port.w());
    if (org.x < lim) d.x = max(0.0f, min(lim - org.x, cb.x1 - (org.x + w)));
  }
  if (d.x == 0 && L.inset[SideRight].kind == LenKind::Fixed) {
    f32 lim = port.x1 - resolve(L.inset[SideRight], port.w());
    if (org.x + w > lim) d.x = -max(0.0f, min(org.x + w - lim, org.x - cb.x0));
  }
  return d;
}

Frame viewport_frame(Rect scrollport) {
  Frame f = {};
  f.scrollport = scrollport;
  f.opacity = 1;
  return f;
}
Frame viewport_frame(const Document* doc) {
  return viewport_frame(doc ? Rect{0, 0, doc->viewport.x, doc->viewport.y} : kUnbounded);
}

gfx::Xform about_box(const gfx::Xform& m, V2 o) {
  return {m.a, m.b, m.c, m.d, m.e + o.x - (m.a * o.x + m.c * o.y), m.f + o.y - (m.b * o.x + m.d * o.y)};
}

// Gives frame f of a scaled, rotated or skewed element a space of its own: the parent's space times
// the element's transform m (element_transform) placed at its border box. Its clip node is copied
// into the new space (DrawList clip entries carry the transform), and the scrollport of sticky
// descendants is mapped into the new coordinates (bounds).
void enter_space(Clips& clips, const gfx::Xform& m, bool collapses_axis, Frame& f) {
  gfx::Xform local = about_box(m, f.org);
  Space sp;
  const Space& parent = clips.space(f.space);
  sp.m = gfx::compose(parent.m, local);
  sp.collapsed = parent.collapsed || collapses_axis;
  sp.inverse_ok = !sp.collapsed && invert(sp.m, &sp.inv);
  gfx::Xform back;
  if (invert(local, &back)) f.scrollport = map_bounds(back, f.scrollport);
  f.space = clips.push_space(sp);
  ClipNode n = clips.at(f.clip);
  n.space = f.space;
  n.dl = kNoClip;
  f.clip = clips.push(n);
}

// The transform of element c in its frame f: a translation moves the frame (pixel snapped boxes, no
// transformed quads), other transforms give it a space of its own. Out of line: most elements have
// none, and the walks inline place().
IW_NOINLINE void transform_frame(Clips& clips, const Element* c, Frame& f) {
  gfx::Xform m = element_transform(c);
  if (translation_only(m)) f.org += V2{m.e, m.f};
  else {
    // Rotation and the two skew operations preserve rank. Check scale before matrix rounding.
    const Transform& t = c->style->transform;
    enter_space(clips, m, t.scale_x == 0 || t.scale_y == 0, f);
  }
}

// The cheap part of the frame of c (a child of parent, null for the root, whose frame is p): where
// its border box goes, the clip it paints in, its opacity. Enough to cull it. Its own escaping
// descendants use p's containing blocks (c captures them only when positioned or transformed, and
// then has none).
IW_INLINE void place(const Frame& p, const Element* parent, const Element* c, Clips& clips, Frame& f) {
  const Style* s = c->style;
  Position pos = s->layout.position;
  V2 o = {c->rect.x0, c->rect.y0};
  f.u = p.u + o;
  if (pos == Position::Absolute) {
    f.org = p.abs_shift + f.u;
    f.clip = p.abs_clip;
  } else if (pos == Position::Fixed) {
    f.org = p.fixed_shift + f.u;
    f.clip = p.fixed_clip;
  } else {
    f.org = p.content + o;
    f.clip = p.inner;
    if (pos == Position::Sticky) f.org += sticky_offset(c, f.org, p, parent);
  }
  f.org += c->offset();  // the overlays module's shift (anchored content), before the transform
  f.opacity = p.opacity * s->opacity;
  f.abs_shift = p.abs_shift;
  f.abs_clip = p.abs_clip;
  f.fixed_shift = p.fixed_shift;
  f.fixed_clip = p.fixed_clip;
  f.scrollport = p.scrollport;
  f.space = p.space;
  if (s->has_transform) transform_frame(clips, c, f);  // after the sticky offset, like CSS
  f.content = f.org;  // complete() adds the scroll offset and the overflow clip
  f.inner = f.clip;
}

// A circular window clip in a contour chain keeps its original box: a tighter
// descendant scissor must not move its corners. Match the cap used by sd_box.
u32 window_contour(Clips& clips, Rect box, const f32 r[4], u32 parent) {
  if (!any_radius(r)) return parent;
  f32 k = clips.paint_scale ? clips.paint_scale : 1;
  if (clips.paint_scale) box = snap_rect(box, k);
  clips.masks->push({box, clip_radii(box, r, k), 0, parent});
  return clips.masks->len;
}

// Both walks snap the physical padding edge in device px before applying the element's transform.
PaddingMask scrollbar_padding(const Element* el, const Frame& f, f32 k) {
  const Style* s = el->style;
  Rect b = snap_rect(translate(local_box(el), f.org), k);
  f32 br[4], bw[4];
  box_radii(s, b.w(), b.h(), k, br);
  for (u32 i = 0; i < 4; ++i) {
    f32 v = s->layout.border[i];
    bw[i] = v > 0 ? snap_width(v * k) : 0;
  }
  Rect inner = {b.x0 + bw[SideLeft], b.y0 + bw[SideTop], b.x1 - bw[SideRight], b.y1 - bw[SideBottom]};
  return {inner, padding_radii(br, bw, 0.5f * min(b.w(), b.h())), f.space, 0};
}

// Each corner's nearest point in ink must lie inside its ellipse. A point query passes a
// degenerate rect after checking the half-open bounds of the padding box.
bool padding_covers(const PaddingMask& pad, Rect ink) {
  if (!encloses(pad.box, ink)) return false;
  auto inside = [](f32 x, f32 y, V2 r) {
    if (x >= r.x || y >= r.y) return true;
    f32 dx = 1 - x / r.x, dy = 1 - y / r.y;
    return dx * dx + dy * dy <= 1;
  };
  f32 l = ink.x0 - pad.box.x0, r = pad.box.x1 - ink.x1;
  f32 t = ink.y0 - pad.box.y0, b = pad.box.y1 - ink.y1;
  return inside(l, t, pad.radii.tl) && inside(r, t, pad.radii.tr) &&
         inside(r, b, pad.radii.br) && inside(l, b, pad.radii.bl);
}

u32 scrollbar_clip(const Frame& f, Clips& clips, PaddingMask pad) {
  ClipNode node = clips.at(f.clip);
  if (!f.space && !pad.radii.elliptical()) {
    f32 k = clips.paint_scale;
    const auto& r = pad.radii;
    if (any_radius(node.radius)) {
      if (snap_rect(node.rect, k) == pad.box) {
        auto inherited = clip_radii(pad.box, node.radius, k);
        if (inherited.tl.x == r.tl.x && inherited.tr.x == r.tr.x &&
            inherited.br.x == r.br.x && inherited.bl.x == r.bl.x) return f.clip;
      }
    } else {
      Rect box = {pad.box.x0 / k, pad.box.y0 / k, pad.box.x1 / k, pad.box.y1 / k};
      f32 cap = 0.5f * min(pad.box.w(), pad.box.h());
      if (encloses(node.rect, box) && max(max(r.tl.x, r.tr.x), max(r.br.x, r.bl.x)) <= cap) {
        node.rect = box;
        node.radius[0] = r.tl.x / k; node.radius[1] = r.tr.x / k;
        node.radius[2] = r.br.x / k; node.radius[3] = r.bl.x / k;
        node.dl = kNoClip;
        return clips.push(node);
      }
    }
  }
  node.mask = window_contour(clips, node.rect, node.radius, node.mask);
  for (f32& r : node.radius) r = 0;  // already in the contour chain
  pad.parent = node.mask;
  clips.masks->push(pad);
  node.mask = clips.masks->len;
  node.dl = kNoClip;
  node.space = f.space;
  return clips.push(node);
}

// The rest of the frame, for elements that are visited: scroll offset, overflow clip, containing
// blocks of its descendants.
void complete(const Element* parent, const Element* c, Clips& clips, Frame& f) {
#ifdef IW_TEST_PAINT_FRAME_COMPLETE
  IW_TEST_PAINT_FRAME_COMPLETE();
#endif
  const Style* s = c->style;
  const LayoutStyle& L = s->layout;
  bool scrolls = is_scroll_container(s);
  f.content = scrolls ? f.org - c->scroll() : f.org;
  f.inner = f.clip;
  if (clips_any(s)) {
    Rect pb = padding_local(c);
    Rect r = {clips_x(s) ? pb.x0 : -kInf, clips_y(s) ? pb.y0 : -kInf, clips_x(s) ? pb.x1 : kInf,
              clips_y(s) ? pb.y1 : kInf};
    r = translate(r, f.org);
    u32 mask = clips.at(f.clip).mask;
    f32 rad[4] = {};
    bool device_bounds = false;
    if (clips_x(s) && clips_y(s)) {
      f32 br[4];
      box_radii(s, c->rect.w(), c->rect.h(), 1, br);
      f32 in[4];
      scrollport_insets(c, L, in);
      auto radii = padding_radii(br, in, 0.5f * min(c->rect.w(), c->rect.h()));
      if (radii.elliptical() && clips.masks) {
        Rect inner = r;
        if (f32 k = clips.paint_scale) {
          // Use box()'s snapped border geometry for both the sample and its scissor.
          Rect b = snap_rect(translate(local_box(c), f.org), k);
          f32 bw[4];
          for (u32 i = 0; i < 4; i++) bw[i] = (L.border[i] > 0 ? snap_width(L.border[i] * k) : 0) + snap((in[i] - L.border[i]) * k);
          box_radii(s, b.w(), b.h(), k, br);
          radii = padding_radii(br, bw, 0.5f * min(b.w(), b.h()));
          inner = {b.x0 + bw[SideLeft], b.y0 + bw[SideTop], b.x1 - bw[SideRight], b.y1 - bw[SideBottom]};
          auto m = clips.space(f.space).m;
          m.e *= k; m.f *= k;
          Rect bounds = inner.empty() ? Rect{} : map_bounds(m, inner);
          r = {floorf(bounds.x0) / k, floorf(bounds.y0) / k, ceilf(bounds.x1) / k, ceilf(bounds.y1) / k};
          device_bounds = true;
        }
        clips.masks->push({inner, radii, f.space, mask});
        mask = clips.masks->len;
      } else {
        rad[0] = radii.tl.x; rad[1] = radii.tr.x;
        rad[2] = radii.br.x; rad[3] = radii.bl.x;
      }
    }
    if (f.space && !device_bounds) {
      // Clip nodes are window rects: the bounds of the transformed clip, rounded only under scales.
      const gfx::Xform& m = clips.space(f.space).m;
      r = map_bounds(m, r);
      f32 k = m.b == 0 && m.c == 0 && m.a > 0 && m.d > 0 ? min(m.a, m.d) : 0;
      for (f32& v : rad) v *= k;
    }
    ClipNode n{};
    const ClipNode& pn = clips.at(f.clip);
    if (mask) {
      n.rect = intersect(pn.rect, r);
      mask = window_contour(clips, pn.rect, pn.radius, mask);
      mask = window_contour(clips, r, rad, mask);
    } else clip_intersect(pn.rect, pn.radius, r, rad, &n.rect, n.radius);
    n.space = f.space;
    n.dl = kNoClip;
    n.mask = mask;
    f.inner = clips.push(n);
  }
  bool transformed = s->has_transform;
  if (positioned(s) || transformed || !parent) {  // the root stands for the initial containing block
    f.abs_shift = f.content - f.u;
    f.abs_clip = f.inner;
  }
  if (transformed) {
    f.fixed_shift = f.content - f.u;
    f.fixed_clip = f.inner;
  }
  if (scrolls) f.scrollport = translate(padding_local(c), f.org);
}

Frame child_frame(const Frame& p, const Element* parent, const Element* c, Clips& clips) {
  Frame f;
  place(p, parent, c, clips, f);
  complete(parent, c, clips, f);
  return f;
}

// Window bounds of the descendants escaping el's frame (absolute and fixed ones whose containing
// block is above it, in the same space: transformed elements contain every descendant).
Rect esc_window(const PaintCache* pc, const Frame& f, Clips& clips) {
  Rect r = {};
  if (!pc->esc_abs.empty())
    r = intersect(clips.ink(f.space, translate(pc->esc_abs, f.abs_shift + f.u)), clips.at(f.abs_clip).rect);
  if (!pc->esc_fixed.empty())
    r = unite(r, intersect(clips.ink(f.space, translate(pc->esc_fixed, f.fixed_shift + f.u)),
                           clips.at(f.fixed_clip).rect));
  return r;
}

// Window bounds of the element's paint (PaintCache::sub) in frame f, clipped.
IW_INLINE Rect painted_window(const PaintCache* pc, const Frame& f, Clips& clips) {
  return intersect(clips.ink(f.space, translate(pc->sub, f.org)), clips.at(f.clip).rect);
}

// ---------------------------------------------------------------------------------------------
// Paint data (PaintCache)

// Fresh painted hosts at and below el that the update still visits, counted on from n up to cap:
// every child of a fresh host, only the dirty children of a cached one. Hidden descendants need no
// slots; an unstyled host is skipped with its subtree.
static u32 fresh_hosts(const Element* el, u32 n, u32 cap) {
  if (!el->style) return n;
  bool fresh = !el->paint_cache;
  if ((fresh && ++n == cap) || !renders(el)) return n;
  if (fresh) {
    for (const Element* c = el->first; c && n < cap; c = c->next) n = fresh_hosts(c, n, cap);
  } else {
    for (const Element* c = el->dirty_first; c && n < cap; c = c->dirty_next)
      if (c->dirty & (DirtyPaint | DirtyPaintBelow)) n = fresh_hosts(c, n, cap);
  }
  return n;
}

// On an actual compact-pool miss at el, size one chunk for the fresh painted hosts the update has
// yet to visit: el's subtree, then the rest of each ancestor's child walk (all children on a full
// paint, the dirty ones otherwise). Fresh runs under several cached parents share one chunk, and
// clean branches are never entered, so a probe costs O(changed nodes) and stops at 256.
u32 fresh_chunk_size(const Element* el, bool full) {
  u32 n = fresh_hosts(el, 0, 256);
  for (const Element* p = el; n < 256 && p->parent; p = p->parent) {
    if (full) {
      for (const Element* c = p->next; c && n < 256; c = c->next) n = fresh_hosts(c, n, 256);
    } else {
      for (const Element* c = p->dirty_next; c && n < 256; c = c->dirty_next)
        if (c->dirty & (DirtyPaint | DirtyPaintBelow)) n = fresh_hosts(c, n, 256);
    }
  }
  return (u32)align_up(max(1u, n), 64);
}

PaintState& state(Document* doc) {
  if (!doc->paint_state) doc->paint_state = heap_new<PaintState>();
  return *doc->paint_state;
}

// The clip nodes and spaces of a new walk: node 0 is the unbounded clip (DrawList clip 0), space 0
// the window.
Clips begin_walk(PaintState& ps, f32 paint_scale = 0) {
  ps.clips.clear();
  ps.clips.push({kUnbounded, {}, 0, 0});
  ps.spaces.clear();
  ps.spaces.push({});
  Clips c;
  c.paint_scale = paint_scale;
  c.index_epoch = ps.index_epoch;
  c.viewport = ps.viewport;
  ps.masks.clear();
  c.masks = &ps.masks;
  c.arr = &ps.clips;
  c.spaces = &ps.spaces;
  return c;
}

// How far (logical px) past its shape a blurred outer shadow can change a pixel: the renderer's
// reach (gpu::quad_bounds: at most 3 sigma, less for faint colors), sigma = blur / 2.
IW_INLINE f32 shadow_reach(const Shadow& sh) {
  f32 a = (f32)sh.color.a;
  if (sh.blur <= 0 || a <= 1) return 0;
  return min(3.0f, sqrtf(2.0f * logf(a))) * sh.blur * 0.5f;
}

static IW_NOINLINE Rect grid_ink(const Element* el, Rect& box) {
  const Style* s = el->style;
  Rect edges;
  if (s->text.border_collapse)
    if (const TableBorders* b = explicit_grid(el)) edges = b->segment_ink;
  if (const auto* runs = anonymous_grids(el)) {
    Rect content;
    for (u32 i = 0; i < runs->active; ++i) {
      const auto& grid = runs->grids[i];
      content = unite(content, translate(grid.segment_ink, grid.origin));
    }
    if (!content.empty()) edges = unite(edges, translate(content, V2{} - el->scroll()));
  }
  if (s->visibility != Visibility::Visible) return edges;  // a winning cell can still be visible
  box = decoration_box(el);
  Rect ink = unite(box, edges);
  // A column background reaches the far edge of cells originating in it, including colspans.
  if (column_part(s->layout.display)) {
    const Element* table = layer_table(el);
    if (table && table->table_borders() && table->table_borders()->has_column_span) {
      f32 x = 0;
      for (const Element* p = el; p != table; p = box_ancestor(p)) x += p->rect.x0;
      ink.x0 = min(ink.x0, -x);
      ink.x1 = max(ink.x1, table->rect.w() - x);
    }
  }
  return ink;
}

// Ink of the element's own painting relative to its border box: the box, outer shadows, outline,
// text overhang.
Rect own_ink(const Element* el, const PaintContext& ctx, bool* grid_seen = nullptr,
             const GridRuns** run_cache = nullptr) {
  const Style* s = el->style;
  if (s->layout.display == Display::Contents) {
    if (IW_UNLIKELY(el->wraps_grid_run)) {
      const GridRuns* local = nullptr;
      if (const auto* scope = wrapper_scope(el, run_cache ? *run_cache : local)) return scope->ink;
    }
    return {};
  }
  Rect box = local_box(el), ink = box;
  if (IW_UNLIKELY(s->layout.display >= Display::Table || el->anonymous_grid)) {
    if (grid_seen) *grid_seen = true;
    ink = grid_ink(el, box);
    if (s->visibility != Visibility::Visible) return ink;
  } else if (s->visibility != Visibility::Visible) return {};
  if (s->shadows) {
    for (u32 i = 0; i < s->shadows->count; i++) {
      const Shadow& sh = s->shadows->layers[i];
      if (sh.inset) continue;
      Rect r = translate(grow(box, sh.spread), {sh.x, sh.y});
      if (sh.blur > 0) r = grow(r, shadow_reach(sh) + 1);
      ink = unite(ink, r);
    }
  }
  if (s->outline_style != LineStyle::None && s->outline_style != LineStyle::Hidden && s->outline_width > 0)
    ink = unite(ink, grow(box, max(0.0f, s->outline_offset + s->outline_width)));
  if (text_like(el->tag)) ink = unite(ink, ctx.text_ink ? ctx.text_ink(el) : grow(box, s->text.size * 0.25f));
  if (const ListMarker* m = shown_marker(el); IW_UNLIKELY(m && m->box.style)) {
    // The marker box sits outside the border box when outside, and its glyphs overhang it.
    Rect mb = local_box(&m->box);
    Rect mi = m->shape != MarkerShape::None ? m->symbol
              : ctx.text_ink                ? ctx.text_ink(&m->box)
                                            : grow(mb, m->box.style->text.size * 0.25f);
    ink = unite(ink, translate(unite(mb, mi), V2{m->box.rect.x0, m->box.rect.y0}));
  }
  return ink;
}

// Group opacity: an element with opacity below 1 paints its subtree through a layer (gpu
// push_layer) unless the subtree paints one piece, which then takes the opacity in its colors (as
// before layers existed, and for free). A piece is what one paint step draws without overlapping
// itself: a background, a border (its sides do not overlap), both as one quad when the border is
// uniform and opaque, each box shadow, a text's glyphs (decorations apart), an icon's stroke or
// fill, an image, an outline, a scrollbar. Inputs count two (text inputs draw carets and
// selections). Saturates at 2.
u32 own_pieces(const Element* el, bool& has_fades) {
  const Style* s = el->style;
  if (s->layout.display == Display::Contents) return 0;
  const auto* runs = anonymous_grids(el);
  u32 n = runs ? min(runs->active, 2u) : 0;  // shared edges do not draw in the cell's box quad
  if (s->visibility != Visibility::Visible) return n;
  const f32* bw = s->layout.border;
  LineStyle bs = s->border_style;
  bool border = bs != LineStyle::None && bs != LineStyle::Hidden &&
                ((bw[0] > 0 && s->border_color[0].a) || (bw[1] > 0 && s->border_color[1].a) ||
                 (bw[2] > 0 && s->border_color[2].a) || (bw[3] > 0 && s->border_color[3].a));
  bool bg = s->background.a > 0, inset = false;
  if (s->shadows) {
    for (u32 i = 0; i < s->shadows->count; i++) {
      n += s->shadows->layers[i].color.a > 0;
      inset = inset || s->shadows->layers[i].inset;
    }
  }
  n += (u32)bg + (u32)border;
  if (s->gradient) n += s->gradient->above ? 2 : 1;
  if (bg && border && !inset && !s->gradient && !s->bg_clip_text && bs != LineStyle::Double && uniform_opaque_border(s))
    n--;  // box() draws one quad
  if (has_decoration(s)) {
    if (s->outline_style != LineStyle::None && s->outline_style != LineStyle::Hidden && s->outline_width > 0 &&
        s->outline_color.a) n++;
    if (s->scroll_fade) {
      // Cache logical overflow only. A new scale or placement can change both
      // snapped edges without dirtying the port. FadeGroupWalk uses the painter's box.
      f32 depth[4];
      fade_depths(el, 1, el->scroll(), el->scroll(), depth);
      for (f32 d : depth) has_fades |= d > 0;
    }
  }
  if (is_scroll_container(s) && (user_scrollable(s, 0) || user_scrollable(s, 1))) {
    const PaintCache* pc = el->paint_cache;
    n += s->scrollbar || (pc && pc->scrolled && pc->scrolled->hooks) ? 2 : 1;  // hooks: markers or callbacks
  }
  if (el->tag == Tag::Input || el->tag == Tag::TextArea) {
    n += 2;
  } else if (el->tag == Tag::Text) {
    if (!el->text.empty()) n += 1 + (s->text.decoration_lines != DecorationNone);
  } else if (el->tag == Tag::Icon) {
    Color f = s->text.fill, k = s->text.stroke;
    n += f.a && k.a && f == k ? 1 : (u32)(f.a > 0) + (u32)(k.a > 0);
  } else if (el->tag == Tag::Img) {
    n++;
  }
  if (IW_UNLIKELY(shown_marker(el) != nullptr)) n++;
  return min(n, 2u);
}

enum : u8 { GroupSingle, GroupLayer, GroupNeedsOneFade, GroupNeedsTwoFades };

void index_build(const Element* el, ChildIndex* ix, u32 epoch);

ChildIndex* group_index(const Element* el, u32 epoch) {
  PaintCache* pc = el->paint_cache;
  if (!pc->index) pc->index = heap_new<ChildIndex>();
  if (!pc->index->group_slots) pc->index->group_slots = heap_new<GroupSlots>();
  if (!pc->index->group_slots->valid || !pc->index->matches_children(el, epoch)) index_build(el, pc->index, epoch);
  return pc->index;
}

struct GroupKids {
  const Element* parent;
  const Element* child = parent->first;
  u32 epoch;
  u32 slot = 0;

  const Element* next_slot() {
    if (parent->child_count < kIndexMin || !parent->paint_cache) {
      const Element* c = child;
      if (c) child = c->next;
      return c;
    }
    if (slot >= parent->child_count) return nullptr;
    ChildIndex* ix = group_index(parent, epoch);
    u32 at = ix->group_slots->next(slot);
    if (at >= ix->count) return nullptr;
    slot = at + 1;
    return ix->kids[at];
  }

  // Both opacity walks must skip an invisible context and its descendants
  // before counting the prefix, just as emission skips the whole context.
  const Element* next() {
    while (const Element* c = next_slot())
      if (c->style && c->style->opacity > 0) return c;
    return nullptr;
  }
};

// Cache the ordinary piece count, not a band's visibility: scrolling an ancestor
// can uncover a clean port without revisiting it in the dirty walk.
struct GroupPolicy {
  static constexpr u32 limit = 64;
  Clips& clips;
  u32 n = 0, rendered = 0, inspected = 0;
  u8 fade_scan = 0;

  // A deferred subtree still has its dirty lists. A hidden child becoming
  // visible there must be included before the emitter refreshes its bounds.
  void sync_pending(const Element* el) {
    ChildIndex* ix = el->paint_cache ? el->paint_cache->index : nullptr;
    if (!ix || !ix->group_slots || !ix->group_slots->valid || !ix->matches_children(el, clips.index_epoch))
      return;  // the first indexed walk builds from the live tree
    for (const Element* c = el->dirty_first; c; c = c->dirty_next) {
#ifdef IW_TEST_GROUP_POLICY_VISIT
      IW_TEST_GROUP_POLICY_VISIT();
#endif
      u32 k = ix->slot_of(c);
      if (k == ix->count) { ix->group_slots->valid = false; break; }
      ix->group_slots->set(k, renders(c));
    }
  }

  bool layered(const Element* c, bool pending = false) {
    ++inspected;
#ifdef IW_TEST_GROUP_POLICY_VISIT
    IW_TEST_GROUP_POLICY_VISIT();
#endif
    if (!renders(c)) return false;
    if (++rendered > limit) return true;
    bool has_fades = false;
    n += own_pieces(c, has_fades);
    if (n > 1) return true;
    if (has_fades) fade_scan = (u8)rendered;
    pending |= c->paint_cache && (c->paint_cache->flags & kCacheStale);
    bool large = c->child_count >= kIndexMin;
    if (large && pending && c->dirty_first) sync_pending(c);
    GroupKids kids{.parent = c, .epoch = clips.index_epoch};
    while (const Element* kid = kids.next()) {
      if (large && !c->paint_cache && inspected >= limit) return true;
      if (layered(kid, pending)) return true;
    }
    return false;
  }
};

// Only ambiguous groups walk again (at most 64 rendered elements). Resolve placement once
// per ancestor on a registered port's path, never for a plain sibling subtree.
struct FadeGroupWalk {
  const Element* el;
  FadeGroupWalk* parent;
  Frame f;
  bool placed;

  const Frame& frame(Clips& clips) {
    if (!placed) {
      f = child_frame(parent->frame(clips), el->parent, el, clips);
      placed = true;
    }
    return f;
  }

  bool enough(Clips& clips, u32& needed, u32& remaining) {
    const Style* s = el->style;
    if (s->scroll_fade && s->visibility == Visibility::Visible && s->layout.display != Display::Contents) {
      const Frame& cf = frame(clips);
      auto bands = fade_bands(el, cf, clips.paint_scale, el->scroll(), el->scroll());
      for (u32 i = 0; i < 4; ++i)
        if (!bands.drawable_ink(el, clips, cf, bands.band(i)).empty() && --needed == 0) return true;
    }
    GroupKids kids{.parent = el, .epoch = clips.index_epoch};
    while (remaining) {
      const Element* c = kids.next();
      if (!c) break;
#ifdef IW_TEST_FADE_GROUP_VISIT
      IW_TEST_FADE_GROUP_VISIT();
#endif
      if (!renders(c)) continue;
      --remaining;
      FadeGroupWalk child{c, this};
      if (child.enough(clips, needed, remaining)) return true;
    }
    return false;
  }
};

IW_NOINLINE bool fade_group(const Element* el, const Frame& f, Clips& clips, u32 needed) {
#ifdef IW_TEST_FADE_GROUP_VISIT
  IW_TEST_FADE_GROUP_VISIT();
#endif
  FadeGroupWalk root{el, nullptr, f, true};
  u32 remaining = el->paint_cache->fade_scan - 1u;  // the root is already inspected
  return root.enough(clips, needed, remaining);
}

IW_INLINE bool needs_group(const Element* el, const Frame& f, Clips& clips) {
  u8 policy = el->paint_cache->group;
  return policy == GroupLayer || (policy > GroupLayer && fade_group(el, f, clips, policy == GroupNeedsOneFade ? 1 : 2));
}

IW_INLINE bool group_changed(PaintCache* pc, bool layer) {
  if (layer == bool(pc->flags & kCacheGrouped)) return false;
  pc->flags ^= kCacheGrouped;
  return true;
}

// Union of children contributions, relative to the parent's border box (unscrolled).
struct Acc {
  Rect kids;       // descendants whose containing frame chain passes through the parent
  Rect esc_abs;    // absolute descendants escaping the parent
  Rect esc_fixed;  // fixed descendants escaping the parent
  bool layers = false;
  bool stale = false;  // kCacheStaleBelow
  bool bars = false;   // PaintCache::bars_below
};

// A stale subtree keeps its cached ink (including newly deferred own ink) and may now paint
// anywhere inside its current border box, for example when a hidden row becomes visible.
IW_INLINE Rect sub_bounds(const Element* c, const PaintCache* cc) {
  return (cc->flags & kCacheStale) ? unite(cc->sub, local_box(c)) : cc->sub;
}

void add_child(Acc& a, const Element* el, const Element* c, bool item) {
#ifdef IW_TEST_PAINT_CHILD_CONTRIBUTION
  IW_TEST_PAINT_CHILD_CONTRIBUTION();
#endif
  const PaintCache* cc = c->paint_cache;
  if (!cc || !renders(c)) return;
  const Style* s = el->style;
  const Style* cs = c->style;
  bool cb_abs = positioned(s) || s->has_transform || !el->parent;
  bool cb_fixed = s->has_transform;
  V2 o = {c->rect.x0, c->rect.y0};
  if (Rect sub = sub_bounds(c, cc); !sub.empty()) {
    Rect b = transformed(c, sub);  // relative to c
    Rect r = translate(b, o + c->offset());  // its descendants escaping it do not move with its offset
    Position p = cs->layout.position;
    if (p == Position::Absolute && !cb_abs) a.esc_abs = unite(a.esc_abs, r);
    else if (p == Position::Fixed && !cb_fixed) a.esc_fixed = unite(a.esc_fixed, r);
    else a.kids = unite(a.kids, r);
    if (p == Position::Sticky) {
      // Sticking moves the box anywhere in the parent's content box: cover that, overflow included.
      f32 m = max(max(0.0f, max(-b.x0, -b.y0)), max(b.x1 - c->rect.w(), b.y1 - c->rect.h()));
      a.kids = unite(a.kids, grow(padding_local(el), m));
    }
  }
  if (!cc->esc_abs.empty()) {
    Rect r = translate(cc->esc_abs, o);
    if (cb_abs) a.kids = unite(a.kids, r);
    else a.esc_abs = unite(a.esc_abs, r);
  }
  if (!cc->esc_fixed.empty()) {
    Rect r = translate(cc->esc_fixed, o);
    if (cb_fixed) a.kids = unite(a.kids, r);
    else a.esc_fixed = unite(a.esc_fixed, r);
  }
  if (is_layer(cs, item) || (cc->flags & kCacheLayers)) a.layers = true;
  if (cc->flags & (kCacheStale | kCacheStaleBelow)) a.stale = true;
  if (cc->bars_below || paints_bars(cs)) a.bars = true;
}

// Children's contribution after el's scroll offset and overflow clip.
Rect clip_kids(const Element* el, Rect k) {
  const Style* s = el->style;
  if (k.empty() || !clips_any(s)) return k;
  if (is_scroll_container(s)) k = translate(k, V2{} - el->scroll());
  Rect pb = padding_local(el);
  if (clips_x(s)) {
    k.x0 = max(k.x0, pb.x0);
    k.x1 = min(k.x1, pb.x1);
  }
  if (clips_y(s)) {
    k.y0 = max(k.y0, pb.y0);
    k.y1 = min(k.y1, pb.y1);
  }
  return k;
}

// An inline element containing in-flow block-level boxes (a link wrapping a card). CSS splits the
// inline box around them; layout gives it one rect, so its box paints (and hits) with the block
// boxes, behind them, instead of over them with the inline content.
bool has_block_child(const Element* el) {
  for (const Element* c = el->first; c; c = c->next) {
    if (!renders(c) || is_layer(c->style, false)) continue;
    Display d = c->style->layout.display;
    if (d == Display::Block || d == Display::Flex || d == Display::Grid || d == Display::Table) return true;
  }
  return false;
}

// Flex and grid containers make their children atomic items; display: contents passes its
// parent's choice through.
IW_INLINE bool items_of(const Element* el, bool item_parent) {
  Display d = el->style->layout.display;
  return d == Display::Contents ? item_parent : flex_or_grid(d);
}

// ---------------------------------------------------------------------------------------------
// Child index (see ChildIndex)

constexpr u32 kNoSlot = 0xFFFFFFFF;

void index_free(PaintCache* pc) {
  if (!pc->index) return;
  heap_delete(pc->index->group_slots);
  heap_free(pc->index->kids);  // one block for every array
  heap_delete(pc->index);
  pc->index = nullptr;
}

void free_scroll_record(ScrollPainted* record) {
  if (record && record->has_parts) heap_delete(static_cast<ScrollbarPainted*>(record));
  else heap_delete(record);
}

// Frees what the cache points to (before it goes back to the free list, which reuses index). A
// plain scroll record can stay as the menu's spare; a record with scrollbar parts is freed.
void cache_parts_free(PaintCache* pc, ScrollPainted** spare) {
  index_free(pc);
  if (pc->scrolled) {
    if (spare && !*spare && !pc->scrolled->has_parts) *spare = pc->scrolled;
    else free_scroll_record(pc->scrolled);
    pc->scrolled = nullptr;
  }
}

IW_INLINE void index_invalidate(PaintCache* pc) {
  if (pc && pc->index) pc->index->valid = false;
}

// How child c sits in its parent el's content: bounds there (empty when it paints nothing), or
// false when it is not placed relative to it (sticky, escaping el's containing block, with escaping
// descendants, or without paint data yet).
bool index_bounds(const Element* el, const Element* c, Rect* out) {
#ifdef IW_TEST_PAINT_INDEX_BOUNDS
  IW_TEST_PAINT_INDEX_BOUNDS();
#endif
  *out = Rect{};
  if (!renders(c)) return true;
  const PaintCache* cc = c->paint_cache;
  if (!cc) return false;
  const Style* s = el->style;
  Position p = c->style->layout.position;
  bool cb_abs = positioned(s) || s->has_transform || !el->parent;
  if (p == Position::Sticky || (p == Position::Absolute && !cb_abs) || (p == Position::Fixed && !s->has_transform) ||
      !cc->esc_abs.empty() || !cc->esc_fixed.empty())
    return false;
  *out = translate(transformed(c, sub_bounds(c, cc)), V2{c->rect.x0, c->rect.y0} + c->offset());
  return true;
}

IW_INLINE f32 axis_start(Rect r, u32 axis) { return axis ? r.y0 : r.x0; }
IW_INLINE f32 axis_end(Rect r, u32 axis) { return axis ? r.y1 : r.x1; }

// First i in [0, n) with v[i] > x (v non-decreasing), n when none.
template<typename T> IW_INLINE u32 first_above(const T* v, u32 n, T x) {
  u32 lo = 0, hi = n;
  while (lo < hi) {
    u32 m = (lo + hi) / 2;
    if (v[m] > x) hi = m;
    else lo = m + 1;
  }
  return lo;
}
// Position of x in the ascending array v, or n.
IW_INLINE u32 find_sorted(const u32* v, u32 n, u32 x) {
  u32 i = first_above(v, n, x);
  return i > 0 && v[i - 1] == x ? i - 1 : n;
}

void index_build(const Element* el, ChildIndex* ix, u32 epoch) {
  u32 n = el->child_count;
  bool rebuild_slots = ix->group_slots && (!ix->group_slots->valid || !ix->matches_children(el, epoch));
  if (rebuild_slots) ix->group_slots->reset(n);
  if (ix->cap < n) {
    heap_free(ix->kids);
    u32 side_cap = 8 + n / 16;
    u8* mem = (u8*)heap_alloc((usize)n * (sizeof(Element*) + sizeof(u32) + 2 * sizeof(f32)) + side_cap * sizeof(u32));
    ix->kids = (Element**)mem;
    ix->ord = (u32*)(mem + (usize)n * sizeof(Element*));
    ix->lo = (f32*)(ix->ord + n);
    ix->hi = ix->lo + n;
    ix->side = (u32*)(ix->hi + n);
    ix->cap = n;
    ix->side_cap = side_cap;
  }
  ix->count = ix->n = ix->nside = ix->changes = 0;
  ix->valid = true;
  ix->usable = false;
  ix->style = el->style;
  ix->style_gen = style_generation();
  ix->epoch = epoch;
  ArenaScope scope(scratch());
  Rect* b = arena_array<Rect>(scratch(), n);
  u8* kind = arena_array<u8>(scratch(), n);  // 0: paints nothing, 1: placed in el's content, 2: side
  u32 i = 0, irregular = 0;
  for (Element* c = el->first; c && i < n; c = c->next, i++) {
    if (ix->group_slots && (rebuild_slots || ix->kids[i] != c)) {
#ifdef IW_TEST_GROUP_POLICY_VISIT
      IW_TEST_GROUP_POLICY_VISIT();
#endif
      ix->group_slots->set(i, renders(c));
    }
    ix->kids[i] = c;
    if (c->paint_cache) c->paint_cache->slot = i;
    bool placed = index_bounds(el, c, &b[i]);
    kind[i] = !placed ? 2 : b[i].empty() ? 0 : 1;
    irregular += kind[i] == 2;
  }
  ix->count = i;
  if (i != n || el->last != ix->kids[n - 1] || irregular > ix->side_cap) return;
  // The axis the placed children are sorted along and spread out on: the few out of order join
  // the side list.
  u32 best = 2, best_out = 0;
  f32 best_spread = 0;
  for (u32 a = 0; a < 2; a++) {
    f32 run = -kInf, first_end = 0, last_start = 0;
    u32 out = 0;
    bool any = false;
    for (u32 k = 0; k < n; k++) {
      if (kind[k] != 1) continue;
      f32 s = axis_start(b[k], a);
      if (s < run) {
        out++;
        continue;
      }
      run = s;
      if (!any) first_end = axis_end(b[k], a);
      any = true;
      last_start = s;
    }
    f32 spread = last_start - first_end;
    if (!any || spread <= 0 || irregular + out > ix->side_cap) continue;
    if (best == 2 || out < best_out || (out == best_out && spread > best_spread)) {
      best = a;
      best_out = out;
      best_spread = spread;
    }
  }
  if (best == 2) return;
  ix->axis = best;
  f32 run = -kInf, end = -kInf;
  for (u32 k = 0; k < n; k++) {
    if (kind[k] == 0) continue;
    f32 s = axis_start(b[k], best);
    if (kind[k] == 2 || s < run) {
      ix->side[ix->nside++] = k;
      continue;
    }
    run = s;
    end = max(end, axis_end(b[k], best));
    ix->ord[ix->n] = k;
    ix->lo[ix->n] = s;
    ix->hi[ix->n] = end;
    ix->n++;
  }
  ix->usable = true;
}

// Child c of el changed: patch its index entry in place when the order survives, else rebuild on
// the next walk. Changes of other children leave the index alone.
void index_note(Element* el, const Element* c, u32 epoch) {
  ChildIndex* ix = el->paint_cache ? el->paint_cache->index : nullptr;
  // The next query rebuilds an expired index.
  if (!ix || ix->epoch != epoch || (!ix->valid && !(ix->group_slots && ix->group_slots->valid))) return;
  // Still where it was in the tree (a moved element is marked like an inserted one)?
  u32 k = ix->slot_of(c);
  if (k == ix->count) {
    ix->valid = false;
    if (ix->group_slots) ix->group_slots->valid = false;
    return;
  }
  if (ix->group_slots && ix->group_slots->valid) ix->group_slots->set(k, renders(c));
  if (!ix->valid) return;
  if (!ix->usable) {
    if (++ix->changes > 8 + ix->count / 8) ix->valid = false;  // retry once enough changed
    return;
  }
  Rect b;
  bool placed = index_bounds(el, c, &b);
  u32 j = find_sorted(ix->ord, ix->n, k);
  if (j == ix->n) {
    if (find_sorted(ix->side, ix->nside, k) < ix->nside || (placed && b.empty())) return;  // walked anyway, or paints nothing
    if (ix->nside == ix->side_cap) {
      ix->valid = false;
      return;
    }
    u32 at = first_above(ix->side, ix->nside, k);  // it painted nothing when built: walk it from now on
    memmove(ix->side + at + 1, ix->side + at, (usize)(ix->nside - at) * sizeof(u32));
    ix->side[at] = k;
    ix->nside++;
    return;
  }
  if (!placed) {
    ix->valid = false;
    return;
  }
  if (b.empty()) return;  // paints nothing now: its old range stays (conservative)
  f32 start = axis_start(b, ix->axis), end = axis_end(b, ix->axis);
  if ((j > 0 && start < ix->lo[j - 1]) || (j + 1 < ix->n && start > ix->lo[j + 1])) {
    ix->valid = false;
    return;
  }
  ix->lo[j] = start;
  for (u32 q = j; q < ix->n && ix->hi[q] < end; q++) ix->hi[q] = end;
}

// Children to walk, in tree order: all of them, or with an index the indexed ones that can touch
// the walk's range merged with the side ones.
struct Kids {
  Element* cur = nullptr;            // list mode
  Element* const* kids = nullptr;    // index mode
  const u32* ord = nullptr;
  const u32* side = nullptr;
  u32 i = 0, n = 0, s = 0, ns = 0;
  IW_INLINE Element* next() {
    if (!kids) {
      Element* c = cur;
      if (c) cur = c->next;
      return c;
    }
    u32 oi = i < n ? ord[i] : kNoSlot, os = s < ns ? side[s] : kNoSlot;
    if (oi == kNoSlot && os == kNoSlot) return nullptr;
    if (oi < os) {
      i++;
      return kids[oi];
    }
    s++;
    return kids[os];
  }
};

// q: the walk's range (window logical px), mapped into the frame's space.
Kids kids_in(Element* el, const Frame& f, Rect q, u32 epoch, const Clips& clips) {
  Kids k;
  k.cur = el->first;
  PaintCache* pc = el->paint_cache;
  if (!pc || el->child_count < kIndexMin) return k;
  ChildIndex* ix = pc->index;
  if (!ix) ix = pc->index = heap_new<ChildIndex>();
  if (!ix->valid || !ix->matches_children(el, epoch) || ix->style != el->style || ix->style_gen != style_generation() ||
      (ix->group_slots && !ix->group_slots->valid))
    index_build(el, ix, epoch);
  if (!ix->usable) return k;
  if (f.space && !clips.local(f.space, grow(q, 1), &q)) return k;  // grown: a window px of antialiasing
  f32 o = ix->axis ? f.content.y : f.content.x;
  f32 q0 = (ix->axis ? q.y0 : q.x0) - o - 1, q1 = (ix->axis ? q.y1 : q.x1) - o + 1;
  u32 a = first_above(ix->hi, ix->n, q0);
  u32 b = first_above(ix->lo, ix->n, q1);
  while (b > a && ix->lo[b - 1] >= q1) b--;
  k.kids = ix->kids;
  k.ord = ix->ord + a;
  k.n = b > a ? b - a : 0;
  k.side = ix->side;
  k.ns = ix->nside;
  return k;
}
// The dirty walk: recomputes the paint data of changed elements (post-order, children first) and
// collects the damage, their old and new painted bounds. An element is changed when marked
// DirtyPaint or new; its subtree moves with it, so a changed ancestor's damage covers its
// descendants ("covered"), which then only refresh their data.
//
// Children bounds only grow (kids, escapes, the layers flag) as changed children report; a changed
// element recomputes them exactly when it is new, has few children or on paint_invalidate, so a
// scrolled or restyled container with thousands of children costs O(1), not O(children).
struct Updater {
  static constexpr u32 kExactChildren = 32;
  static constexpr u16 kPaintDirt = DirtyPaint | DirtyPaintBelow | detail::kPaintGeometry | detail::kPaintGeometryBelow |
                                    detail::kPaintInk;
  PaintState& ps;
  Clips& clips;
  const PaintContext& ctx;
  bool force;  // every element changed (first paint, paint_invalidate, a stale subtree)
  bool moves = false;  // a scrolled container may move its pixels (PaintContext::move_pixels)
  bool hidden_subtree = false;  // hidden children with retained descendants; deferred children are counted separately
  u32 updated = 0;
  u32 deferred = 0;
  Rect view = kUnbounded;  // the viewport (window logical px)
  const GridRuns* run_cache = nullptr;
  transient_detail::RowPool* rows = nullptr;  // plain scroll records of the rows that left

  // old: r holds pixels painted before (an element's last painted bounds), else new ones.
  void damage(Rect r, bool old) {
    if (r.empty()) return;
    ps.damage.push(r);
    ps.damage_old.push(old);
  }

  void note_unclassified() {
#ifdef IW_TEST_GRID_SKIP_NOTE
    IW_TEST_GRID_SKIP_NOTE();
#endif
    hidden_subtree = true;
  }

  void compute(Element* el, PaintCache* pc, bool items, bool exact) {
    if (!renders(el)) {
      if (el->first) note_unclassified();
      pc->sub = Rect{};
      pc->flags |= kCacheExact;  // its children were not walked meanwhile
      return;
    }
    const Style* s = el->style;
    // Which descendants it contains decides where their bounds go (kids or escapes): when that
    // changes (it starts or stops being positioned or transformed) they move between the two.
    u8 cb = (u8)((positioned(s) || s->has_transform || !el->parent ? kCacheCbAbs : 0) |
                 (s->has_transform ? kCacheCbFixed : 0));
    if (exact || (pc->flags & kCacheExact) || el->child_count <= kExactChildren ||
        (pc->flags & (kCacheCbAbs | kCacheCbFixed)) != cb) {
      Acc a;
      for (const Element* c = el->first; c; c = c->next) add_child(a, el, c, items);
      pc->kids = a.kids;
      pc->esc_abs = a.esc_abs;
      pc->esc_fixed = a.esc_fixed;
      pc->flags = (u8)((pc->flags & kCacheGrouped) | (a.layers ? kCacheLayers : 0) |
                       (a.stale ? kCacheStaleBelow : 0) | cb);
      pc->bars_below = a.bars;
    }
    Rect ink = own_ink(el, ctx, &ps.grid_ink_seen, &run_cache);
    // A scroll container's bounds cover its padding box, which a scroll moves its kids within. Any
    // other clip box's cover its kids, clipped: an invisible one moved by translation damages
    // where they show, not its whole box.
    if (el->first && clips_x(s) && clips_y(s) && is_scroll_container(s)) pc->sub = unite(ink, padding_local(el));
    else pc->sub = unite(ink, clip_kids(el, pc->kids));
    if (paints_bars(s)) pc->sub = unite(pc->sub, bar_reach(el, clips.paint_scale > 0 ? clips.paint_scale : 1));
  }

  // Bounds grow by a changed child's contribution (they shrink only on exact recomputes).
  void grow_by(Element* el, PaintCache* pc, const Element* c, bool items) {
    Acc a;
    add_child(a, el, c, items);
    pc->kids = unite(pc->kids, a.kids);
    pc->sub = unite(pc->sub, clip_kids(el, a.kids));
    pc->esc_abs = unite(pc->esc_abs, a.esc_abs);
    pc->esc_fixed = unite(pc->esc_fixed, a.esc_fixed);
    if (a.layers) pc->flags |= kCacheLayers;
    if (a.stale) pc->flags |= kCacheStaleBelow;
    if (a.bars) pc->bars_below = 1;
  }

  // Whether changed child c (placed in frame f) may stay out of date: nothing of its subtree paints
  // in the viewport, by its last bounds and its border box now, give or take kDeferMargin. Not when
  // parts of it paint elsewhere (escaping, positioned or layered descendants, sticky, fixed), nor
  // when a change of the frame may have made them so (PaintContext::defer).
  bool deferrable(const Element* c, const Frame& f) {
    // place() accounted for c's own movement, but not movement relative to it.
    if (!ctx.defer || (c->dirty & detail::kPaintGeometryBelow)) return false;
    PaintCache* cc = c->paint_cache;
    if (!cc || !renders(c) || (cc->flags & kCacheLayers) || !cc->esc_abs.empty() || !cc->esc_fixed.empty()) return false;
    Position p = c->style->layout.position;
    if (p == Position::Fixed || p == Position::Sticky) return false;
    Rect r = clips.ink(f.space, translate(grow(unite(cc->sub, local_box(c)), kDeferMargin), f.org));
    Rect visible = intersect(clips.at(f.clip).rect, view);
    if (overlaps(r, visible)) return false;
    if (!force && !(c->dirty & detail::kPaintInk)) return true;
    // A changed shadow, outline or text run may reach beyond even the margin. Keep its ink
    // in the cached range as well: scrolling an ancestor later may expose it without a move.
    Rect ink = own_ink(c, ctx, nullptr, &run_cache);
    if (!ink.empty() && !encloses(cc->sub, ink)) {
      if (overlaps(clips.ink(f.space, translate(ink, f.org)), visible)) return false;
      cc->sub = unite(cc->sub, ink);
    }
    return true;
  }

  // Leaves c's subtree out of date (kCacheStale) with its dirty bits below it: what it painted last
  // is damaged, it paints nothing now.
  void defer(Element* c, bool covered) {
    PaintCache* cc = c->paint_cache;
    if (!covered) {
      damage(c->painted, true);
      damage(cc->esc_painted, true);
    }
    c->painted = {};
    cc->esc_painted = {};
    cc->flags |= kCacheStale;
    if (force) cc->flags |= kCacheStaleAll;
    c->dirty &= (u16)~kPaintDirt;
    deferred++;
  }

  // An edge uses its owner's current color/visibility but paints in the table's frame.
  // Follow dirty grid parts only, before the update consumes their dirty marks.
  static Rect dirty_edge_ink(const Element* parent, const TableBorders& b) {
    Rect ink;
    for (const Element* c = parent->dirty_first; c; c = c->dirty_next) {
      if (c->dirty & DirtyPaint)
        if (const Rect* owned = b.overflow_owners.find(c)) ink = unite(ink, *owned);
      if ((c->dirty & DirtyPaintBelow) && c->style) {
        Display d = c->style->layout.display;
        if (row_group(d) || d == Display::Contents || d == Display::TableRow || d == Display::TableColumnGroup)
          ink = unite(ink, dirty_edge_ink(c, b));
      }
    }
    return ink;
  }

  static bool owns_edge_layout(const Element* el) {
#ifdef IW_TEST_EDGE_OWNER_PROBE
    IW_TEST_EDGE_OWNER_PROBE();
#endif
    return el->owns_table_layout;
  }

  bool damage_layer_edge(const Element* host, const Frame& f, const GridRuns& runs,
                         const GridRuns::Grid& grid, Rect ink) {
    bool items = items_of(host, false);
    u32 depth = grid.shared_depth;
    while (depth && !is_layer(runs.path[grid.path_end - depth]->style, items)) --depth;
    if (!depth) return false;
    // The dirty winner belongs to this layer, so its overhang uses the same frame as edge emission.
    Frame layer = f;
    for (u32 i = 0; i < depth; ++i) {
      Element* wrapper = runs.path[grid.path_end - 1 - i];
      layer = child_frame(layer, host, wrapper, clips);
      host = wrapper;
    }
    damage(intersect(clips.ink(layer.space, translate(ink, layer.content)), clips.at(layer.inner).rect), false);
    return true;
  }

  void node(Element* el, const Frame& f, bool covered) {
    PaintCache* pc = el->paint_cache;
    bool fresh = !pc;
    // Ordinary deferral kept the dirty children linked. Only a deferred full invalidation
    // owes work for otherwise clean children; remember it across later ordinary deferrals.
    bool outer = force;
    bool stale = pc && (pc->flags & kCacheStale);
    if (stale) {
      force |= (pc->flags & kCacheStaleAll) != 0;
      pc->flags &= (u8)~(kCacheStale | kCacheStaleAll);
    }
    bool changed = force || stale || fresh || (el->dirty & DirtyPaint);
    if (!changed && !covered && (el->dirty & DirtyPaintBelow) && IW_UNLIKELY(owns_edge_layout(el))) {
      if (const TableBorders* b = el->style ? explicit_grid(el) : nullptr; b && b->overflow_owners.len) {
        Rect ink = dirty_edge_ink(el, *b);
        if (!ink.empty()) damage(intersect(clips.ink(f.space, translate(ink, f.org)), clips.at(f.clip).rect), false);
      }
      if (const auto* runs = anonymous_grids(el)) {
        Rect ink;
        for (u32 i = 0; i < runs->active; ++i) {
          const auto& b = runs->grids[i];
          if (!b.overflow_owners.len) continue;
          Rect owned = dirty_edge_ink(el, b);
          if (owned.empty()) continue;
          owned = translate(owned, b.origin);
          if (!b.shared_depth || !damage_layer_edge(el, f, *runs, b, owned)) ink = unite(ink, owned);
        }
        if (!ink.empty()) damage(intersect(clips.ink(f.space, translate(ink, f.content)), clips.at(f.inner).rect), false);
      }
    }
    if (fresh) pc = el->paint_cache = ps.caches.take(ps.compact_caches ? el : nullptr, ps.full);
    // Where its escaping descendants were painted: their frame may have moved with el already.
    Rect old_esc = pc->esc_painted;
    // A scroll container that scrolled, its style as last painted (not an animated style, which
    // changes in place): maybe only its content moved (paint() decides: scroll_move). Its children
    // report their own damage meanwhile.
    u32 gen = style_generation();
    const ScrollPainted* was = pc->scrolled;
    bool scrolled = changed && moves && !fresh && !covered && !ps.scrolled.el && was && renders(el) &&
                    !el->computed_style() && is_scroll_container(el->style) && !(el->scroll() == was->scroll) &&
                    el->scroll_size() == was->scroll_size && el->style == was->style && was->gen == gen;
    u32 first = ps.damage.len;
    // Whether el's children are flex or grid items (display: contents passes its parent's through).
    bool items = renders(el) && items_of(el, el->parent && el->parent->style && items_of(el->parent, false));
    if (renders(el)) {
      auto visit = [&](Element* c) {
#ifdef IW_TEST_PAINT_UPDATE_VISIT
        IW_TEST_PAINT_UPDATE_VISIT();
#endif
        if (!c->style) {
          if (c->first) note_unclassified();
          if (c->paint_cache && pc->index && pc->index->group_slots) index_note(el, c, ps.index_epoch);
          c->dirty &= (u16)~kPaintDirt;
          return;
        }
        Frame cf;
        place(f, el, c, clips, cf);
        bool child_covered = covered || (changed && !scrolled);
        if (deferrable(c, cf)) {
          defer(c, child_covered);
        } else {
          complete(el, c, clips, cf);
          node(c, cf, child_covered);
        }
        // A forced compute below collects every child's final contribution from scratch.
        if (!force) grow_by(el, pc, c, items);
        index_note(el, c, ps.index_epoch);
      };
      // Every child the first time (and after paint_invalidate), else only the dirty ones
      // (Element::dirty_first): new children are marked by whoever inserts them. Paint runs last
      // in a frame, so the full walk also drops the children it left clean from the dirty list.
      if (force) {
        for (Element* c = el->first; c; c = c->next) {
          visit(c);
          if (!c->dirty && dirty_listed(c)) dirty_unlink(el, c);
        }
      } else {
        each_dirty_child(el, DirtyPaint | DirtyPaintBelow, visit);
      }
      // Build membership with the ordinary child index even if today's group
      // stops at two early pieces. Hiding one later must not scan the tail.
      if (f.opacity < 1 && el->child_count >= kIndexMin) group_index(el, clips.index_epoch);
    }
    if (changed) {
      compute(el, pc, items, force || fresh);
      updated++;
      Rect now = painted_window(pc, f, clips);
      Rect esc_now = esc_window(pc, f, clips);
      bool candidate = scrolled && !ps.scrolled.el && now == el->painted && old_esc.empty() && esc_now.empty() &&
                       !(pc->flags & kCacheLayers);
      if (candidate) {
        ps.scrolled = {el, f, was->scroll, first, ps.damage.len};
      } else if (!covered) {
        // A candidate inside a subtree damaged whole moves nothing: this damage covers it.
        if (ps.scrolled.el && ps.scrolled.first >= first) ps.scrolled = {};
        damage(el->painted, true);
        damage(now, false);
        damage(old_esc, true);
        damage(esc_now, false);
      }
      el->painted = now;
      pc->esc_painted = esc_now;
      bool parts = el->style && el->style->scrollbar &&
                   (user_scrollable(el->style, 0) || user_scrollable(el->style, 1));
      bool container = el->style && is_scroll_container(el->style);
      u8 hooks = container && ps.scroll_hooks.len ? scroll_hook_bits(ps.scroll_hooks.find(el)) : 0;
      if (pc->scrolled || (container && (parts || hooks || scroll_move_tag(el->tag)))) {
        if (!pc->scrolled || pc->scrolled->has_parts != parts) {
          u8 hover = pc->scrolled ? pc->scrolled->hover_axis : 0;
          free_scroll_record(pc->scrolled);
          if (parts) {
            pc->scrolled = heap_new<ScrollbarPainted>();
          } else if (ps.spare_scroll) {
            pc->scrolled = ps.spare_scroll;
            ps.spare_scroll = nullptr;
          } else if (rows && rows->scrolls.count && transient_detail::recycles(el)) {
            pc->scrolled = IW_NEW(rows->scrolls.pop()) ScrollPainted();
          } else {
            pc->scrolled = heap_new<ScrollPainted>();
          }
          pc->scrolled->has_parts = parts;
          pc->scrolled->hover_axis = parts || hooks ? hover : 0;
        }
        pc->scrolled->scroll = el->scroll();
        pc->scrolled->scroll_size = el->scroll_size();
        pc->scrolled->style = el->style;
        pc->scrolled->gen = gen;
        pc->scrolled->hooks = hooks;
      }
    }
    // Group opacity: whether the subtree needs a layer, recomputed whenever something in it
    // changed (this walk visits every ancestor of a change). Layered and multiplied colors round
    // differently, so a change of mind repaints the whole group.
    if (renders(el) && el->style->opacity < 1) {
      GroupPolicy policy{clips};
      // A contents group can paint a retained edge whose host is outside this subtree. Count it here,
      // not again at every nested contents wrapper along the same route.
      policy.n = el->wraps_grid_run && el->style->layout.display == Display::Contents;
      pc->group = el->style->opacity > 0 && policy.layered(el) ? GroupLayer : !policy.fade_scan ? GroupSingle :
                  policy.n ? GroupNeedsOneFade : GroupNeedsTwoFades;
      pc->fade_scan = policy.fade_scan;
      if (group_changed(pc, needs_group(el, f, clips)) && !covered && !changed) {
        damage(el->painted, true);
        damage(pc->esc_painted, true);
      }
    }
    el->dirty &= (u16)~kPaintDirt;
    force = outer;
  }
};

// ---------------------------------------------------------------------------------------------
// Paint order walk, shared by emission and hit testing (V: Painter or HitTester)

// Stable sort by z.
void sort_layers(Array<LayerEntry>& a) {
  u32 n = a.len;
  bool sorted = true;
  for (u32 i = 1; i < n && sorted; i++) sorted = a[i - 1].z <= a[i].z;
  if (sorted) return;
  if (n <= 16) {
    for (u32 i = 1; i < n; i++) {
      LayerEntry e = a[i];
      u32 j = i;
      for (; j > 0 && a[j - 1].z > e.z; j--) a[j] = a[j - 1];
      a[j] = e;
    }
    return;
  }
  ArenaScope scope(scratch());
  LayerEntry* tmp = arena_array<LayerEntry>(scratch(), n);
  LayerEntry* src = a.data;
  LayerEntry* dst = tmp;
  for (u32 width = 1; width < n; width *= 2) {
    for (u32 lo = 0; lo < n; lo += 2 * width) {
      u32 mid = min(lo + width, n), hi = min(lo + 2 * width, n);
      u32 i = lo, j = mid, k = lo;
      while (i < mid && j < hi) dst[k++] = src[j].z < src[i].z ? src[j++] : src[i++];
      while (i < mid) dst[k++] = src[i++];
      while (j < hi) dst[k++] = src[j++];
    }
    LayerEntry* t = src;
    src = dst;
    dst = t;
  }
  if (src != a.data) memcpy((void*)a.data, (const void*)src, (usize)n * sizeof(LayerEntry));
}

template<typename V, bool PaintCellBoxes = false> struct Walker {
  V& v;
  PaintState& ps;
  Clips& clips;
  u32 depth = 0;
  const GridRuns* layer_run_cache = nullptr;

  Kids children(Element* el, const Frame& f) {
    Kids k = kids_in(el, f, v.query(), ps.index_epoch, clips);
    if constexpr (requires { v.pending_children(el, k); }) return v.pending_children(el, k);
    return k;
  }

  static bool grid_container(Display d) { return d == Display::TableRow || row_group(d); }
  static bool grid_box(Display d) { return d == Display::TableCell || grid_container(d); }

  // Relative grid boxes without a stacking context decorate the table before the shared edges.
  // Their contents and hit targets still participate in positioned order.
  static IW_NOINLINE bool positioned_grid_decoration(const Element* el) {
    const Style* s = el->style;
    return s->layout.position == Position::Relative &&
           !is_context(s, false) && collapsed_part(el);
  }

  static IW_INLINE bool grid_decoration(const Element* el) {
    return PaintCellBoxes && grid_box(el->style->layout.display) && positioned_grid_decoration(el);
  }

  void run(Element* root, const Frame& vf) {
#ifdef IW_TEST_TABLE_PAINT_WALK
    if constexpr (PaintCellBoxes) IW_TEST_TABLE_PAINT_WALK();
#endif
    if (!renders(root)) return;
    Frame f = child_frame(vf, nullptr, root, clips);
    if (v.visit(root, f)) context(root, f);
  }

  // A stacking context: CSS steps 1 to 7 (see paint.h). Its opacity applies to all of it at once
  // (the painter's group_begin: a layer, or colors multiplied when it paints one piece).
  void context(Element* el, const Frame& outer) {
    u32 d = depth++;
    if (ps.layers.len <= d) ps.layers.resize(d + 1);
    ps.layers[d].clear();
    Frame f = outer;
    bool group = v.group_begin(el, f);
    const PaintCache* pc = el->paint_cache;
    if (el->first && (!pc || (pc->flags & (kCacheLayers | kCacheStaleBelow)))) collect(el, f, items_of(el, false), d);
    u32 n = ps.layers[d].len;
    if (n > 1) sort_layers(ps.layers[d]);
    v.box(el, f);
    u32 i = 0;
    for (; i < n; i++) {
      LayerEntry e = ps.layers[d][i];  // a copy: nested contexts may grow ps.layers
      if (e.z >= 0) break;
      context(e.el, e.f);
    }
    body(el, f);
    for (; i < n; i++) {
      LayerEntry e = ps.layers[d][i];
      if (e.context) context(e.el, e.f);
      else if (IW_UNLIKELY(grid_decoration(e.el))) atomic<false>(e.el, e.f);
      else atomic(e.el, e.f);
    }
    v.outline(el, f);
    v.scrollbar(el, f);
    if (group) v.group_end();
    depth--;
  }

  // Positioned descendants and child contexts of the context whose list is ps.layers[d], in tree
  // order. Descends into positioned elements (their layers belong to the same context) but not
  // into child contexts.
  void collect(Element* el, const Frame& f, bool items, u32 d) {
    Kids it = children(el, f);
    for (Element* c; (c = it.next()) != nullptr;) {
      if (!renders(c)) continue;
      const Style* cs = c->style;
      bool ctx = is_context(cs, items), pos = positioned(cs);
      const PaintCache* cc = c->paint_cache;
      // A stale subtree may hold layers it does not know of yet: visiting it brings it up to date.
      bool deeper = c->first && (!cc || (cc->flags & (kCacheLayers | kCacheStale | kCacheStaleBelow)));
      if (!ctx && !pos && !deeper) continue;
      Frame cf;
      place(f, el, c, clips, cf);
      if (!v.visit(c, cf)) continue;
      if (c->first) complete(el, c, clips, cf);
      if (ctx) {
        ps.layers[d].push({c, cf, z_of(cs), true});
        continue;
      }
      if (pos) ps.layers[d].push({c, cf, 0, false});
      if (deeper) collect(c, cf, items_of(c, items), d);
    }
  }

  // An element painted whole: an atomic box, or a positioned element with z-index auto.
  template<bool PaintBox = true> void atomic(Element* el, const Frame& f) {
    if constexpr (PaintBox) v.box(el, f);
    body(el, f, !PaintBox && grid_container(el->style->layout.display));
    v.outline(el, f);
    v.scrollbar(el, f);
  }

  // Own content, then the in-flow descendants: block boxes first, then inline content.
  enum class GridPass { Normal, Decoration, Content };

  IW_NOINLINE void layered_grid_box(Element* el, Element* c, const Frame& f) {
    if (!positioned_grid_decoration(c)) return;
    Frame cf;
    place(f, el, c, clips, cf);
    if (!v.visit(c, cf)) return;
    v.box(c, cf);
    if (c->first && grid_container(c->style->layout.display)) {
      complete(el, c, clips, cf);
      bg<GridPass::Decoration>(c, cf, false);
    }
  }

  void body(Element* el, const Frame& f, bool grid_decorated = false) {
    v.content(el, f);
    if (!el->first) return;
    bool items = flex_or_grid(el->style->layout.display);
    if (grid_decorated) bg<GridPass::Content>(el, f, false);
    else if (!items) bg(el, f, false);
    if constexpr (PaintCellBoxes)
      if (IW_UNLIKELY(el->wraps_grid_run) && el->style->layout.display == Display::Contents &&
          fg_layer_runs(el, f, items)) return;
    fg(el, f, items);
  }

  // Step 3: boxes of in-flow, non-positioned, block-level descendants, including the blocks inside
  // inline elements (a link wrapping a card): the inline boxes themselves paint with step 4.
  template<GridPass pass = GridPass::Normal> void bg(Element* el, const Frame& f, bool items) {
    Kids it = children(el, f);
    for (Element* c; (c = it.next()) != nullptr;) {
      if (!renders(c)) continue;
      const Style* cs = c->style;
      Display d = cs->layout.display;
      if constexpr (pass == GridPass::Decoration)
        if (d != Display::Contents && !grid_box(d)) continue;
      if (is_layer(cs, items)) {
        if constexpr (PaintCellBoxes && pass != GridPass::Content)
          if (IW_UNLIKELY(grid_box(d))) layered_grid_box(el, c, f);
        continue;
      }
      if (d == Display::Contents || (d == Display::Inline && !items)) {
        Frame cf;
        place(f, el, c, clips, cf);
        if (!c->first || !v.visit(c, cf)) continue;
        if (d == Display::Inline && has_block_child(c)) v.box(c, cf);
        complete(el, c, clips, cf);
        if (d == Display::Contents) bg<pass>(c, cf, items);
        else bg(c, cf, false);
        continue;
      }
      if (items || atomic_inline(d)) continue;
      Frame cf;
      place(f, el, c, clips, cf);
      if (!v.visit(c, cf)) continue;
      if (pass != GridPass::Content || !grid_box(d)) v.box(c, cf);
      if constexpr (pass == GridPass::Decoration)
        if (!grid_container(d)) continue;  // stop at the cell; its descendants are content
      if (!flex_or_grid(d) && c->first) {
        complete(el, c, clips, cf);
        if (pass != GridPass::Normal && grid_container(d)) bg<pass>(c, cf, false);
        else bg(c, cf, false);
      }
    }
  }

  // Step 4: inline content and atomic boxes, plus the content, outlines and scrollbars of block
  // descendants.
  void fg(Element* el, const Frame& f, bool items) {
    if constexpr (PaintCellBoxes)
      if (IW_UNLIKELY(el->owns_table_layout)) return fg_grid(el, f, items);
    fg_children(el, f, items);
  }

  void fg_children(Element* el, const Frame& f, bool items) {
    Kids it = children(el, f);
    for (Element* c; (c = it.next()) != nullptr;) fg_child<false>(el, c, f, items, nullptr);
  }

  struct RunCursor {
    const TableBoxLayout::Runs& runs;
    const Frame& host;
    u32 i, end;
    const Element* checked_tip = nullptr;
    u32 barrier_depth = 0;

    Element* anchor(Element* parent, u32 depth) const {
      if (i == end) return nullptr;
      const auto& g = runs.grids[i];
      u32 n = g.path_end - g.path_begin;
      if (depth > n) return nullptr;
#ifdef IW_TEST_RUN_ANCHOR_STEP
      IW_TEST_RUN_ANCHOR_STEP();
#endif
      Element* c = depth == n ? g.last : runs.path[g.path_end - 1 - depth];
      return c->parent == parent ? c : nullptr;
    }

    bool emits_here(const GridRuns::Grid& g, const Element* wrapper, u32 level, bool items) {
      if (level >= g.shared_depth) return true;
      if (!renders(wrapper) || is_layer(wrapper->style, items)) return false;
      if (level + 1 == g.shared_depth) return true;

      // Culling skipped the rest of the common route. A layer takes its edges into
      // its own frame; a non-rendering wrapper suppresses them altogether. Use live
      // styles, reusing the result for consecutive runs with the same innermost wrapper.
      const Element* tip = runs.path[g.path_end - g.shared_depth];
#ifdef IW_TEST_RUN_ANCHOR_STEP
      IW_TEST_RUN_ANCHOR_STEP();
#endif
      if (checked_tip != tip) {
        checked_tip = tip;
        barrier_depth = g.shared_depth;
        while (renders(tip) && !is_layer(tip->style, items) && --barrier_depth) {
#ifdef IW_TEST_RUN_ANCHOR_STEP
          IW_TEST_RUN_ANCHOR_STEP();
#endif
          tip = runs.path[g.path_end - barrier_depth];
        }
      }
      return level >= barrier_depth;
    }
  };

  // Merge run ends with the flattened box walk. A culled last cell still marks
  // the sibling position: another cell's edge may reach the damage.
  void fg_runs(Element* el, const Frame& f, bool items, RunCursor& cursor, u32 level) {
    Kids it = children(el, f);
    auto slot = [&](Element* c) {
      u32 n = el->child_count;
      u32 k = c->paint_cache ? c->paint_cache->slot : kNoSlot;
      if (k < n && it.kids[k] == c) return k;
      for (k = 0; k < n && it.kids[k] != c; ++k) {}
      return k;
    };
    Element* anchor = cursor.anchor(el, level);
    u32 pos = it.kids && anchor ? slot(anchor) : kNoSlot;
    auto advance = [&]() {
      anchor = cursor.anchor(el, level);
      pos = it.kids && anchor ? slot(anchor) : kNoSlot;
    };
    auto emit = [&]() {
      const auto& grid = cursor.runs.grids[cursor.i++];
      if (cursor.emits_here(grid, anchor, level, items)) {
        Frame placed = cursor.host;
        placed.org = placed.content + grid.origin;
        placed.clip = placed.inner;
        v.table_edges(grid, placed);
      }
      advance();
    };
    for (Element* c; (c = it.next()) != nullptr;) {
      if (it.kids && anchor) {
        u32 child = slot(c);
        while (pos < child) emit();
      }
      u32 before = cursor.i;
      fg_child<true>(el, c, f, items, &cursor, level);
      if (before != cursor.i) advance();  // contents recursively consumed one or more run ends
      while (anchor == c) emit();
    }
    while (anchor) emit();
  }

  template<bool WithRuns>
  void fg_child(Element* el, Element* c, const Frame& f, bool items, RunCursor* cursor, u32 level = 0) {
    if (!renders(c)) return;
    const Style* cs = c->style;
    if (is_layer(cs, items)) return;
    Display d = cs->layout.display;
    Frame cf;
    place(f, el, c, clips, cf);
    if (!v.visit(c, cf)) return;
    if (c->first) complete(el, c, clips, cf);
    if (d == Display::Contents) {
      if (c->first) {
        if constexpr (WithRuns) fg_runs(c, cf, items, *cursor, level + 1);
        else fg(c, cf, items);
      }
      return;
    }
    if (items || atomic_inline(d)) {
      atomic(c, cf);
      return;
    }
    if (d == Display::Inline) {
      if (!c->first || !has_block_child(c)) v.box(c, cf);  // else painted with the block boxes
      v.content(c, cf);
      if (c->first) fg(c, cf, false);
      v.outline(c, cf);
      return;
    }
    v.content(c, cf);
    if (c->first) fg(c, cf, flex_or_grid(d));
    v.outline(c, cf);
    v.scrollbar(c, cf);
  }

  bool fg_layer_runs(Element* el, const Frame& f, bool items) {
    const auto* scope = wrapper_scope(el, layer_run_cache);
    if (!scope) return false;
    RunCursor cursor{*layer_run_cache, f, scope->first, scope->end};
    fg_runs(el, f, items, cursor, scope->depth);
    return true;
  }

  IW_NOINLINE void fg_grid(Element* el, const Frame& f, bool items) {
    if (const auto* runs = anonymous_grids(el); runs && runs->active) {
      RunCursor cursor{*runs, f, 0, runs->active};
      fg_runs(el, f, items, cursor, 0);
    } else {
      fg_children(el, f, items);
    }
    if (el->style->text.border_collapse)
      if (const auto* borders = explicit_grid(el)) v.table_edges(*borders, f);
  }
};

// ---------------------------------------------------------------------------------------------
// Emission

const Element* clipped_text_owner(const Element* el) {
  if (el->style_scope && !el->style_scope->clipped_text) return nullptr;
  for (; el; el = el->parent)
    if (el->style && el->style->bg_clip_text) return el;
  return nullptr;
}

struct GlyphMapping {
  V2 origin;
  gfx::Xform to_owner;
  bool mapped = false;
};
GlyphMapping glyph_mapping(const Element* el, const Element* owner, V2 viewport, const Frame& f);

struct Painter {
  Document* doc;
  PaintState& ps;
  Clips& clips;
  gpu::DrawList* dl;
  const PaintContext& ctx;
  f32 s;    // device px per logical px
  u64 now;
  const RectI* dmg;
  u32 ndmg;
  Rect damage_bounds;  // union of the damage, window logical px
  u32 visited = 0;
  u32 refreshed = 0;  // elements of stale subtrees updated
  u32 groups = 0;  // layers open (group opacity)

  Rect query() const { return damage_bounds; }

  // Group opacity of a stacking context: a layer over everything it paints when that overlaps
  // (needs_group), drawn at opacity 1 inside (f's opacity restarts); one piece multiplies the
  // opacity into its colors instead (f's opacity carries on, the default).
  bool group_begin(Element* el, Frame& f) {
    PaintCache* pc = el->paint_cache;
    if (!(el->style->opacity < 1) || !pc || groups >= kMaxLayerDepth) return false;
    bool layer = needs_group(el, f, clips);
    if (pc->group > GroupLayer) group_changed(pc, layer);
    if (!layer) return false;
    Rect b = unite(el->painted, pc->esc_painted);  // window logical px, from visit()
    if (b.empty()) return false;
    RectI d = device_cover(b, s);
    dl->push_layer({(f32)d.x0, (f32)d.y0, (f32)d.x1, (f32)d.y1}, f.opacity);
    f.opacity = 1;
    groups++;
    return true;
  }
  void group_end() {
    dl->pop_layer();
    groups--;
  }

  // A window rect (logical px) touches the damage.
  bool touches(Rect r) const {
    if (r.empty()) return false;
    f32 x0 = r.x0 * s - 1, y0 = r.y0 * s - 1, x1 = r.x1 * s + 1, y1 = r.y1 * s + 1;
    for (u32 i = 0; i < ndmg; i++) {
      const RectI& d = dmg[i];
      if (x0 < (f32)d.x1 && (f32)d.x0 < x1 && y0 < (f32)d.y1 && (f32)d.y0 < y1) return true;
    }
    return false;
  }

  // Brings a stale subtree (Updater::defer) up to date before it is culled and painted. When it now
  // paints past its old bounds (outside this frame's damage perhaps) or escapes, the next frame
  // updates it the usual way.
  IW_NOINLINE void refresh(Element* el, const Frame& f, PaintCache* pc) {
    Rect old = sub_bounds(el, pc);  // what its parent and the index counted on
    Frame cf = f;
    complete(el->parent, el, clips, cf);
    Updater u{ps, clips, ctx, false};
    u.rows = transient_detail::row_pool(doc);
    u.view = view_rect(ps.viewport);
    u.node(el, cf, true);
    refreshed += u.updated;
    Rect now = pc->sub;
    bool inside = now.empty() || (now.x0 >= old.x0 && now.y0 >= old.y0 && now.x1 <= old.x1 && now.y1 <= old.y1);
    if (!inside || !pc->esc_abs.empty() || !pc->esc_fixed.empty()) mark_dirty(el, DirtyPaint);
  }

  bool visit(Element* el, const Frame& f) {
    visited++;
    PaintCache* pc = el->paint_cache;
    if (!pc) return f.opacity > 0;
    if (pc->flags & kCacheStale) refresh(el, f, pc);
    Rect p = painted_window(pc, f, clips);
    el->painted = p;
    bool escapes = !pc->esc_abs.empty() || !pc->esc_fixed.empty();
    if (escapes) pc->esc_painted = esc_window(pc, f, clips);
    if (f.opacity <= 0) return false;
    return touches(p) || (escapes && touches(pc->esc_painted));
  }

  // DrawList clip index of a clip node, added on first use: its window rect and the transform of
  // its space (device px).
  u16 padding_mask(u32 index) {
    if (!index) return 0;
    PaddingMask& p = (*clips.masks)[index - 1];
    if (!p.dl) {
      auto m = clips.space(p.space).m;
      m.e *= s; m.f *= s;
      p.dl = gpu::detail::store_contour(*dl, p.box, p.radii, m, padding_mask(p.parent));
    }
    return p.dl;
  }

  u16 clip(u32 node) {
    ClipNode& n = clips.at(node);
    if (n.dl != kNoClip) return n.dl;
    IW_CHECK(dl->clips.len < 0xFFFF);
    gpu::Clip c;
    c.rect = snap_rect(n.rect, s);
    if (n.mask) c.contour = padding_mask(n.mask);
    for (u32 i = 0; i < 4; i++) c.radius[i] = n.radius[i] * s;
    if (n.space) {
      const gfx::Xform& m = clips.space(n.space).m;
      c.transform = {m.a, m.b, m.c, m.d, m.e * s, m.f * s};
      dl->transforms = true;
    }
    dl->clips.push(c);
    n.dl = (u16)(dl->clips.len - 1);
    return n.dl;
  }

  static void set_radii(gpu::Quad& q, const f32 r[4]) {
    for (u32 i = 0; i < 4; i++) q.radius[i] = gpu::fx(r[i]);
  }

  // A rounded band (border-only quad): the outline of r, w wide inside it, solid, dashed or dotted.
  void band(Rect r, const f32 (&rad)[4], f32 w, Color c, gpu::BorderStyle style = gpu::BorderSolid) {
    dl->bordered(r, Color{}, rad, w, c, style);
  }

  // A box-shadow layer's offset, spread and blur in device px. Layers without blur land on device
  // pixels, and rings (no offset either) snap their width like borders, so they stay crisp. False
  // when the layer shows nothing (a ring without width).
  bool shadow_geometry(const Shadow& sh, V2* off, f32* spread, f32* blur) const {
    *off = {sh.x * s, sh.y * s};
    *spread = sh.spread * s;
    *blur = sh.blur * s;
    if (*blur > 0) return true;
    if (off->x == 0 && off->y == 0) {
      *spread = snap_width(*spread);
      return *spread > 0;
    }
    *off = {snap(off->x), snap(off->y)};
    *spread = snap(*spread);
    return true;
  }

  // An outer box-shadow layer of the border box B (device px, radii r): the renderer's shadow
  // quad, cut out under the box like CSS. opaque: the element's background covers its border box,
  // so the cut-out shrinks under the box's antialiased edge instead of leaving a seam (Chrome).
  void outer_shadow(const Shadow& sh, Rect B, const f32 (&r)[4], f32 op, bool opaque) {
    Color c = fade(sh.color, op);
    V2 off;
    f32 spread, blur;
    if (c.a == 0 || !shadow_geometry(sh, &off, &spread, &blur)) return;
    dl->shadow(B, gpu::CornerRadii::circular(r[0], r[1], r[2], r[3]), off, blur, spread, c, false, opaque);
  }

  // An inset box-shadow layer of the padding box P (device px, radii ri): the renderer's inset
  // shadow quad, which paints inside P only.
  void inset_shadow(const Shadow& sh, Rect P, const gpu::CornerRadii& ri, f32 op) {
    Color c = fade(sh.color, op);
    V2 off;
    f32 spread, blur;
    if (c.a == 0 || P.empty() || !shadow_geometry(sh, &off, &spread, &blur)) return;
    dl->shadow(P, ri, off, blur, spread, c, true);
  }

  // Uniform bands and square solid sides need no corner patches.
  void borders(Rect B, const f32 (&bw)[4], const Color (&bc)[4], const f32 (&r)[4], LineStyle style) {
    gpu::BorderStyle pattern = border_pattern(style);
    bool same_w = bw[0] == bw[1] && bw[1] == bw[2] && bw[2] == bw[3];
    bool same_c = bc[0] == bc[1] && bc[1] == bc[2] && bc[2] == bc[3];
    if (same_w && same_c) {
      if (bw[0] <= 0 || bc[0].a == 0) return;
      if (style == LineStyle::Double && bw[0] >= 3) {
        f32 t = floorf(bw[0] / 3 + 0.5f), gap = bw[0] - 2 * t;
        band(B, r, t, bc[0]);
        f32 ri[4];
        for (u32 i = 0; i < 4; i++) ri[i] = max(0.0f, r[i] - t - gap);
        band(grow(B, -(t + gap)), ri, t, bc[0]);
        return;
      }
      band(B, r, bw[0], bc[0], pattern);
      return;
    }
    bool one_color = true;
    i32 first = -1;
    for (i32 i = 0; i < 4; i++) if (bw[i] > 0) {
      if (first < 0) first = i;
      else if (bc[i] != bc[first]) one_color = false;
    }
    if (!any_radius(r) && pattern == gpu::BorderSolid && one_color) {
      if (bw[SideTop] > 0 && bc[SideTop].a) dl->rect({B.x0, B.y0, B.x1, B.y0 + bw[SideTop]}, bc[SideTop]);
      if (bw[SideBottom] > 0 && bc[SideBottom].a) dl->rect({B.x0, B.y1 - bw[SideBottom], B.x1, B.y1}, bc[SideBottom]);
      f32 y0 = B.y0 + bw[SideTop], y1 = B.y1 - bw[SideBottom];
      if (y1 > y0) {
        if (bw[SideLeft] > 0 && bc[SideLeft].a) dl->rect({B.x0, y0, B.x0 + bw[SideLeft], y1}, bc[SideLeft]);
        if (bw[SideRight] > 0 && bc[SideRight].a) dl->rect({B.x1 - bw[SideRight], y0, B.x1, y1}, bc[SideRight]);
      }
      return;
    }
    dl->side_border(B, bw, bc, r, pattern);
  }

  enum class GradientTarget { Box, Glyph, Cells };

  // background-image: a gradient over the background color, sized (background-size, auto: the
  // padding box, CSS's background-origin) and placed (background-position) in the padding box of
  // the border box B (widths bw). Device px; op: the opacity faded into its colors. Lengths of stop
  // positions are along the gradient line (linear), the ray to the ending shape's right (radial);
  // conic positions are fractions of a turn. Returns the DrawList::gradients entry + 1 (0: nothing
  // to paint).
  u16 gradient_entry(const Gradient& gr, const Style& owner, Rect B, const f32 (&bw)[4], f32 op,
                     GradientTarget target = GradientTarget::Box, const gfx::Xform* to_owner = nullptr) {
    Rect O = {B.x0 + bw[SideLeft], B.y0 + bw[SideTop], B.x1 - bw[SideRight], B.y1 - bw[SideBottom]};
    if (O.empty() || gr.count == 0) return 0;
    f32 ow = O.w(), oh = O.h();
    f32 w = gr.size_x.kind == LenKind::Auto ? ow : max(resolve(gr.size_x, ow / s) * s, 0.0f);
    f32 h = gr.size_y.kind == LenKind::Auto ? oh : max(resolve(gr.size_y, oh / s) * s, 0.0f);
    if (w <= 0 || h <= 0) return 0;
    Rect P;  // the image
    auto axis = [&](f32 origin, f32 available, const Length& pos, bool repeat, f32& extent, f32& period) {
      if (gr.repeat == BgRepeat::Round)
        extent = available / max(1.0f, floorf(available / extent + 0.5f));
      period = repeat ? extent : 0;
      if (gr.repeat == BgRepeat::Space) {
        f32 n = floorf(available / extent);
        period = n >= 2 ? (available - extent) / (n - 1) : 0;
        if (n >= 2) return origin;
      }
      return origin + resolve(pos, (available - extent) / s) * s;
    };
    f32 dx, dy;
    P.x0 = axis(O.x0, ow, owner.bg_x(), gr.repeat != BgRepeat::Y && gr.repeat != BgRepeat::None, w, dx);
    P.y0 = axis(O.y0, oh, owner.bg_y(), gr.repeat != BgRepeat::X && gr.repeat != BgRepeat::None, h, dy);
    P.x1 = P.x0 + w, P.y1 = P.y0 + h;
    auto space = (gpu::GradientSpace)gr.space;
    auto hue = (gpu::GradientHue)gr.hue;
    f32 angle = gr.angle, ray = 1;  // the length of t's unit, device px
    V2 center = {P.x0 + resolve(gr.center_x, w / s) * s, P.y0 + resolve(gr.center_y, h / s) * s}, radius;
    if (gr.kind == GradientKind::Linear) {
      if (gr.corner) {  // perpendicular to the diagonal between the two other corners
        f32 sx = (gr.corner & 2) ? 1.0f : -1.0f, sy = (gr.corner & 4) ? 1.0f : -1.0f;
        angle = atan2f(sx * h, -sy * w) * (180.0f / 3.14159265f);
      }
      f32 a = angle * (3.14159265f / 180.0f);
      ray = fabsf(w * sinf(a)) + fabsf(h * cosf(a));
    } else if (gr.kind == GradientKind::Radial) {
      f32 dl = fabsf(center.x - P.x0), dr = fabsf(P.x1 - center.x);
      f32 dt = fabsf(center.y - P.y0), db = fabsf(P.y1 - center.y);
      f32 near_x = min(dl, dr), near_y = min(dt, db), far_x = max(dl, dr), far_y = max(dt, db);
      // A corner's ellipse keeps the sides' aspect ratio: its radii are the sides' times sqrt(2).
      switch (gr.extent) {
        case RadialExtent::ClosestSide:
          radius = gr.circle ? V2{min(near_x, near_y), 0} : V2{near_x, near_y};
          break;
        case RadialExtent::FarthestSide:
          radius = gr.circle ? V2{max(far_x, far_y), 0} : V2{far_x, far_y};
          break;
        case RadialExtent::ClosestCorner:
          radius = gr.circle ? V2{sqrtf(near_x * near_x + near_y * near_y), 0}
                             : V2{near_x * 1.41421356f, near_y * 1.41421356f};
          break;
        case RadialExtent::FarthestCorner:
          radius = gr.circle ? V2{sqrtf(far_x * far_x + far_y * far_y), 0} : V2{far_x * 1.41421356f, far_y * 1.41421356f};
          break;
        case RadialExtent::Explicit:
          radius = {resolve(gr.radius_x, w / s) * s, resolve(gr.radius_y, h / s) * s};
          break;
      }
      if (gr.circle) radius.y = radius.x;
      ray = radius.x;
    }
    // CSS's color stop fixup: the first and last default to the ends, positions never go back, and
    // the omitted ones spread evenly between their neighbors.
    gpu::GradientStop stops[12];
    bool known[12];
    u32 n = min<u32>(gr.count, 12);
    for (u32 i = 0; i < n; i++) {
      const ColorStop& cs = gr.stops[i];
      known[i] = cs.pos.kind != LenKind::Auto;
      f32 t = gr.kind == GradientKind::Conic ? cs.pos.pct * 0.01f
                                             : (cs.pos.px * s + cs.pos.pct * 0.01f * ray) / max(ray, 1e-6f);
      stops[i] = {known[i] ? t : 0, fade(cs.color, op), cs.exact ? cs.oklab : nullptr};
    }
    if (!known[0]) stops[0].pos = 0, known[0] = true;
    if (!known[n - 1]) stops[n - 1].pos = 1, known[n - 1] = true;
    f32 most = stops[0].pos;
    for (u32 i = 1; i < n; i++)
      if (known[i]) most = stops[i].pos = max(stops[i].pos, most);
    for (u32 i = 1; i < n; i++) {
      if (known[i]) continue;
      u32 j = i;
      while (!known[j]) j++;
      for (u32 k = i; k < j; k++)
        stops[k].pos = stops[i - 1].pos + (stops[j].pos - stops[i - 1].pos) * (f32)(k - i + 1) / (f32)(j - i + 1);
      i = j;
    }
    Slice<const gpu::GradientStop> list(stops, n);
    u16 g = gr.kind == GradientKind::Linear  ? dl->linear_gradient(P, angle, list, space, hue)
            : gr.kind == GradientKind::Radial ? dl->radial_gradient(center, radius, list, space, hue)
                                              : dl->conic_gradient(center, gr.angle, list, space, hue);
    if (target != GradientTarget::Box || !encloses(P, B)) {
      auto& entry = dl->gradients[g];
      entry.tiled = target != GradientTarget::Cells;  // cells test their painted area in layer_fill
      entry.stops[0].tile[0] = P.x0, entry.stops[0].tile[1] = w, entry.stops[0].tile[2] = dx;
      entry.stops[1].tile[0] = P.y0, entry.stops[1].tile[1] = h, entry.stops[1].tile[2] = dy;
      if (to_owner) {
        entry.tiled = 2;
        auto& x = entry.stops[2].tile;
        auto& y = entry.stops[3].tile;
        x[0] = to_owner->a, x[1] = to_owner->c, x[2] = to_owner->e * s;
        y[0] = to_owner->b, y[1] = to_owner->d, y[2] = to_owner->f * s;
      }
    }
    return (u16)(g + 1);
  }

  // The gradient painted over the border box B (background-clip, radii r), under inset shadows
  // and borders.
  void gradient(const Style& owner, Rect B, const f32 (&r)[4], const f32 (&bw)[4], f32 op) {
    for (auto layer = owner.gradient; layer; layer = layer->above) {
      u16 g = gradient_entry(*layer, owner, B, bw, op);
      if (!g) continue;
      gpu::Quad& q = dl->rect(B, Color{});
      set_radii(q, r);
      dl->fill_gradient(q, (u16)(g - 1));
    }
  }

  // The border widths of el's box, device px.
  void border_widths(const Style* st, f32 (&bw)[4]) {
    for (u32 i = 0; i < 4; i++) bw[i] = st->layout.border[i] > 0 ? snap_width(st->layout.border[i] * s) : 0;
  }

  struct TableGradients { u32 first, end; };

  TableGradients table_gradients(const Style& owner, Rect box, f32 opacity) {
    if (!owner.gradient) return {};
    const f32 bw[4] = {};
    u32 first = dl->gradients.len;
    // A spanning cell can extend beyond its row or column's positioning box.
    for (auto layer = owner.gradient; layer; layer = layer->above)
      gradient_entry(*layer, owner, box, bw, opacity, GradientTarget::Cells);
    return {first, dl->gradients.len};
  }

  void layer_fill(Rect area, Color color, TableGradients gradients) {
    if (area.empty()) return;
    if (color.a) dl->rect(area, color);
    for (u32 g = gradients.first; g < gradients.end; g++) {
      auto& entry = dl->gradients[g];
      if (!entry.tiled) {
        const auto& x = entry.stops[0].tile;
        const auto& y = entry.stops[1].tile;
        if (!encloses(rect_xywh(x[0], y[0], x[1], y[1]), area)) entry.tiled = 1;
      }
      dl->fill_gradient(dl->rect(area, Color{}), (u16)g);
    }
  }

  // A row (group) covers the entire boxes of cells originating in it, including spans,
  // not its rectangular strip. Flatten display:contents just as layout collects the children.
  void row_background(const Element* parent, bool group, V2 origin, Rect query, Color color, TableGradients gradients) {
    for (const Element* c = parent->first; c; c = c->next) {
      if (!c->style) continue;
      const auto& ls = c->style->layout;
      if (ls.display == Display::None || ls.position == Position::Absolute || ls.position == Position::Fixed) continue;
      if (ls.display == Display::Contents)
        row_background(c, group, origin, query, color, gradients);
      else if (group && ls.display == Display::TableRow)
        row_background(c, false, origin + V2{c->rect.x0, c->rect.y0}, query, color, gradients);
      else if (!group || ls.display == Display::TableCell) {
#ifdef IW_TEST_TABLE_BG_CHECK
        IW_TEST_TABLE_BG_CHECK(false);
#endif
        Rect cell = translate(c->rect, origin);
        if (overlaps(cell, query)) layer_fill(snap_rect(cell, s), color, gradients);
      }
    }
  }

  void column_background(const Element* owner, Rect positioning_box, Rect cell, f32 opacity) {
    const Style* st = owner->style;
    if (st->visibility != Visibility::Visible || st->bg_clip_text || cell.empty() || opacity <= 0) return;
    // Columns paint through their originating cells, outside the column element's own opacity group.
    bool group = opacity < 1 && groups < kMaxLayerDepth && st->gradient && (st->gradient->above || st->background.a);
    if (group) {
      const auto& clip = dl->clips[dl->clip];
      Rect bounds = gpu::is_identity(clip.transform) ? cell : grow(map_bounds(clip.transform, cell), kTransformedFringe);
      bounds = intersect(bounds, clip.rect);
      if (bounds.empty()) return;
      dl->push_layer(bounds, opacity);
      opacity = 1;
    }
    layer_fill(cell, fade(st->background, opacity), table_gradients(*st, positioning_box, opacity));
    if (group) dl->pop_layer();
  }

  // Column is the table's column pass from the table origin. Otherwise `owner` (a row or row
  // group) paints its range from its origin; `table` is that origin less the owner's offsets.
  template<bool Column, class Emit>
  void background_cells(const TableBorders& b, TableBorders::Range range, V2 table, const Element* owner, V2 origin,
                        u32 space, Emit emit) {
    auto touches_cell = [&](Rect box) {
      if (box.empty()) return false;
      // The quad snaps before its transform, which can magnify a half-pixel shift.
      if (space) box = grow(box, 0.5f / s);
      return touches(clips.ink(space, box));
    };
    auto leaf = [&](u32 first, u32 end) {
      for (u32 i = max(first, range.first), stop = min(end, range.end); i < stop; ++i) {
#ifdef IW_TEST_TABLE_BG_CHECK
        IW_TEST_TABLE_BG_CHECK(Column);
#endif
        const auto& cell = b.backgrounds[i];
        if (Column ? cell.track == nullptr : cell.column_only) continue;
        V2 at = Column ? table : origin;
        if (!Column && cell.row && cell.row != owner) at = at + V2{cell.row->rect.x0, cell.row->rect.y0};
        Rect box = translate(Column ? cell.box : cell.local, at);
        if (touches_cell(box)) emit(cell, snap_rect(box, s));
      }
    };
    if (!b.bounds.len || range.end - range.first <= TableBorders::background_leaf) {
      leaf(range.first, range.end);
      return;
    }
    auto walk = [&](auto& self, u32 node, u32 first, u32 size) -> void {
      if (first >= range.end || first + size <= range.first) return;
#ifdef IW_TEST_TABLE_BG_CHECK
      IW_TEST_TABLE_BG_CHECK(Column);
#endif
      if (!touches_cell(translate(b.bounds[node], table))) return;
      if (size == TableBorders::background_leaf) leaf(first, first + size);
      else {
        self(self, 2 * node, first, size / 2);
        self(self, 2 * node + 1, first + size / 2, size / 2);
      }
    };
    walk(walk, 1, 0, (b.bounds.len / 2) * TableBorders::background_leaf);
  }

  // Emit the column layers above the table decoration but before visiting rows, independent
  // of DOM order. The originating column owns the whole cell, even across a colspan.
  IW_NOINLINE void grid_box(Element* el, const Frame& f) {
    decoration<true>(el, f);
    const auto* grid = explicit_grid(el);
    if (!grid || !grid->has_columns) return;
    background_cells<true>(*grid, {0, grid->backgrounds.len}, f.org, el, f.org, f.space, [&](const auto& entry, Rect cell) {
      const Element* track = entry.track;
      const Element* group = track->style->layout.display == Display::TableColumnGroup ? track : box_ancestor(track);
      V2 origin = f.org;
      f32 opacity = f.opacity;
      dl->clip = clip(f.clip);
      if (group && group->style->layout.display == Display::TableColumnGroup) {
        opacity *= group->style->opacity;
        column_background(group, snap_rect(translate(group->rect, origin), s), cell, opacity);
        origin = origin + V2{group->rect.x0, group->rect.y0};
      }
      if (track != group)
        column_background(track, snap_rect(translate(track->rect, origin), s), cell, opacity * track->style->opacity);
    });
  }

  // Step 1 for one element: outer shadows, background, inset shadows, borders.
  void box(Element* el, const Frame& f) {
    Display d = el->style->layout.display;
    if (IW_UNLIKELY(d >= Display::Contents)) {
      if (d >= Display::Table) grid_box(el, f);
      return;
    }
    decoration<false>(el, f);
  }

  template<bool Grid> IW_INLINE void decoration(Element* el, const Frame& f) {
    const Style* st = el->style;
    if (st->visibility != Visibility::Visible) return;
    const Shadow* layers = st->shadows ? st->shadows->layers : nullptr;
    u32 nsh = st->shadows ? st->shadows->count : 0;
    const f32* bwl = st->layout.border;
    const Element* owner_table = Grid ? layer_table(el) : nullptr;
    bool internal = owner_table != nullptr;
    LineStyle bs = st->border_style;
    bool border = !internal && bs != LineStyle::None && bs != LineStyle::Hidden &&
                  ((bwl[0] > 0 && st->border_color[0].a) || (bwl[1] > 0 && st->border_color[1].a) ||
                   (bwl[2] > 0 && st->border_color[2].a) || (bwl[3] > 0 && st->border_color[3].a)) &&
                  (!Grid || !collapsed_part(el));
    // background-clip: text: the text paints the background (content()).
    const Gradient* grad = st->bg_clip_text ? nullptr : st->gradient;
    Color background = st->bg_clip_text ? Color{} : st->background;
    if (internal && column_part(st->layout.display)) {
      background = {};
      grad = nullptr;
    }
    if (background.a == 0 && !border && nsh == 0 && !grad) return;
    Rect B = snap_rect(translate(Grid ? decoration_box(el) : local_box(el), f.org), s);
    if (B.empty() && !internal) return;
    f32 op = f.opacity;
    f32 r[4];
    box_radii(st, B.w(), B.h(), s, r);
    f32 bw[4];
    Color bc[4];
    for (u32 i = 0; i < 4; i++) {
      bw[i] = bwl[i] > 0 ? snap_width(bwl[i] * s) : 0;
      bc[i] = fade(st->border_color[i], op);
    }
    dl->clip = clip(f.clip);
    Color bg = fade(background, op);
    if (!el->parent && ctx.clear_is_root_background && bg == ctx.clear) bg = Color{};  // the canvas shows it
    bool inset = false;
    for (u32 i = nsh; i-- > 0;) {
      if (layers[i].inset) inset = true;
      else outer_shadow(layers[i], B, r, op, bg.a == 255);
    }
    bool same = bw[0] == bw[1] && bw[1] == bw[2] && bw[2] == bw[3] && bc[0] == bc[1] && bc[1] == bc[2] && bc[2] == bc[3];
    if (same && border && !inset && !grad && bs != LineStyle::Double &&
        (bg.a == 0 || st->border_color[0].a == 255)) {
      // One quad: an opaque border hides the background under it (the fill shows between dashes),
      // so nothing needs blending. An opacity faded into both colors keeps it one quad: the
      // border does not blend over the background, as group opacity paints it.
      dl->bordered(B, bg, r, bw[0], bc[0], border_pattern(bs));
      return;
    }
    if (internal && (bg.a || grad)) {
      TableGradients fill = table_gradients(*st, B, op);
      const auto* grid = owner_table->table_borders();
      const auto* range = grid ? grid->row_ranges.find(el) : nullptr;
      if (range) {
        V2 table = f.org - V2{el->rect.x0, el->rect.y0};
        const Element* parent = box_ancestor(el);
        if (parent && row_group(parent->style->layout.display))
          table = table - V2{parent->rect.x0, parent->rect.y0};
        background_cells<false>(*grid, *range, table, el, f.org, f.space, [&](const auto&, Rect cell) {
          layer_fill(cell, bg, fill);
        });
      } else {
        Rect q = grow(damage_bounds, 1);
        if (f.space && !clips.local(f.space, q, &q)) q = kUnbounded;
        row_background(el, row_group(st->layout.display), f.org, q, bg, fill);
      }
    } else {
      if (bg.a) set_radii(dl->rect(B, bg), r);
      if (grad) gradient(*st, B, r, bw, op);
    }
    if (inset) {
      Rect P = {B.x0 + bw[SideLeft], B.y0 + bw[SideTop], B.x1 - bw[SideRight], B.y1 - bw[SideBottom]};
      auto ri = padding_radii(r, bw, 0.5f * min(B.w(), B.h()));
      for (u32 i = nsh; i-- > 0;)
        if (layers[i].inset) inset_shadow(layers[i], P, ri, op);
    }
    if (border) borders(B, bw, bc, r, bs);
  }

  // A list item's marker (ui/dom.h ListMarker): a shape, or its text through draw_text.
  void marker(Element* el, const Frame& f) {
    ListMarker* m = el->list_marker();
    const Style* ms = m->box.style;
    if (!ms || ms->visibility != Visibility::Visible) return;
    V2 org = f.org + V2{m->box.rect.x0, m->box.rect.y0};
    dl->clip = clip(f.clip);
    if (m->shape != MarkerShape::None) {
      Color c = fade(ms->text.color, f.opacity);
      Rect r = snap_rect(translate(m->symbol, org), s);
      if (c.a == 0 || r.empty()) return;
      if (m->shape == MarkerShape::Square) {
        dl->rect(r, c);
      } else if (m->shape == MarkerShape::Disc) {
        dl->rounded(r, c, r.w() * 0.5f);
      } else {
        const f32 rad[4] = {r.w() * 0.5f, r.w() * 0.5f, r.w() * 0.5f, r.w() * 0.5f};
        band(r, rad, max(1.0f, floorf(s + 0.5f)), c);
      }
      return;
    }
    if (!ctx.draw_text || m->box.text.empty()) return;
    ContentPaint cp;
    cp.dl = dl;
    cp.el = &m->box;
    cp.box = snap_rect(translate(local_box(&m->box), org), s);
    cp.content = {org.x * s, org.y * s, (org.x + m->box.rect.w()) * s, (org.y + m->box.rect.h()) * s};
    cp.scale = s;
    cp.opacity = f.opacity;
    if (!f.space) cp.damage = {damage_bounds.x0 * s, damage_bounds.y0 * s, damage_bounds.x1 * s, damage_bounds.y1 * s};
    ctx.draw_text(cp);
  }

  void content(Element* el, const Frame& f) {
    Tag t = el->tag;
    if (IW_UNLIKELY(shown_marker(el) && el->style->visibility == Visibility::Visible))
      marker(el, f);
    const Fn<void(const ContentPaint&)>* fn = text_like(t) ? &ctx.draw_text
                                              : t == Tag::Icon ? &ctx.draw_icon
                                              : t == Tag::Img  ? &ctx.draw_image
                                                               : nullptr;
    if (!fn || !*fn) return;
    const Style* st = el->style;
    if (st->visibility != Visibility::Visible || st->layout.display == Display::Contents) return;
    ContentPaint cp;
    cp.dl = dl;
    cp.el = el;
    cp.box = snap_rect(translate(local_box(el), f.org), s);
    Rect c = content_window(el, f.org);
    cp.content = {c.x0 * s, c.y0 * s, c.x1 * s, c.y1 * s};
    cp.scale = s;
    cp.opacity = f.opacity;
    if (!f.space) cp.damage = {damage_bounds.x0 * s, damage_bounds.y0 * s, damage_bounds.x1 * s, damage_bounds.y1 * s};
    dl->clip = clip(f.clip);
    if (t == Tag::Text) {
      const Element* owner = clipped_text_owner(el);
      if (owner) {
        const Style* os = owner->style;
        cp.text_background = os->background;
        if (os->gradient) {
          f32 bw[4];
          border_widths(os, bw);
          GlyphMapping glyph = glyph_mapping(el, owner, ps.viewport, f);
          Rect box = snap_rect(translate(local_box(owner), glyph.origin), s);
          const gfx::Xform* map = glyph.mapped ? &glyph.to_owner : nullptr;
          for (auto layer = os->gradient; layer; layer = layer->above) {
            u16 entry = gradient_entry(*layer, *os, box, bw, 1, GradientTarget::Glyph, map);
            if (!entry) continue;
            if (!cp.text_gradient) cp.text_gradient = entry;
            cp.gradient_count++;
          }
        }
      }
    }
    (*fn)(cp);
  }

  // First tile start >= x (or > x for an upper bound). Include the preceding tile at the
  // low end: its last segment extends all the way to the next start.
  static u32 tile_bound(const Array<f32>& starts, f32 x, bool upper) {
    u32 lo = 0, hi = starts.len;
    while (lo < hi) {
      u32 mid = lo + (hi - lo) / 2;
      if (starts[mid] < x || (upper && starts[mid] == x)) lo = mid + 1;
      else hi = mid;
    }
    return upper || !lo ? lo : lo - 1;
  }

  void table_edges(const TableBorders& b, const Frame& f) {
    if (!b.segments.len) return;
    Rect local_px[gpu::kMaxDamageRects];
    RectI ranges[gpu::kMaxDamageRects];
    u64 tile_count = 0;
    bool bounded = true;
    for (u32 i = 0; i < ndmg; ++i) {
      Rect px{(f32)dmg[i].x0, (f32)dmg[i].y0, (f32)dmg[i].x1, (f32)dmg[i].y1};
      Rect q{px.x0 / s, px.y0 / s, px.x1 / s, px.y1 / s};
      if (f.space) {
        if (!clips.local(f.space, grow(q, 2 / s), &q)) {
          bounded = false;
          break;
        }
        px = {q.x0 * s, q.y0 * s, q.x1 * s, q.y1 * s};
      }
      local_px[i] = px;
      if (!b.tiles.len) continue;
      // Inverse mapping precedes expansion for local snapping and border thickness.
      q = grow(translate(q, V2{} - f.org), b.reach + 1 / s);
      auto& range = ranges[i];
      range = {(i32)tile_bound(b.tile_x, q.x0, false), (i32)tile_bound(b.tile_y, q.y0, false),
               (i32)tile_bound(b.tile_x, q.x1, true), (i32)tile_bound(b.tile_y, q.y1, true)};
      tile_count += (u64)range.area();
    }
    dl->clip = clip(f.clip);
    auto visit = [&](u32 index) -> const TableBorders::Segment& {
#ifdef IW_TEST_TABLE_SEGMENT_VISIT
      IW_TEST_TABLE_SEGMENT_VISIT();
#endif
      return b.segments[index];
    };
    auto emit = [&](const TableBorders::Segment& segment) {
      Rect r = snap_rect(translate(segment.box, f.org), s);
      if (r.empty()) return;
      if (bounded) {
        u32 i = 0;
        while (i < ndmg && !overlaps(r, local_px[i])) ++i;
        if (i == ndmg) return;
      }
      const auto& edge = segment.edge;
      const Style* owner = edge.owner->style;
      if (!owner || owner->visibility != Visibility::Visible) return;
      Color c = fade(owner->border_color[edge.side], f.opacity);
      if (!c.a) return;
      bool vertical = edge.side == SideLeft || edge.side == SideRight;
      f32 width = vertical ? r.w() : r.h();
      if (owner->border_style == LineStyle::Double && width >= 3) {
        f32 t = floorf(width / 3 + 0.5f);
        dl->rect(vertical ? Rect{r.x0,r.y0,r.x0+t,r.y1} : Rect{r.x0,r.y0,r.x1,r.y0+t}, c);
        dl->rect(vertical ? Rect{r.x1-t,r.y0,r.x1,r.y1} : Rect{r.x0,r.y1-t,r.x1,r.y1}, c);
      } else if (owner->border_style == LineStyle::Dashed || owner->border_style == LineStyle::Dotted) {
        const f32 radii[4] = {};
        f32 widths[4] = {};
        Color colors[4] = {};
        widths[edge.side] = width;
        colors[edge.side] = c;
        dl->side_border(r, widths, colors, radii, border_pattern(owner->border_style));
      } else dl->rect(r,c);
    };
    if (!bounded || tile_count >= b.tiles.len) {
      for (u32 i = 0; i < b.segments.len; ++i) emit(visit(i));
      return;
    }
    if (!tile_count) return;
    // Merge the touched tile lists by segment index: the order at intersecting edges is
    // identical to full paint. Repeated tiles from disjoint damage must not blend twice.
    ArenaScope scope(scratch());
    u32* heads = arena_array<u32>(scratch(), (u32)tile_count);
    u32 n = 0;
    for (u32 i = 0; i < ndmg; ++i)
      for (i32 y = ranges[i].y0; y < ranges[i].y1; ++y)
        for (i32 x = ranges[i].x0; x < ranges[i].x1; ++x)
          if (auto* tile = b.tiles.find(TableBorders::tile_key(x, y))) heads[n++] = tile->first;
    auto sift = [&](u32 i) {
      u32 v = heads[i];
      while (i < n / 2) {
        u32 child = 2 * i + 1;
        if (child + 1 < n && heads[child + 1] < heads[child]) ++child;
        if (v <= heads[child]) break;
        heads[i] = heads[child];
        i = child;
      }
      heads[i] = v;
    };
    for (u32 i = n / 2; i; --i) sift(i - 1);
    u32 previous = 0;
    while (n) {
      u32 index = heads[0];
      const auto& segment = visit(index - 1);
      if (index != previous) emit(segment);
      previous = index;
      heads[0] = segment.next ? segment.next : heads[--n];
      if (n) sift(0);
    }
  }

  // Outline: a band around the border box grown by the offset, following the radii.
  void draw_outline(Element* el, const Frame& f) {
    const Style* st = el->style;
    Color c = fade(st->outline_color, f.opacity);
    if (c.a == 0) return;
    Rect B = snap_rect(translate(decoration_box(el), f.org), s);
    f32 w = snap_width(st->outline_width * s), off = snap(st->outline_offset * s);
    Rect O = grow(B, off + w);
    if (O.empty() || !touches(clips.ink(f.space, {O.x0 / s, O.y0 / s, O.x1 / s, O.y1 / s}))) return;
    f32 r[4], ro[4];
    box_radii(st, B.w(), B.h(), s, r);
    for (u32 i = 0; i < 4; i++) ro[i] = spread_radius(r[i], off + w);
    dl->clip = clip(f.clip);
    const f32 w4[4] = {w, w, w, w};
    const Color c4[4] = {c, c, c, c};
    borders(O, w4, c4, ro, st->outline_style);
  }

  void scroll_fades(Element* el, const Frame& f) {
    auto bands = fade_bands(el, f, s, el->scroll(), el->scroll());
    Color surface{};
    for (u32 i = 0; i < 4; ++i) {
      Rect b = bands.band(i);
      if (!touches(bands.drawable_ink(el, clips, f, b))) continue;
      if (!surface.a) {
        surface = ctx.clear;
        for (const Element* p = el; p; p = p->parent) {
          if (!p->style || p->style->bg_clip_text || p->style->background.a != 255 ||
              p->style->layout.display == Display::Contents || p->style->visibility != Visibility::Visible) continue;
          surface = p->style->background;
          break;
        }
        surface = fade(surface, f.opacity);
        if (!surface.a) return;
        dl->clip = clip(f.clip);
        // Even a single-axis port has a rounded painted padding edge. Keep its local
        // contour under transforms without tightening the overflow clip of its children.
        if (any_radius(el->style->radius)) {
          gpu::Clip c = dl->clips[dl->clip];
          c.contour = gpu::detail::store_contour(*dl, bands.pad, bands.radii(el->style, s),
                                                 c.transform, (u16)c.contour);
          IW_CHECK(dl->clips.len < 0xFFFF);
          dl->clip = (u16)dl->clips.len;
          dl->clips.push(c);
        }
      }
      const gpu::GradientStop stops[] = {{0, surface}, {1, {}}};
      // The move fast path relies on constant color along the edge. A cardinal
      // angle through sin/cos leaves a slope that can flip a rounded channel.
      f32 geom[4] = {b.x0, b.y0, 0, 0};
      if (i == SideTop) geom[3] = 1 / b.h();
      else if (i == SideRight) { geom[0] = b.x1; geom[2] = -1 / b.w(); }
      else if (i == SideBottom) { geom[1] = b.y1; geom[3] = -1 / b.h(); }
      else geom[2] = 1 / b.w();
      u16 g = dl->add_gradient(gpu::GradientLinear, geom, {stops, 2});
      dl->fill_gradient(dl->rect(b, {}), g);
    }
  }

  void outline(Element* el, const Frame& f) {
    const Style* st = el->style;
    if (!has_decoration(st) || st->visibility != Visibility::Visible || st->layout.display == Display::Contents) return;
    if (st->outline_style != LineStyle::None && st->outline_style != LineStyle::Hidden && st->outline_width > 0)
      draw_outline(el, f);
    if (st->scroll_fade) scroll_fades(el, f);
  }

  void scrollbar(Element* el, const Frame& f) {
    const Style* st = el->style;
    if ((!user_scrollable(st, 0) && !user_scrollable(st, 1)) || st->visibility != Visibility::Visible) return;
    PaintCache* pc = el->paint_cache;
    const ScrollbarStyle& bars = st->scrollbar ? *st->scrollbar : kDefaultBars;
    u8 axes = scrollbar_axes(el);
    if (!axes) return;
    bool timed = timed_bars(bars) && pc && pc->scrollbar_until > now;
    if (timed) {
      bool listed = false;
      for (ScrollbarTimer& t : ps.timers) {
        if (t.el != el) continue;
        t.at = pc->scrollbar_until;
        listed = true;
      }
      if (!listed) ps.timers.push({el, pc->scrollbar_until});
      pc->bars_timed = 1;
    }
    bool hovered = bars.show == ScrollbarShow::Scroll ? pc && pc->scrolled && pc->scrolled->hover_axis :
                                                       (el->state & StateHover) != 0;
    if (!hovered && !timed && !(pc && pc->scrollbar_drag) &&
        bars.show != ScrollbarShow::Always && bars.show != ScrollbarShow::Auto) return;
    if (st->scrollbar && pc && pc->scrolled && pc->scrolled->has_parts) {
      auto* record = static_cast<ScrollbarPainted*>(pc->scrolled);
      for (u32 a = 0; a < 2; ++a) {
        if (!(axes & (1u << a))) continue;
        u8 target = pc->scrollbar_drag == 1 + a ? ScrollbarActive :
                    pc->scrolled->hover_axis == 1 + a ? ScrollbarHovered : ScrollbarNormal;
        u8 before = record->part_target[a];
        if (before == target) continue;
        bool differs = part_looks_different(bars, a, before, target, ctx.scrollbar);
        anim_scrollbar_target(doc, el, a, target, bars.fade_ms, !differs);
      }
    }
    Rect pb = translate(padding_local(el), f.org);
    ScrollbarParts parts = scrollbar_parts(el, pb, bars);
    u32 part_clip = ~0u;  // A resolved part clip can be f.clip itself.
    PaddingMask pad{};
    bool have_padding = false;
    auto part_node = [&](Rect t) {
      u32 node = f.clip;
      if (any_radius(st->radius)) {
        if (!have_padding) { pad = scrollbar_padding(el, f, s); have_padding = true; }
        // Include the antialiased fringe. Under an affine transform that fringe is in
        // window px, not local px: retain the exact contour there.
        if (f.space || !padding_covers(pad, grow(t, 0.5f))) {
          if (part_clip == ~0u) part_clip = scrollbar_clip(f, clips, pad);
          node = part_clip;
        }
      }
      return node;
    };
    auto draw = [&](Rect r, Color c, f32 radius) {
      if (!c.a || r.empty() || !touches(clips.snapped_ink(f.space, r, s))) return;
      Rect t = snap_rect(r, s);
      if (t.empty()) return;
      dl->clip = clip(part_node(t));
      dl->rounded(t, fade(c, f.opacity), min(radius * s, min(t.w(), t.h()) * 0.5f));
    };
    const ScrollHooks* hooks = pc && pc->scrolled && pc->scrolled->hooks ? ps.scroll_hooks.find(el) : nullptr;
    for (u32 axis = 0; axis < 2; axis++) {
      const ScrollbarGeometry& g = parts.axes[axis];
      if (g.track.empty()) continue;
      V2 w = part_weights(el, axis);
      auto color = [&](bool thumb) {
        auto at = [&](u32 i) { return !thumb ? bars.track[i] :
            (bars.thumb_set & (1u << i)) ? bars.thumb[i] : ctx.scrollbar; };
        Color c = at(0);
        if (w.y >= 1) return at(2);
        if (w.x > 0) c = mix_srgb(c, at(1), clamp(w.x / (1 - w.y), 0.f, 1.f));
        return w.y > 0 ? mix_srgb(c, at(2), w.y) : c;
      };
      if (IW_LIKELY(!hooks)) {
        draw(g.track, color(false), bars.track_radius);
        draw(g.thumb, color(true), bars.thumb_radius);
      } else {
        hooked_rail(el, f, *hooks, axis, g, color(false), color(true), bars, part_node);
      }
    }
    draw(parts.corner, bars.corner, 0);
  }

  // A rail with scrollbar_markers or scrollbar_painters: the track (a callback's or the default),
  // its markers clipped to the track's rounded shape, then the thumb (a callback's or the default).
  template<typename PartNode>
  void hooked_rail(Element* el, const Frame& f, const ScrollHooks& hooks, u32 axis, const ScrollbarGeometry& g,
                   Color track_color, Color thumb_color, const ScrollbarStyle& bars, PartNode& part_node) {
    const PaintCache* pc = el->paint_cache;
    ScrollbarState state = pc->scrollbar_drag == 1 + axis ? ScrollbarActive :
                           pc->scrolled->hover_axis == 1 + axis ? ScrollbarHovered : ScrollbarNormal;
    Rect track = snap_rect(g.track, s);
    auto part = [&](Rect r, Rect t, Color c, f32 radius, const Fn<void(const ScrollbarPartPaint&)>& paint) {
      if (r.empty() || t.empty() || !touches(clips.snapped_ink(f.space, r, s))) return false;
      u32 node = part_node(t);
      c = fade(c, f.opacity);
      radius = min(radius * s, min(t.w(), t.h()) * 0.5f);
      dl->clip = clip(node);
      if (paint) {
        Fn<void(const ScrollbarPartPaint&)> call = paint;
        ps.painting_part = true;
        call({dl, el, axis, t, track, c, radius, s, f.opacity, state});
        ps.painting_part = false;
      } else if (c.a) {
        dl->rounded(t, c, radius);
      }
      return true;
    };
    if (part(g.track, track, track_color, bars.track_radius, hooks.painters.track) && hooks.markers[axis].len) {
      f32 radius = min(bars.track_radius * s, min(track.w(), track.h()) * 0.5f);
      u32 node = part_node(track);
      if (radius > 0) {
        Frame parent = f;
        parent.clip = node;
        node = scrollbar_clip(parent, clips, {track, gpu::CornerRadii::circular(radius, radius, radius, radius), f.space, 0});
      }
      dl->clip = clip(node);
      i64 n = (i64)(axis ? track.h() : track.w()), min_px = marker_min_px(s);
      f64 extent = marker_extent(el, translate(padding_local(el), f.org), axis);
      for (const ScrollbarMarker& m : hooks.markers[axis]) {
        Color c = fade(m.color, f.opacity);
        if (!c.a) continue;
        MarkerBand b = marker_band(n, m, extent, min_px);
        Rect r = track;
        if (axis) r.y1 = (r.y0 = track.y0 + (f32)b.first) + (f32)(b.end - b.first);
        else r.x1 = (r.x0 = track.x0 + (f32)b.first) + (f32)(b.end - b.first);
        dl->rounded(r, c, 0);
      }
    }
    part(g.thumb, snap_rect(g.thumb, s), thumb_color, bars.thumb_radius, hooks.painters.thumb);
  }
};

// ---------------------------------------------------------------------------------------------
// Hit testing

struct HitTester {
  Clips& clips;
  V2 p;  // window logical px
  HitResult hit;
  u64 now;
  f32 scale;
  bool live_moved;
  const Document* doc;
  ScrollHitClips* cached = nullptr;
  bool cacheable = true;

  bool pending_bounds(const Element* el) const { return live_moved && (el->dirty & DirtyPaintBelow); }

  Kids pending_children(Element* el, Kids k) const {
    if (!k.kids || !live_moved) return k;
    if (paint_stale(el)) return {el->first};  // layout of this deferred subtree is no longer indexed
    if (!pending_bounds(el)) return k;
    // Keep clean siblings in the spatial index. Merge only the changed paths with the
    // original query, in tree order: a translated earlier sibling still paints below a later one.
    u32 dirty = 0;
    for (Element* c = el->dirty_first; c; c = c->dirty_next)
      if (c->dirty & (DirtyPaint | DirtyPaintBelow)) dirty++;
    if (!dirty) return k;
    u32* slots = arena_array<u32>(scratch(), 2 * dirty + k.n + k.ns);
    u32 n = 0;
    for (Element* c = el->dirty_first; c; c = c->dirty_next) {
      if (!(c->dirty & (DirtyPaint | DirtyPaintBelow))) continue;
      u32 i = c->paint_cache ? c->paint_cache->slot : kNoSlot;
      if (i >= el->child_count || k.kids[i] != c) return {el->first};  // structural change
      slots[n++] = i;
    }
    if (n > 1) qsort(slots, n, sizeof(u32), [](const void* a, const void* b) {
      u32 x = *(const u32*)a, y = *(const u32*)b;
      return (x > y) - (x < y);
    });
    u32* merged = slots + n;
    u32 d = 0, used = 0;
    while (d < n || k.i < k.n || k.s < k.ns) {
      u32 next = min(d < n ? slots[d] : kNoSlot,
                     min(k.i < k.n ? k.ord[k.i] : kNoSlot, k.s < k.ns ? k.side[k.s] : kNoSlot));
      merged[used++] = next;
      if (d < n && slots[d] == next) d++;
      if (k.i < k.n && k.ord[k.i] == next) k.i++;
      if (k.s < k.ns && k.side[k.s] == next) k.s++;
    }
    return {.kids = k.kids, .ord = merged, .n = used};
  }

  Rect query() const { return {p.x, p.y, p.x, p.y}; }
  bool group_begin(Element*, Frame&) { return false; }
  void group_end() {}
  bool visit(Element* el, const Frame& f) {
    if (el->state & StateInert) return false;  // the subtree takes no pointer events: what is below gets them
    const PaintCache* pc = el->paint_cache;
#ifdef IW_TEST_HIT_VISIT
    IW_TEST_HIT_VISIT();
#endif
    if (!pc || pending_bounds(el)) return true;
    if (painted_window(pc, f, clips).contains(p)) return true;
    if (live_moved && paint_stale(el)) return true;  // test current boxes and clips, not deferred ink
    if (near_bar(el, pc, f)) return true;
    if (pc->esc_abs.empty() && pc->esc_fixed.empty()) return false;
    return esc_window(pc, f, clips).contains(p);
  }
  // Paint scissors in device px, so a snapped scrollbar part can show (and take the pointer) a
  // little past the logical clip. Walk on toward such scrollers there: box() still rejects the
  // point by the logical clip, bar_at() tests the snapped track and clip as painted.
  bool near_bar(const Element* el, const PaintCache* pc, const Frame& f) {
    if (!pc->bars_below && !paints_bars(el->style)) return false;
    const ClipNode& clip = clips.at(f.clip);
    if (clip.rect.contains(p)) return false;
    // A mask-free clip has the same window bounds as paint. A mask's replay can move its edges.
    if (!clip.mask && !snap_rect(clip.rect, scale).contains(p * scale)) return false;
    return clips.ink(f.space, translate(pc->sub, f.org)).contains(p) && in_scrollbar_clip(el, f.clip);
  }
  bool in_clip(u32 node) {
    const ClipNode& n = clips.at(node);
    if (!n.rect.contains(p)) return false;
    if (!n.mask && !any_radius(n.radius)) return true;
    if (!in_rounded(p, n.rect, n.radius)) return false;
    for (u32 i = n.mask; i;) {
      const auto& mask = (*clips.masks)[i - 1];
      const Space& space = clips.space(mask.space);
      if (!space.inverse_ok) return false;
      auto local = gfx::apply(space.inv, p);
      if (!mask.box.contains(local)) return false;
      auto inside = [](f32 x, f32 y, V2 r) {
        if (x >= r.x || y >= r.y) return true;
        f32 dx = 1 - x / r.x, dy = 1 - y / r.y;
        return dx * dx + dy * dy <= 1;
      };
      f32 l = local.x - mask.box.x0, r = mask.box.x1 - local.x;
      f32 t = local.y - mask.box.y0, b = mask.box.y1 - local.y;
      if (!inside(l, t, mask.radii.tl) || !inside(r, t, mask.radii.tr) ||
          !inside(r, b, mask.radii.br) || !inside(l, b, mask.radii.bl)) return false;
      i = mask.parent;
    }
    return true;
  }
  // The point in the coordinates of the frame's space (through the inverse of its transforms).
  // False without a usable inverse.
  bool local(const Frame& f, V2* q) const {
    *q = p;
    if (!f.space) return true;
    const Space& sp = clips.space(f.space);
    if (!sp.inverse_ok) return false;
    *q = gfx::apply(sp.inv, p);
    return true;
  }
  void box(Element* el, const Frame& f) {
    const Style* s = el->style;
    if (s->pointer_events == PointerEvents::None || s->visibility != Visibility::Visible ||
        s->layout.display == Display::Contents)
      return;
    V2 q;
    Rect b = translate(decoration_box(el), f.org);
    if (!local(f, &q) || !b.contains(q)) return;
    if (any_radius(s->radius)) {
      f32 r[4];
      box_radii(s, b.w(), b.h(), 1, r);
      if (!in_rounded(q, b, r)) return;
    }
    if (in_clip(f.clip)) hit = {el, nullptr, 0};
  }
  void content(Element*, const Frame&) {}
  void outline(Element*, const Frame&) {}
  bool in_scrollbar_clip(const Element* el, u32 node);
  u8 bar_at(Element* el, const Frame& f) {
    const Style* s = el->style;
    if (!is_scroll_container(s) || s->pointer_events == PointerEvents::None || s->visibility != Visibility::Visible)
      return 0;
    if (!scrollbar_axes(el)) return 0;
    V2 q;
    Rect pb = translate(padding_local(el), f.org);
    if (!local(f, &q)) return 0;
    const V2 at = q * scale;  // compare with the device-pixel rect used by Painter::scrollbar
    for (u32 axis = 0; axis < 2; axis++) {
      ScrollbarGeometry g;
      if (scrollbar_geometry(el, pb, axis, &g) && snap_rect(g.track, scale).contains(at)) {
        if (!in_scrollbar_clip(el, f.clip)) return 0;
        if (any_radius(s->radius)) {
          auto pad = scrollbar_padding(el, f, scale);
          if (!pad.box.contains(at) || !padding_covers(pad, {at.x, at.y, at.x, at.y})) return 0;
        }
        if (s->scrollbar && s->scrollbar->show == ScrollbarShow::Scroll) {
          // Both a hit and the box exposed by expiry depend on time, not just frame/DOM revisions.
          cacheable = false;
          const PaintCache* pc = el->paint_cache;
          if (!pc || (!pc->scrollbar_drag && !(pc->scrolled && pc->scrolled->hover_axis) &&
                      pc->scrollbar_until <= now)) return 0;
        }
        return (u8)(axis + 1);
      }
    }
    return 0;
  }
  void scrollbar(Element* el, const Frame& f) {
    if (u8 bar = bar_at(el, f)) hit = {el, el, (u32)(bar - 1)};
  }
};

// Whether a scrolled container's pixels can move (scroll_move): walks the paint order over the
// region that would move (window logical px) and finds what would not move with the container's
// content there. Its descendants move with it; it and its ancestors may paint solid backgrounds
// there (the same under every pixel), nothing else; anything else painting there, under or over
// it, keeps it from moving. Visited elements get their painted bounds refreshed, as emission
// does: the moved ones are where their pixels went.
struct MoveProbe {
  Clips& clips;
  const PaintContext& ctx;
  const Element* scroller;
  Rect region;
  bool ok = true;

  Rect query() const { return region; }
  enum Rel { Inside, Self, Ancestor, Other };
  Rel rel(const Element* el) const {
    for (const Element* p = el; p; p = p->parent)
      if (p == scroller) return p == el ? Self : Inside;
    for (const Element* p = scroller->parent; p; p = p->parent)
      if (p == el) return Ancestor;
    return Other;
  }
  bool touches(Rect r) const { return !r.empty() && !intersect(r, region).empty(); }
  bool visit(Element* el, const Frame& f) {
    PaintCache* pc = el->paint_cache;
    if (!ok) return false;
    if (!pc) {
      ok = false;  // never painted: unknown
      return false;
    }
    Rect p = painted_window(pc, f, clips);
    el->painted = p;
    bool escapes = !pc->esc_abs.empty() || !pc->esc_fixed.empty();
    if (escapes) pc->esc_painted = esc_window(pc, f, clips);
    return touches(p) || (escapes && touches(pc->esc_painted));
  }
  bool group_begin(Element* el, Frame& f) {
    const PaintCache* pc = el->paint_cache;
    if (el->style->opacity < 1 && pc && pc->group != GroupSingle && rel(el) != Inside && needs_group(el, f, clips))
      ok = false;
    return false;
  }
  void group_end() {}
  // Ink of el's own painting (own_ink) in the window.
  Rect ink(const Element* el, const Frame& f) const {
    return intersect(clips.ink(f.space, translate(own_ink(el, ctx), f.org)), clips.at(f.clip).rect);
  }
  void box(Element* el, const Frame& f) {
    const Style* s = el->style;
    if (s->visibility != Visibility::Visible || s->layout.display == Display::Contents) return;
    Rel r = rel(el);
    if (r == Inside) return;
    bool inset = false, outer = false;
    for (u32 i = 0; s->shadows && i < s->shadows->count; i++) (s->shadows->layers[i].inset ? inset : outer) = true;
    const f32* bw = s->layout.border;
    bool border = s->border_style != LineStyle::None && s->border_style != LineStyle::Hidden &&
                  (bw[0] > 0 || bw[1] > 0 || bw[2] > 0 || bw[3] > 0);
    bool paints = s->background.a || s->gradient || inset || outer || border;
    if (!paints || !touches(ink(el, f))) return;
    if (r == Other) {
      ok = false;
      return;
    }
    // The container or an ancestor: a solid background under the whole region, borders and
    // outer shadows outside it.
    Rect b = translate(decoration_box(el), f.org);
    Rect pb = {b.x0 + bw[SideLeft], b.y0 + bw[SideTop], b.x1 - bw[SideRight], b.y1 - bw[SideBottom]};
    if (s->gradient || s->bg_clip_text || inset || !encloses(b, region) || (border && !encloses(pb, region))) ok = false;
  }
  void content(Element* el, const Frame& f) {
    if (rel(el) == Inside) return;
    Tag t = el->tag;
    if ((text_like(t) || t == Tag::Icon || t == Tag::Img || shown_marker(el)) && touches(ink(el, f))) ok = false;
  }
  void outline(Element* el, const Frame& f) {
    const Style* s = el->style;
    if (!has_decoration(s)) return;
    Rel r = rel(el);
    if (r == Inside) return;
    if (r != Self && s->scroll_fade) {
      auto bands = fade_bands(el, f, clips.paint_scale, el->scroll(), el->scroll());
      for (u32 i = 0; i < 4; ++i) {
        if (touches(bands.drawable_ink(el, clips, f, bands.band(i)))) ok = false;
      }
    }
    if (s->outline_style == LineStyle::None || s->outline_style == LineStyle::Hidden || !(s->outline_width > 0)) return;
    Rect b = translate(decoration_box(el), f.org);
    if (touches(grow(b, max(0.0f, s->outline_offset + s->outline_width))) && !encloses(b, region)) ok = false;
    else if (s->outline_offset < 0 && touches(b)) ok = false;  // drawn inside the box
  }
  void scrollbar(Element* el, const Frame& f) {
    Rel r = rel(el);
    if (r == Inside || r == Self || (!user_scrollable(el->style, 0) && !user_scrollable(el->style, 1))) return;
    Rect pb = translate(padding_local(el), f.org);
    const ScrollbarStyle* bars = el->style->scrollbar;
    ScrollbarParts parts = scrollbar_parts(el, pb, bars ? *bars : kDefaultBars);
    if (touches(parts.axes[0].track) || touches(parts.axes[1].track) || touches(parts.corner)) ok = false;
  }
};

// A scrolled container's content moves on the canvas (gpu::DrawList::move) instead of being drawn
// again: out gets the move (device px), exact (device px) the bands of rounded corners and the
// strip the move uncovers, and the damage what else it does not bring: the scrollbar thumbs
// (where they were, moved, and are), the subtree's own damage also where its old pixels moved.
// The region is the container's content clip as the renderer snaps it, so its edge pixels are
// content or not, never antialiased. False when it cannot (see paint()): the caller damages the
// container whole. ps.scrolled.f holds clip indexes of clips; the probe walk starts a new walk.
bool scroll_move(Document* doc, PaintState& ps, Clips& clips, const PaintContext& ctx, f32 s, gpu::PixelMove* out,
                 RectI (&exact)[4], u32* nexact) {
  const Scrolled& c = ps.scrolled;
  Element* el = c.el;
  const Frame& f = c.f;
  const Style* st = el->style;
  Tag tag = el->tag;
  const Element* owner = clipped_text_owner(el);
  if (owner && owner->style->gradient) return false;  // moved glyphs resample the stationary image
  if (f.space || f.opacity < 1 || st->visibility != Visibility::Visible || !scroll_move_tag(tag))
    return false;
  // Whole device pixels: the content snaps to the same pixels moved.
  V2 shift = c.from - el->scroll();  // window logical px the content moves by
  f32 sx = shift.x * s, sy = shift.y * s;
  if (!__builtin_isfinite(sx) || !__builtin_isfinite(sy) || fabsf(sx) >= (f32)kMaxPaintCoord || fabsf(sy) >= (f32)kMaxPaintCoord)
    return false;
  V2i d = {(i32)floorf(sx + 0.5f), (i32)floorf(sy + 0.5f)};
  if (fabsf(sx - (f32)d.x) > 1e-3f || fabsf(sy - (f32)d.y) > 1e-3f) return false;
  if (d == V2i{0, 0}) return false;  // under 1e-3 device px: the content repaints in place
  // The content clip (the padding box inside the clips around it) without the bands its rounded
  // corners cut, nor corners of an enclosing rounded clip.
  Rect pb = translate(padding_local(el), f.org);
  const ClipNode& cn = clips.at(f.clip);
  const f32 cx[4] = {cn.rect.x0, cn.rect.x1, cn.rect.x1, cn.rect.x0}, cy[4] = {cn.rect.y0, cn.rect.y0, cn.rect.y1, cn.rect.y1};
  if (cn.mask) return false;  // do not move pixels across an ancestor mask
  Rect content = intersect(pb, cn.rect);
  for (u32 k = 0; k < 4; k++) {
    f32 r = cn.radius[k];
    if (r > 0 && !intersect(Rect{cx[k] - r, cy[k] - r, cx[k] + r, cy[k] + r}, content).empty()) return false;
  }
  RectI vp = {0, 0, max(0, clamp_px(ceilf(doc->viewport.x * s))), max(0, clamp_px(ceilf(doc->viewport.y * s)))};
  Rect snapped = snap_rect(content, s);
  RectI region = intersect(clamp_rect_i(snapped), vp);
  f32 br[4];
  box_radii(st, el->rect.w(), el->rect.h(), 1, br);
  auto ri = padding_radii(br, st->layout.border, 0.5f * min(el->rect.w(), el->rect.h()));
  RectI p = region, repair = region;
  if (st->scroll_fade) {
    auto bands = fade_bands(el, f, s, c.from, el->scroll());
    Rect scissor = intersect(snap_rect(cn.rect, s), Rect{0, 0, (f32)vp.x1, (f32)vp.y1});
    auto radii = any_radius(st->radius) ? bands.radii(st, s) : gpu::CornerRadii{};
    for (u32 side = 0; side < 4; ++side) {
      Rect b = intersect(bands.band(side), scissor);
      if (b.empty()) continue;
      if ((side & 1) ? !d.x : !d.y) {
        // Along a side its gradient is constant, but only between the ends
        // of the painted padding contour. Never copy a tinted row over the border.
        if (side & 1) {
          if (shift.x != 0) return false;
          p.y0 = max(p.y0, clamp_px(ceilf(bands.pad.y0 + (side == SideLeft ? radii.tl.y : radii.tr.y))));
          p.y1 = min(p.y1, clamp_px(floorf(bands.pad.y1 - (side == SideLeft ? radii.bl.y : radii.br.y))));
        } else {
          if (shift.y != 0) return false;
          p.x0 = max(p.x0, clamp_px(ceilf(bands.pad.x0 + (side == SideTop ? radii.tl.x : radii.bl.x))));
          p.x1 = min(p.x1, clamp_px(floorf(bands.pad.x1 - (side == SideTop ? radii.tr.x : radii.br.x))));
        }
        continue;
      }
      if (side == SideTop) p.y0 = max(p.y0, clamp_px(b.y1));
      else if (side == SideRight) p.x1 = min(p.x1, clamp_px(b.x0));
      else if (side == SideBottom) p.y1 = min(p.y1, clamp_px(b.y0));
      else p.x0 = max(p.x0, clamp_px(b.x1));
      // Fractional borders can put the painted band outside the snapped content
      // clip. Repaint its old and new ink there, without moving any extra pixels.
      repair = unite(repair, clamp_rect_i(b));
    }
  }
  if (d.y) {
    p.y0 = max(p.y0, clamp_px(ceilf((pb.y0 + max(ri.tl.y, ri.tr.y)) * s)));
    p.y1 = min(p.y1, clamp_px(floorf((pb.y1 - max(ri.bl.y, ri.br.y)) * s)));
  }
  if (d.x) {
    p.x0 = max(p.x0, clamp_px(ceilf((pb.x0 + max(ri.tl.x, ri.bl.x)) * s)));
    p.x1 = min(p.x1, clamp_px(floorf((pb.x1 - max(ri.tr.x, ri.br.x)) * s)));
  }
  if (p.w() <= abs(d.x) || p.h() <= abs(d.y)) return false;  // all of it uncovered
  Rect moved = {(f32)p.x0 / s, (f32)p.y0 / s, (f32)p.x1 / s, (f32)p.y1 / s};
  // Nothing outside the subtree changed there (its old pixels would move).
  for (u32 i = 0; i < ps.damage.len; i++)
    if ((i < c.first || i >= c.end) && !intersect(ps.damage[i], moved).empty()) return false;
  for (Rect r : ps.pending)
    if (!intersect(r, moved).empty()) return false;
  // The scrollbar thumbs, decided before the probe walk reuses the clip nodes.
  Rect thumbs[6];
  u32 nthumbs = 0;
  V2 mx = scroll_max(el);
  const ScrollbarStyle* bars = st->scrollbar;
  // Markers and painted parts sit on the track, which does not move with the content, and a track
  // painter's pixels are unknown: repaint each such track where the move copies to (both its own
  // pixels and its copy), two rects per axis whatever the marker count. They stop where the strips
  // the move uncovers begin (those repaint anyway), so the damage does not merge into one box.
  const ScrollHooks* hooks = !bars && el->paint_cache->scrolled->hooks ? ps.scroll_hooks.find(el) : nullptr;
  u32 whole = 0;  // axis bits whose tracks repaint whole
  for (u32 axis = 0; hooks && axis < 2; axis++) {
    ScrollbarGeometry g;
    if (!(hooks->painters.track || hooks->markers[axis].len) || !scrollbar_geometry(el, pb, axis, &g)) continue;
    whole |= 1u << axis;
    Rect rs[2] = {g.track, translate(g.track, shift)};
    for (Rect r : rs) {
      if (!el->gutters) {  // a reserved gutter is outside the strips: repaint all of it
        if (d.y) r.y0 = max(r.y0, (p.y0 + max(d.y, 0)) / s), r.y1 = min(r.y1, (p.y1 + min(d.y, 0)) / s);
        if (d.x) r.x0 = max(r.x0, (p.x0 + max(d.x, 0)) / s), r.x1 = min(r.x1, (p.x1 + min(d.x, 0)) / s);
      }
      if (!r.empty()) thumbs[nthumbs++] = r;
    }
  }
  // Styled rails (and their corner) do not move with the content. Damage both their
  // original and copied pixels, including the widest state if a gesture changed this frame.
  if (bars) {
    Rect box = translate(local_box(el), f.org);
    for (u32 axis = 0; axis < 2; ++axis) {
      if (!user_scrollable(st, axis) || (bars->hidden & (1u << axis))) continue;
      f32 size = max(bars->size[0][axis], max(bars->size[1][axis], bars->size[2][axis]));
      Rect band = box;
      if (axis) band.x0 = max(box.x0, box.x1 - st->layout.border[SideRight] - bars->margin[SideRight] - size);
      else band.y0 = max(box.y0, box.y1 - st->layout.border[SideBottom] - bars->margin[SideRight] - size);
      thumbs[nthumbs++] = band;
      thumbs[nthumbs++] = translate(band, shift);
    }
  }
  for (u32 axis = 0; !bars && axis < 2; axis++) {
    ScrollbarGeometry g;
    if ((whole & (1u << axis)) || !scrollbar_geometry(el, pb, axis, &g)) continue;
    f32 maxv = axis ? mx.y : mx.x, from = axis ? c.from.y : c.from.x, now = axis ? el->scroll().y : el->scroll().x;
    f32 back = g.range * (clamp(from / maxv, 0.0f, 1.0f) - clamp(now / maxv, 0.0f, 1.0f));
    thumbs[nthumbs++] = g.thumb;
    Rect old = translate(g.thumb, axis ? V2{0, back} : V2{back, 0});
    if (el->gutters) thumbs[nthumbs++] = old;  // pixels in a reserved gutter did not move
    thumbs[nthumbs++] = translate(old, shift);
  }
  Clips walk = begin_walk(ps, s);
  MoveProbe probe{walk, ctx, el, intersect(moved, content)};  // not the half pixels the snap adds
  Walker<MoveProbe> w{probe, ps, walk};
  w.run(doc->root, viewport_frame(doc));
  if (!probe.ok) return false;
  // The subtree's old pixels moved with the content: their damage moves too.
  for (u32 i = c.first; i < c.end; i++)
    if (ps.damage_old[i]) ps.damage[i] = translate(ps.damage[i], shift);
  for (u32 i = 0; i < nthumbs; i++) {
    ps.damage.push(thumbs[i]);
    ps.damage_old.push(0);
  }
#ifdef IW_TEST_SCROLL_MOVE_BARS
  IW_TEST_SCROLL_MOVE_BARS(nthumbs);
#endif
  // The bands around the moved pixels (the rounded corners), and the strip the move uncovers.
  u32 n = 0;
  if (d.y) {
    exact[n++] = {repair.x0, repair.y0, repair.x1, p.y0 + max(d.y, 0)};
    exact[n++] = {repair.x0, p.y1 + min(d.y, 0), repair.x1, repair.y1};
  }
  if (d.x) {
    i32 y0 = d.y ? p.y0 + max(d.y, 0) : repair.y0, y1 = d.y ? p.y1 + min(d.y, 0) : repair.y1;
    exact[n++] = {repair.x0, y0, p.x0 + max(d.x, 0), y1};
    exact[n++] = {p.x1 + min(d.x, 0), y0, repair.x1, y1};
  }
  *nexact = n;
  *out = {p, d};
  return true;
}

// The earliest overlay scrollbar hide still pending: frames without damage report it too.
u64 next_wake(const PaintState& ps) {
  u64 at = 0;
  for (const ScrollbarTimer& t : ps.timers)
    if (!at || t.at < at) at = t.at;
  return at;
}

}  // namespace paint_detail

// ---------------------------------------------------------------------------------------------
// Public API

bool is_scroll_container(const Style* s) {
  Overflow x = s->layout.overflow_x, y = s->layout.overflow_y;
  return x == Overflow::Hidden || x == Overflow::Scroll || x == Overflow::Auto || y == Overflow::Hidden ||
         y == Overflow::Scroll || y == Overflow::Auto;
}

bool user_scrollable(const Style* s, u32 axis) {
  Overflow o = axis ? s->layout.overflow_y : s->layout.overflow_x;
  return o == Overflow::Scroll || o == Overflow::Auto;
}

V2 scroll_max(const Element* el) {
  const LayoutStyle& l = el->style->layout;
  Rect port = scrollport_local(el, l);
  return {overflow_scrolls(l.overflow_x) ? max(0.f, el->scroll_size().x - port.w()) : 0.f,
          overflow_scrolls(l.overflow_y) ? max(0.f, el->scroll_size().y - port.h()) : 0.f};
}

u8 scrollbar_axes(const Element* el) {
  const Style* s = el->style;
  u8 axes = (u8)(user_scrollable(s, 0) | (user_scrollable(s, 1) << 1));
  const ScrollbarStyle* bars = s->scrollbar;
  if (bars) axes &= (u8)~bars->hidden;
  if (!axes || (bars && bars->show == ScrollbarShow::Always)) return axes;
  V2 mx = scroll_max(el);
  return (u8)(axes & ((mx.x >= 0.5f) | ((mx.y >= 0.5f) << 1)));
}

bool scrollbar_geometry(const Element* el, Rect pb, u32 axis, ScrollbarGeometry* out) {
  using namespace paint_detail;
  const Style* s = el->style;
  if (!s || axis > 1 || !user_scrollable(s, axis)) return false;
  *out = scrollbar_parts(el, pb, s->scrollbar ? *s->scrollbar : kDefaultBars).axes[axis];
  return !out->thumb.empty();
}

bool scrollbar_hover_axis(Document* doc, Element* el, u8 next, u64 now) {
  using namespace paint_detail;
  PaintCache* pc = el ? el->paint_cache : nullptr;
  if (!pc || !pc->scrolled || !el->style) return false;
  u8 old = pc->scrolled->hover_axis;
  if (old == next) return false;
  // Styled rails record it for their part states, rails with scrollbar_painters for
  // ScrollbarPartPaint::state. Leaving always clears: the painters may have gone while hovered.
  if (!el->style->scrollbar && next && !(pc->scrolled->hooks & kHookPainters)) return false;
  pc->scrolled->hover_axis = next;
  if (!el->style->scrollbar) return true;
  const ScrollbarStyle& bars = *el->style->scrollbar;
  const Color thumb = state(doc).default_thumb;
  auto changes = [&](u8 part) {
    return part && part != pc->scrollbar_drag &&
           part_looks_different(bars, part - 1, ScrollbarNormal, ScrollbarHovered, thumb);
  };
  if (changes(old) || changes(next) ||
      (bars.show == ScrollbarShow::Scroll && !next && !pc->scrollbar_drag && pc->scrollbar_until <= now))
    mark_dirty(el, DirtyPaint);
  return true;
}

void scrollbar_show(Element* el, u64 until) {
  using namespace paint_detail;
  const ScrollbarStyle& bars = el->style->scrollbar ? *el->style->scrollbar : kDefaultBars;
  if (el->paint_cache && timed_bars(bars) && el->paint_cache->scrollbar_until < until && scrollbar_axes(el)) {
    el->paint_cache->scrollbar_until = until;
    // Showing on a timer already: the next paint's timers move the wake, nothing repaints.
    if (!el->paint_cache->bars_timed) mark_dirty(el, DirtyPaint);
  }
}

// local_root (an ancestor of el, or el) starts the path at the origin of f: its own and its
// ancestors' placement and transforms are skipped, but its scrollport and clipping still apply.
template<typename R, typename F, typename Step>
static R read_element_path(const Element* el, paint_detail::Frame f, F read, Step step,
                           const Element* local_root = nullptr) {
  using namespace paint_detail;
  if (!el) return {};
  u32 depth = 0;
  for (const Element* p = el; p; p = p->parent) {
    ++depth;
    if (p == local_root) break;
  }
  ArenaScope scope(scratch());
  const Element** path = arena_array<const Element*>(scratch(), depth);
  u32 i = depth;
  for (const Element* p = el; i; p = p->parent) path[--i] = p;
  if (local_root && path[0] != local_root) return {};
  Clips clips;
  clips.fixed = arena_array<ClipNode>(scratch(), 2 * depth + 1);  // per level: a space's copy and an overflow clip
  clips.fixed_spaces = arena_array<Space>(scratch(), depth + 1);
  clips.push({kUnbounded, {}, 0, 0});
  clips.push_space({});
  u32 k = 0;
  if (local_root) {
    if (!local_root->style) return {};
    complete(nullptr, local_root, clips, f);
    ++k;
  }
  for (; k < depth; ++k) {
    if (!path[k]->style) return {};
    u32 space = f.space;
    f = child_frame(f, k ? path[k - 1] : nullptr, path[k], clips);
    step(path[k], f, f.space != space);
  }
  return read(f, clips);
}

template<typename R, typename F>
static R read_element_frame(const Element* el, const Document* doc, F read) {
  return read_element_path<R>(el, paint_detail::viewport_frame(doc), read, [](const Element*, const auto&, bool) {});
}

paint_detail::GlyphMapping paint_detail::glyph_mapping(const Element* el, const Element* owner, V2 viewport, const Frame& f) {
#ifdef IW_TEST_GLYPH_MAPPING
  IW_TEST_GLYPH_MAPPING();
#endif
  if (el == owner) return {f.org};
  GlyphMapping result;
  bool inside = false;
  // Follow the same placement rules as paint. Compose forward below the owner: a tiny
  // owner determinant need not be invertible even when the final glyph is visible.
  return read_element_path<GlyphMapping>(el, viewport_frame({0, 0, viewport.x, viewport.y}),
      [&](const Frame&, Clips&) { return result; },
      [&](const Element* cur, const Frame& cf, bool new_space) {
        if (cur == owner) {
          result.origin = cf.org;
          inside = true;
        } else if (inside && new_space) {
          auto local = about_box(element_transform(cur), cf.org);
          result.to_owner = result.mapped ? gfx::compose(result.to_owner, local) : local;
          result.mapped = true;
        }
      });
}

bool paint_detail::HitTester::in_scrollbar_clip(const Element* el, u32 node) {
  if (!node) return true;
  auto contains = [&](const ClipNode& n) {
    Rect box = snap_rect(n.rect, scale);
    f32 cap = 0.5f * min(box.w(), box.h()), r[4];
    for (u32 i = 0; i < 4; ++i) r[i] = min(n.radius[i] * scale, cap);
    return in_rounded(p * scale, box, r);
  };
  if (!clips.at(node).mask) return contains(clips.at(node));

  // Replay only the missing suffix of this candidate's path in paint units. The hit walk's
  // node/space indices stay valid across appends; its logical masks remain separate.
  if (!cached) {
    auto& store = doc->paint_state->scroll_hits;
    if (!store) store = heap_new<ScrollHitClips>();
    cached = store;
  }
  Clips paint = clips;
  paint.paint_scale = scale;
  paint.masks = &cached->masks;
  Frame f = viewport_frame(doc);
  u32 start = cached->keys.len;
  for (const Element* a = el; a; a = a->parent) {
    if (const Frame* found = cached->frames.find(a)) {
      f = *found;
      break;
    }
    cached->keys.push(a);
  }
  for (u32 i = cached->keys.len; i > start;) {
    const Element* a = cached->keys[--i];
    f = child_frame(f, a->parent, a, paint);
    cached->frames.set(a, f);
  }
  const ClipNode& n = paint.at(f.clip);
  if (!contains(n)) return false;
  // Parents precede children in the mask array. Evaluate each contour at most once per point.
  while (cached->inside.len < n.mask) {
    const PaddingMask& mask = cached->masks[cached->inside.len];
    const Space& sp = paint.space(mask.space);
    bool ok = sp.inverse_ok && (!mask.parent || cached->inside[mask.parent - 1]);
    if (ok) {
      V2 q = gfx::apply(sp.inv, p) * scale;
      ok = mask.box.contains(q) && padding_covers(mask, {q.x, q.y, q.x, q.y});
    }
    cached->inside.push((u8)ok);
  }
  return !n.mask || cached->inside[n.mask - 1];
}

bool gesture_detail::press_frame(const Element* el, const Document* doc, Rect& box, bool& transformed,
                                 V2& local_x, V2& local_y) {
  using namespace paint_detail;
  return read_element_frame<bool>(el, doc, [&](const Frame& f, Clips& clips) {
    const Space& sp = clips.space(f.space);
    if (!sp.inverse_ok) return false;
    box = clips.window(f.space, translate(local_box(el), f.org));
    transformed = f.space != 0;
    if (transformed) {
      local_x = {sp.inv.a, sp.inv.c};
      local_y = {sp.inv.b, sp.inv.d};
    }
    return true;
  });
}

Rect paint_detail::border_in_scrollport(const Element* el, const Element* scroller) {
  return read_element_path<Rect>(el, viewport_frame((const Document*)nullptr), [el](const Frame& f, Clips& clips) {
    return clips.window(f.space, translate(local_box(el), f.org));
  }, [](const Element*, const auto&, bool) {}, scroller);
}

ElementBox element_box(const Element* el, const Document* doc) {
  using namespace paint_detail;
  return read_element_frame<ElementBox>(el, doc, [el](const Frame& f, Clips& clips) -> ElementBox {
    return {clips.window(f.space, translate(local_box(el), f.org)), clips.window(f.space, translate(padding_local(el), f.org)),
            clips.at(f.clip).rect, f.space != 0};
  });
}

ElementSpace element_space(const Element* el, const Document* doc) {
  using namespace paint_detail;
  return read_element_frame<ElementSpace>(el, doc, [](const Frame& f, Clips& clips) -> ElementSpace {
    const Space& sp = clips.space(f.space);
    if (!sp.inverse_ok) return {};
    ElementSpace result{sp.m, sp.inv, true};
    V2 origin = gfx::apply(sp.m, f.org);
    result.to_window.e = origin.x;
    result.to_window.f = origin.y;
    result.to_local.e -= f.org.x;
    result.to_local.f -= f.org.y;
    return result;
  });
}

namespace paint_detail {

bool marker_jump(Document* doc, Element* el, u32 axis, V2 pos, u64 now, f32* offset) {
  const PaintState* ps = doc->paint_state;
  if (IW_LIKELY(!ps || !ps->scroll_hooks.len) || axis > 1 || !el->style) return false;
  const ScrollHooks* hooks = ps->scroll_hooks.find(el);
  if (!hooks || hooks->press[axis] != ScrollbarMarkerPress::Jump || !hooks->markers[axis].len) return false;
  const Style* st = el->style;
  const ScrollbarStyle& bars = st->scrollbar ? *st->scrollbar : kDefaultBars;
  const PaintCache* pc = el->paint_cache;
  if (!(el->state & StateHover) && !(pc && (pc->scrollbar_until > now || pc->scrollbar_drag)) &&
      bars.show != ScrollbarShow::Always && bars.show != ScrollbarShow::Auto) return false;
  f32 scale = doc->scale > 0 ? doc->scale : 1;
  return read_element_frame<bool>(el, doc, [&](const Frame& f, Clips& clips) {
    const Space& sp = clips.space(f.space);
    if (!sp.inverse_ok || !(f.opacity > 0)) return false;
    V2 at = (f.space ? gfx::apply(sp.inv, pos) : pos) * scale;  // device px, as Painter::scrollbar snaps
    Rect pb = translate(padding_local(el), f.org);
    ScrollbarGeometry g = scrollbar_parts(el, pb, bars).axes[axis];
    Rect track = snap_rect(g.track, scale), thumb = snap_rect(g.thumb, scale);
    auto inside = [at](Rect r, f32 radius) {
      f32 k = min(radius, min(r.w(), r.h()) * 0.5f), rad[4] = {k, k, k, k};
      return !r.empty() && r.contains(at) && in_rounded(at, r, rad);
    };
    if (!inside(track, bars.track_radius * scale) || inside(thumb, bars.thumb_radius * scale)) return false;
    i64 n = (i64)(axis ? track.h() : track.w());
    i64 px = (i64)floorf(axis ? at.y - track.y0 : at.x - track.x0);
    f64 extent = marker_extent(el, pb, axis);
    Slice<const ScrollbarMarker> markers = hooks->markers[axis].slice();
    u32 i = marker_at(markers, n, px, extent, marker_min_px(scale), f.opacity);
    if (i >= markers.len) return false;
    const ScrollbarMarker& m = markers[i];
    f64 to = (f64)m.offset + (m.length > 0 ? (f64)m.length : 0.0) * 0.5 - (axis ? pb.h() : pb.w()) * 0.5;
    *offset = to == to ? (f32)to : 0;  // NaN: the start
    return true;
  });
}

bool rail_painters(const Element* el) {
  const PaintCache* pc = el ? el->paint_cache : nullptr;
  return pc && pc->scrolled && (pc->scrolled->hooks & kHookPainters);
}

void anchor_pointer(Document* doc, V2 pos) {
  if (!doc->root) return;
  PaintState& ps = state(doc);
  if (ps.anchored && (ps.keys[0] == pos || ps.keys[1] == pos)) return;
#ifdef IW_TEST_HIT_STORE
  IW_TEST_HIT_STORE();
#endif
  ps.keys[0] = ps.keys[1] = pos;
  ps.hits[0] = ps.hits[1] = {};
  ps.anchored = true;
}

static HitResult hit_walk(Document* doc, PaintState& ps, V2 pos, u64 now, HitResult* proof = nullptr) {
#ifdef IW_TEST_HIT_WALK
  IW_TEST_HIT_WALK();
#endif
  Clips clips = begin_walk(ps);
  HitTester h{clips, pos, {}, now ? now : ps.last_paint, doc->scale > 0 ? doc->scale : 1, doc->live_offset_moved, doc};
  ArenaScope scope(scratch());  // pending child slots live through nested walks
  Walker<HitTester> w{h, ps, clips};
  w.run(doc->root, viewport_frame(doc));
  if (h.cached) h.cached->finish();
  // The root covers the viewport, as CSS's root element does (its background paints the canvas):
  // a point no box covers hits it, even outside its own box.
  const Element* root = doc->root;
  if (!h.hit.el && !(root->state & StateInert) && renders(root) && root->style->pointer_events != PointerEvents::None &&
      root->style->visibility == Visibility::Visible && Rect{0, 0, doc->viewport.x, doc->viewport.y}.contains(pos))
    h.hit.el = doc->root;
  if (proof && h.cacheable) *proof = h.hit;
  return h.hit;
}

HitResult pointer_hit(Document* doc, V2 pos, V2 previous, u64 now) {
  IW_ZONE("hit test");
  if (!doc->root) return {};
  PaintState& ps = state(doc);
  bool first = ps.keys[0] == pos;
  if ((!first && ps.keys[1] != pos) || !ps.anchored) return hit_walk(doc, ps, pos, now);
#ifdef IW_TEST_HIT_CHECK
  IW_TEST_HIT_CHECK();
#endif
  if (!ps.hit_frame || ps.hit_frame != doc->frame || ps.hit_root != doc->root ||
      ps.full || ps.viewport != doc->viewport || ps.scale != doc->scale ||
      (doc->root->dirty & (DirtyLayout | DirtyLayoutBelow | DirtyPaint | DirtyPaintBelow)))
    return hit_walk(doc, ps, pos, now);
  u32 gen = style_generation();
  if (ps.hit_revision != dom_detail::hit_revision || ps.hit_style_gen != gen) {
    ps.hits[0] = ps.hits[1] = {};
    ps.hit_revision = dom_detail::hit_revision;
    ps.hit_style_gen = gen;
  }
  if (first && previous != pos && ps.keys[1] == pos) {
#ifdef IW_TEST_HIT_STORE
    IW_TEST_HIT_STORE();
#endif
    ps.keys[1] = previous;
  }
  HitResult& saved = ps.hits[first ? 0 : 1];
  if (saved.el) return saved;
#ifdef IW_TEST_HIT_STORE
  IW_TEST_HIT_STORE();
#endif
  return hit_walk(doc, ps, pos, now, &saved);
}
}  // namespace paint_detail

HitResult hit_test(Document* doc, V2 pos, u64 now) { return paint_detail::pointer_hit(doc, pos, pos, now); }

PaintStats paint(Document* doc, gpu::DrawList* dl, const PaintContext& ctx) {
  IW_ZONE("paint");
  // Scheduling reads from paint callbacks can see partially updated bounds. Discard
  // their cached result on every exit, including paints outside a runtime frame.
  struct InvalidateOnExit {
    Document* doc;
    ~InvalidateOnExit() { anim_scrollbar_prune(doc); doc->anim_deadline_valid = false; }
  } invalidate_on_exit{doc};
  doc->anim_deadline_valid = false;
  using namespace paint_detail;
  PaintStats st;
  dl->reset();
  dl->clear = ctx.clear;
  Element* root = doc->root;
  if (!root) return st;
  PaintState& ps = state(doc);
  bool same_tree = ps.hit_frame && ps.hit_root == root && ps.hit_revision == dom_detail::hit_revision;
  ps.hit_frame = 0;  // no cache lookup while paint data is being updated
  ps.hit_revision = dom_detail::hit_revision;
  bool timed = ctx.stage_times;
  u64 t0 = timed ? time_ns() : 0;
  u64 now = ctx.now ? ctx.now : timed ? t0 : time_ns();
  ps.last_paint = now;
  ps.default_thumb = ctx.scrollbar;
  f32 s = doc->scale > 0 ? doc->scale : 1;
  bool full = ps.full || !(ps.viewport == doc->viewport) || ps.scale != s;
  ps.viewport = doc->viewport;
  ps.scale = s;

  // Overlay scrollbars whose time ran out repaint (hidden now).
  for (u32 i = 0; i < ps.timers.len;) {
    ScrollbarTimer t = ps.timers[i];
    PaintCache* pc = t.el->paint_cache;
    const Style* s = t.el->style;
    const ScrollbarStyle& bars = s && s->scrollbar ? *s->scrollbar : kDefaultBars;
    if (pc && pc->scrollbar_until > now && s && timed_bars(bars) && scrollbar_axes(t.el)) {
      ps.timers[i++].at = pc->scrollbar_until;  // scrollbar_show may have moved it
      continue;
    }
    if (pc) pc->scrollbar_until = 0, pc->bars_timed = 0;
    mark_dirty(t.el, DirtyPaint);
    ps.timers.remove_swap(i);
  }
  st.wake_at = next_wake(ps);
  // Only an unchanged tree with no update or emit can carry its proofs through a frame.
  // Zero output damage alone does not establish that (offscreen updates, detached children).
  if (!same_tree || full || !root->paint_cache || ps.pending.len ||
      (root->dirty & (DirtyLayout | DirtyLayoutBelow | DirtyPaint | DirtyPaintBelow)))
    ps.hits[0] = ps.hits[1] = {};
  if (ps.full) ps.index_epoch++;  // paint_invalidate: child indexes rebuild too

  ps.damage.clear();
  ps.damage_old.clear();
  ps.scrolled = {};
  Clips clips = begin_walk(ps, s);
  Frame vf = viewport_frame(doc);
  if (root->style && (ps.full || !root->paint_cache || (root->dirty & (DirtyPaint | DirtyPaintBelow)))) {
    IW_ZONE("paint update");
    bool had_grid = ps.grid_ink_seen;
    if (ps.full) ps.grid_ink_seen = false;
    Updater u{ps, clips, ctx, ps.full};
    u.rows = transient_detail::row_pool(doc);
    doc->live_offset_moved = false;
    u.view = view_rect(doc->viewport);
    u.moves = ctx.move_pixels && !full;
    u.node(root, child_frame(vf, nullptr, root, clips), full);
    // Hidden/deferred children keep their paint caches. On reveal they need not be dirty.
    if (ps.full && had_grid && (u.hidden_subtree || u.deferred)) ps.grid_ink_seen = true;
    st.updated = u.updated;
    st.deferred = u.deferred;
  }
  ps.full = false;
  gpu::PixelMove move = {};
  RectI exact[4];
  u32 nexact = 0;
  if (ps.scrolled.el && !scroll_move(doc, ps, clips, ctx, s, &move, exact, &nexact)) {
    ps.damage.push(ps.scrolled.el->painted);
    ps.damage_old.push(1);
  }
  ps.scrolled = {};

  RectI vp = {0, 0, max(0, clamp_px(ceilf(doc->viewport.x * s))), max(0, clamp_px(ceilf(doc->viewport.y * s)))};
  RectI rects[gpu::kMaxDamageRects];
  u32 n = 0;
  if (full) {
    rects[n++] = vp;
  } else {
    ps.damage_px.clear();
    u64 total = (u64)ps.damage.len + ps.pending.len + nexact;
    IW_CHECK(total <= UINT32_MAX);
    RectI* w = ps.damage_px.push_uninit((u32)total);
    // Disable 4-rect vectorization (mostly shuffles); one-rect loop already holds each rect in one register.
#pragma clang loop vectorize(disable) interleave(disable)
    for (Rect r : ps.damage) *w++ = device_cover(r, s);
#pragma clang loop vectorize(disable) interleave(disable)
    for (Rect r : ps.pending) *w++ = device_cover(r, s);
    for (u32 i = 0; i < nexact; i++) *w++ = exact[i];
    n = gpu::merge_damage(ps.damage_px.slice(), vp, rects, gpu::kMaxDamageRects);
    i64 area = 0;
    for (u32 i = 0; i < n; i++) area += rects[i].area();
    // Past half the window culling saves little, and every rect costs the backend a pass.
    if (n && area * 2 >= vp.area()) {
      rects[0] = vp;
      n = 1;
      full = true;
    }
  }
  ps.pending.clear();
  if (timed) st.update_ms = ms_since(t0);
  if (n == 0 || vp.empty()) {
    ps.hit_frame = doc->frame;
    ps.hit_root = root;
    return st;
  }
  dl->damage.append(rects, n);
  if (!full) dl->move = move;
  st.moved_px = (u64)dl->move.rect.area();
  st.damage_rects = n;
  for (u32 i = 0; i < n; i++) st.damage_px += (u64)rects[i].area();
  st.full = full;

  u64 t1 = timed ? time_ns() : 0;
  clips = begin_walk(ps, s);
  Painter p{doc, ps, clips, dl, ctx, s, now, rects, n, {}};
  for (u32 i = 0; i < n; i++)
    p.damage_bounds = unite(p.damage_bounds, Rect{(f32)rects[i].x0 / s, (f32)rects[i].y0 / s, (f32)rects[i].x1 / s,
                                                  (f32)rects[i].y1 / s});
  {
    IW_ZONE("paint emit");
    if (root->style) {
      // Deferred subtrees can reveal a new grid during emission, after the update walk.
      if (ps.grid_ink_seen || (root->paint_cache && (root->paint_cache->flags & (kCacheStale | kCacheStaleBelow)))) {
        Walker<Painter, true> w{p, ps, clips};
        w.run(root, vf);
      } else {
        Walker<Painter> w{p, ps, clips};
        w.run(root, vf);
      }
    }
  }
  dl->clip = 0;
  st.visited = p.visited;
  st.updated += p.refreshed;
  st.quads = dl->quads.len;
  st.wake_at = next_wake(ps);
  if (timed) st.emit_ms = ms_since(t1);
  ps.hit_frame = doc->frame;
  ps.hit_root = root;
  return st;
}

void paint_invalidate(Document* doc) { paint_detail::state(doc).full = true; }

bool paint_stale(const Element* el) {
  for (; el; el = el->parent)
    if (el->paint_cache && (el->paint_cache->flags & paint_detail::kCacheStale)) return true;
  return false;
}

u16 paint_content_clip(gpu::DrawList* dl, Rect r, const f32 radius[4], u16* local_mask) {
  const gpu::Clip b = dl->clips[dl->clip];  // a copy: the push below may move the array
  gpu::Clip c;
  c.transform = b.transform;
  c.contour = b.contour;
  *local_mask = 0;
  f32 scaled[4];
  if (!gpu::is_identity(b.transform)) {
    const gfx::Xform& m = b.transform;
    if (m.b == 0 && m.c == 0 && m.a > 0 && m.a == m.d) {
      for (u32 i = 0; i < 4; i++) scaled[i] = radius[i] * m.a;
      radius = scaled;
    } else {
      gpu::Clip mask{};
      mask.rect = r;
      memcpy(mask.radius, radius, sizeof mask.radius);
      IW_CHECK(dl->clips.len < 0xFFFF);
      *local_mask = (u16)dl->clips.len;
      dl->clips.push(mask);
      radius = nullptr;
    }
    r = paint_detail::map_bounds(m, r);
  }
  paint_detail::clip_intersect(b.rect, dl->clip ? b.radius : nullptr, r, radius, &c.rect, c.radius);
  IW_CHECK(dl->clips.len < 0xFFFF);
  dl->clips.push(c);
  return (u16)(dl->clips.len - 1);
}

void paint_damage(Document* doc, Rect r) {
  if (!r.empty()) paint_detail::state(doc).pending.push(r);
}

namespace detail {
u32 g_scrollbar_hook_misuses = 0;
}

namespace paint_detail {
// Null when the call is a misuse that changes nothing (reported, the first one logged).
static ScrollHooks* scroll_hooks_for(Document* doc, Element* el, bool clearing, const char* api) {
  IW_CHECK(doc && el);
  PaintState& ps = state(doc);
  const char* why = nullptr;
  if (ps.painting_part) why = "called from a ScrollbarPainters callback (ignored): set hooks outside paint";
  else if (el->style && !is_scroll_container(el->style))
    why = "on an element that is not a scroll container (kept; they show once it scrolls): pass the "
          "overflow-auto or overflow-scroll element itself, not a wrapper";
  if (why && detail::g_scrollbar_hook_misuses++ == 0 && IW_DEBUG)
    log_info("ui: %s %s (later misuses are not logged)", api, why);
  if (ps.painting_part) return nullptr;
  if (clearing) return ps.scroll_hooks.find(el);
  return &ps.scroll_hooks.get_or_add(el);
}

static void scroll_hooks_changed(Document* doc, Element* el, ScrollHooks* hooks) {
  PaintState& ps = state(doc);
  if (!scroll_hook_bits(hooks)) ps.scroll_hooks.remove(el);
  // A change and a scroll can coincide: the old bands and parts must not move with the content.
  if (!el->painted.empty()) ps.pending.push(el->painted);
  mark_dirty(el, DirtyPaint);
}
}  // namespace paint_detail

void scrollbar_markers(Document* doc, Element* el, u32 axis, Slice<const ScrollbarMarker> markers,
                       ScrollbarMarkerPress press) {
  using namespace paint_detail;
  IW_CHECK(axis < 2 && markers.len < 0xFFFFFFFFu);
  ScrollHooks* hooks = scroll_hooks_for(doc, el, !markers.len, "scrollbar_markers");
  if (!hooks) return;
  Array<ScrollbarMarker>& to = hooks->markers[axis];
  to.clear();
  if (markers.len) to.append(markers.data, (u32)markers.len);
  else to.release();
  hooks->press[axis] = press;
  scroll_hooks_changed(doc, el, hooks);
}

void scrollbar_painters(Document* doc, Element* el, ScrollbarPainters painters) {
  using namespace paint_detail;
  bool clearing = !painters.track && !painters.thumb;
  ScrollHooks* hooks = scroll_hooks_for(doc, el, clearing, "scrollbar_painters");
  if (!hooks) return;
  hooks->painters = painters;
  scroll_hooks_changed(doc, el, hooks);
}

namespace paint_detail {
u32 popup_slots(const Element* el, bool full) {
#ifdef IW_TEST_POPUP_VISIT
  IW_TEST_POPUP_VISIT();
#endif
  if (!el->style) return 0;
  const PaintCache* pc = el->paint_cache;
  u32 n = pc ? 0 : 1;
  if (!renders(el)) return n;
  full |= !pc || (pc->flags & (kCacheStaleAll | kCacheStaleBelow));
  if (full) {
    for (const Element* c = el->first; c; c = c->next) n += popup_slots(c, true);
  } else {
    for (const Element* c = el->dirty_first; c; c = c->dirty_next)
      if (c->dirty & (DirtyPaint | DirtyPaintBelow)) n += popup_slots(c, false);
  }
  return n;
}

void reserve_menu_slots(Document* doc, u32 needed) {
  PaintState& ps = state(doc);
  PaintCaches& caches = ps.caches;
  u32 available = caches.remaining;
  for (auto* p = caches.free; available < needed && p; p = p->next) ++available;
  while (available < needed) {
    if (!caches.capacity) ps.compact_caches = true;
    caches.grow(64);
    available += 64;
  }
}

void release_menu_spare(PaintState* ps) {
  heap_delete(ps->spare_scroll);
  ps->spare_scroll = nullptr;
}
}  // namespace paint_detail

void paint_prepare_menu(Document* doc, u32 live_elements) {
  using namespace paint_detail;
  PaintState& ps = state(doc);
  if (!ps.caches.capacity) reserve_menu_slots(doc, 64);
  if (live_elements <= ps.caches.capacity || !transient_detail::menu_leased(doc)) return;
  // The host count is only a fast proof that everything fits, never a reservation size.
  // Closed menus have no popup refs. An open menu owns its content and portal wrappers,
  // not its DOM siblings; count common ancestors only once for simultaneous opens.
  const auto& popups = doc->transient_labels->popups;
  u32 needed = 0;
  for (u32 i = 0; i < popups.len; ++i) {
    const Element* root = popups[i].get();
    if (!root) continue;
    u32 path = 0;
    bool visible = true;
    for (const Element* p = root->parent; p; p = p->parent) {
      if (!renders(p)) { visible = false; path = 0; }
      if (!p->style || p->paint_cache) continue;
      bool shared = false;
      for (u32 j = 0; j < i && !shared; ++j)
        for (const Element* q = popups[j].get(); q; q = q->parent)
          if (q == p) { shared = true; break; }
      if (!shared) ++path;
    }
    needed += path + (visible ? popup_slots(root, ps.full) : 0);
  }
  if (needed) reserve_menu_slots(doc, needed);
}

bool paint_damage_pending(const Document* doc) {
  const PaintState* ps = doc->paint_state;
  return ps && (ps->full || ps->pending.len);
}

void paint_release(Document* doc, Element* el) {
  PaintState* ps = doc->paint_state;
  PaintCache* pc = el->paint_cache;
  if (ps) ps->hit_frame = 0;  // including removal before the element ever acquired paint data
  if (ps && ps->scroll_hooks.len) ps->scroll_hooks.remove(el);
  if (!ps || !pc) return;
  if (!el->painted.empty()) ps->pending.push(el->painted);
  if (!pc->esc_painted.empty()) ps->pending.push(pc->esc_painted);
  if (auto* rows = transient_detail::rows_releasing(doc, el);
      rows && pc->scrolled && !pc->scrolled->has_parts && rows->offer_scroll(pc->scrolled))
    pc->scrolled = nullptr;
  paint_detail::cache_parts_free(pc, transient_detail::menu_leased(doc) ? &ps->spare_scroll : nullptr);
  // Its parent's index holds it: invalidate that one, or every index when it was detached first
  // (the old parent is unknown and may get a new child in its place before the next paint).
  if (el->parent) {
    PaintCache* parent = el->parent->paint_cache;
    paint_detail::index_invalidate(parent);
    if (parent && parent->index && parent->index->group_slots) parent->index->group_slots->valid = false;
  } else if (el != doc->root) ps->index_epoch++;
  for (u32 i = 0; i < ps->timers.len;) {
    if (ps->timers[i].el == el) ps->timers.remove_swap(i);
    else i++;
  }
  ps->caches.put(pc);
  el->paint_cache = nullptr;
  el->painted = {};
}

void paint_style_updated(Element* el) {
  dom_detail::hit_revision++;
  paint_detail::index_invalidate(el->paint_cache);
}

void paint_shutdown(Document* doc) {
  PaintState* ps = doc->paint_state;
  if (!ps) return;
  // Pre-order walk without recursion.
  for (Element* el = doc->root; el;) {
    if (el->paint_cache) paint_detail::cache_parts_free(el->paint_cache, nullptr);
    el->paint_cache = nullptr;
    if (el->first) {
      el = el->first;
      continue;
    }
    while (el && !el->next) el = el->parent;
    if (el) el = el->next;
  }
  heap_delete(ps->spare_scroll);
  heap_delete(ps->scroll_hits);
  heap_delete(ps);
  doc->paint_state = nullptr;
}

}  // namespace iw::ui
