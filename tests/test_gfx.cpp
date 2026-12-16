// gfx: path filling against exact coverage.
#include "test.h"
#include "gfx/path.h"

namespace iw::test_gfx {

using gfx::Path;

void add_rect(Path& p, Rect r, bool reverse = false) {
  p.move_to({r.x0, r.y0});
  if (reverse) {
    p.line_to({r.x0, r.y1});
    p.line_to({r.x1, r.y1});
    p.line_to({r.x1, r.y0});
  } else {
    p.line_to({r.x1, r.y0});
    p.line_to({r.x1, r.y1});
    p.line_to({r.x0, r.y1});
  }
  p.close();
}

f64 coverage_sum(const u8* m, i32 w, i32 h, i32 stride) {
  f64 sum = 0;
  for (i32 y = 0; y < h; y++)
    for (i32 x = 0; x < w; x++) sum += m[y * stride + x] / 255.0;
  return sum;
}

// Exact area of convex polygon poly inside the unit pixel at (px, py): Sutherland-Hodgman
// clipping against the four pixel edges, then the shoelace formula.
f64 pixel_coverage(const V2* poly, u32 n, f64 px, f64 py) {
  struct P {
    f64 x, y;
  };
  P a[16], b[16];
  for (u32 i = 0; i < n; i++) a[i] = {poly[i].x, poly[i].y};
  // Edges as (axis, bound, keep below): x >= px, x <= px + 1, y >= py, y <= py + 1.
  const struct {
    bool y;
    f64 v;
    bool below;
  } edges[] = {{false, px, false}, {false, px + 1, true}, {true, py, false}, {true, py + 1, true}};
  for (const auto& e : edges) {
    u32 m = 0;
    for (u32 i = 0; i < n; i++) {
      P p = a[i], q = a[(i + 1) % n];
      f64 pv = e.y ? p.y : p.x, qv = e.y ? q.y : q.x;
      bool pin = e.below ? pv <= e.v : pv >= e.v, qin = e.below ? qv <= e.v : qv >= e.v;
      if (pin) b[m++] = p;
      if (pin != qin) {
        f64 t = (e.v - pv) / (qv - pv);
        b[m++] = {p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
      }
    }
    n = m;
    for (u32 i = 0; i < n; i++) a[i] = b[i];
    if (n == 0) return 0;
  }
  f64 area = 0;
  for (u32 i = 0; i < n; i++) area += a[i].x * a[(i + 1) % n].y - a[(i + 1) % n].x * a[i].y;
  return fabs(area) * 0.5;
}

TEST(raster_pixel_aligned_rect) {
  Path p;
  add_rect(p, {2, 2, 6, 5});
  u8 m[8 * 8];
  memset(m, 0xAB, sizeof m);  // every pixel must be written
  gfx::fill_path(p, {}, m, 8, 8, 8);
  u32 bad = 0;
  for (i32 y = 0; y < 8; y++) {
    for (i32 x = 0; x < 8; x++) {
      bool in = x >= 2 && x < 6 && y >= 2 && y < 5;
      if (m[y * 8 + x] != (in ? 255 : 0)) bad++;
    }
  }
  EXPECT_EQ(bad, 0);
}

TEST(raster_fractional_edges) {
  // Edges at half and quarter pixels: coverage is the covered fraction of each pixel.
  Path p;
  add_rect(p, {1.5f, 1.25f, 4.5f, 3.75f});
  u8 m[6 * 5];
  gfx::fill_path(p, {}, m, 6, 5, 6);
  auto at = [&](i32 x, i32 y) { return (i32)m[y * 6 + x]; };
  EXPECT_EQ(at(1, 1), 96);   // 0.5 x 0.75
  EXPECT_EQ(at(2, 1), 191);  // 0.75
  EXPECT_EQ(at(1, 2), 128);  // 0.5
  EXPECT_EQ(at(2, 2), 255);
  EXPECT_EQ(at(4, 3), 96);
  EXPECT_EQ(at(5, 2), 0);
  EXPECT_EQ(at(0, 0), 0);
  EXPECT_NEAR(coverage_sum(m, 6, 5, 6), 3.0 * 2.5, 0.05);
}

TEST(raster_nonzero_winding) {
  u8 m[10 * 10];
  Path p;
  add_rect(p, {1, 1, 6, 6});
  add_rect(p, {4, 4, 9, 9});  // same direction: the overlap (winding 2) stays fully covered
  gfx::fill_path(p, {}, m, 10, 10, 10);
  EXPECT_EQ(m[5 * 10 + 5], 255);
  EXPECT_EQ(m[2 * 10 + 2], 255);
  EXPECT_EQ(m[8 * 10 + 8], 255);
  EXPECT_EQ(m[8 * 10 + 2], 0);

  p.clear();
  add_rect(p, {1, 1, 9, 9});
  add_rect(p, {3, 3, 7, 7}, true);  // opposite direction: a hole
  gfx::fill_path(p, {}, m, 10, 10, 10);
  EXPECT_EQ(m[5 * 10 + 5], 0);
  EXPECT_EQ(m[2 * 10 + 2], 255);
  EXPECT_EQ(m[1 * 10 + 8], 255);
}

// Random triangles, many partly or fully outside the mask, against exact per pixel coverage.
TEST(raster_triangles_match_exact_coverage) {
  constexpr i32 w = 10, h = 8, stride = 13;
  u8 m[stride * (h + 1)];
  Rng rng;
  rng.state = 5;
  u32 bad_triangles = 0, canaries = 0;
  i32 worst = 0;
  for (u32 t = 0; t < 400; t++) {
    V2 v[3];
    for (V2& q : v) q = {rng.range(-6, 16), rng.range(-6, 14)};
    Path p;
    p.move_to(v[0]);
    p.line_to(v[1]);
    p.line_to(v[2]);
    p.close();
    memset(m, 0xAB, sizeof m);
    gfx::fill_path(p, {}, m, w, h, stride);
    bool ok = true;
    for (i32 y = 0; y < h; y++) {
      for (i32 x = 0; x < w; x++) {
        i32 want = (i32)(pixel_coverage(v, 3, x, y) * 255.0 + 0.5);
        i32 err = abs(m[y * stride + x] - want);
        worst = max(worst, err);
        if (err > 1) ok = false;
      }
      for (i32 x = w; x < stride; x++) canaries += m[y * stride + x] != 0xAB;
    }
    for (i32 x = 0; x < stride; x++) canaries += m[h * stride + x] != 0xAB;
    bad_triangles += !ok;
  }
  EXPECTF(bad_triangles == 0, "%u of 400 triangles off by more than 1/255 somewhere (worst %d/255)", bad_triangles,
          worst);
  EXPECT_EQ(canaries, 0);  // nothing written outside w x h
}

TEST(raster_curves_within_flattening_tolerance) {
  constexpr f32 kTolerance = 0.1f;  // raster.cpp: kFlattenTolerance, px
  // Circle of radius 20 from four cubic arcs: the polyline stays inside the convex outline, by
  // at most the tolerance.
  constexpr f32 r = 20, k = 0.5522847f * r, cx = 24, cy = 24;
  Path p;
  p.move_to({cx + r, cy});
  p.cubic_to({cx + r, cy + k}, {cx + k, cy + r}, {cx, cy + r});
  p.cubic_to({cx - k, cy + r}, {cx - r, cy + k}, {cx - r, cy});
  p.cubic_to({cx - r, cy - k}, {cx - k, cy - r}, {cx, cy - r});
  p.cubic_to({cx + k, cy - r}, {cx + r, cy - k}, {cx + r, cy});
  p.close();
  u8 m[48 * 48];
  gfx::fill_path(p, {}, m, 48, 48, 48);
  f64 area = 3.14159265358979 * r * r, perimeter = 2 * 3.14159265358979 * r;
  f64 sum = coverage_sum(m, 48, 48, 48);
  EXPECT(sum <= area + 0.5);
  EXPECT(sum >= area - perimeter * kTolerance);

  // Parabolic segment (quad from p0 to p2, control p1, closed by the chord): 2/3 of the
  // control triangle.
  p.clear();
  p.move_to({2, 18});
  p.quad_to({10, -2}, {18, 18});
  p.close();
  u8 q[20 * 20];
  gfx::fill_path(p, {}, q, 20, 20, 20);
  f64 exact = 2.0 / 3.0 * 160.0, curve_length = 26.81;  // arc length of the parabola
  sum = coverage_sum(q, 20, 20, 20);
  EXPECT(sum <= exact + 0.5);
  EXPECT(sum >= exact - curve_length * kTolerance);
}

TEST(raster_transform_and_bounds) {
  Path p;
  add_rect(p, {0, 0, 2, 1});
  gfx::Xform m = {2, 0, 0, -2, 1, 6};  // scale 2, flip y (font units are y up), offset
  Rect b = gfx::bounds(p, m);
  EXPECT_EQ(b, (Rect{1, 4, 5, 6}));
  u8 px[8 * 8];
  gfx::fill_path(p, m, px, 8, 8, 8);
  EXPECT_EQ(px[4 * 8 + 1], 255);
  EXPECT_EQ(px[5 * 8 + 4], 255);
  EXPECT_EQ(px[3 * 8 + 1], 0);
  EXPECT_EQ(px[4 * 8 + 5], 0);
  EXPECT_NEAR(coverage_sum(px, 8, 8, 8), 8, 0.01);
  EXPECT(gfx::bounds(Path{}, m).empty());
}

// Regression (font fuzzer, UBSan): clipping at x = 0 split a nearly horizontal segment at a point
// whose y rounded onto an endpoint, and the zero-height piece's NaN slope poisoned the rest of its
// row. The sliver (a line there and back) covers nothing; the rect around it keeps exact values
// (fractions chosen away from rounding ties, so float noise cannot flip a byte).
TEST(raster_zero_height_clip_piece) {
  Path p;
  add_rect(p, {0.25f, 3, 3.75f, 3.75f});
  p.move_to({-1, 3.5f});
  p.line_to({1, nextafterf(3.5f, 4.0f)});  // crosses x = 0 at y = 3.5 + ulp / 2, which rounds to 3.5
  p.close();
  const u8 want[4 * 6] = {
      0,   0,   0,   0,    //
      0,   0,   0,   0,    //
      0,   0,   0,   0,    //
      143, 191, 191, 143,  // 0.75 x 0.75, 0.75
      0,   0,   0,   0,    //
      0,   0,   0,   0,
  };
  for (u32 filler = 0; filler < 2; filler++) {
    u8 m[4 * 6];
    memset(m, 0xAB, sizeof m);
    if (filler == 0) {
      gfx::fill_path(p, {}, m, 4, 6, 4);
    } else {
      gfx::FillLayer layer = {&p, {}, gfx::FillRule::NonZero};
      gfx::fill_layers(Slice<const gfx::FillLayer>(&layer, 1), m, 4, 6, 4);
    }
    u32 bad = 0;
    for (u32 i = 0; i < sizeof m; i++) bad += m[i] != want[i];
    EXPECTF(bad == 0, "%s: %u of 24 pixels differ (row 3: %u %u %u %u)", filler ? "fill_layers" : "fill_path", bad,
            m[12], m[13], m[14], m[15]);
  }
}

TEST(raster_truncated_path_is_bounded) {
  auto check_fill = [](const Path& p, bool expect_empty) {
    u8 m[8 * 8];
    memset(m, 0xAB, sizeof m);
    gfx::fill_path(p, {}, m, 8, 8, 8);
    u32 untouched = 0;
    u32 nonzero = 0;
    for (u8 v : m) {
      if (v == 0xAB) untouched++;
      if (v != 0) nonzero++;
    }
    EXPECT_EQ(untouched, 0u);
    if (expect_empty) EXPECT_EQ(nonzero, 0u);
    else EXPECT(nonzero > 0u);
  };

  // Non-empty verbs with null/empty points buffer.
  {
    Path p;
    p.verbs.push(gfx::Verb::Move);
    p.verbs.push(gfx::Verb::Line);
    p.verbs.push(gfx::Verb::Quad);
    p.verbs.push(gfx::Verb::Cubic);
    p.verbs.push(gfx::Verb::Close);
    check_fill(p, true);
  }
  // Truncated Quad (needs 2 points, only 1 available).
  {
    Path p;
    p.verbs.push(gfx::Verb::Move);
    p.points.push({1, 1});
    p.verbs.push(gfx::Verb::Quad);
    p.points.push({4, 2});
    check_fill(p, true);
  }
  // Truncated Cubic (needs 3 points, only 2 available).
  {
    Path p;
    p.verbs.push(gfx::Verb::Move);
    p.points.push({1, 1});
    p.verbs.push(gfx::Verb::Cubic);
    p.points.push({2, 2});
    p.points.push({4, 2});
    check_fill(p, true);
  }
  // Valid contour followed by a truncated Cubic must keep the valid contour and not read OOB.
  {
    Path p;
    add_rect(p, {1, 1, 5, 5});
    p.verbs.push(gfx::Verb::Cubic);
    p.points.push({6, 6});
    check_fill(p, false);
  }
}

}  // namespace iw::test_gfx
