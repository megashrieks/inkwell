#include "text/glyph_atlas.h"
#include "text/internal/color_glyph_page.h"
#include "text/internal/color_tables.h"
#include "text/internal/glyph_mask.h"
#include "text/internal/sbix_png.h"
#include "text/positioned_glyph_cache.h"

namespace iw::text {

namespace {

// Each glyph takes one extra column and row (its right and bottom border). The texels left of and
// above a glyph belong to a neighbor's border or to unused space, never to ink, so all four sides
// are zeroed: linear filtering never mixes neighbors, even when texels are reused. A plot's last
// row and column are never ink either (the border fits inside the plot), so zeroing across a plot
// edge only touches borders or unused texels.
constexpr i32 kPad = 1;
constexpr i32 kMaxPlot = 512;

using Plot = GlyphAtlas::Plot;

// A layout can outlive its atlas, including destruction and reinitialization at the same address.
u64 next_atlas_identity() {
  static u64 identity;
  return __atomic_add_fetch(&identity, u64(1), __ATOMIC_RELAXED);
}

// Top row for a w x h rect whose left edge is at node i of a plot, or -1 when it does not fit.
i32 fit(const Plot& p, i32 side, u32 i, i32 w, i32 h) {
  if (p.skyline[i].x + w > side) return -1;
  i32 y = 0;
  for (i32 left = w; left > 0; i++) {
    IW_ASSERT(i < p.skyline.len);  // the segments cover every column
    y = max(y, p.skyline[i].y);
    if (y + h > side) return -1;
    left -= p.skyline[i].w;
  }
  return y;
}

// Bottom-left heuristic: the position with the lowest bottom edge, then the narrowest segment.
bool pack(Plot& p, i32 side, i32 w, i32 h, i32* out_x, i32* out_y) {
  u32 best = ~0u;
  i32 best_y = 0, best_bottom = 0, best_w = 0;
  for (u32 i = 0; i < p.skyline.len; i++) {
    i32 y = fit(p, side, i, w, h);
    if (y < 0) continue;
    if (best == ~0u || y + h < best_bottom || (y + h == best_bottom && p.skyline[i].w < best_w)) {
      best = i;
      best_y = y;
      best_bottom = y + h;
      best_w = p.skyline[i].w;
    }
  }
  if (best == ~0u) return false;
  i32 x = p.skyline[best].x;
  p.skyline.insert(best, {x, best_y + h, w});
  // Segments under the new one shrink or disappear.
  for (u32 i = best + 1; i < p.skyline.len;) {
    GlyphAtlas::Node& n = p.skyline[i];
    i32 cut = x + w - n.x;
    if (cut <= 0) break;
    if (cut < n.w) {
      n.x += cut;
      n.w -= cut;
      break;
    }
    p.skyline.remove(i);
  }
  // Equal neighbors merge (the rest of the skyline is already merged).
  if (best + 1 < p.skyline.len && p.skyline[best + 1].y == p.skyline[best].y) {
    p.skyline[best].w += p.skyline[best + 1].w;
    p.skyline.remove(best + 1);
  }
  if (best > 0 && p.skyline[best - 1].y == p.skyline[best].y) {
    p.skyline[best - 1].w += p.skyline[best].w;
    p.skyline.remove(best);
  }
  *out_x = x;
  *out_y = best_y;
  return true;
}

// Zeroes the texel ring around the rect at (x, y, w, h). x + w and y + h are inside the atlas.
void zero_ring(GlyphAtlas& a, i32 x, i32 y, i32 w, i32 h) {
  usize s = (usize)a.size, t = a.texel_bytes;
  i32 x0 = max(x - 1, 0), x1 = x + w + 1;
  if (y > 0) memset(a.pixels + ((usize)(y - 1) * s + (usize)x0) * t, 0, (usize)(x1 - x0) * t);
  memset(a.pixels + ((usize)(y + h) * s + (usize)x0) * t, 0, (usize)(x1 - x0) * t);
  for (i32 r = y; r < y + h; r++) {
    u8* row = a.pixels + (usize)r * s * t;
    if (x > 0) memset(row + (usize)(x - 1) * t, 0, t);
    memset(row + (usize)(x + w) * t, 0, t);
  }
}

IW_INLINE u32 plot_of(const GlyphAtlas& a, i32 x, i32 y) {
  return ((u32)y >> a.plot_shift) * a.grid + ((u32)x >> a.plot_shift);
}

bool plot_in_use(const GlyphAtlas& a, u32 i) {
  i32 px = (i32)(i % a.grid), py = (i32)(i / a.grid);
  return ((px + 1) << a.plot_shift) <= a.size && ((py + 1) << a.plot_shift) <= a.size;
}

void reset_plot(GlyphAtlas& a, Plot& p) {
  p.skyline.clear();
  p.skyline.push({0, 0, a.plot});
  p.keys.clear();
}

bool try_plot(GlyphAtlas& a, u32 i, i32 w, i32 h, i32* x, i32* y) {
  Plot& p = a.plots[i];
  i32 px, py;
  if (!pack(p, a.plot, w, h, &px, &py)) return false;
  *x = (i32)((i % a.grid) << a.plot_shift) + px;
  *y = (i32)((i / a.grid) << a.plot_shift) + py;
  a.current = i;
  p.used = a.frame;
  return true;
}

void grow(GlyphAtlas& a) {
  i32 ns = a.size * 2;
  usize t = a.texel_bytes;
  u8* np = (u8*)heap_alloc_zero((usize)ns * (usize)ns * t);
  for (i32 y = 0; y < a.size; y++)
    memcpy(np + (usize)y * (usize)ns * t, a.pixels + (usize)y * (usize)a.size * t, (usize)a.size * t);
  heap_free(a.pixels);
  a.pixels = np;
  a.size = ns;
  a.grows++;
  a.redraw = true;  // the texture is recreated at the next upload: quads built so far name the old one
  for (u32 i = 0; i < a.plots.len; i++)
    if (plot_in_use(a, i) && a.plots[i].skyline.empty()) reset_plot(a, a.plots[i]);
}

void evict(GlyphAtlas& a, u32 i) {
  Plot& p = a.plots[i];
  for (u64 key : p.keys) a.glyphs.remove(key);
  reset_plot(a, p);
  if (++a.epoch == 0) a.identity = next_atlas_identity();
  a.evictions++;
}

// Room for a w x h rect (border included): the current plot, any plot in use, new plots from
// growth, then the least recently used plot after evicting it.
bool find_space(GlyphAtlas& a, i32 w, i32 h, i32* x, i32* y) {
  if (w <= 0 || h <= 0 || w > a.plot || h > a.plot) return false;
  if (try_plot(a, a.current, w, h, x, y)) return true;
  for (u32 i = 0; i < a.plots.len; i++)
    if (i != a.current && plot_in_use(a, i) && try_plot(a, i, w, h, x, y)) return true;
  while (a.size < a.max_size) {
    i32 old = a.size;
    grow(a);
    for (u32 i = 0; i < a.plots.len; i++) {
      i32 px = (i32)(i % a.grid) << a.plot_shift, py = (i32)(i / a.grid) << a.plot_shift;
      if (plot_in_use(a, i) && (px >= old || py >= old) && try_plot(a, i, w, h, x, y)) return true;
    }
  }
  u32 lru = ~0u;
  for (u32 i = 0; i < a.plots.len; i++)
    if (plot_in_use(a, i) && (lru == ~0u || a.plots[i].used < a.plots[lru].used)) lru = i;
  if (a.plots[lru].used == a.frame) a.redraw = true;  // the frame being built used it
  evict(a, lru);
  return try_plot(a, lru, w, h, x, y);
}

// Finds room for a w x h rect (w, h > 0), zeroes its border and marks it dirty.
bool place(GlyphAtlas& a, i32 w, i32 h, i32* x, i32* y) {
  if (w <= 0 || h <= 0 || w > a.plot - kPad || h > a.plot - kPad) return false;
  if (!find_space(a, w + kPad, h + kPad, x, y)) return false;
  zero_ring(a, *x, *y, w, h);
  RectI r = {max(*x - 1, 0), max(*y - 1, 0), *x + w + 1, *y + h + 1};
  a.dirty = unite(a.dirty, r);
  a.used = unite(a.used, r);
  return true;
}

// Color glyphs are drawn as linearly filtered image quads without half-texel UV clamping, so each
// glyph reserves a dedicated 1-texel border on all four sides (w + 2 x h + 2) whose edges and
// corners replicate the glyph's edge texels after baking.
bool place_color(GlyphAtlas& a, i32 w, i32 h, i32* x, i32* y) {
  i32 bx, by;
  if (!find_space(a, w + 2, h + 2, &bx, &by)) return false;
  *x = bx + 1;
  *y = by + 1;
  RectI r = {bx, by, bx + w + 2, by + h + 2};
  a.dirty = unite(a.dirty, r);
  a.used = unite(a.used, r);
  return true;
}

void clamp_color_border(GlyphAtlas& a, i32 x, i32 y, i32 w, i32 h) {
  usize stride = (usize)a.size * 4;
  u8* top = a.pixels + (usize)(y - 1) * stride + (usize)(x - 1) * 4;
  for (i32 row = 0; row < h; row++) {
    u8* dst = top + (usize)(row + 1) * stride;
    memcpy(dst, dst + 4, 4);
    memcpy(dst + (usize)(w + 1) * 4, dst + (usize)w * 4, 4);
  }
  memcpy(top, top + stride, (usize)(w + 2) * 4);
  memcpy(top + (usize)(h + 1) * stride, top + (usize)h * stride, (usize)(w + 2) * 4);
}

u32 verb_points(gfx::Verb v) {
  return v == gfx::Verb::Move || v == gfx::Verb::Line ? 1 : v == gfx::Verb::Quad ? 2 : v == gfx::Verb::Cubic ? 3 : 0;
}

// Synthetic bold: moves every point of every contour outward along the bisector of its edges, so
// each edge moves by delta (font units), like FreeType's FT_Outline_EmboldenXY. The orientation of
// the whole outline picks the outward side, so counters (contours of the other direction) shrink.
void embolden(gfx::Path* path, f32 delta) {
  Array<V2>& pts = path->points;
  if (pts.len < 3) return;
  ArenaScope scope(scratch());
  u32* starts = arena_array<u32>(scratch(), path->verbs.len + 1);
  u32 contours = 0, at = 0;
  for (gfx::Verb v : path->verbs) {
    if (v == gfx::Verb::Move) starts[contours++] = at;
    at += verb_points(v);
  }
  starts[contours] = at;
  f32 area = 0;
  for (u32 c = 0; c < contours; c++) {
    for (u32 i = starts[c]; i < starts[c + 1]; i++) {
      V2 p = pts[i], q = pts[i + 1 < starts[c + 1] ? i + 1 : starts[c]];
      area += p.x * q.y - q.x * p.y;
    }
  }
  f32 side = area > 0 ? 1.0f : -1.0f;  // counterclockwise (y up): the outside is on the right
  V2* out = arena_array<V2>(scratch(), pts.len);
  for (u32 c = 0; c < contours; c++) {
    u32 from = starts[c], n = starts[c + 1] - from;
    if (!n) continue;
    // Walk maximal runs of coincident vertices in O(n): every point in a run shares the same
    // nearest distinct neighbors.
    u32 start = 0;
    if (pts[from] == pts[from + n - 1]) {
      start = 1;
      while (start < n && pts[from + start] == pts[from]) {
#ifdef IW_TEST_EMBOLDEN_STEP
        IW_TEST_EMBOLDEN_STEP();
#endif
        start++;
      }
      if (start == n) {
        memcpy(out + from, pts.data + from, n * sizeof(V2));
        continue;
      }
    }
    V2 prev = pts[from + (start ? start - 1 : n - 1)];
    for (u32 done = 0; done < n;) {
      u32 run = done;
      u32 idx = start + done;
      if (idx >= n) idx -= n;
      V2 p = pts[from + idx];
      done++;
      while (done < n) {
#ifdef IW_TEST_EMBOLDEN_STEP
        IW_TEST_EMBOLDEN_STEP();
#endif
        u32 next_idx = start + done;
        if (next_idx >= n) next_idx -= n;
        if (!(pts[from + next_idx] == p)) break;
        done++;
      }
      u32 next_idx = start + (done < n ? done : 0);
      if (next_idx >= n) next_idx -= n;
      V2 next = pts[from + next_idx];
      V2 d1 = p - prev, d2 = next - p;
      f32 l1 = length(d1), l2 = length(d2);
      V2 moved = p;
      if (l1 != 0 && l2 != 0) {
        d1 = d1 / l1;
        d2 = d2 / l2;
        V2 n1 = {d1.y * side, -d1.x * side}, n2 = {d2.y * side, -d2.x * side};
        f32 k = max(1 + dot(n1, n2), 0.25f);  // limits the miter at sharp corners
        moved = p + (n1 + n2) * (delta / k);
      }
      for (u32 k = run; k < done; k++) {
#ifdef IW_TEST_EMBOLDEN_STEP
        IW_TEST_EMBOLDEN_STEP();
#endif
        u32 dst = start + k;
        if (dst >= n) dst -= n;
        out[from + dst] = moved;
      }
      prev = p;
    }
  }
  memcpy((void*)pts.data, out, pts.len * sizeof(V2));
}

f32 srgb_to_linear(f32 x) { return x <= 0.04045f ? x / 12.92f : powf((x + 0.055f) / 1.055f, 2.4f); }
f32 linear_to_srgb(f32 x) { return x <= 0.0031308f ? x * 12.92f : 1.055f * powf(x, 1 / 2.4f) - 0.055f; }

// text_luminance_bucket without a power per call (it ran on every text_draw): each channel's linear
// value from a table, and the bucket from the linear luminances where it steps up (bucket_of in
// tools/gen_lum_tables.py, which computes both in double precision, each value the nearest float).
#include "lum_tables.inc"

}  // namespace

u32 text_luminance_bucket(Color c) {
  f32 lin = 0.2126f * kLumLin[c.r] + 0.7152f * kLumLin[c.g] + 0.0722f * kLumLin[c.b];
  u32 n = 0;
  for (u32 k = 1; k < 8; k++) n += lin >= kLumEdge[k];
  return n;
}

// SkTMaskGamma_build_correcting_lut with contrast 1 and the sRGB transfer for source and
// destination: the destination is guessed as the perceptual inverse of the text luminance.
const u8* atlas_gamma_table(u32 bucket) {
  static u8 tables[8][256];
  static bool ready = false;
  if (!ready) {
    for (u32 b = 0; b < 8; b++) {
      f32 src = (f32)(b << 5 | b << 2 | b >> 1) / 255.0f;  // bucket to byte, bits replicated
      f32 dst = 1 - src, lin_src = srgb_to_linear(src), lin_dst = srgb_to_linear(dst);
      f32 contrast = 1.0f * lin_dst;  // the contrast boost fades as the text gets lighter
      for (u32 i = 0; i < 256; i++) {
        f32 a = (f32)i / 255.0f;
        f32 srca = a + (1 - a) * contrast * a;
        f32 v = srca;
        if (fabsf(src - dst) >= 1.0f / 256) {
          f32 out = linear_to_srgb(lin_src * srca + (1 - srca) * lin_dst);
          v = (out - dst) / (src - dst);
        }
        tables[b][i] = (u8)(clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
      }
    }
    ready = true;
  }
  return tables[bucket & 7];
}

void atlas_init(GlyphAtlas* a, i32 size, i32 max_size, u32 texel_bytes) {
  IW_ASSERT(!a->pixels && size >= 16 && size <= 32768 && (size & (size - 1)) == 0);
  IW_ASSERT(texel_bytes == 1 || texel_bytes == 4);
  a->texel_bytes = texel_bytes;
  if (max_size < size) max_size = size;
  IW_ASSERT((max_size & (max_size - 1)) == 0);
  a->size = size;
  a->max_size = max_size;
  a->identity = next_atlas_identity();
  a->plot = min(size, kMaxPlot);
  a->plot_shift = (u32)__builtin_ctz((u32)a->plot);
  a->grid = (u32)(max_size / a->plot);
  a->pixels = (u8*)heap_alloc_zero((usize)size * (usize)size * texel_bytes);  // matches the zeroed GPU texture
  a->plots.resize(a->grid * a->grid);
  for (u32 i = 0; i < a->plots.len; i++)
    if (plot_in_use(*a, i)) reset_plot(*a, a->plots[i]);
  a->glyphs.reserve(512);
}

void atlas_destroy(GlyphAtlas* a) {
  if (a->color) {
    atlas_destroy(&a->color->atlas);
    heap_delete(a->color);
  }
  heap_free(a->pixels);
  a->~GlyphAtlas();
  IW_NEW(a) GlyphAtlas();
}

GlyphAtlas::~GlyphAtlas() {
  for (auto& list : positioned) while (auto* c = list.head) {
    c->unlink();
    c->invalidate();
  }
}

void atlas_clear(GlyphAtlas* a) {
  for (u32 i = 0; i < a->plots.len; i++)
    if (plot_in_use(*a, i)) reset_plot(*a, a->plots[i]);
  a->current = 0;
  a->glyphs.clear();
  a->clears++;
  if (ColorAtlas* c = a->color) {
    atlas_clear(&c->atlas);
    c->foreground.clear();
  }
  if (++a->epoch == 0) a->identity = next_atlas_identity();
  // Invalidating an ordinary cache may move it to the waiting list, so visit that list first.
  for (i32 i = 1; i >= 0; i--) {
    for (auto* c = a->positioned[i].head; c;) {
      auto* next = c->next;
      c->invalidate();
      c = next;
    }
  }
}

void atlas_begin_frame(GlyphAtlas* a) {
  ui::finish_positioned_frame(*a);
  a->paint_frame++;
  a->paint_finished = false;
  ui::restart_atlas_pass(*a);
}

bool atlas_alloc(GlyphAtlas* a, i32 w, i32 h, RectI* out) {
  IW_ASSERT(w >= 0 && h >= 0 && a->texel_bytes == 1);
  *out = {};
  if (w <= 0 || h <= 0) return true;
  i32 x, y;
  if (!place(*a, w, h, &x, &y)) return false;
  for (i32 r = y; r < y + h; r++) memset(a->pixels + (usize)r * (usize)a->size + (usize)x, 0, (usize)w);
  *out = {x, y, x + w, y + h};
  return true;
}

void atlas_touch(GlyphAtlas* a, RectI r) {
  if (!r.empty() && r.x0 >= 0 && r.y0 >= 0 && r.x0 < a->size && r.y0 < a->size) a->plots[plot_of(*a, r.x0, r.y0)].used = a->frame;
}

void atlas_remember(GlyphAtlas* a, u64 key, const GlyphBitmap& b) {
  IW_ASSERT(key >> 48 == 0);  // font id 0: client keys never collide with glyphs
  a->glyphs.set(key, b);
  if (b.w && b.h) a->plots[plot_of(*a, b.x, b.y)].keys.push(key);
}

detail::MaskOutline detail::prepare_mask(gfx::Path& path, const Font& f, u16 glyph, u32 q, u32 sub,
                                         u32 style, i32 plot_side, PreparedMask& plan) {
#ifdef IW_TEST_MASK_ALLOWED
  if (!IW_TEST_MASK_ALLOWED(glyph)) return MaskOutline::Failed;
#endif
  if (!font_outline(f, glyph, &path)) return MaskOutline::Failed;
  if (path.verbs.empty() || !q) return MaskOutline::Empty;
  f32 size = (f32)q * 0.25f, s = size / (f32)f.upem;
  if (style & GlyphBold) {
    // Grow by size / 24 at 9 px and below, size / 32 at 36 px and above.
    f32 t = clamp((size - 9) / 27, 0.0f, 1.0f);
    f32 extra = size * (1.0f / 24 + (1.0f / 32 - 1.0f / 24) * t);
    embolden(&path, extra * 0.5f / s);
  }
  f32 skew = style & GlyphOblique ? 0.25f : 0;
  for (u32 shift = 0; shift < 8; shift++) {  // larger than a plot: try a smaller mask
    f32 k = s / (f32)(1u << shift);
    gfx::Xform m = {k, 0, skew * k, -k, (f32)sub / (f32)kSubpixel / (f32)(1u << shift), 0};
    Rect r = gfx::bounds(path, m);
    if (!(fabsf(r.x0) < 16384 && fabsf(r.y0) < 16384 && fabsf(r.x1) < 16384 && fabsf(r.y1) < 16384))
      return MaskOutline::Failed;
    RectI c = rect_cover(r);
    i32 w = c.w(), h = c.h();
    if (w <= 0 || h <= 0) return MaskOutline::Empty;
    if (w + kPad > plot_side || h + kPad > plot_side) continue;
    i32 ox = c.x0 * (1 << shift), oy = c.y0 * (1 << shift);
    if (ox < -32768 || ox > 32767 || oy < -32768 || oy > 32767) return MaskOutline::Failed;
    m.e -= (f32)c.x0;
    m.f -= (f32)c.y0;
    plan = {m, {0, 0, (u16)w, (u16)h, (i16)ox, (i16)oy, (u16)(w << shift), (u16)(h << shift)}};
    return MaskOutline::Ink;
  }
  return MaskOutline::Failed;
}

bool detail::fill_mask(GlyphAtlas& a, const gfx::Path& path, const PreparedMask& plan, u32 style, GlyphBitmap& out) {
  i32 x, y, w = plan.bitmap.w, h = plan.bitmap.h;
  if (!place(a, w, h, &x, &y)) return false;
  u8* dst = a.pixels + (usize)y * (usize)a.size + (usize)x;
  gfx::fill_path(path, plan.matrix, dst, w, h, a.size);
  const u8* lut = atlas_gamma_table(style >> 4 & 7);
  for (i32 r = 0; r < h; r++)
    for (u8 *p = dst + (usize)r * (usize)a.size, *e = p + w; p < e; p++) *p = lut[*p];
  out = plan.bitmap;
  out.x = (u16)x;
  out.y = (u16)y;
  return true;
}

bool atlas_glyph_miss(GlyphAtlas* a, const Font& f, u16 glyph, u64 key, GlyphBitmap* out, u32 style) {
  IW_ZONE("glyph raster");
  u64 t0 = time_ns();
  GlyphBitmap b;
  detail::PreparedMask plan;
  if (detail::prepare_mask(a->path, f, glyph, (u32)(key >> 8 & 0xFFFFFF), (u32)key & 3, style, a->plot, plan)
          == detail::MaskOutline::Ink && detail::fill_mask(*a, a->path, plan, style, b))
    a->plots[plot_of(*a, b.x, b.y)].keys.push(key);
  a->rasterized++;
  a->raster_ns += time_ns() - t0;
  a->glyphs.set(key, b);
  *out = b;
  return true;
}

namespace {

enum class ColorForm { None, Empty, Ink };

// Premultiplied texels for a rect placed in the color atlas: zeroed (place zeroes only the border).
u8* color_texels(GlyphAtlas& ca, i32 x, i32 y, i32 w, i32 h) {
  u8* dst = ca.pixels + ((usize)y * (usize)ca.size + (usize)x) * 4;
  for (i32 r = 0; r < h; r++) memset(dst + (usize)r * (usize)ca.size * 4, 0, (usize)w * 4);
  return dst;
}

bool layer_outline(gfx::Path& path, const Font& f, u16 glyph, f32 s, u8 synth, f32 size) {
  if (!font_outline(f, glyph, &path)) return false;
  if ((synth & GlyphBold) && !path.verbs.empty()) {
    f32 t = clamp((size - 9) / 27, 0.0f, 1.0f);  // as prepare_mask
    embolden(&path, size * (1.0f / 24 + (1.0f / 32 - 1.0f / 24) * t) * 0.5f / s);
  }
  return true;
}

// COLR v0: the layers' outlines filled in their palette 0 colors (foreground layers in fg) and
// composited bottom to top (source over, premultiplied, sRGB values as browsers blend them).
ColorForm bake_colr(ColorAtlas& c, const Font& f, u16 glyph, u32 q, u32 sub, u8 synth, Color fg, GlyphBitmap* out) {
  Slice<const u8> colr(f.data + f.colr, f.colr_len), cpal(f.data + f.cpal, f.cpal_len);
  const detail::ColrLayers stack = detail::ColrLayers::find(colr, cpal, f.num_glyphs, glyph, 0, detail::kMaxColrLayers);
  detail::ColrLayers layers = stack;
  detail::ColrLayer layer;
  if (!layers.next(fg, &layer) || !q) return ColorForm::None;
  GlyphAtlas& ca = c.atlas;
  f32 size = (f32)q * 0.25f, s = size / (f32)f.upem, skew = synth & GlyphOblique ? 0.25f : 0;
  gfx::Xform m = {s, 0, skew * s, -s, (f32)sub / (f32)kSubpixel, 0};
  Rect r;
  do {
    if (!layer_outline(ca.path, f, layer.glyph, s, synth, size)) return ColorForm::None;
    if (!ca.path.verbs.empty()) r = unite(r, gfx::bounds(ca.path, m));
  } while (layers.next(fg, &layer));
  if (r.empty()) return ColorForm::Empty;
  if (!(fabsf(r.x0) < 16384 && fabsf(r.y0) < 16384 && fabsf(r.x1) < 16384 && fabsf(r.y1) < 16384)) return ColorForm::None;
  // Larger than a plot: drawn at a power-of-two reduced scale and magnified, like atlas_glyph's.
  u32 shift = 0;
  RectI cover = rect_cover(r);
  while (cover.w() + 2 > ca.plot || cover.h() + 2 > ca.plot) {
    if (++shift == 8) return ColorForm::None;
    f32 k = 1.0f / (f32)(1u << shift);
    cover = rect_cover({r.x0 * k, r.y0 * k, r.x1 * k, r.y1 * k});
  }
  f32 k = 1.0f / (f32)(1u << shift);
  m = {m.a * k, 0, m.c * k, m.d * k, m.e * k - (f32)cover.x0, -(f32)cover.y0};
  i32 w = cover.w(), h = cover.h(), x, y;
  if (!place_color(ca, w, h, &x, &y)) return ColorForm::None;
  u8* dst = color_texels(ca, x, y, w, h);
  c.mask.resize((u32)(w * h));
  layers = stack;
  while (layers.next(fg, &layer)) {
    if (!layer.ink.a || !layer_outline(ca.path, f, layer.glyph, s, synth, size) || ca.path.verbs.empty()) continue;
    gfx::fill_path(ca.path, m, c.mask.data, w, h, w);
    for (i32 row = 0; row < h; row++) {
      const u8* cov = c.mask.data + (usize)row * (usize)w;
      u8* px = dst + (usize)row * (usize)ca.size * 4;
      for (i32 i = 0; i < w; i++, px += 4) {
        u32 a = (u32)cov[i] * layer.ink.a;  // 0..255 * 255
        if (!a) continue;
        u32 keep = 255 * 255 - a;
        px[0] = (u8)((layer.ink.r * a + px[0] * keep + 32512) / 65025);
        px[1] = (u8)((layer.ink.g * a + px[1] * keep + 32512) / 65025);
        px[2] = (u8)((layer.ink.b * a + px[2] * keep + 32512) / 65025);
        px[3] = (u8)((255 * a + px[3] * keep + 32512) / 65025);
      }
    }
  }
  clamp_color_border(ca, x, y, w, h);
  *out = {(u16)x, (u16)y, (u16)w, (u16)h, (i16)(cover.x0 << shift), (i16)(cover.y0 << shift),
          (u16)(w << shift), (u16)(h << shift)};
  return ColorForm::Ink;
}

// Box filter: each destination texel averages the source area it covers (premultiplied RGBA).
void downscale(const u8* src, i32 sw, i32 sh, u8* dst, i32 dw, i32 dh, usize dst_stride) {
  ArenaScope scope(scratch());
  f32* rows = arena_array<f32>(scratch(), (usize)dw * (usize)sh * 4);
  f32 fx = (f32)sw / (f32)dw, fy = (f32)sh / (f32)dh;
  for (i32 x = 0; x < dw; x++) {
    f32 a0 = (f32)x * fx, a1 = a0 + fx;
    for (i32 y = 0; y < sh; y++) {
      f32 acc[4] = {};
      for (i32 i = (i32)a0; i < sw && (f32)i < a1; i++) {
        f32 wt = min(a1, (f32)(i + 1)) - max(a0, (f32)i);
        const u8* p = src + ((usize)y * (usize)sw + (usize)i) * 4;
        for (u32 k = 0; k < 4; k++) acc[k] += (f32)p[k] * wt;
      }
      for (u32 k = 0; k < 4; k++) rows[((usize)y * (usize)dw + (usize)x) * 4 + k] = acc[k] / fx;
    }
  }
  for (i32 y = 0; y < dh; y++) {
    f32 a0 = (f32)y * fy, a1 = a0 + fy;
    for (i32 x = 0; x < dw; x++) {
      f32 acc[4] = {};
      for (i32 i = (i32)a0; i < sh && (f32)i < a1; i++) {
        f32 wt = min(a1, (f32)(i + 1)) - max(a0, (f32)i);
        const f32* p = rows + ((usize)i * (usize)dw + (usize)x) * 4;
        for (u32 k = 0; k < 4; k++) acc[k] += p[k] * wt;
      }
      u8* d = dst + (usize)y * dst_stride + (usize)x * 4;
      for (u32 k = 0; k < 4; k++) d[k] = (u8)min(acc[k] / fy + 0.5f, 255.0f);
    }
  }
}

// sbix or CBDT: the PNG of the strike nearest px. Smaller sizes are box filtered into the atlas;
// larger ones keep the strike's texels and are magnified by the quad (dw x dh).
ColorForm bake_bitmap(ColorAtlas& c, const Font& f, u16 glyph, f32 px, GlyphBitmap* out) {
  u16 ppem = (u16)clamp(px + 0.5f, 1.0f, 65535.0f);
  codec::Image img;
  u32 strike = 0;
  i32 left = 0, top = 0;
  if (f.color & ColorSbix) {
    sbix::BitmapView v = sbix::lookup(f.data + f.sbix, f.sbix_len, f.num_glyphs, glyph, ppem);
    if (v.data) {
      img = sbix::decode_png(v);
      strike = v.ppem;
      left = v.x;
      top = -(v.y + img.h);  // the bitmap's bottom left corner is at (x, y), y up
    }
  }
  if (!img.w && (f.color & ColorCbdt)) {
    cbdt::Lookup index = cbdt::Cache::get(f);
    cbdt::Glyph g = index.lookup(glyph, ppem);
    if (g.png) {
      constexpr i64 max_pixels = 1024 * 1024;
      if (codec::image_decode({g.png, g.length}, 0, &img, {.max_pixels = max_pixels, .max_source_pixels = max_pixels})
          != codec::ImageError::None) img = {};
      strike = g.ppem_y;
      left = g.bearing_x;
      top = -g.bearing_y;
    }
  }
  if (!img.w || !img.h || !strike) return ColorForm::None;
  f32 scale = px / (f32)strike;
  i32 w = img.w, h = img.h;
  if (scale < 1) {
    w = max(1, (i32)((f32)img.w * scale + 0.5f));
    h = max(1, (i32)((f32)img.h * scale + 0.5f));
  }
  // A malformed strike (tiny ppem, huge origin or bitmap) can scale past the quad's i16 offsets and
  // u16 sizes; 65535 is also kNoColor. Reject before placing: clamping would draw a misplaced glyph.
  // The negated compares also reject NaN.
  f32 ox = roundf((f32)left * scale), oy = roundf((f32)top * scale);
  f32 dw = max(1.0f, roundf(scale < 1 ? (f32)w : (f32)img.w * scale));
  f32 dh = max(1.0f, roundf(scale < 1 ? (f32)h : (f32)img.h * scale));
  if (!(ox >= -32768.0f && ox <= 32767.0f && oy >= -32768.0f && oy <= 32767.0f && dw <= 65534.0f && dh <= 65534.0f))
    return ColorForm::None;
  u32 shift = 0;
  while (((w + (1 << shift) - 1) >> shift) + 2 > c.atlas.plot || ((h + (1 << shift) - 1) >> shift) + 2 > c.atlas.plot) shift++;
  i32 fit_w = (w + (1 << shift) - 1) >> shift, fit_h = (h + (1 << shift) - 1) >> shift, x, y;
  if (!place_color(c.atlas, fit_w, fit_h, &x, &y)) return ColorForm::None;
  u8* dst = color_texels(c.atlas, x, y, fit_w, fit_h);
  usize stride = (usize)c.atlas.size * 4;
  if (fit_w == img.w && fit_h == img.h) {
    for (i32 r = 0; r < fit_h; r++) memcpy(dst + (usize)r * stride, img.rgba.data + (usize)r * (usize)img.w * 4, (usize)fit_w * 4);
  } else {
    downscale(img.rgba.data, img.w, img.h, dst, fit_w, fit_h, stride);
  }
  clamp_color_border(c.atlas, x, y, fit_w, fit_h);
  *out = {(u16)x, (u16)y, (u16)fit_w, (u16)fit_h, (i16)ox, (i16)oy, (u16)dw, (u16)dh};
  return ColorForm::Ink;
}

}  // namespace

bool atlas_color_glyph_miss(GlyphAtlas* a, const Font& f, u16 glyph, f32 px, u64 key, Color fg, GlyphBitmap* out) {
  IW_ZONE("color glyph");
  a->lookups++;
  if (!a->color) a->color = heap_new<ColorAtlas>();
  ColorAtlas& c = *a->color;
  GlyphAtlas& ca = c.atlas;
  if (!ca.pixels) atlas_init(&ca, 512, 2048, 4);  // 1 MiB of texels, up to 16 MiB
  u64 t0 = time_ns();
  u32 epoch = ca.epoch;
  ca.frame = a->frame;
  GlyphBitmap b;
  ColorForm form = ColorForm::None;
  if (f.color & ColorLayers)
    form = bake_colr(c, f, glyph, (u32)(key >> 14 & 0x3FFFF), (u32)key & 3, (u8)(key >> 2 & 3), fg, &b);
  if (form == ColorForm::None && (f.color & (ColorSbix | ColorCbdt))) form = bake_bitmap(c, f, glyph, px, &b);
  if (form == ColorForm::None) b.dw = ColorAtlas::kNoColor;
  if (form == ColorForm::Ink) {
    ca.plots[plot_of(ca, b.x, b.y)].keys.push(key);
    a->rasterized++;
    if (!ca.texture) a->redraw = true;  // the quads need the texture the next upload creates
  }
  if (ca.redraw) a->redraw = true;  // grown (a new texture) or a plot this frame used evicted
  ca.redraw = false;
  if (ca.epoch != epoch && ++a->epoch == 0) a->identity = next_atlas_identity();
  ca.glyphs.set(key, b);
  if ((f.color & ColorForeground) && form != ColorForm::None) c.foreground.set(key, fg);
  a->raster_ns += time_ns() - t0;
  *out = b;
  return form != ColorForm::None;
}
void atlas_upload(GlyphAtlas* a, gpu::Backend* b) {
  IW_ZONE("atlas upload");
  if (a->texture && a->texture_size != a->size) {
    b->texture_destroy(a->texture);
    a->texture = 0;
  }
  if (a->color && a->color->atlas.pixels) atlas_upload(&a->color->atlas, b);
  if (!a->texture) {
    a->texture = b->texture_create(a->size, a->size, a->texel_bytes == 4 ? gpu::TexFormat::RGBA8 : gpu::TexFormat::R8);
    if (!a->texture) return;
    a->texture_size = a->size;
    a->dirty = unite(a->dirty, a->used);  // a new texture starts zeroed
  }
  if (a->dirty.empty()) return;
  b->texture_update(a->texture, a->dirty, a->pixels + ((usize)a->dirty.y0 * (usize)a->size + (usize)a->dirty.x0) * a->texel_bytes,
                   a->size);
  a->dirty = {};
}

void atlas_drop_texture(GlyphAtlas* a) {
  if (a->color) atlas_drop_texture(&a->color->atlas);
  a->texture = 0;
  a->texture_size = 0;
}

void atlas_release_textures(GlyphAtlas* a, gpu::Backend* b) {
  if (a->color) atlas_release_textures(&a->color->atlas, b);
  if (a->texture) b->texture_destroy(a->texture);
  a->texture = 0;
  a->texture_size = 0;
}

bool atlas_texture_failed(GlyphAtlas* a, AtlasRecovery* r, gpu::Backend* b, gpu::Texture t, u64 now) {
  if (!t || (t != a->texture && !(a->color && t == a->color->atlas.texture))) return false;
  atlas_release_textures(a, b);
  constexpr u64 kQuiet = 1'000'000'000, kFirstWait = 25'000'000, kMaxWait = 1'000'000'000;
  if (r->failures && now - r->last_failure > kQuiet) r->failures = 0;
  r->failures++;
  r->last_failure = now;
  r->retry_at = r->failures == 1 ? 0 : now + min(kFirstWait << min(r->failures - 2, 6u), kMaxWait);
  return true;
}

bool atlas_may_upload(AtlasRecovery* r, u64 now, bool* recovered) {
  *recovered = false;
  if (!r->retry_at) return true;
  if (now < r->retry_at) return false;
  r->retry_at = 0;
  *recovered = true;
  return true;
}

ColorGlyphPage::~ColorGlyphPage() {
  if (texture_) backend_.texture_destroy(texture_);
}

RectI ColorGlyphPage::find(u64 key) const {
  const RectI* r = entries_.find(key);
  return r ? *r : RectI{};
}

RectI ColorGlyphPage::insert(u64 key, V2i size, Slice<const u8> premultiplied) {
  if (const RectI* r = entries_.find(key)) return *r;
  const i32 w = size.x, h = size.y;
  if (w <= 0 || h <= 0 || w > side - 2 || h > side - 2 || !premultiplied.data ||
      premultiplied.len != (usize)(w * h * 4)) return {};

  // The untransformed image sampler filters across subrect boundaries. Give
  // each glyph its own clamp-to-edge texels, including all four corners.
  if (plot_.skyline.empty()) plot_.skyline.push({0, 0, side});
  i32 x, y;
  if (!pack(plot_, side, w + 2, h + 2, &x, &y)) return {};
  const RectI r{x + 1, y + 1, x + 1 + w, y + 1 + h};
  if (pixels_.empty()) pixels_.resize(side * side * 4);
  u8* top = pixels_.data + (y * side + x) * 4;
  for (i32 row = 0; row < h; ++row) {
    u8* dst = top + (row + 1) * side * 4;
    const u8* src = premultiplied.data + row * w * 4;
    memcpy(dst, src, 4);
    memcpy(dst + 4, src, (usize)w * 4);
    memcpy(dst + (w + 1) * 4, src + (w - 1) * 4, 4);
  }
  memcpy(top, top + side * 4, (usize)(w + 2) * 4);
  memcpy(top + (h + 1) * side * 4, top + h * side * 4, (usize)(w + 2) * 4);
  entries_.set(key, r);
  dirty_ = unite(dirty_, {x, y, r.x1 + 1, r.y1 + 1});
  return r;
}

gpu::Texture ColorGlyphPage::upload() {
  if (dirty_.empty()) return texture_;
  if (!texture_) {
    texture_ = backend_.texture_create(side, side, gpu::TexFormat::RGBA8);
    if (!texture_) return 0;
  }
  backend_.texture_update(texture_, dirty_, pixels_.data + ((usize)dirty_.y0 * (usize)side + (usize)dirty_.x0) * 4, side);
  dirty_ = {};
  return texture_;
}

bool ColorGlyphPage::can_fit(V2i size) const {
  constexpr i32 max_payload = side - 2;
  if (size.x <= 0 || size.y <= 0 || size.x > max_payload || size.y > max_payload) return false;
  if (plot_.skyline.empty()) return true;
  // The maximum payload fills the square plot including its padding. The
  // skyline spans the plot, so the difference is the gutter charged per cell,
  // whether adjacent glyphs share a clear border or have their own edge texels.
  const auto& last = plot_.skyline.last();
  const i32 extent = last.x + last.w, gutter = extent - max_payload;
  for (u32 i = 0; i < plot_.skyline.len; ++i)
    if (fit(plot_, extent, i, size.x + gutter, size.y + gutter) >= 0) return true;
  return false;
}

}  // namespace iw::text
