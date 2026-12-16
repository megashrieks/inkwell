// Path filling by signed area accumulation (the font-rs algorithm by Raph Levien). Every line
// segment adds, for each pixel row it crosses, the signed area it covers to an accumulation
// buffer; a running sum along each row then gives the coverage. The cost is proportional to the
// outline length plus the pixel count: no edge lists, no sorting, no per-scanline intersections.
#include "gfx/path.h"
#include "gfx/weighted_internal.h"

namespace iw::gfx {

Rect bounds(const Path& path, const Xform& m) {
  if (path.points.len == 0) return {};
  V2 p = apply(m, path.points[0]);
  Rect r = {p.x, p.y, p.x, p.y};
  for (u32 i = 1; i < path.points.len; i++) {
    p = apply(m, path.points[i]);
    r.x0 = min(r.x0, p.x);
    r.y0 = min(r.y0, p.y);
    r.x1 = max(r.x1, p.x);
    r.y1 = max(r.y1, p.y);
  }
  return r;
}

// Maximum distance between a curve and its flattened polyline, in pixels.
static constexpr f32 kFlattenTolerance = 0.1f;

// 8-bit coverage of c >= 0, clamped to 1. NaN, which no valid input produces, becomes 255 rather
// than undefined behavior, at no cost: the clamp is one min instruction that returns 1 for NaN.
static IW_INLINE u8 coverage_u8(f32 c) { return (u8)((c < 1.0f ? c : 1.0f) * 255.0f + 0.5f); }

struct Raster {
  f32* acc;  // h rows of w + 2 cells: cells w and w + 1 absorb area right of the mask
  i32 w, h;
  i32 row_cells;
};

// Adds the signed area of a segment with 0 <= x <= w (port of font-rs draw_line).
static void accumulate_line(Raster& r, V2 p0, V2 p1) {
  f32 dir = 1;
  if (p0.y > p1.y) {
    swap(p0, p1);
    dir = -1;
  }
  // Clipping can round a nearly horizontal segment into a zero-height piece: it covers nothing,
  // and its slope would be NaN.
  if (p0.y == p1.y) return;
  if (p0.y >= (f32)r.h || p1.y <= 0) return;
  f32 fw = (f32)r.w;
  f32 dxdy = (p1.x - p0.x) / (p1.y - p0.y);
  f32 x = p0.x;
  if (p0.y < 0) x = clamp(x - p0.y * dxdy, 0.0f, fw);
  i32 y_begin = p0.y < 0 ? 0 : (i32)p0.y;
  i32 y_end = (i32)ceilf(min(p1.y, (f32)r.h));
  for (i32 y = y_begin; y < y_end; y++) {
    f32* row = r.acc + (usize)y * (usize)r.row_cells;
    f32 dy = min((f32)(y + 1), p1.y) - max((f32)y, p0.y);
    // Clamped because x drifts by rounding error; the exact line stays inside [0, w].
    f32 xnext = clamp(x + dxdy * dy, 0.0f, fw);
    f32 d = dy * dir;
    f32 xa = min(x, xnext), xb = max(x, xnext);
    f32 xa_floor = floorf(xa);
    i32 xai = (i32)xa_floor;
    f32 xb_ceil = ceilf(xb);
    i32 xbi = (i32)xb_ceil;
    if (xbi <= xai + 1) {
      // The segment stays within one pixel column of this row.
      f32 xmf = 0.5f * (x + xnext) - xa_floor;
      row[xai] += d - d * xmf;
      row[xai + 1] += d * xmf;
    } else {
      f32 s = 1.0f / (xb - xa);
      f32 xaf = xa - xa_floor;
      f32 a0 = 0.5f * s * (1 - xaf) * (1 - xaf);
      f32 xbf = xb - xb_ceil + 1;
      f32 am = 0.5f * s * xbf * xbf;
      row[xai] += d * a0;
      if (xbi == xai + 2) {
        row[xai + 1] += d * (1 - a0 - am);
      } else {
        f32 a1 = s * (1.5f - xaf);
        row[xai + 1] += d * (a1 - a0);
        for (i32 xi = xai + 2; xi < xbi - 1; xi++) row[xi] += d * s;
        f32 a2 = a1 + (f32)(xbi - xai - 3) * s;
        row[xbi - 1] += d * (1 - a2 - am);
      }
      row[xbi] += d * am;
    }
    x = xnext;
  }
}

// Clips x to [0, w]. Parts left of the mask still cover every pixel to their right, so they
// become vertical lines at x = 0. Parts right of it cover nothing: as vertical lines at x = w
// their area lands in the padding cells, which are never read.
static void line(Raster& r, V2 p0, V2 p1) {
  if (p0.y == p1.y) return;
  // Malformed input only: NaN or huge coordinates cover nothing meaningful, and the clipping
  // below would turn them into NaN (inf * 0).
  constexpr f32 kHuge = 1e30f;
  if (!(fabsf(p0.x) <= kHuge && fabsf(p0.y) <= kHuge && fabsf(p1.x) <= kHuge && fabsf(p1.y) <= kHuge)) return;
  f32 fw = (f32)r.w;
  if (p0.x >= 0 && p0.x <= fw && p1.x >= 0 && p1.x <= fw) {
    accumulate_line(r, p0, p1);
    return;
  }
  f32 ts[2];
  u32 nt = 0;
  if ((p0.x < 0) != (p1.x < 0)) ts[nt++] = (0 - p0.x) / (p1.x - p0.x);
  if ((p0.x < fw) != (p1.x < fw)) ts[nt++] = (fw - p0.x) / (p1.x - p0.x);
  if (nt == 2 && ts[0] > ts[1]) swap(ts[0], ts[1]);
  V2 a = p0;
  for (u32 i = 0; i <= nt; i++) {
    V2 b = i < nt ? lerp(p0, p1, ts[i]) : p1;
    accumulate_line(r, {clamp(a.x, 0.0f, fw), a.y}, {clamp(b.x, 0.0f, fw), b.y});
    a = b;
  }
}

static u32 segment_count(f32 v) {
  if (!(v > 1)) return 1;  // also catches NaN
  return v >= 128 ? 128 : (u32)ceilf(v);
}

// Uniform subdivision with the segment count from Wang's formula: the polyline error is at most
// max|B''| / (8 n^2), where B'' = 2 (p0 - 2 p1 + p2).
static void quad(Raster& r, V2 p0, V2 p1, V2 p2) {
  u32 n = segment_count(sqrtf(length(p0 - p1 * 2 + p2) / (4 * kFlattenTolerance)));
  f32 dt = 1.0f / (f32)n;
  V2 prev = p0;
  for (u32 i = 1; i < n; i++) {
    f32 t = (f32)i * dt, mt = 1 - t;
    V2 q = p0 * (mt * mt) + p1 * (2 * mt * t) + p2 * (t * t);
    line(r, prev, q);
    prev = q;
  }
  line(r, prev, p2);
}

// Cubic: max|B''| <= 6 max(|p0 - 2 p1 + p2|, |p1 - 2 p2 + p3|).
static void cubic(Raster& r, V2 p0, V2 p1, V2 p2, V2 p3) {
  f32 m = max(length(p0 - p1 * 2 + p2), length(p1 - p2 * 2 + p3));
  u32 n = segment_count(sqrtf(3 * m / (4 * kFlattenTolerance)));
  f32 dt = 1.0f / (f32)n;
  V2 prev = p0;
  for (u32 i = 1; i < n; i++) {
    f32 t = (f32)i * dt, mt = 1 - t;
    V2 q = p0 * (mt * mt * mt) + p1 * (3 * mt * mt * t) + p2 * (3 * mt * t * t) + p3 * (t * t * t);
    line(r, prev, q);
    prev = q;
  }
  line(r, prev, p3);
}

void fill_path(const Path& path, const Xform& m, u8* out, i32 w, i32 h, i32 stride) {
  if (w <= 0 || h <= 0) return;
  ArenaScope scope(scratch());
  Raster r = {nullptr, w, h, w + 2};
  usize cells = (usize)r.row_cells * (usize)h;
  r.acc = arena_array<f32>(scratch(), cells);
  memset(r.acc, 0, cells * sizeof(f32));

  V2 start = apply(m, {0, 0}), cur = start;
  const V2* p = path.points.data;
  const V2* end = p + path.points.len;
  for (Verb v : path.verbs) {
    u32 need = v == Verb::Move || v == Verb::Line ? 1 : v == Verb::Quad ? 2 : v == Verb::Cubic ? 3 : 0;
    if (IW_UNLIKELY((usize)(end - p) < need)) break;  // malformed path: fewer points than its verbs need
    switch (v) {
      case Verb::Move:
        line(r, cur, start);  // implicit close (no-op when closed)
        start = cur = apply(m, p[0]);
        break;
      case Verb::Line: {
        V2 q = apply(m, p[0]);
        line(r, cur, q);
        cur = q;
        break;
      }
      case Verb::Quad: {
        V2 q = apply(m, p[1]);
        quad(r, cur, apply(m, p[0]), q);
        cur = q;
        break;
      }
      case Verb::Cubic: {
        V2 q = apply(m, p[2]);
        cubic(r, cur, apply(m, p[0]), apply(m, p[1]), q);
        cur = q;
        break;
      }
      case Verb::Close:
        line(r, cur, start);
        cur = start;
        break;
    }
    p += need;
  }
  line(r, cur, start);

  // Closed outlines add up to zero along each row, so the running sum is the covered area.
  for (i32 y = 0; y < h; y++) {
    const f32* row = r.acc + (usize)y * (usize)r.row_cells;
    u8* o = out + (usize)y * (usize)stride;
    f32 sum = 0;
    for (i32 x = 0; x < w; x++) {
      sum += row[x];
      o[x] = coverage_u8(fabsf(sum));
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Exact filling (fill_layers): a sweep over horizontal strips. Strips end at pixel row boundaries,
// where edges start or end, and where two edges cross, so inside a strip the edges keep their
// left to right order and the winding numbers are constant between neighbors. The filled part of
// a strip is then a set of disjoint trapezoids between the edges where the union is entered and
// left. Their sides go to an accumulation row like above (entering side down, leaving side up),
// and the running sum along the row is the exact covered area of each pixel.

namespace sweep {

// A line of the flattened layers in pixel space: y0 < y1, 0 <= y <= h, 0 <= x <= w.
struct Edge {
  f32 x0, y0, x1, y1;
  f32 dxdy;
  i16 dir;  // +1: the contour runs down (y grows), -1: up
  u16 layer;
};

// An edge crossing the current strip, with its x at the strip top and bottom.
struct Active {
  f32 x, xb;
  f32 x0, y0, dxdy, y1;
  i16 dir;
  u16 layer;
};

// Crossings closer than this to the strip top swap their edges right away instead of starting a
// strip: the area error is at most kCrossEps^2 times the slope difference.
constexpr f32 kCrossEps = 1.0f / 1024;

struct Edges {
  Edge* data = nullptr;
  u32 len = 0, cap = 0;
  f32 w = 0, h = 0;
  u16 layer = 0;
};

void push(Edges& b, f32 x0, f32 y0, f32 x1, f32 y1) {
  if (y0 == y1) return;
  i16 dir = 1;
  if (y0 > y1) {
    swap(x0, x1);
    swap(y0, y1);
    dir = -1;
  }
  if (b.len == b.cap) {
    u32 cap = b.cap ? b.cap * 2 : 256;
    Edge* e = arena_array<Edge>(scratch(), cap);
    if (b.len) memcpy(e, b.data, b.len * sizeof(Edge));
    b.data = e;
    b.cap = cap;
  }
  // A height of a few ulps near y = 0 can make the slope infinite, and 0 * inf at the edge's top
  // would be NaN. Such an edge spans almost no area, so the clamp changes nothing visible.
  f32 dxdy = clamp((x1 - x0) / (y1 - y0), -1e30f, 1e30f);
  u32 n = b.len;
  b.data[n] = {x0, y0, x1, y1, dxdy, dir, b.layer};
  b.len = n + 1;
}

IW_INLINE bool finite(V2 p) { return __builtin_isfinite(p.x) && __builtin_isfinite(p.y); }

// Adds the line p0 -> p1 clipped to 0 <= y <= h. Parts left of x = 0 become vertical edges on it
// (they still change the winding number of every pixel), parts right of x = w are dropped (they
// change nothing to their left; a span they would close runs to the end of the row instead).
void add_line(Edges& b, V2 p0, V2 p1) {
  if (p0.y == p1.y || !finite(p0) || !finite(p1)) return;
  if (p0.x >= 0 && p0.x <= b.w && p1.x >= 0 && p1.x <= b.w && p0.y >= 0 && p0.y <= b.h && p1.y >= 0 &&
      p1.y <= b.h) {
    push(b, p0.x, p0.y, p1.x, p1.y);
    return;
  }
  // Clipping in double precision: any finite float coordinates work.
  f64 x0 = p0.x, y0 = p0.y, dx = (f64)p1.x - x0, dy = (f64)p1.y - y0;
  f64 fw = b.w, fh = b.h;
  f64 ta = (0 - y0) / dy, tb = (fh - y0) / dy;
  if (ta > tb) swap(ta, tb);
  ta = max(ta, 0.0);
  tb = min(tb, 1.0);
  if (!(ta < tb)) return;
  f64 ts[4] = {ta};
  u32 n = 1;
  if (dx != 0) {
    f64 t0 = (0 - x0) / dx, t1 = (fw - x0) / dx;
    if (t0 > ta && t0 < tb) ts[n++] = t0;
    if (t1 > ta && t1 < tb) ts[n++] = t1;
    if (n == 3 && ts[1] > ts[2]) swap(ts[1], ts[2]);
  }
  ts[n++] = tb;
  for (u32 i = 0; i + 1 < n; i++) {
    f64 xm = x0 + 0.5 * (ts[i] + ts[i + 1]) * dx;
    if (xm >= fw) continue;
    f64 ya = clamp(y0 + ts[i] * dy, 0.0, fh), yb = clamp(y0 + ts[i + 1] * dy, 0.0, fh);
    f64 xa = 0, xb = 0;
    if (xm > 0) {
      xa = clamp(x0 + ts[i] * dx, 0.0, fw);
      xb = clamp(x0 + ts[i + 1] * dx, 0.0, fw);
    }
    push(b, (f32)xa, (f32)ya, (f32)xb, (f32)yb);
  }
}

// Same subdivision as quad() and cubic() above, with the given tolerance, without their bias.
// Between samples dt apart, a curve leaves its chord by B''(t) s (dt - s) / 2 on the side of
// -B'': at most |B''| dt^2 / 8 (what Wang's formula bounds), |B''| dt^2 / 12 on average. So chords
// cut convex curves short by 2/3 of the tolerance on average, which shrinks thin shapes and moves
// strokes. Moving each inner sample out by the average, -B''(t) dt^2 / 12, leaves no bias: the
// error is then at most 2/3 of the tolerance, either side, and averages out over each chord.
void add_quad(Edges& b, V2 p0, V2 p1, V2 p2, f32 tol) {
  V2 dd = p0 - p1 * 2 + p2;  // B'' / 2
  u32 n = segment_count(sqrtf(length(dd) / (4 * tol)));
  f32 dt = 1.0f / (f32)n;
  V2 shift = dd * (-dt * dt / 6);
  V2 prev = p0;
  for (u32 i = 1; i < n; i++) {
    f32 t = (f32)i * dt, mt = 1 - t;
    V2 q = p0 * (mt * mt) + p1 * (2 * mt * t) + p2 * (t * t) + shift;
    add_line(b, prev, q);
    prev = q;
  }
  add_line(b, prev, p2);
}

void add_cubic(Edges& b, V2 p0, V2 p1, V2 p2, V2 p3, f32 tol) {
  V2 da = p0 - p1 * 2 + p2, db = p1 - p2 * 2 + p3;  // B''(t) = 6 ((1 - t) da + t db)
  u32 n = segment_count(sqrtf(3 * max(length(da), length(db)) / (4 * tol)));
  f32 dt = 1.0f / (f32)n, k = -dt * dt / 2;
  V2 prev = p0;
  for (u32 i = 1; i < n; i++) {
    f32 t = (f32)i * dt, mt = 1 - t;
    V2 q = p0 * (mt * mt * mt) + p1 * (3 * mt * mt * t) + p2 * (3 * mt * t * t) + p3 * (t * t * t) + (da * mt + db * t) * k;
    add_line(b, prev, q);
    prev = q;
  }
  add_line(b, prev, p3);
}

template<bool Weighted> void add_path(Edges& b, const Path& path, const Xform& m, f32 tol, weighted::Interior inner) {
  V2 start = apply(m, {0, 0}), cur = start;
  const V2* p = path.points.data;
  const V2* end = p + path.points.len;
  u32 index = 0;
  for (Verb v : path.verbs) {
    if constexpr (Weighted) {
      b.layer = index >= inner.begin && index < inner.end ? 1 : 0;
      ++index;
    }
    u32 need = v == Verb::Move || v == Verb::Line ? 1 : v == Verb::Quad ? 2 : v == Verb::Cubic ? 3 : 0;
    if ((usize)(end - p) < need) break;  // malformed path: fewer points than its verbs need
    switch (v) {
      case Verb::Move:
        add_line(b, cur, start);
        start = cur = apply(m, p[0]);
        break;
      case Verb::Line: {
        V2 q = apply(m, p[0]);
        add_line(b, cur, q);
        cur = q;
        break;
      }
      case Verb::Quad: {
        V2 q = apply(m, p[1]);
        add_quad(b, cur, apply(m, p[0]), q, tol);
        cur = q;
        break;
      }
      case Verb::Cubic: {
        V2 q = apply(m, p[2]);
        add_cubic(b, cur, apply(m, p[0]), apply(m, p[1]), q, tol);
        cur = q;
        break;
      }
      case Verb::Close:
        add_line(b, cur, start);
        cur = start;
        break;
    }
    p += need;
  }
  add_line(b, cur, start);
}

// Adds the signed area right of the segment (x0, top) - (x1, bottom) inside one pixel row to the
// accumulation cells (the one-row case of accumulate_line). d: strip height, negated for the
// side where a span ends. 0 <= x0, x1 <= w.
IW_INLINE void cover(f32* acc, f32 x0, f32 x1, f32 d) {
  f32 xa = min(x0, x1), xb = max(x0, x1);
  f32 xa_floor = floorf(xa);
  i32 xai = (i32)xa_floor;
  f32 xb_ceil = ceilf(xb);
  i32 xbi = (i32)xb_ceil;
  if (xbi <= xai + 1) {
    f32 xmf = 0.5f * (x0 + x1) - xa_floor;
    acc[xai] += d - d * xmf;
    acc[xai + 1] += d * xmf;
    return;
  }
  f32 s = 1.0f / (xb - xa);
  f32 xaf = xa - xa_floor;
  f32 a0 = 0.5f * s * (1 - xaf) * (1 - xaf);
  f32 xbf = xb - xb_ceil + 1;
  f32 am = 0.5f * s * xbf * xbf;
  acc[xai] += d * a0;
  if (xbi == xai + 2) {
    acc[xai + 1] += d * (1 - a0 - am);
  } else {
    f32 a1 = s * (1.5f - xaf);
    acc[xai + 1] += d * (a1 - a0);
    for (i32 xi = xai + 2; xi < xbi - 1; xi++) acc[xi] += d * s;
    f32 a2 = a1 + (f32)(xbi - xai - 3) * s;
    acc[xbi - 1] += d * (1 - a2 - am);
  }
  acc[xbi] += d * am;
}

}  // namespace sweep

template<bool Weighted>
static void fill_impl(Slice<const FillLayer> layers, u8* out, i32 w, i32 h, i32 stride, f32 tolerance, weighted::Interior inner) {
  using namespace sweep;
  if (w <= 0 || h <= 0) return;
  ArenaScope scope(scratch());
  Arena& arena = scratch();
  if (!(tolerance >= 0.001f)) tolerance = 0.001f;  // also catches NaN

  u32 nl = (u32)min<usize>(layers.len, 0xFFFF);
  FillRule* rules = arena_array<FillRule>(arena, max(nl, 1u));
  Edges b;
  b.w = (f32)w;
  b.h = (f32)h;
  for (u32 i = 0; i < nl; i++) {
    rules[i] = layers[i].rule;
    b.layer = (u16)i;
    if (layers[i].path) add_path<Weighted>(b, *layers[i].path, layers[i].m, tolerance, inner);
  }
  const Edge* edges = b.data;
  u32 n = b.len;
  if (n == 0) {
    for (i32 y = 0; y < h; y++) memset(out + (usize)y * (usize)stride, 0, (usize)w);
    return;
  }

  // Edges in order of y0: bucketed by pixel row, then sorted inside each (small) bucket.
  u32* bucket = (u32*)arena_alloc_zero(arena, ((usize)h + 1) * sizeof(u32), alignof(u32));
  for (u32 i = 0; i < n; i++) bucket[min((i32)edges[i].y0, h - 1) + 1]++;
  for (i32 y = 0; y < h; y++) bucket[y + 1] += bucket[y];
  u32* order = arena_array<u32>(arena, n);
  {
    ArenaScope fill_scope(arena);
    u32* cursor = arena_array<u32>(arena, (usize)h);
    memcpy(cursor, bucket, (usize)h * sizeof(u32));
    for (u32 i = 0; i < n; i++) order[cursor[min((i32)edges[i].y0, h - 1)]++] = i;
  }
  for (i32 y = 0; y < h; y++) {
    for (u32 i = bucket[y] + 1; i < bucket[y + 1]; i++) {
      u32 e = order[i], j = i;
      for (; j > bucket[y] && edges[order[j - 1]].y0 > edges[e].y0; j--) order[j] = order[j - 1];
      order[j] = e;
    }
  }

  Active* act = arena_array<Active>(arena, n);
  f32* acc = (f32*)arena_alloc_zero(arena, ((usize)w + 2) * sizeof(f32), alignof(f32));
  i32* wind = (i32*)arena_alloc_zero(arena, (usize)max(nl, 1u) * sizeof(i32), alignof(i32));
  f32 fw = (f32)w;
  auto x_at = [fw](const Active& e, f32 y) { return clamp(e.x0 + (y - e.y0) * e.dxdy, 0.0f, fw); };
  // One non-zero layer (a fill, a stroke outline): the walk keeps a single winding number.
  bool single = nl == 1 && rules[0] == FillRule::NonZero;

  u32 na = 0, next = 0;
  for (i32 y = 0; y < h; y++) {
    f32 ya = (f32)y, row_end = (f32)(y + 1);
    bool covered = false;
    for (;;) {
      // Edges starting here join, sorted by x (ties: the one going left first).
      while (next < n && edges[order[next]].y0 <= ya) {
        const Edge& e = edges[order[next++]];
        Active a = {0, 0, e.x0, e.y0, e.dxdy, e.y1, e.dir, e.layer};
        a.x = x_at(a, ya);
        u32 pos = na;
        while (pos > 0 && (act[pos - 1].x > a.x || (act[pos - 1].x == a.x && act[pos - 1].dxdy > a.dxdy))) pos--;
        memmove(act + pos + 1, act + pos, (na - pos) * sizeof(Active));
        act[pos] = a;
        na++;
      }
      // Edges ending here leave; the strip ends at the next start or end.
      f32 yb = row_end;
      if (next < n) yb = min(yb, edges[order[next]].y0);
      u32 kept = 0;
      for (u32 i = 0; i < na; i++) {
        if (act[i].y1 <= ya) continue;
        yb = min(yb, act[i].y1);
        if (kept != i) act[kept] = act[i];
        kept++;
      }
      na = kept;
      if (na == 0) {
        if (next < n && edges[order[next]].y0 < row_end) {
          ya = edges[order[next]].y0;
          continue;
        }
        break;
      }
      // Lines cross at most once, and the first crossing is between neighbors: when the order
      // still holds at the strip bottom, nothing crosses inside the strip.
      bool sorted = true;
      for (u32 i = 0; i < na; i++) {
        f32 xb = x_at(act[i], yb);
        act[i].xb = xb;
        sorted &= i == 0 || act[i - 1].xb <= xb;
      }

      // Neighbors swapping places before the strip bottom cross. A crossing at the strip top
      // swaps them now (bubbling, as several may tie); the first later one ends the strip.
      f32 cut = yb, height = yb - ya;
      for (u32 i = 0; !sorted && i + 1 < na;) {
        Active& l = act[i];
        Active& r = act[i + 1];
        if (l.xb <= r.xb) {
          i++;
          continue;
        }
        f32 d0 = r.x - l.x, d1 = l.xb - r.xb;
        f32 yc = ya + (d0 > 0 ? d0 / (d0 + d1) : 0.0f) * height;
        if (!(yc > ya + kCrossEps)) {
          swap(l, r);
          if (i > 0) i--;
          continue;
        }
        cut = min(cut, yc);
        i++;
      }
      if (cut < yb) {
        yb = cut;
        for (u32 i = 0; i < na; i++) act[i].xb = x_at(act[i], yb);
      }

      // Spans where at least one layer is inside, from left to right.
      f32 dy = yb - ya;
      if constexpr (Weighted) {
        i32 total = 0, interior = 0;
        f32 prev = 0;
        for (u32 i = 0; i < na; ++i) {
          Active& e = act[i];
          total += e.dir;
          if (e.layer) interior += e.dir;
          f32 alpha = total && !inner.only ? 1.f : interior ? 0.18f : 0.f;
          if (alpha != prev) {
            cover(acc, e.x, e.xb, (alpha - prev) * dy);
            covered = true;
          }
          prev = alpha;
          e.x = e.xb;
        }
      } else if (single) {
        i32 wd = 0;
        for (u32 i = 0; i < na; i++) {
          Active& e = act[i];
          i32 was = wd;
          wd += e.dir;
          if (was == 0) {
            cover(acc, e.x, e.xb, dy);
            covered = true;
          } else if (wd == 0) {
            cover(acc, e.x, e.xb, -dy);
          }
          e.x = e.xb;
        }
      } else {
        i32 inside = 0;
        for (u32 i = 0; i < na; i++) {
          const Active& e = act[i];
          i32& wd = wind[e.layer];
          bool even_odd = rules[e.layer] == FillRule::EvenOdd;
          bool was = even_odd ? (wd & 1) != 0 : wd != 0;
          wd += e.dir;
          bool now = even_odd ? (wd & 1) != 0 : wd != 0;
          if (was == now) continue;
          if (now) {
            if (inside++ == 0) cover(acc, e.x, e.xb, dy);
          } else if (--inside == 0) {
            cover(acc, e.x, e.xb, -dy);
          }
          covered = true;
        }
        for (u32 i = 0; i < na; i++) {
          wind[act[i].layer] = 0;
          act[i].x = act[i].xb;
        }
      }
      ya = yb;
      if (ya >= row_end) break;
    }

    u8* o = out + (usize)y * (usize)stride;
    if (!covered) {
      memset(o, 0, (usize)w);
      continue;
    }
    f32 sum = 0;
    for (i32 x = 0; x < w; x++) {
      sum += acc[x];
      acc[x] = 0;
      o[x] = coverage_u8(sum > 0 ? sum : 0);  // rounding can leave sums a hair below 0
    }
    acc[w] = acc[w + 1] = 0;
  }
}

void fill_layers(Slice<const FillLayer> layers, u8* out, i32 w, i32 h, i32 stride, f32 tolerance) {
  fill_impl<false>(layers, out, w, h, stride, tolerance, {});
}

void weighted::fill(Slice<const FillLayer> layers, Interior inner, u8* out, i32 w, i32 h, i32 stride, f32 tolerance) {
  fill_impl<true>(layers, out, w, h, stride, tolerance, inner);
}

}  // namespace iw::gfx
