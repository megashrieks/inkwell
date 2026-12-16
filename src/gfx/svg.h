#pragma once
// SVG geometry as gfx::Path in user units: path data (the "d" attribute) and the basic shapes.
// Path data is untrusted input: every read is bounds checked, and malformed data ends the path at
// the last complete command before the error, as SVG's error handling specifies.
//
//   gfx::Path p;
//   gfx::svg_path("M4 12h16M12 4v16", &p);  // a plus sign, two open subpaths
//   gfx::svg_circle(12, 12, 10, &p);
#include "gfx/path.h"

namespace iw::gfx {

// Appends the subpaths of SVG path data d to out: every command (M L H V C S Q T A Z, absolute and
// relative), implicit repetition, the number syntax ("1.5.5" is 1.5 and .5, "-1-2", "1e-3", no
// separators where unambiguous) and arcs as cubic Beziers. A closepath followed by a drawing
// command starts the next subpath at the closed one's start, so out always has a moveto first.
// Returns false when d is malformed; out then ends with the last command before the error.
bool svg_path(Str d, Path* out);

// The elliptical arc of an "A" command from p0 (the current point) to p1 as cubic Beziers of at
// most 90 degrees each (SVG implementation notes: endpoint to center parameterization, radii that
// cannot reach p1 scaled up). Appends nothing when p0 == p1 and a line when a radius is 0.
void svg_arc(V2 p0, f32 rx, f32 ry, f32 x_axis_rotation_deg, bool large_arc, bool sweep, V2 p1, Path* out);

// The basic shapes as SVG 2 defines their equivalent paths (closed, starting at the "3 o'clock"
// point and going clockwise on screen), appended to out. Shapes that do not render (a radius or
// size <= 0) append nothing.
void svg_circle(f32 cx, f32 cy, f32 r, Path* out);
// rx or ry < 0: auto (the other radius).
void svg_ellipse(f32 cx, f32 cy, f32 rx, f32 ry, Path* out);
// rx or ry < 0: auto (the other radius, 0 when both are auto). Both are clamped to half the size.
void svg_rect(f32 x, f32 y, f32 w, f32 h, f32 rx, f32 ry, Path* out);
// An open two-point subpath (a zero-length line still strokes a dot with round caps).
void svg_line(f32 x1, f32 y1, f32 x2, f32 y2, Path* out);
// points: the "points" attribute of polyline (open) and polygon (closed). Returns false for a
// malformed list (or an odd number of coordinates); out then holds the pairs before the error.
bool svg_polyline(Str points, bool closed, Path* out);

// Reads the number at the start of *s, after whitespace and at most one comma (SVG's comma-wsp),
// and advances *s past it. Returns false (leaving *s) at the end or when no valid finite number
// starts there.
bool svg_number(Str* s, f32* out);

}  // namespace iw::gfx
