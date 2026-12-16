// Stroking by offsetting polylines. Each subpath is flattened (curves within the tolerance, without
// the chord bias: see add_quad in raster.cpp). The outline of an open subpath is its left side
// forward, a cap, its right side backward and a cap (one polygon); a closed one gets one polygon
// per side. At a vertex, the side outside the turn gets the join (miter, round arc or bevel). The
// side inside the turn connects through the point where the two offset lines meet when both
// segments are long enough, else through the vertex itself (the pivot), which leaves small
// overlapping loops. As a chain, such an outline is the sum of one rectangle per segment, one
// wedge per join and the caps, all wound the same way, so the winding number of a point counts
// the pieces covering it and the non-zero rule fills their union.
#include "gfx/stroke.h"
#include "gfx/weighted_internal.h"

namespace iw::gfx {

namespace stroker {

constexpr f32 kPi = 3.14159265358979f;
constexpr u32 kMaxArcSegments = 1024;
constexpr u32 kMaxCurveSegments = 256;
// Coordinates beyond this are malformed input and dropped, so squared lengths stay finite.
constexpr f32 kHuge = 1e18f;

struct Pt {
  V2 p;
  bool corner;  // a path vertex, joined with style.join; false: inside a flattened curve (round)
};

// Growable array in the scratch arena: growing leaves the old block to the enclosing scope.
template<typename T> struct Buf {
  T* data = nullptr;
  u32 len = 0, cap = 0;
  void push(T v) {
    if (len == cap) {
      u32 c = cap ? cap * 2 : 64;
      T* d = arena_array<T>(scratch(), c);
      if (len) memcpy((void*)d, (const void*)data, len * sizeof(T));
      data = d;
      cap = c;
    }
    u32 n = len;
    data[n] = v;
    len = n + 1;
  }
};

IW_INLINE V2 normal(V2 d) { return {-d.y, d.x}; }  // d turned by +90 degrees
IW_INLINE f32 cross(V2 a, V2 b) { return a.x * b.y - a.y * b.x; }
// Turns v by -angle, given that angle's cosine and sine.
IW_INLINE V2 turn_back(V2 v, f32 cs, f32 sn) { return {v.x * cs + v.y * sn, v.y * cs - v.x * sn}; }

u32 curve_segments(f32 v) {
  if (!(v > 1)) return 1;  // also NaN
  return v >= (f32)kMaxCurveSegments ? kMaxCurveSegments : (u32)ceilf(v);
}

template<bool Weighted> struct Stroker {
  weighted::Interior* inner = nullptr;
  StrokeStyle style;
  f32 hw = 0;          // half the width
  f32 max_step = 0;    // largest angle of one segment of a round join or cap
  f32 cos_step = 0;    // cosf(max_step): joins turning less need no arc points
  f32 merge2 = 0;      // consecutive points closer than this (squared) merge
  Path* out = nullptr;
  bool poly_open = false;
  V2 last;

  void emit(V2 q) {
    if (!poly_open) {
      out->move_to(q);
      poly_open = true;
    } else if (!(q == last)) {
      out->line_to(q);
    }
    last = q;
  }
  void close_poly() {
    if (poly_open) out->close();
    poly_open = false;
  }

  u32 arc_segments(f32 angle) const {
    f32 m = ceilf(angle / max_step - 0.001f);
    if (!(m > 1)) return 1;  // also NaN
    return m >= (f32)kMaxArcSegments ? kMaxArcSegments : (u32)m;
  }

  // The points between the ends of an arc of radius hw around c, from direction u (unit) turning
  // by -angle (the opposite of normal()), which is the way every outline piece winds. The ends are
  // on the circle (the caller emits them); the points between move out to the radius that gives
  // the polygon the sector's area, so small round caps keep their weight.
  void arc(V2 c, V2 u, f32 angle) {
    u32 m = arc_segments(angle);
    if (m < 2) return;
    f32 step = angle / (f32)m, sn = sinf(step), cs = cosf(step);
    // Fan area with ends at hw and m - 1 points at r = hw f: (m - 2) f^2 + 2 f = angle / sin(step).
    f32 k = angle / sn;
    f32 f = m == 2 ? 0.5f * k : (sqrtf(1 + (f32)(m - 2) * k) - 1) / (f32)(m - 2);
    V2 v = u;
    for (u32 i = 1; i < m; i++) {
      v = turn_back(v, cs, sn);
      emit(c + v * (hw * f));
    }
  }

  // A zero-length subpath: a dot (round caps) or an axis-aligned square (square caps).
  void point(V2 p) {
    if (style.cap == LineCap::Square) {
      emit(p + V2{hw, hw});
      emit(p + V2{hw, -hw});
      emit(p + V2{-hw, -hw});
      emit(p + V2{-hw, hw});
    } else if (style.cap == LineCap::Round) {
      u32 m = max(arc_segments(2 * kPi), 4u);
      f32 step = 2 * kPi / (f32)m, sn = sinf(step), cs = cosf(step);
      f32 r = hw * sqrtf(step / sn);  // the polygon's area is the circle's
      V2 v = {1, 0};
      for (u32 i = 0; i < m; i++) {
        emit(p + v * r);
        v = turn_back(v, cs, sn);
      }
    }
    close_poly();
  }

  // From p + hw normal(d) to p - hw normal(d) around the end of a side going in direction d.
  void cap(V2 p, V2 d) {
    V2 n = normal(d);
    if (style.cap == LineCap::Square) {
      emit(p + (n + d) * hw);
      emit(p + (d - n) * hw);
    } else if (style.cap == LineCap::Round) {
      arc(p, n, kPi);
    }
  }

  // The vertex at, from direction d0 (segment of length len0) to d1 (len1), on the side toward
  // normal(). turn: +1 when the path turns toward this side, -1 when away, 0 straight on.
  // *used: how much of the incoming segment the previous join took on this side (updated for the
  // outgoing one). first: the first vertex of a closed loop, whose incoming segment's start is
  // not known yet.
  void join(const Pt& at, V2 d0, V2 d1, f32 len0, f32 len1, i32 turn, bool first, f32* used) {
    V2 p = at.p, n0 = normal(d0), n1 = normal(d1);
    f32 dt = dot(d0, d1), denom = 1 + dt;
    if (turn >= 0) {
      if (denom > 1e-4f && !first) {
        f32 c = hw * fabsf(cross(d0, d1)) / denom;  // from p to where the offset lines meet
        if (*used + c <= len0 && c <= len1) {
          emit(p + (n0 + n1) * (hw / denom));
          *used = c;
          return;
        }
      }
      emit(p + n0 * hw);
      emit(p);
      emit(p + n1 * hw);
      *used = 0;
      return;
    }
    *used = 0;
    LineJoin j = at.corner ? style.join : LineJoin::Round;
    if (j == LineJoin::Round && dt >= cos_step) {
      // A turn small enough for one arc segment (every vertex inside a curve): the miter point,
      // where the offset lines meet, is closer to the arc than a bevel (half its area error) and
      // one point instead of two.
      emit(p + (n0 + n1) * (hw / denom));
      return;
    }
    emit(p + n0 * hw);
    if (j == LineJoin::Miter) {
      // SVG's limit on miter length / width, which is 1 / cos(turn angle / 2).
      if (denom > 0 && denom * style.miter_limit * style.miter_limit >= 2) {
        V2 m = p + (n0 + n1) * (hw / denom);
        if (fabsf(m.x) < kHuge && fabsf(m.y) < kHuge) emit(m);
      }
    } else if (j == LineJoin::Round) {
      arc(p, n0, atan2f(fabsf(cross(d0, d1)), dt));
    }
    emit(p + n1 * hw);
  }

  // The side of polyline q (n >= 2 points) toward normal(): an open polyline from its first
  // offset point to its last (the caller adds the caps), a closed one as a whole loop.
  void side(const Pt* q, u32 n, bool closed, const i8* turn) {
    u32 s_in = closed ? n - 1 : 0;
    V2 d_in = q[(s_in + 1) % n].p - q[s_in].p;
    f32 len_in = length(d_in);
    d_in = d_in / len_in;
    if (!closed) emit(q[0].p + normal(d_in) * hw);
    f32 used = 0;
    for (u32 v = closed ? 0 : 1, end = closed ? n : n - 1; v < end; v++) {
      V2 d_out = q[(v + 1) % n].p - q[v].p;
      f32 len_out = length(d_out);
      d_out = d_out / len_out;
      join(q[v], d_in, d_out, len_in, len_out, turn[v], closed && v == 0, &used);
      d_in = d_out;
      len_in = len_out;
    }
    if (!closed) emit(q[n - 1].p + normal(d_in) * hw);
  }

  // With round joins the stroke is every point within hw of the polyline. A closed convex polyline
  // at most 2 hw across in x or y encloses nothing farther than that (a point inside has the
  // polyline above and below it, and left and right), so its inside side adds only crossings:
  // small circles and dots draw as one polygon. Returns +1 when the side toward normal() is that
  // side, -1 for the other one, 0 when both sides are needed.
  i32 covered_side(const Pt* q, u32 n, const i8* turn) const {
    i32 sign = 0;
    u32 flips = 0;
    f32 last_dx = 0;
    Rect b = {q[0].p.x, q[0].p.y, q[0].p.x, q[0].p.y};
    for (u32 i = 0; i < n; i++) {
      if (turn[i] != 0) {
        if (sign != 0 && turn[i] != sign) return 0;  // turns both ways: not convex
        sign = turn[i];
      }
      f32 dx = q[(i + 1) % n].p.x - q[i].p.x;
      if (dx != 0) {
        flips += last_dx != 0 && (dx > 0) != (last_dx > 0);
        last_dx = dx;
      }
      b = {min(b.x0, q[i].p.x), min(b.y0, q[i].p.y), max(b.x1, q[i].p.x), max(b.y1, q[i].p.y)};
    }
    // One revolution: the direction's x component changes sign twice around the loop (the last
    // change, back to the first segment, is not counted above), more for a star polygon.
    if (sign == 0 || flips > 2 || min(b.w(), b.h()) > 2 * hw) return 0;
    return sign;
  }

  // Strokes one flattened subpath (consecutive points already distinct). drawn: it had a drawing
  // command, so a single point is a dot (a lone moveto draws nothing).
  void subpath(Pt* q, u32 n, bool closed, bool drawn) {
    if (closed && n >= 2) {
      V2 d = q[n - 1].p - q[0].p;
      if (dot(d, d) <= merge2) {
        q[0].corner = true;
        n--;
      }
    }
    if (n == 0) return;
    if (n == 1) {
      if (drawn) point(q[0].p);
      return;
    }
    ArenaScope scope(scratch());
    // Each vertex's turn as seen walking forward. Walking backward sees the opposite turn: deciding
    // once keeps exactly one side outside the turn, even for a reversal (cross product 0).
    i8* turn = arena_array<i8>(scratch(), n);
    for (u32 v = 0; v < n; v++) {
      turn[v] = 0;
      if (!closed && (v == 0 || v == n - 1)) continue;
      V2 d0 = q[v].p - q[(v + n - 1) % n].p, d1 = q[(v + 1) % n].p - q[v].p;
      f32 c = cross(d0, d1);
      turn[v] = c > 0 ? 1 : c < 0 ? -1 : dot(d0, d1) > 0 ? 0 : -1;
    }
    Pt* r = arena_array<Pt>(scratch(), n);
    i8* rturn = arena_array<i8>(scratch(), n);
    for (u32 i = 0; i < n; i++) {
      u32 j = closed ? (n - i) % n : n - 1 - i;
      r[i] = q[j];
      rturn[i] = (i8)-turn[j];
    }
    if (closed) {
      i32 covered = style.join == LineJoin::Round ? covered_side(q, n, turn) : 0;
      u32 begin = out->verbs.len;
      if (covered <= 0) {
        side(q, n, true, turn);
        close_poly();
      }
      u32 split = out->verbs.len;
      if (covered >= 0) {
        side(r, n, true, rturn);
        close_poly();
      }
      if constexpr (Weighted) {
        if (inner) {
          f32 area = 0;
          for (u32 j = 0; j < n; ++j) area += cross(q[j].p, q[(j + 1) % n].p);
          *inner = area > 0 ? weighted::Interior{begin, split} : weighted::Interior{split, out->verbs.len};
          inner = nullptr;
        }
      }
      return;
    }
    u32 start_side = out->verbs.len;
    side(q, n, false, turn);
    u32 end_side = out->verbs.len;
    V2 d_end = q[n - 1].p - q[n - 2].p, d_start = q[0].p - q[1].p;
    cap(q[n - 1].p, d_end / length(d_end));
    u32 back = out->verbs.len;
    side(r, n, false, rturn);
    if constexpr (Weighted) {
      if (inner) {
        f32 area = 0;
        for (u32 j = 1; j < n; ++j) area += cross(q[j - 1].p, q[j].p);
        *inner = area > 0 ? weighted::Interior{start_side + 1, end_side} : weighted::Interior{back + 1, out->verbs.len};
        inner = nullptr;
      }
    }
    cap(q[0].p, d_start / length(d_start));
    close_poly();
  }
};

}  // namespace stroker

template<bool Weighted>
static void stroke_impl(const Path& path, const StrokeStyle& style, f32 tolerance, Path* out, weighted::Interior* inner) {
  using namespace stroker;
  f32 hw = style.width * 0.5f;
  if (!(hw > 0 && hw < kHuge)) return;
  ArenaScope scope(scratch());
  Stroker<Weighted> s;
  s.inner = inner;
  s.style = style;
  constexpr f32 kMaxMiterLimit = 1000.0f;
  s.style.miter_limit = style.miter_limit >= 1.0f ? min(style.miter_limit, kMaxMiterLimit) : 0.0f;
  s.hw = hw;
  f32 tol = tolerance > 0 ? tolerance : hw * 0.01f;  // also NaN
  s.max_step = tol < hw ? 2 * acosf(1 - tol / hw) : kPi / 2;
  s.max_step = min(s.max_step, kPi / 2);
  s.cos_step = cosf(s.max_step);
  s.merge2 = tol * 1e-3f * (tol * 1e-3f);
  s.out = out;

  Buf<Pt> pts;
  auto add = [&](V2 q, bool corner) {
    if (!(fabsf(q.x) < kHuge && fabsf(q.y) < kHuge)) return;  // also NaN
    if (pts.len) {
      Pt& l = pts.data[pts.len - 1];
      V2 d = q - l.p;
      if (dot(d, d) <= s.merge2) {
        l.corner = l.corner || corner;
        return;
      }
    }
    pts.push({q, corner});
  };
  V2 start{}, cur{};
  bool has_move = false;
  bool drawn = false;
  const V2* p = path.points.data;
  const V2* end = p + path.points.len;
  for (Verb v : path.verbs) {
    u32 need = v == Verb::Move || v == Verb::Line ? 1 : v == Verb::Quad ? 2 : v == Verb::Cubic ? 3 : 0;
    if ((usize)(end - p) < need) break;  // malformed path: fewer points than its verbs need
    if (v != Verb::Move && !has_move) {
      p += need;
      continue;
    }
    if (v != Verb::Move && v != Verb::Close && pts.len == 0) add(cur, true);  // a subpath after a close
    switch (v) {
      case Verb::Move:
        s.subpath(pts.data, pts.len, false, drawn);
        pts.len = 0;
        start = cur = p[0];
        has_move = true;
        add(cur, true);
        drawn = false;
        break;
      case Verb::Line:
        cur = p[0];
        add(cur, true);
        drawn = true;
        break;
      case Verb::Quad: {
        V2 p0 = cur, p1 = p[0], p2 = p[1], dd = p0 - p1 * 2 + p2;
        u32 n = curve_segments(sqrtf(length(dd) / (4 * tol)));
        V2 shift = dd * (-1.0f / (6.0f * (f32)(n * n)));  // -B'' dt^2 / 12: unbiased, see add_quad in raster.cpp
        for (u32 i = 1; i < n; i++) {
          f32 t = (f32)i / (f32)n, mt = 1 - t;
          add(p0 * (mt * mt) + p1 * (2 * mt * t) + p2 * (t * t) + shift, false);
        }
        cur = p2;
        add(cur, true);
        drawn = true;
        break;
      }
      case Verb::Cubic: {
        V2 p0 = cur, p1 = p[0], p2 = p[1], p3 = p[2], da = p0 - p1 * 2 + p2, db = p1 - p2 * 2 + p3;
        u32 n = curve_segments(sqrtf(3 * max(length(da), length(db)) / (4 * tol)));
        f32 k = -1.0f / (2.0f * (f32)(n * n));  // -B''(t) dt^2 / 12 = k ((1 - t) da + t db)
        for (u32 i = 1; i < n; i++) {
          f32 t = (f32)i / (f32)n, mt = 1 - t;
          add(p0 * (mt * mt * mt) + p1 * (3 * mt * mt * t) + p2 * (3 * mt * t * t) + p3 * (t * t * t) +
                  (da * mt + db * t) * k,
              false);
        }
        cur = p3;
        add(cur, true);
        drawn = true;
        break;
      }
      case Verb::Close:
        s.subpath(pts.data, pts.len, true, true);
        pts.len = 0;
        cur = start;
        drawn = false;
        break;
    }
    p += need;
  }
  s.subpath(pts.data, pts.len, false, drawn);
}

void stroke_path(const Path& path, const StrokeStyle& style, f32 tolerance, Path* out) {
  stroke_impl<false>(path, style, tolerance, out, nullptr);
}

void weighted::stroke(const Path& path, const StrokeStyle& style, f32 tolerance, Path* out, Interior* inner) {
  *inner = {};
  stroke_impl<true>(path, style, tolerance, out, inner);
}

}  // namespace iw::gfx
