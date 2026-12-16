#pragma once
// Private draw storage. A block can recycle the buffers when a paragraph leaves the painted range.
#include "text/text_layout.h"

namespace iw::ui {

// A repaint can emit several text passes. They share the atlas frame stamp; only a subsequent
// frame can confirm a smaller working set. Zero is reserved for "no partial repaint".
inline bool transient_positioned_damage(u64& stamp, u64 frame) {
  if (stamp && stamp != frame) return false;
  stamp = frame;
  return true;
}

struct PositionedGlyphCache {
  // Array's eight-slot minimum would put a steady one-glyph row on the reclaim queue at birth.
  // Start unknown-size cache buffers in proportion to demand; ordinary geometric growth follows.
  template<class T> static void append(Array<T>& a, T value) {
    if (a.len == a.cap && a.cap < 8) a.reserve(a.cap ? 2 * a.cap : 1);
    a.push(value);
  }
  static constexpr u16 kColorEntry = 0x8000;  // Entry::height: a color glyph (texels in the color atlas)
  static constexpr u32 kColorPlot = 0x80000000;  // Plots: a plot of the color atlas
  struct Entry {
    f32 x0, x1, dy;
    i16 oy;
    u16 height, u0, v0, u1, v1;
  };
  struct Texel { u16 u, v; };
  struct Plots {
    u32 first = UINT32_MAX;
    Array<u32> more;
    void clear() { first = UINT32_MAX; more.clear(); }
    bool add(u32 plot, bool grow = true) {
      if (first == UINT32_MAX) first = plot;
      if (plot == first) return true;
      for (u32 p : more) if (p == plot) return true;
      if (!grow && more.len == more.cap) return false;
      append(more, plot);
      return true;
    }
    static void stamp_color(text::GlyphAtlas* a, u32 p) {
#ifdef IW_TEST_COLOR_PLOT_CHECK
      IW_TEST_COLOR_PLOT_CHECK();
#endif
      if (p & kColorPlot) {
        a->color->atlas.plots[p & ~kColorPlot].used = a->frame;
        if (!a->color->atlas.texture) a->redraw = true;
      } else {
        a->plots[p].used = a->frame;
      }
    }
    template<bool Color = true>
    void touch(text::GlyphAtlas* a) const {
      if constexpr (Color) {
        if (first != UINT32_MAX) stamp_color(a, first);
        for (u32 p : more) stamp_color(a, p);
      } else {
        if (first != UINT32_MAX) {
          IW_ASSERT(!(first & kColorPlot));
          a->plots[first].used = a->frame;
        }
        for (u32 p : more) {
          IW_ASSERT(!(p & kColorPlot));
          a->plots[p].used = a->frame;
        }
      }
    }
  };
  Array<Entry> entries;
  Array<u32> ends;  // no allocation for a single line
  Plots plots;
  // Coverage correction changes the bitmap's bytes and atlas position, not its metrics or size.
  // Two paint passes share all geometry. Only the second bucket needs these extra texel origins.
  struct Alternate {
    Array<Texel> texels;
    Plots plots;
    u32 tint = UINT32_MAX;
    bool recent = false;
  };
  Alternate* alt = nullptr;
  u32 tint = 0;
  bool color = false;  // entries include color glyphs
  bool obsolete = false;  // an uncached draw superseded the old contents; they can go on reclaim
  bool borrowed = false;  // no buffer growth in the new owner's first logical frame
  u64 atlas = 0;
  u32 epoch = 0, first = 0;
  f32 x = 0, scale = 0, left = 0, right = 0;
  u64 partial_frame = 0;
  u64 used_frame = 0;  // last logical frame that actually used or filled this run
  text::GlyphAtlas* owner = nullptr;
  PositionedGlyphCache *prev = nullptr, *next = nullptr;
  u64 due = 0;  // 0: ordinary list, otherwise the final frame of the retention interval
  f32 probe_x = 0;  // admission probe for a new origin while this storage exists
  u32 probe_frame = 0;

  ~PositionedGlyphCache() { unlink(); heap_delete(alt); }
  void begin_primary(u32 bucket) {
    tint = bucket;
    color = false;
    entries.clear();
    ends.clear();
    plots.clear();
  }
  usize buffers(bool capacity) const {
    auto size = [capacity](const auto& a) { return (capacity ? a.cap : a.len) * sizeof(*a.data); };
    return size(entries) + size(ends) + size(plots.more) + (alt ? size(alt->texels) + size(alt->plots.more) : 0);
  }
  usize bytes() const { return sizeof(*this) + (alt ? sizeof(*alt) : 0) + buffers(true); }
  // Colors: entries may be color glyphs, drawn as images in white at the text's alpha.
  template<bool Other, bool Colors = false>
  void copy(gpu::Quad* out, u32 from, u32 to, f32 by, Color color, u16 clip) const {
    for (u32 i = from; i < to; i++, out++) {
      const auto& q = entries[i];
      f32 y = (by + q.dy) + q.oy;
      u16 height = Colors ? (u16)(q.height & ~kColorEntry) : q.height;
      *out = {.x0 = q.x0, .y0 = y, .x1 = q.x1, .y1 = y + height, .u0 = q.u0, .v0 = q.v0,
              .u1 = q.u1, .v1 = q.v1, .color = color, .clip = clip, .kind = gpu::QuadGlyph};
      if constexpr (Colors) if (q.height & kColorEntry) {
        out->kind = gpu::QuadImage;
        out->color = {255, 255, 255, color.a};
      }
      if constexpr (Other) {
        Texel uv = alt->texels[i];
        out->u0 = uv.u;
        out->v0 = uv.v;
        out->u1 = (u16)(uv.u + (q.u1 - q.u0));
        out->v1 = (u16)(uv.v + (q.v1 - q.v0));
      }
    }
  }
  void unlink() {
    if (!owner) return;
    auto& l = owner->positioned[due != 0];
    if (prev) prev->next = next; else l.head = next;
    if (next) next->prev = prev; else l.tail = prev;
    owner = nullptr;
    prev = next = nullptr;
    due = 0;
  }
  // A recorded run restarts the interval: storage refilled every few frames (a recycled row's
  // changing labels) is in use, and trimming it would regrow it whenever a longer label returns.
  void track(text::GlyphAtlas& a, bool oversized, bool recorded = false) {
    u64 deadline = oversized ? a.paint_frame + a.paint_finished + 119 : 0;
    if (owner == &a && (due != 0) == oversized && (!recorded || due == deadline)) return;
    unlink();
    owner = &a;
    due = deadline;
    auto& l = a.positioned[oversized];
    prev = l.tail;
    if (prev) prev->next = this; else l.head = this;
    l.tail = this;
  }
  void observe(text::GlyphAtlas& a, bool recorded = false) {
    obsolete = false;
    track(a, buffers(true) > 2 * buffers(false), recorded);
  }
  void observe_miss(text::GlyphAtlas& a, u32 quads) {
    obsolete = true;
    track(a, buffers(true) > 2ull * quads * sizeof(Entry));
  }
  void clear_contents() {
    obsolete = false;
    used_frame = 0;
    borrowed = false;
    atlas = partial_frame = 0;
    begin_primary(0);
    if (alt) {
      alt->tint = UINT32_MAX;
      alt->recent = false;
      alt->texels.clear();
      alt->plots.clear();
    }
  }
  void invalidate() {
    if (!atlas) return;
    clear_contents();
    if (owner) observe(*owner);
  }
  // Storage for another layout (text::internal::RowRecycler): no contents, origin, probe or atlas
  // list, the capacities kept.
  void park() {
    unlink();
    clear_contents();
    epoch = first = 0;
    x = scale = left = right = probe_x = 0;
    probe_frame = 0;
  }
  template<class F> void each_buffer(F&& f) {
    f(entries.data, (usize)entries.cap * sizeof(Entry));
    f(ends.data, (usize)ends.cap * sizeof(u32));
    f(plots.more.data, (usize)plots.more.cap * sizeof(u32));
    if (alt) {
      f(alt->texels.data, (usize)alt->texels.cap * sizeof(Texel));
      f(alt->plots.more.data, (usize)alt->plots.more.cap * sizeof(u32));
    }
  }
  void reclaim() {
    // Plot eviction invalidates other layouts lazily, without walking this list on every eviction.
    if (obsolete || (owner && (atlas != owner->identity || epoch != owner->epoch))) clear_contents();
    auto shrink = [](auto& a) {
      u64 target = a.len + ((u64)a.len + 3) / 4;
      if (target < a.cap) a.set_capacity((u32)target);
    };
    shrink(entries);
    shrink(ends);
    shrink(plots.more);
    if (alt) { shrink(alt->texels); shrink(alt->plots.more); }
  }
};

// Deadlines are ordered by the frame in which a cache became oversized. Healthy warm draws
// need no observation; frames with no deadlines due check only the queue head.
inline void finish_positioned_frame(text::GlyphAtlas& a) {
  a.paint_finished = true;
  while (auto* c = a.positioned[1].head) {
    if (c->due > a.paint_frame) break;
    c->reclaim();
    c->track(a, false);
  }
}

inline void trim_positioned_glyphs(text::GlyphAtlas& a) {
  for (auto* c = a.positioned[0].head; c; c = c->next) c->reclaim();
  while (auto* c = a.positioned[1].head) {
    c->reclaim();
    c->track(a, false);
  }
}

// Retry the raster pass without advancing logical time or requesting another frame.
inline void restart_atlas_pass(text::GlyphAtlas& a) { a.frame++; a.redraw = false; }

// TextLayout::positioned holds the cache pointer (even), or before one is admitted, the probe of
// the last uncached plain draw: x bits in the high word, logical frame in bits 1..31, bit 0 set.
// One-shot text therefore needs neither an allocation nor bytes of its own.
constexpr u32 kProbeFrameMask = 0x7FFFFFFF;

inline PositionedGlyphCache* positioned_cache(const TextLayout* t) {
  return t->positioned & 1 ? nullptr : (PositionedGlyphCache*)(usize)t->positioned;
}

struct PositionedProbe { f32 x = 0; u32 frame = 0; };  // frame 0: none

inline PositionedProbe positioned_probe(const TextLayout* t) {
  if (PositionedGlyphCache* c = positioned_cache(t)) return {c->probe_x, c->probe_frame};
  if (!(t->positioned & 1)) return {};
  return {__builtin_bit_cast(f32, (u32)(t->positioned >> 32)), (u32)(t->positioned >> 1) & kProbeFrameMask};
}

inline void set_positioned_probe(const TextLayout* t, f32 x, u32 frame) {
  frame &= kProbeFrameMask;
  if (PositionedGlyphCache* c = positioned_cache(t)) {
    c->probe_x = x;
    c->probe_frame = frame;
    return;
  }
  u64 next = frame ? (u64)__builtin_bit_cast(u32, x) << 32 | (u64)frame << 1 | 1 : 0;
  if (t->positioned == next) return;
#ifdef IW_TEST_POSITIONED_PROBE_WRITE
  IW_TEST_POSITIONED_PROBE_WRITE();
#endif
  t->positioned = next;
}

// Text, shaping or line geometry changed: nothing positioned so far can replay.
inline void invalidate_positioned(const TextLayout* t) {
  u64 v = t->positioned;
  if (!v) return;
  if (v & 1) {
    t->positioned = 0;
  } else {
    auto* c = (PositionedGlyphCache*)(usize)v;
    c->probe_x = 0;
    c->probe_frame = 0;
    c->invalidate();
  }
}

inline void discard_positioned(TextLayout* t) {
  heap_delete(positioned_cache(t));
  t->positioned = 0;
}

}  // namespace iw::ui
