#pragma once
// Chart-space geometry; no document registration or frame scheduler.
#include "gfx/svg.h"

namespace iw::ui::charts::detail {

struct TickRange {
  f64 first_index = 0, step = 0;
  u32 count = 0;
  bool endpoints = false;
  f64 at(u32 i) const { return endpoints ? (i ? step : first_index) : (first_index + i) * step; }
};

inline TickRange nice_ticks(f64 from, f64 to, u32 intervals) {
  if (!__builtin_isfinite(from) || !__builtin_isfinite(to) || !intervals) return {};
  if (from == to) return {from, 1, 1};
  const f64 low = min(from, to), high = max(from, to);
  const u32 n = min(intervals, 256u);
  const f64 span = high - low;
  f64 raw = __builtin_isfinite(span) ? span / n : high / n - low / n;
  if (!__builtin_isfinite(raw)) raw = high * 0.5 - low * 0.5;
  // Keep step above the endpoints' ULP so consecutive indices produce distinct ticks.
  raw = max(raw, max(fabs(low), fabs(high)) * 0x1p-51);
  if (!(raw > 0) || !__builtin_isfinite(raw)) return {from, to, 2, true};
  const f64 unit = pow(10.0, floor(log10(raw)));
  if (!(unit > 0) || !__builtin_isfinite(unit)) return {from, to, 2, true};
  const f64 step = raw <= unit ? unit : raw <= 2 * unit ? 2 * unit : raw <= 5 * unit ? 5 * unit : 10 * unit;
  if (!(step > 0) || !__builtin_isfinite(step)) return {from, to, 2, true};
  f64 first = floor(low / step), last = ceil(high / step);
  if (first * step > low) --first;
  if (last * step < high) ++last;
  const f64 count = last - first;
  if (!(count >= 1) || count > 1024 || !__builtin_isfinite(first * step) || !__builtin_isfinite(last * step))
    return {from, to, 2, true};
  return {from < to ? first : -last, from < to ? step : -step, (u32)count + 1};
}

struct LinearScale {
  f64 low, high;
  f32 start, end;
  f32 at(f64 value) const {
    if (high == low) return (f32)(start + ((f64)end - start) * 0.5);
    const f64 span = high - low, delta = value - low;
    const f64 t = __builtin_isfinite(span) && __builtin_isfinite(delta) ? delta / span
                                                                        : (value * 0.5 - low * 0.5) / (high * 0.5 - low * 0.5);
    return (f32)(start + ((f64)end - start) * t);
  }
};

struct Band { f32 start, end; };

inline Band band_at(f32 start, f32 end, u32 index, u32 count) {
  if (index >= count) return {start, start};
  LinearScale axis{0, (f64)count, start, end};
  return {axis.at(index), axis.at(index + 1)};
}

struct Stack {
  f64 positive = 0, negative = 0;
  void add(f32 value, f64* from, f64* to) {
    f64& side = value < 0 ? negative : positive;
    *from = side;
    if (__builtin_isfinite(value)) side += value;
    *to = side;
  }
};

inline Rect bar_rect(Band band, LinearScale scale, f64 from, f64 to, bool horizontal) {
  const f32 a = scale.at(from), b = scale.at(to);
  return horizontal ? Rect{min(a, b), band.start, max(a, b), band.end}
                    : Rect{band.start, min(a, b), band.end, max(a, b)};
}

// Step holds each value until the next sample (then rises or falls); Natural
// is the natural cubic spline through the samples (zero curvature at the ends).
enum class LineShape : u8 { Linear, Step, Natural };

// Continues the current point p[0] through p[1..n). step_before: rise or fall
// first (a step curve walked backwards). A natural spline's first control
// points solve a tridiagonal system (end rows 2,1 and 2,7; interior 1,4,1).
inline void curve_to(gfx::Path* out, const V2* p, usize n, LineShape shape, bool step_before = false) {
  if (shape == LineShape::Natural && n > 2) {
    bool finite = true;
    for (usize i = 0; i < n && finite; ++i) finite = __builtin_isfinite(p[i].x) && __builtin_isfinite(p[i].y);
    if (finite) {
      const usize m = n - 1;
      ArenaScope scope(scratch());
      f64* diag = arena_array<f64>(scratch(), m);
      f64* ax = arena_array<f64>(scratch(), m);
      f64* ay = arena_array<f64>(scratch(), m);
      diag[0] = 2;
      ax[0] = (f64)p[0].x + (f64)p[1].x * 2;
      ay[0] = (f64)p[0].y + (f64)p[1].y * 2;
      for (usize i = 1; i < m; ++i) {
        const bool last = i + 1 == m;
        const f64 sub = last ? 2.0 : 1.0, w = sub / diag[i - 1];
        diag[i] = (last ? 7.0 : 4.0) - w;
        ax[i] = (last ? (f64)p[i].x * 8 + p[m].x : (f64)p[i].x * 4 + (f64)p[i + 1].x * 2) - ax[i - 1] * w;
        ay[i] = (last ? (f64)p[i].y * 8 + p[m].y : (f64)p[i].y * 4 + (f64)p[i + 1].y * 2) - ay[i - 1] * w;
      }
      ax[m - 1] /= diag[m - 1];
      ay[m - 1] /= diag[m - 1];
      for (usize i = m - 1; i-- > 0;) {
        ax[i] = (ax[i] - ax[i + 1]) / diag[i];
        ay[i] = (ay[i] - ay[i + 1]) / diag[i];
      }
      for (usize i = 0; i < m; ++i) {
        const f64 bx = i + 1 < m ? (f64)p[i + 1].x * 2 - ax[i + 1] : (ax[m - 1] + p[m].x) * 0.5;
        const f64 by = i + 1 < m ? (f64)p[i + 1].y * 2 - ay[i + 1] : (ay[m - 1] + p[m].y) * 0.5;
        const V2 c1{(f32)ax[i], (f32)ay[i]}, c2{(f32)bx, (f32)by};
        if (__builtin_isfinite(c1.x) && __builtin_isfinite(c1.y) && __builtin_isfinite(c2.x) && __builtin_isfinite(c2.y))
          out->cubic_to(c1, c2, p[i + 1]);
        else out->line_to(p[i + 1]);
      }
      return;
    }
  }
  for (usize k = 1; k < n; ++k) {
    if (shape == LineShape::Step) out->line_to(step_before ? V2{p[k - 1].x, p[k].y} : V2{p[k].x, p[k - 1].y});
    out->line_to(p[k]);
  }
}

// Missing samples break the line. An area closes each contiguous run
// against its own lower edge (the same curve through lower, walked back),
// not the next valid point across a gap.
inline void series_path(gfx::Path* out, Slice<const f64> values, LinearScale x, LinearScale y,
                        LineShape shape, bool filled, Slice<const f64> lower = {}) {
  if (lower.len && lower.len != values.len) return;
  const f32 zero_y = filled && !lower.len ? y.at(0) : 0;
  if (filled && !lower.len && !__builtin_isfinite(zero_y)) return;
  ArenaScope scope(scratch());
  V2* p = arena_array<V2>(scratch(), max(values.len, (usize)1));
  for (usize i = 0; i < values.len;) {
    const usize first = i;
    for (; i < values.len && __builtin_isfinite(values[i]) && (!lower.len || __builtin_isfinite(lower[i])); ++i) {
      const V2 pt{x.at((f64)i), y.at(values[i])};
      if (!__builtin_isfinite(pt.x) || !__builtin_isfinite(pt.y)) break;
      if (filled && lower.len && !__builtin_isfinite(y.at(lower[i]))) break;
      p[i - first] = pt;
    }
    const usize n = i - first;
    if (n) {
      out->move_to(p[0]);
      if (!filled && n == 1) out->line_to(p[0]);
      else curve_to(out, p, n, shape);
      if (filled) {
        if (lower.len) {
          for (usize k = 0; k < n; ++k) p[k] = {x.at((f64)(i - 1 - k)), y.at(lower[i - 1 - k])};
          out->line_to(p[0]);
          curve_to(out, p, n, shape, true);
        } else {
          out->line_to({x.at((f64)(i - 1)), zero_y});
          out->line_to({x.at((f64)first), zero_y});
        }
        out->close();
      }
    }
    if (i != values.len) ++i;
  }
}

// A disc of radius r at each finite sample (line and area dots).
inline void dots_path(gfx::Path* out, Slice<const f64> values, LinearScale x, LinearScale y, f32 r) {
  if (!__builtin_isfinite(r) || !(r > 0)) return;
  for (usize i = 0; i < values.len; ++i) {
    if (!__builtin_isfinite(values[i])) continue;
    const V2 p{x.at((f64)i), y.at(values[i])};
    if (__builtin_isfinite(p.x) && __builtin_isfinite(p.y)) gfx::svg_circle(p.x, p.y, r, out);
  }
}

// Stacks series in order, each on the running total of the ones before it.
// Bars stack negative values down from zero and positive ones up (a mixed
// category keeps both sides apart); areas add every value to one total. A
// missing sample adds nothing; its own top and bottom stay missing. Totals
// stay f64: f32 samples near FLT_MAX still add up to finite endpoints.
inline void stack_series(Slice<const f32> values, f64* positive, f64* negative, bool split, f64* bottom, f64* top) {
  for (usize i = 0; i < values.len; ++i) {
    const f32 v = values[i];
    f64& side = split && v < 0 ? negative[i] : positive[i];
    if (!__builtin_isfinite(v)) {
      bottom[i] = top[i] = __builtin_nan("");
      continue;
    }
    bottom[i] = side;
    side += v;
    top[i] = side;
  }
}

// A bar whose corners round by radius at its low end (left or bottom), its
// high end (right or top), or both: a stack rounds its outer ends only.
inline void bar_path(gfx::Path* out, Rect r, f32 radius, bool round_low, bool round_high, bool horizontal) {
  if (!__builtin_isfinite(r.x0) || !__builtin_isfinite(r.y0) || !__builtin_isfinite(r.x1) || !__builtin_isfinite(r.y1)) return;
  const f32 w = r.w(), h = r.h();
  if (!(w > 0 && h > 0) || !__builtin_isfinite(w) || !__builtin_isfinite(h)) return;
  radius = radius > 0 ? min(radius, min(w, h) * 0.5f) : 0;
  if (!(radius > 0) || (!round_low && !round_high)) {
    gfx::svg_rect(r.x0, r.y0, w, h, 0, 0, out);
    return;
  }
  // Corner radii clockwise from the top left. A vertical bar's high end is its top.
  const f32 hi = round_high ? radius : 0, lo = round_low ? radius : 0;
  const f32 tl = horizontal ? lo : hi, tr = hi, br = horizontal ? hi : lo, bl = lo;
  constexpr f32 k = 0.5522847f;  // a quarter circle's cubic handle
  out->move_to({r.x0 + tl, r.y0});
  out->line_to({r.x1 - tr, r.y0});
  if (tr > 0) out->cubic_to({r.x1 - tr * (1 - k), r.y0}, {r.x1, r.y0 + tr * (1 - k)}, {r.x1, r.y0 + tr});
  out->line_to({r.x1, r.y1 - br});
  if (br > 0) out->cubic_to({r.x1, r.y1 - br * (1 - k)}, {r.x1 - br * (1 - k), r.y1}, {r.x1 - br, r.y1});
  out->line_to({r.x0 + bl, r.y1});
  if (bl > 0) out->cubic_to({r.x0 + bl * (1 - k), r.y1}, {r.x0, r.y1 - bl * (1 - k)}, {r.x0, r.y1 - bl});
  out->line_to({r.x0, r.y0 + tl});
  if (tl > 0) out->cubic_to({r.x0, r.y0 + tl * (1 - k)}, {r.x0 + tl * (1 - k), r.y0}, {r.x0 + tl, r.y0});
  out->close();
}

// Clockwise from twelve o'clock. Integral turns share an exact endpoint.
inline V2 polar_point(V2 center, f32 radius, f64 turns) {
  const f64 a = (turns - floor(turns)) * 6.2831853071795864769;
  return {center.x + (f32)(radius * sin(a)), center.y - (f32)(radius * cos(a))};
}

inline void sector_arc(gfx::Path* out, V2 center, f32 radius, f64 start, f64 end) {
  const u32 n = (u32)ceil(fabs(end - start) * 4);
  V2 p = polar_point(center, radius, start);
  for (u32 i = 1; i <= n; ++i) {
    V2 q = polar_point(center, radius, i == n ? end : start + (end - start) * i / n);
    gfx::svg_arc(p, radius, radius, 0, false, end > start, q, out);
    p = q;
  }
}

inline void sector_path(gfx::Path* out, V2 center, f32 inner, f32 outer, f64 start, f64 end) {
  if (!__builtin_isfinite(center.x) || !__builtin_isfinite(center.y) || !__builtin_isfinite(outer) ||
      !(inner >= 0 && outer > inner && start >= 0 && end <= 1 && end > start))
    return;
  out->move_to(polar_point(center, outer, start));
  sector_arc(out, center, outer, start, end);
  out->line_to(polar_point(center, inner, end));
  if (inner > 0) sector_arc(out, center, inner, end, start);
  out->close();
}

struct PieSweep {
  f64 total = 0, used = 0;
  explicit PieSweep(Slice<const f32> weights) {
    for (f32 w : weights) if (__builtin_isfinite(w) && w > 0) total += w;
  }
  // Same ordered weights as the constructor. An empty slice occupies no angle.
  void next(f32 w, f64* start, f64* end) {
    *start = total ? used / total : 0;
    if (__builtin_isfinite(w) && w > 0) used += w;
    *end = total ? used / total : 0;
  }
};

inline void radar_path(gfx::Path* out, V2 center, LinearScale radius, Slice<const f64> values, u32 categories) {
  if (values.len < 3 || values.len > categories || !__builtin_isfinite(center.x) || !__builtin_isfinite(center.y)) return;
  for (f64 v : values)
    if (!__builtin_isfinite(v) || !__builtin_isfinite(radius.at(v))) return;
  for (usize i = 0; i < values.len; ++i) {
    V2 p = polar_point(center, max(0.0f, radius.at(values[i])), (f64)i / categories);
    if (!i) out->move_to(p);
    else out->line_to(p);
  }
  out->close();
}

}  // namespace iw::ui::charts::detail
