#pragma once
// Vector paths and an antialiased path filler. Used for glyph outlines and icons.
#include "base/base.h"

namespace iw::gfx {

enum class Verb : u8 { Move, Line, Quad, Cubic, Close };

struct Path {
  Array<Verb> verbs;
  Array<V2> points;  // Move/Line: 1, Quad: 2 (control, end), Cubic: 3 (control, control, end)

  void clear() {
    verbs.clear();
    points.clear();
  }
  void move_to(V2 p) {
    verbs.push(Verb::Move);
    points.push(p);
  }
  void line_to(V2 p) {
    verbs.push(Verb::Line);
    points.push(p);
  }
  void quad_to(V2 c, V2 p) {
    verbs.push(Verb::Quad);
    points.push(c);
    points.push(p);
  }
  void cubic_to(V2 c1, V2 c2, V2 p) {
    verbs.push(Verb::Cubic);
    points.push(c1);
    points.push(c2);
    points.push(p);
  }
  void close() { verbs.push(Verb::Close); }
};

// Affine transform: x' = a x + c y + e, y' = b x + d y + f.
struct Xform {
  f32 a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
};
IW_INLINE V2 apply(const Xform& m, V2 p) { return {m.a * p.x + m.c * p.y + m.e, m.b * p.x + m.d * p.y + m.f}; }
IW_INLINE V2 apply_vector(const Xform& m, V2 v) { return {m.a * v.x + m.c * v.y, m.b * v.x + m.d * v.y}; }
// The transform that applies inner first, then outer.
inline Xform compose(const Xform& outer, const Xform& inner) {
  return {outer.a * inner.a + outer.c * inner.b, outer.b * inner.a + outer.d * inner.b,
          outer.a * inner.c + outer.c * inner.d, outer.b * inner.c + outer.d * inner.d,
          outer.a * inner.e + outer.c * inner.f + outer.e, outer.b * inner.e + outer.d * inner.f + outer.f};
}

// How much m stretches lengths at most (its largest singular value). Converts a tolerance in
// pixels to path units: tolerance_px / xform_scale(m).
inline f32 xform_scale(const Xform& m) {
  f32 s = m.a * m.a + m.b * m.b + m.c * m.c + m.d * m.d;
  f32 det = m.a * m.d - m.b * m.c;
  return sqrtf(0.5f * (s + sqrtf(max(s * s - 4 * det * det, 0.0f))));
}

// Bounds of the transformed control points (contains the curve, may be slightly larger).
// Empty rect for an empty path.
Rect bounds(const Path& path, const Xform& m);

// Fills path, transformed by m into pixel space (y down), into an 8-bit coverage mask of w x h
// pixels (stride bytes per row). Every pixel of the w x h area is written; geometry outside it is
// clipped. Open subpaths are closed implicitly. Fill rule: non-zero winding, computed as the
// clamped absolute signed area: exact for glyphs, whose contours never overlap with mixed
// directions, and the fastest filler. Overlapping contours (stroke outlines, arbitrary paths) need
// fill_layers.
void fill_path(const Path& path, const Xform& m, u8* out, i32 w, i32 h, i32 stride);

enum class FillRule : u8 { NonZero, EvenOdd };

// A region for fill_layers: where the winding number of path (transformed by m into pixel space)
// is non-zero, or odd. Open subpaths are closed implicitly.
struct FillLayer {
  const Path* path = nullptr;
  Xform m;
  FillRule rule = FillRule::NonZero;
};

// Default curve flattening tolerance of fill_layers, px.
constexpr f32 kFillTolerance = 0.05f;

// Fills the union of the layers into an 8-bit coverage mask like fill_path, with exact area
// coverage: a pixel gets the area of its intersection with the union, whatever the contours do
// (overlaps, self-intersections, opposite directions). So the pieces of a stroke outline neither
// darken shared edges nor cancel, and a fill (one layer) plus its stroke outline (another layer)
// are their union. tolerance: the maximum distance between curves and the polylines that replace
// them, px (flattened without bias: the polylines straddle the curves). Up to 65535 layers. The
// work is about (pixel rows + edge ends + crossings) x the edges crossing each, so it suits UI
// shapes and icons, not paths with thousands of edges in one row. Temporaries live in the scratch
// arena (no heap allocation).
void fill_layers(Slice<const FillLayer> layers, u8* out, i32 w, i32 h, i32 stride, f32 tolerance = kFillTolerance);

}  // namespace iw::gfx
