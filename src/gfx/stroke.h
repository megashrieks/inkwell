#pragma once
// Stroking: the outline of a path drawn with a pen, as SVG defines it (caps, joins, the miter
// limit, closed subpaths, dots for zero-length subpaths), as polygons for the exact filler
// (gfx::fill_layers). inkwell icons are stroke_path(icon, {.width = 2, .cap = Round, .join = Round})
// in their 24 unit viewBox.
#include "gfx/path.h"

namespace iw::gfx {

enum class LineCap : u8 { Butt, Round, Square };
enum class LineJoin : u8 { Miter, Round, Bevel };

// SVG's stroke properties and defaults (stroke-width, stroke-linecap, stroke-linejoin,
// stroke-miterlimit), in path units.
struct StrokeStyle {
  f32 width = 1;
  LineCap cap = LineCap::Butt;
  LineJoin join = LineJoin::Miter;
  f32 miter_limit = 4;  // miter length / width above which a miter join becomes a bevel
};

// Appends to out the outline of path stroked with style: closed polygons (Move, Line, Close).
// Their union is the stroke, and they all wind the same way (overlaps at joins, caps and
// self-intersections add up, never cancel), so fill them as one non-zero layer of fill_layers.
// Curves are flattened adaptively, and vertices inside a curve join round whatever style.join is.
// A subpath that is a single point (a moveto followed by a closepath or zero-length segments)
// draws a dot with round caps and an axis-aligned square with square caps, like SVG.
// tolerance: the maximum distance between curves (path curves, round joins and caps) and the
// polylines replacing them, in path units: tolerance_px / xform_scale(m) for a fill under m.
// Temporaries live in the scratch arena; out is only appended to (reuse it to avoid allocating).
void stroke_path(const Path& path, const StrokeStyle& style, f32 tolerance, Path* out);

}  // namespace iw::gfx
