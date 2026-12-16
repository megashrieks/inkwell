// Quad math shared by every renderer. This one source compiles as GLSL 330 (the GL backend
// prepends type aliases), as HLSL shader model 4 (fxc, at build time), as MSL (quad.metal) and as
// C++ (the CPU rasterizer defines the vector types), so every backend computes the same pixels.
// Common subset only: float, int (loop counters), bool, float2, float4, float2(x, y), float4(x, y, z, w),
// arithmetic, comparisons, scalar ?:, abs, min, max, clamp, floor, sqrt, exp, log, sin, cos, atan2,
// length, smoothstep, saturate, lerp, f-suffixed literals, .x .y .z .w access, for loops, no out
// parameters.

// Premultiplied background layers, before element opacity and glyph coverage.
float4 background_over(float4 layer, float4 under) { return layer + under * (1.0f - layer.w); }

// Signed distance from p to a rounded box centered at the origin with half size b. r holds the
// corner radii: top-left, top-right, bottom-right, bottom-left (y down).
float sd_box(float2 p, float2 b, float4 r) {
  float rad = p.x < 0.0f ? (p.y < 0.0f ? r.x : r.w) : (p.y < 0.0f ? r.y : r.z);
  rad = min(rad, min(b.x, b.y));
  float2 q = abs(p) - b + rad;
  return min(max(q.x, q.y), 0.0f) + length(max(q, 0.0f)) - rad;
}

// Unit gradient of sd_box at p: the direction away from the nearest edge.
float2 sd_box_normal(float2 p, float2 b, float4 r) {
  float rad = p.x < 0.0f ? (p.y < 0.0f ? r.x : r.w) : (p.y < 0.0f ? r.y : r.z);
  rad = min(rad, min(b.x, b.y));
  float qx = abs(p.x) - b.x + rad, qy = abs(p.y) - b.y + rad;
  float sx = p.x < 0.0f ? -1.0f : 1.0f, sy = p.y < 0.0f ? -1.0f : 1.0f;
  if (qx > 0.0f && qy > 0.0f) {
    float l = length(float2(qx, qy));
    return float2(sx * qx / l, sy * qy / l);
  }
  return qx > qy ? float2(sx, 0.0f) : float2(0.0f, sy);
}

// Transforms. A quad's space maps to device px by x' = a x + c y + e, y' = b x + d y + f (CSS
// matrix order). Shaders get the inverse linear part inv = (a', b', c', d') of (a, b, c, d) and the
// translation t = (e, f).

// The quad's space position of device position p.
float2 to_local(float2 p, float4 inv, float2 t) {
  float dx = p.x - t.x, dy = p.y - t.y;
  return float2(inv.x * dx + inv.z * dy, inv.y * dx + inv.w * dy);
}

// Device px per unit of the quad's space across an edge with unit normal n (in the quad's space):
// 1 / |inverse transpose * n|. Turns distances in the quad's space into device px for
// antialiasing, so edges stay one device px soft under any scale, rotation or skew.
float aa_scale(float2 n, float4 inv) {
  return 1.0f / max(length(float2(inv.x * n.x + inv.y * n.y, inv.z * n.x + inv.w * n.y)), 1e-20f);
}

// One device px in the quad's space, at most (the reciprocal of the smallest singular value of the
// linear part m = (a, b, c, d)): how far antialiasing reaches. 0 when m is singular (nothing to draw).
float aa_extent(float4 m) {
  float det = m.x * m.w - m.y * m.z;
  float p = m.x * m.x + m.y * m.y + m.z * m.z + m.w * m.w;
  float smax = sqrt(0.5f * (p + sqrt(max(p * p - 4.0f * det * det, 0.0f))));
  // Where abs(det) <= 1e-12, the 0 comes out of the division: 0 over a divisor that is never 0,
  // even in a division computed before the tests. As the quotient is always used, the divisor's
  // test decides results (without it, a zero m gives 0 / 0), so no compiler may drop it. The two
  // tests differ, so they do not merge into one select of a plain smax / abs(det). stop_blend and
  // seam_weight take their fallback out of the division the same way.
  return (abs(det) > 1e-12f ? smax : 0.0f) / (abs(det) >= 1e-12f ? abs(det) : 1.0f);
}

// Coverage of a pixel whose center lies at signed distance d (the quad's space) from an edge, k
// device px per unit. softness > 0 blurs the edge over [-softness, softness] instead.
float edge_coverage(float d, float softness, float k) {
  return softness > 0.0f ? 1.0f - smoothstep(-softness, softness, d) : saturate(0.5f - d * k);
}

// Premultiplied color of a rect pixel at signed distance d. The border band (inside the edge)
// blends from border_color to fill, then the edge coverage applies.
float4 rect_pixel(float4 fill, float4 border_color, float d, float border, float softness, float k) {
  float4 c = fill;
  if (border > 0.0f) c = lerp(border_color, fill, saturate(0.5f - (d + border) * k));
  return c * edge_coverage(d, softness, k);
}

// Coverage of the pixel centered at p by a rounded clip rect (x0, y0, x1, y1).
float clip_coverage(float2 p, float4 rect, float4 radius) {
  float2 half_size = float2(rect.z - rect.x, rect.w - rect.y) * 0.5f;
  float2 center = float2(rect.x, rect.y) + half_size;
  return saturate(0.5f - sd_box(p - center, half_size, radius));
}

// Device coordinate snapped to the 1/256 px grid GPU rasterizers snap vertices to.
float snap256(float v) { return floor(v * 256.0f + 0.5f) * (1.0f / 256.0f); }

// 1 when the pixel center p is inside the clip rect, 0 outside: what clamping an untransformed quad
// to the clip rect gives, for transformed quads (their corners cannot be clamped).
float clip_rect_test(float2 p, float4 rect) {
  return p.x >= snap256(rect.x) && p.x < snap256(rect.z) && p.y >= snap256(rect.y) && p.y < snap256(rect.w) ? 1.0f
                                                                                                         : 0.0f;
}

// Growing r by d on every side.
float4 grow(float4 r, float2 d) { return float4(r.x - d.x, r.y - d.y, r.z + d.x, r.w + d.y); }

// How far (in sigmas, at most 3) an outer shadow of this alpha can still change a pixel: outside a
// convex shape, at distance d, its blur is at most Phi(-d / sigma) <= exp(-d^2 / 2 sigma^2) / 2,
// which times alpha drops below half a level (0.5 / 255) past sigma sqrt(2 ln(255 alpha)). the class compiler's
// shadows (alpha 0.05 to 0.25) reach 2.3 to 2.9 sigma instead of 3.
float shadow_reach(float alpha) {
  float a = 255.0f * alpha;
  return a > 1.0f ? min(3.0f, sqrt(2.0f * log(a))) : 0.0f;
}

// The rect (in the quad's space) a quad rasterizes: its shape plus the room antialiasing (aa: one
// device px in the quad's space), soft edges and shadow blur need. Untransformed glyphs and images
// keep their rect: pixel centers inside it sample, the rest is outside. Transformed glyphs grow by
// half a texel (texel: the size of one in the quad's space), where the zero ring the atlas keeps
// around each glyph fades them out; transformed images by aa, for their antialiased edges.
// shadow: offset x, y, spread (grown for outer, shrunk for inset shadows), sigma; alpha: the
// shadow color's.
float4 quad_extent(float4 rect, float kind, float softness, float4 shadow, float alpha, float aa, float transformed,
                   float2 texel) {
  if (kind == 0.0f) return grow(rect, float2(aa + softness, aa + softness));
  if (kind == 1.0f) return transformed > 0.0f ? grow(rect, texel * 0.5f) : rect;
  if (kind == 2.0f) return transformed > 0.0f ? grow(rect, float2(aa, aa)) : rect;
  if (kind == 3.0f) {
    float4 s = float4(rect.x + shadow.x - shadow.z, rect.y + shadow.y - shadow.z, rect.z + shadow.x + shadow.z,
                      rect.w + shadow.y + shadow.z);
    if (!(s.x < s.z && s.y < s.w)) return float4(0.0f, 0.0f, 0.0f, 0.0f);  // spread swallowed the shape
    float pad = aa + (shadow.w >= 0.25f ? shadow_reach(alpha) * shadow.w : 0.0f);
    return grow(s, float2(pad, pad));
  }
  return grow(rect, float2(aa, aa));
}

// Box shadows: the shadow shape blurred by a Gaussian, cut out of the box (outer) or kept inside it
// (inset), as CSS specifies (Backgrounds 3, 7.1).

// A shadow corner radius: box corner radius r grown by spread s. When growing past a smaller radius
// the spread is scaled by 1 + (r / s - 1)^3, so sharp corners stay sharp (CSS Backgrounds 3, 7.1.1).
float spread_radius(float r, float s) {
  if (s <= 0.0f) return max(r + s, 0.0f);
  if (r >= s) return r + s;
  float t = r / s - 1.0f;
  return r + s * (1.0f + t * t * t);
}

// erf, Abramowitz and Stegun 7.1.27 (absolute error below 5e-4, no exp).
float erf_approx(float x) {
  float a = abs(x);
  float t = 1.0f + (0.278393f + (0.230389f + 0.078108f * (a * a)) * a) * a;
  t = t * t;
  float v = 1.0f - 1.0f / (t * t);
  return x < 0.0f ? -v : v;
}

// The Gaussian integral (k = 1 / (sigma sqrt 2)) over the row [-left, right] at x.
float row_blur(float x, float left, float right, float k) {
  return 0.5f * (erf_approx((x + left) * k) - erf_approx((x - right) * k));
}

// The box row at distance u from its top or bottom edge: the half extent beside a corner arc of
// radius rad (b.x where the row is past the arc).
float row_extent(float u, float bx, float rad) {
  float d = min(u - rad, 0.0f);
  return bx - rad + sqrt(max(rad * rad - d * d, 0.0f));
}

// Rows p.y - y for y in [y0, y1] (one corner zone, all its rows on one side of the center, beside
// corners of radius rl on the left and rr on the right), blurred across exactly and weighted by the
// Gaussian at y: midpoint samples, six across a zone a quarter sigma tall or more, fewer across
// shorter ones (corners small next to the blur), whose rows hardly differ. The weights come by
// recurrence (three exp instead of one per sample): w(y + dy) = w(y) r(y) and r(y + dy) = r(y) q.
float zone_blur(float2 p, float2 b, float rl, float rr, float sigma, float k, float y0, float y1) {
  if (!(y1 > y0)) return 0.0f;
  float n = clamp(floor(4.0f * (y1 - y0) / sigma) + 1.0f, 1.0f, 6.0f);
  float dy = (y1 - y0) / n;
  float y = y0 + dy * 0.5f;
  float is2 = 1.0f / (sigma * sigma);
  float w = exp(-0.5f * (y * y) * is2);
  float r = 1.0f, q = 1.0f;
  if (n > 1.0f) {
    r = exp(-(y * dy + 0.5f * dy * dy) * is2);
    q = exp(-(dy * dy) * is2);
  }
  bool same = rl == rr;  // the usual case: one extent serves both sides
  float sum = 0.0f;
  for (int i = 0; i < 6; i++) {
    if (float(i) >= n) break;
    float u = b.y - abs(p.y - y);
    float left = row_extent(u, b.x, rl);
    float right = left;
    if (!same) right = row_extent(u, b.x, rr);
    sum += row_blur(p.x, left, right, k) * w;
    w *= r;
    r *= q;
    y += dy;
  }
  return sum * dy * (0.39894228f / sigma);
}

// The box blurred across rows: rows of the straight part are exact (erf in both directions), the
// corner zones sampled (zone_blur). The Gaussian is cut at 3 sigma.
float blurred_rows(float2 p, float2 b, float4 r, float sigma) {
  float k = 0.70710678f / sigma;
  float low = p.y - b.y, high = p.y + b.y;  // the box rows, as offsets from p
  float start = clamp(-3.0f * sigma, low, high), end = clamp(3.0f * sigma, low, high);
  float top = max(r.x, r.y), bottom = max(r.z, r.w);
  float a = max(start, low + bottom), e = min(end, high - top);
  float v = 0.0f;
  if (e > a) v = row_blur(p.x, b.x, b.x, k) * 0.5f * (erf_approx(e * k) - erf_approx(a * k));
  v += zone_blur(p, b, r.w, r.z, sigma, k, max(start, low), min(end, low + bottom));  // bottom rows
  v += zone_blur(p, b, r.x, r.y, sigma, k, max(start, high - top), min(end, high));  // top rows
  return v;
}

// Coverage at p (from the center) of the box with half size b and corner radii r, blurred by a
// Gaussian of standard deviation sigma > 0. The rounded-rect closed form after Evan Wallace (exact
// across rows, sampled along them), integrated across the axis nearest the edge normal (rows
// become columns near horizontal edges), with the straight rows exact: within 2/255 of the true
// convolution everywhere (tests/test_gpu.cpp checks it against a numeric integral).
float blurred_box(float2 p, float2 b, float4 r, float sigma) {
  if (!(b.x > 0.0f && b.y > 0.0f)) return 0.0f;
  float lim = min(b.x, b.y);
  float4 rc = float4(min(r.x, lim), min(r.y, lim), min(r.z, lim), min(r.w, lim));
  // Transposed (columns as rows, the top-right and bottom-left corners trade places) when the
  // nearest edge is horizontal.
  bool tr = abs(p.y) - b.y > abs(p.x) - b.x;
  return blurred_rows(float2(tr ? p.y : p.x, tr ? p.x : p.y), float2(tr ? b.y : b.x, tr ? b.x : b.y),
                      float4(rc.x, tr ? rc.w : rc.y, rc.z, tr ? rc.y : rc.w), sigma);
}

// Pixels of the quad kinds that need no texture, at l (the quad's space; device px without a
// transform). transformed: 1 when the quad's clip entry has a transform, whose inverse linear part
// is inv (aa_scale), else 0. The shader variants without transforms pass a literal 0, so they
// compile without the transform math (HLSL's ?: evaluates both sides: the transform-only work sits
// behind if statements).

// Dashed and dotted borders (CSS border-style), drawn the way Chrome draws them: dashes three
// border widths long with gaps of two (two and one from 3 px wide), dots one width across and one
// apart (round from 3 px wide), the gaps stretched or shrunk so the pattern fits. A rounded outline
// is one closed path, dashed from where the top side leaves the top-left corner; a square one is
// dashed side by side, each side with a dash at both ends.

float fitted_period(float len, float dash, float gap, float open) {
  // Of n or n + 1 dashes, choose the gap closer to the desired one. An open path has one fewer gap.
  float n = floor((len + open * gap) / (dash + gap));
  float gaps = n - open;
  // gaps is a whole number (open is 0 or 1), so where gaps > 0, max(gaps, 1) is gaps: the divisor
  // is never 0, even in a division computed before the test.
  float g0 = gaps > 0.0f ? (len - n * dash) / max(gaps, 1.0f) : 1e20f;
  float g1 = (len - (n + 1.0f) * dash) / (gaps + 1.0f);
  float g = g1 <= 0.0f || abs(g0 - gap) < abs(g1 - gap) ? g0 : g1;
  return dash + g;
}

// The coverage (0..1) of the border's pattern at q (from the box center): half size b, corner radii
// r, border width w; style 1 dashed, 2 dotted.
float border_pattern(float2 q, float2 b, float4 r, float w, float style, float turned, float4 inv) {
  float h = w * 0.5f;
  float2 cb = float2(b.x - h, b.y - h);  // the border's centerline: the box inset by half the border
  if (!(cb.x > 0.0f && cb.y > 0.0f)) return 1.0f;
  float lim = min(b.x, b.y);
  float4 rc = float4(max(min(r.x, lim) - h, 0.0f), max(min(r.y, lim) - h, 0.0f), max(min(r.z, lim) - h, 0.0f),
                     max(min(r.w, lim) - h, 0.0f));
  bool rounded = max(max(r.x, r.y), max(r.z, r.w)) > 0.0f;
  bool dots = style > 1.5f;
  bool round_dot = dots && w >= 3.0f;
  // s: the position along the dashed path, len: its length.
  float s = 0.0f;
  float len = 0.0f;
  float2 ds = float2(1.0f, 0.0f);  // local gradient of path position
  bool corner = false;
  if (rounded) {
    float quarter = 1.5707963f;
    // Each completed corner replaces two radius-length straights by a quarter circle.
    float trim = quarter - 2.0f;
    float width = 2.0f * cb.x, height = 2.0f * cb.y;
    len = 2.0f * (width + height) + trim * (rc.x + rc.y + rc.z + rc.w);
    bool top = q.y < 0.0f, left = q.x < 0.0f;
    float rad = left ? (top ? rc.x : rc.w) : (top ? rc.y : rc.z);
    // Start of this arc, measured from the end of the top-left arc (phase zero).
    if (left && top) s = -quarter * rad;
    else {
      s = width - rc.x - rad;
      if (!top) s += height + trim * rc.y;
      if (left) s += width + trim * rc.z;
    }
    float ax = abs(q.x) - cb.x + rad, ay = abs(q.y) - cb.y + rad;
    if (ax > 0.0f && ay > 0.0f) {
      corner = true;
      if (rad > 0.0f) {
        bool across = (q.x > 0.0f) == (q.y < 0.0f);  // top-right and bottom-left start on a horizontal side
        s += atan2(across ? ax : ay, across ? ay : ax) * rad;
        float2 tangent = float2(q.y < 0.0f ? ay : -ay, q.x < 0.0f ? -ax : ax);
        ds = tangent * (rad / max(ax * ax + ay * ay, 1e-20f));
      } else {
        // The entire corner projects to one join. Only the centerline offset of a round dot varies.
        ds = float2(0.0f, 0.0f);
      }
    } else if (ax > ay + 1e-3f) {  // the left or right side (ties, on a square corner's diagonal: the other)
      s += top != left ? quarter * rad - ay : ay;
      ds = float2(0.0f, q.x >= 0.0f ? 1.0f : -1.0f);  // the center column belongs to the right run
    } else {  // the top or bottom side
      s += top != left ? ax : quarter * rad - ax;
      ds = float2(q.y < 0.0f ? 1.0f : -1.0f, 0.0f);
    }
  } else {
    // Square: each side on its own, corner to corner. Dotted sides start past their first corner,
    // and every corner square shows a dot, as in Chrome.
    if (dots && abs(q.x) > b.x - w && abs(q.y) > b.y - w) return 1.0f;
    bool vertical = abs(q.x) - b.x > abs(q.y) - b.y;
    if (vertical) ds = float2(0.0f, 1.0f);
    s = vertical ? q.y + b.y : q.x + b.x;
    len = 2.0f * (vertical ? b.y : b.x);
    if (dots) {
      s -= w;
      len -= w;
    }
  }
  float dash = dots ? w : (w >= 3.0f ? 2.0f * w : 3.0f * w);
  float gap = dots ? w : (w >= 3.0f ? w : 2.0f * w);
  if (len <= 2.0f * dash) return 1.0f;  // no room for a pattern: solid
  float period = fitted_period(len, dash, gap, rounded ? 0.0f : 1.0f);
  float t = s - floor(s / period) * period;  // into the period, which starts with a dash
  float inside = t < dash ? min(t, dash - t) : -min(t - dash, period - t);
  if (round_dot) {  // round dots centered where the dashes start, on the centerline
    float along = t > 0.5f * period ? t - period : t;
    float off = sd_box(q, cb, rc);
    float norm = length(float2(along, off));
    inside = h - norm;
    if ((turned > 0.0f || corner) && norm > 0.0f)
      ds = (ds * along + sd_box_normal(q, cb, rc) * off) * (1.0f / norm);
  }
  if (turned > 0.0f || corner) {
    if (turned > 0.0f) ds = float2(inv.x * ds.x + inv.y * ds.y, inv.z * ds.x + inv.w * ds.y);
    float slope = length(ds);
    inside *= 1.0f / (slope > 0.0f ? slope : 1.0f);  // keep the unscaled phase at a point join
  }
  // Square dots are a pixel or two: an eighth of a pixel of antialiasing keeps them crisp, as in
  // Chrome (a full pixel would gray them where a fitted gap drifts across the pixel grid).
  return saturate(0.5f + inside * (dots && !round_dot ? 8.0f : 1.0f));
}

// Angle from a horizontal tangent to the junction of two border colors on the
// outer arc: intersect the circle with the line (x,y) = t * (vertical,horizontal).
float border_join_angle(float h, float v) {
  return 2.0f * atan2(sqrt(h), sqrt(h) + sqrt(2.0f * v) + 1e-20f);
}

// Measure one side along its straight run and its share of the two adjacent
// arcs. Fit whole periods between joins so the next side starts at exactly the
// same phase, even if its dots or dashes have a different size.
float side_pattern(float2 p, float2 half_size, float4 radii, float4 w, float style, float owner, float width,
                   float turned, float4 inv) {
  float lim = min(half_size.x, half_size.y);
  bool horizontal = owner == 1.0f || owner == 4.0f;
  float half_len = horizontal ? half_size.x : half_size.y;
  float pos = horizontal ? p.x : p.y;
  float inward = horizontal ? half_size.y + (owner == 1.0f ? p.y : -p.y)
                            : half_size.x + (owner == 8.0f ? p.x : -p.x);
  bool dots = style > 1.5f;
  float dash = dots ? width : (width >= 3.0f ? 2.0f : 3.0f) * width;
  float gap = dots || width >= 3.0f ? width : 2.0f * width;
  float s = pos + half_len, len = 2.0f * half_len, period;
  // Local gradients of path position and inward depth, in (along, inward) coordinates.
  float2 ds = float2(1.0f, 0.0f), di = float2(0.0f, 1.0f);
  bool on_arc = false;
  if (max(max(radii.x, radii.y), max(radii.z, radii.w)) > 0.0f) {
    float r0 = min(lim, horizontal ? (owner == 1.0f ? radii.x : radii.w) : (owner == 8.0f ? radii.x : radii.y));
    float r1 = min(lim, horizontal ? (owner == 1.0f ? radii.y : radii.z) : (owner == 8.0f ? radii.w : radii.z));
    float quarter = 1.5707963f;
    float a0 = horizontal ? border_join_angle(width, w.w) : quarter - border_join_angle(w.x, width);
    float a1 = horizontal ? border_join_angle(width, w.y) : quarter - border_join_angle(w.z, width);
    s += r0 * a0 - r0;
    len += r0 * a0 - r0 - r1 + r1 * a1;
    float rad = pos < 0.0f ? r0 : r1;
    float u = abs(pos) - half_len + rad, v = rad - inward;
    if (rad > 0.0f && u > 0.0f && v > 0.0f) {
      float phi = atan2(u, v), rho = length(float2(u, v));
      s = pos < 0.0f ? r0 * (a0 - phi) : len - r1 * (a1 - phi);
      inward = rad - rho;
      on_arc = true;
      float signed_u = pos < 0.0f ? -u : u;
      ds = float2(v, signed_u) * (rad / (rho * rho));  // derivative of rad * phi, even at identity
      di = float2(-signed_u, v) * (1.0f / rho);
    }
    if (len <= dash) return 1.0f;
    period = len / max(1.0f, floor(len / (gap + dash) + 0.5f));
  } else {
    if (dots && half_len - abs(pos) < width && inward < width) return 1.0f;
    if (dots) { s -= width; len -= width; }
    if (len <= 2.0f * dash) return 1.0f;
    period = fitted_period(len, dash, gap, 1.0f);
    if (!dots || width < 3.0f) s -= dash * 0.5f;  // square runs start with a whole dash
  }
  float along = s - period * floor(s / period + 0.5f);
  float dist = dash * 0.5f - abs(along);
  bool round_dot = dots && width >= 3.0f;
  if (round_dot) {
    float off = inward - width * 0.5f;
    float norm = length(float2(along, off));
    dist = width * 0.5f - norm;
    if ((on_arc || turned > 0.0f) && norm > 0.0f) ds = (ds * along + di * off) * (1.0f / norm);
  }
  if (turned > 0.0f) {
    float cross_grad = owner == 1.0f || owner == 8.0f ? ds.y : -ds.y;
    float2 grad = horizontal ? float2(ds.x, cross_grad) : float2(cross_grad, ds.x);
    dist *= aa_scale(grad, inv);
  } else if (on_arc) dist *= 1.0f / max(length(ds), 1e-20f);
  return saturate(0.5f + dist * (dots && !round_dot ? 8.0f : 1.0f));
}

// Signed distance (device px) between two distance/width scores. Multiplying
// through by the widths keeps exact diagonal ties at the middle of the AA ramp.
float join_weight(float numerator, float2 grad, float turned, float4 inv) {
  if (turned > 0.0f) grad = float2(inv.x * grad.x + inv.y * grad.y, inv.z * grad.x + inv.w * grad.y);
  float g2 = grad.x * grad.x + grad.y * grad.y;
  if (numerator * numerator >= 0.25f * g2) return numerator >= 0.0f ? 1.0f : 0.0f;
  return 0.5f + numerator / sqrt(g2);
}

// The four nearest-side cells are intersections of pairwise half-planes.
// Normalize only at a multiple junction so the colors form a partition of unity.
float4 join_weights(float4 d, float4 w, float turned, float4 inv) {
  float tr = w.x <= 0.0f ? 0.0f : w.y <= 0.0f ? 1.0f : join_weight(d.y*w.x-d.x*w.y, float2(-w.x,-w.y), turned, inv);
  float tb = w.x <= 0.0f ? 0.0f : w.z <= 0.0f ? 1.0f : join_weight(d.z*w.x-d.x*w.z, float2(0.0f,-w.x-w.z), turned, inv);
  float tl = w.x <= 0.0f ? 0.0f : w.w <= 0.0f ? 1.0f : join_weight(d.w*w.x-d.x*w.w, float2(w.x,-w.w), turned, inv);
  float rb = w.y <= 0.0f ? 0.0f : w.z <= 0.0f ? 1.0f : join_weight(d.z*w.y-d.y*w.z, float2(w.z,-w.y), turned, inv);
  float rl = w.y <= 0.0f ? 0.0f : w.w <= 0.0f ? 1.0f : join_weight(d.w*w.y-d.y*w.w, float2(w.w+w.y,0.0f), turned, inv);
  float bl = w.z <= 0.0f ? 0.0f : w.w <= 0.0f ? 1.0f : join_weight(d.w*w.z-d.z*w.w, float2(w.z,w.w), turned, inv);
  float4 v = float4(w.x > 0.0f ? min(tr,min(tb,tl)) : 0.0f, w.y > 0.0f ? min(1.0f-tr,min(rb,rl)) : 0.0f,
                    w.z > 0.0f ? min(1.0f-tb,min(1.0f-rb,bl)) : 0.0f,
                    w.w > 0.0f ? 1.0f-max(tl,max(rl,bl)) : 0.0f);
  return v * (1.0f / max(v.x+v.y+v.z+v.w, 1e-20f));
}

// Asymmetric border: coverage of the outer box minus its padding box. The straight
// edges extend to their actual inset, regardless of where the box midpoint falls.
// Only the circular corners need an additional constraint on the inner contour.
float4 border_weights(float2 l, float4 box, float4 radii, float4 sh, float flags, float turned, float4 inv, bool palette) {
  float4 zero = float4(0.0f,0.0f,0.0f,0.0f);
  // Decode the shadow varyings as four unsigned widths only in this effect.
  float4 w = float4(sh.x < 0.0f ? sh.x + 4096.0f : sh.x, sh.y < 0.0f ? sh.y + 4096.0f : sh.y,
                    sh.z < 0.0f ? sh.z + 4096.0f : sh.z, sh.w * 2.0f);
  float2 half_size = float2(box.z - box.x, box.w - box.y) * 0.5f;
  float2 p = l - (float2(box.x, box.y) + half_size);
  float t = l.y - box.y, r = box.z - l.x, b = box.w - l.y, a = l.x - box.x;
  float rad = p.x < 0.0f ? (p.y < 0.0f ? radii.x : radii.w) : (p.y < 0.0f ? radii.y : radii.z);
  rad = min(rad, min(half_size.x, half_size.y));
  float dx = rad - min(a, r), dy = rad - min(t, b);
  bool arc = rad > 0.0f && dx > 0.0f && dy > 0.0f;
  float kx = 1.0f, ky = 1.0f;
  if (turned > 0.0f) {
    kx = aa_scale(float2(1.0f, 0.0f), inv);
    ky = aa_scale(float2(0.0f, 1.0f), inv);
  }
  // Select the closest straight edge in device space on BOTH contours. Choosing
  // it before scaling on just one contour gives coincident edges different AA.
  float ex = -min(a, r) * kx, ey = -min(t, b) * ky;
  float outer_d = max(ex, ey), k = ex > ey ? kx : ky;
  if (arc) {
    float2 n = float2(p.x < 0.0f ? -dx : dx, p.y < 0.0f ? -dy : dy);
    float norm = length(n);
    if (turned > 0.0f) k = aa_scale(n * (1.0f / norm), inv);
    outer_d = max(outer_d, (norm - rad) * k);
  }
  float outer = saturate(0.5f - outer_d);
  if (outer <= 0.0f) return zero;
  float style = floor(flags * 0.0625f);
  // The two local padding edges and their ellipse define the inside of the
  // adjoining curved band independently of any opposite side's straight stroke.
  float4 edge = float4((w.x - t) * ky, (w.y - r) * kx, (w.z - b) * ky, (w.w - a) * kx);
  float corner_d = -1e20f;
  float band = 0.0f;
  if (arc) {
    float wx = p.x < 0.0f ? w.w : w.y, wy = p.y < 0.0f ? w.x : w.z;
    corner_d = max(p.x < 0.0f ? edge.w : edge.y, p.y < 0.0f ? edge.x : edge.z);
    float rx = rad - wx, ry = rad - wy;
    if (rx > 0.0f && ry > 0.0f) {
      float2 e = float2(dx / rx, dy / ry);
      float norm = length(e);
      float2 grad = float2((p.x < 0.0f ? -e.x : e.x) / rx, (p.y < 0.0f ? -e.y : e.y) / ry);
      if (turned > 0.0f) grad = float2(inv.x * grad.x + inv.y * grad.y, inv.z * grad.x + inv.w * grad.y);
      corner_d = max(corner_d, (norm - 1.0f) * norm / max(length(grad), 1e-20f));
    }
    if (wx > 0.0f || wy > 0.0f) band = saturate(0.5f + corner_d);
  }
  float inner = 0.0f;
  if (box.z - box.x > w.y + w.w && box.w - box.y > w.x + w.z) {
    float d = max(max(edge.w, edge.y), max(edge.x, edge.z));
    inner = saturate(0.5f - max(d, corner_d));
  }
  float coverage = max(outer - inner, 0.0f);
  if (coverage <= 0.0f) return zero;
  if (!palette && style == 0.0f) return float4(coverage,0.0f,0.0f,0.0f);
  float4 d = float4(t,r,b,a);
  float4 v = zero;
  if (band < 1.0f) v = join_weights(d,w,turned,inv);
  if (arc) {
    float4 adjacent = float4(p.y < 0.0f ? w.x : 0.0f, p.x >= 0.0f ? w.y : 0.0f,
                             p.y >= 0.0f ? w.z : 0.0f, p.x < 0.0f ? w.w : 0.0f);
    if (adjacent.x+adjacent.y+adjacent.z+adjacent.w > 0.0f) {
      // An opposite stroke only competes where it reaches the corner. Its
      // padding edge and the adjoining curved band are independent AA ramps.
      float reach = max(p.y < 0.0f ? (w.z > 0.0f ? edge.z : -1e20f) : (w.x > 0.0f ? edge.x : -1e20f),
                        p.x < 0.0f ? (w.y > 0.0f ? edge.y : -1e20f) : (w.w > 0.0f ? edge.w : -1e20f));
      band = 1.0f - (1.0f-band)*saturate(0.5f+reach);
      if (band > 0.0f) v = lerp(v,join_weights(d,adjacent,turned,inv),band);
    }
  }
  if (style > 0.0f) {
#ifdef IW_HLSL
    // fxc inlines the entire arc/dash calculation. Rotate the sides through one copy,
    // returning to top-first order. The CPU and other shader compilers keep their straight-line path.
    [loop]
    for (int side = 1; side <= 8; side *= 2) {
      float weight = v.x;
      if (weight > 0.0f) {
        float width = side == 1 ? w.x : side == 2 ? w.y : side == 4 ? w.z : w.w;
        weight *= side_pattern(p,half_size,radii,w,style,float(side),width,turned,inv);
      }
      v = float4(v.y,v.z,v.w,weight);
    }
#else
    if (v.x > 0.0f) v.x *= side_pattern(p,half_size,radii,w,style,1.0f,w.x,turned,inv);
    if (v.y > 0.0f) v.y *= side_pattern(p,half_size,radii,w,style,2.0f,w.y,turned,inv);
    if (v.z > 0.0f) v.z *= side_pattern(p,half_size,radii,w,style,4.0f,w.z,turned,inv);
    if (v.w > 0.0f) v.w *= side_pattern(p,half_size,radii,w,style,8.0f,w.w,turned,inv);
#endif
  }
  if (!palette) return float4(coverage*(v.x+v.y+v.z+v.w),0.0f,0.0f,0.0f);
  return v * coverage;
}

// CSS gradients (gpu::Gradient). gradient_t: where l (the quad's space) is along the gradient, 0
// at its start, 1 at its end; kind 0 linear (geom: the gradient line's start and its direction
// over its length), 1 radial (the center and the reciprocals of the ending shape's radii), 2 conic
// (the center and the start angle in turns: the angle clockwise from up, wrapped into [0, 1)).
// Map a sample into the first tile; a negative offset or one past the extent lies in a gap.
float gradient_offset(float l, float origin, float period) {
  float d = l - origin;
  if (period > 0.0f) d -= period * floor(d / period);
  return d;
}

float gradient_t(float2 l, float4 geom, float kind) {
  float dx = l.x - geom.x, dy = l.y - geom.y;
  if (kind == 0.0f) return dx * geom.z + dy * geom.w;
  if (kind == 1.0f) return length(float2(dx * geom.z, dy * geom.w));
  float a = atan2(dx, -dy) * 0.159154943f - geom.z;
  return a - floor(a);
}

// One unit of the quad's space in t, at l: the width hard stops antialias over.
float gradient_unit(float2 l, float4 geom, float kind) {
  if (kind == 0.0f) return length(float2(geom.z, geom.w));
  if (kind == 1.0f) return max(abs(geom.z), abs(geom.w));
  return 0.159154943f / max(length(float2(l.x - geom.x, l.y - geom.y)), 1.0f);
}

// How far t is from stop position a to b, for blending their colors: straight from a to b, but
// over at least aa (in t) around their middle, so hard stops get an antialiased edge.
// A gradient's color at t (each backend's gradient_fill) is its first stop's, blended toward each
// next stop in turn by stop_blend (positions ascending), each blend starting from the color so
// far: where a hard stop's blend and the next stop's overlap (within aa of it), it stays continuous.
// Where w <= 0 (stops at one t, aa 0), the step at a comes out of the division, 0 or 1 over 1
// (see aa_extent). A NaN w gives 0, as before: the numerator is NaN then, and saturate(NaN) is 0.
float stop_blend(float t, float a, float b, float aa) {
  float d = b - a, w = max(d, aa);
  return saturate((w <= 0.0f ? (t < a ? 0.0f : 1.0f) : t - a - 0.5f * (d - w)) / (w > 0.0f ? w : 1.0f));
}

// How much of a conic gradient's pixel at t lies across its seam (t 0 and 1 meet there), aa wide.
// Where aa <= 0, the 0 comes out of the division, saturate(0.5 - 1 / 1) (see aa_extent); a NaN aa
// gives saturate(NaN), 0, as before.
float seam_weight(float t, float aa) {
  return saturate(0.5f - (aa > 0.0f ? min(t, 1.0f - t) : 1.0f) / (aa <= 0.0f ? 1.0f : aa));
}

// sRGB's transfer function, from linear light (0..1).
float srgb_encode(float v) {
  return v <= 0.0031308f ? 12.92f * v : 1.055f * exp(log(v) * 0.416666667f) - 0.055f;
}

// One channel of CSS's hslToRgb: n 0 (red), 8 (green), 4 (blue); h in degrees, s and l 0..1.
float hsl_channel(float n, float h, float s, float l) {
  float k = n + h * 0.0333333333f;
  k = k - floor(k * 0.0833333333f) * 12.0f;
  return l - s * min(l, 1.0f - l) * max(-1.0f, min(min(k - 3.0f, 9.0f - k), 1.0f));
}

// The premultiplied sRGB color of c, a gradient color interpolated in space (gpu::GradientSpace):
// 0 sRGB (c itself), 1 linear sRGB, 2 Oklab, 3 Oklch (premultiplied L and C, the hue in degrees),
// 4 HSL (the hue in degrees, premultiplied s and l). Out of gamut colors are clipped.
float4 gradient_rgb(float4 c, float space) {
  float a = c.w;
  if (space == 0.0f) return float4(min(max(c.x, 0.0f), a), min(max(c.y, 0.0f), a), min(max(c.z, 0.0f), a), a);
  if (a <= 0.0f) return float4(0.0f, 0.0f, 0.0f, 0.0f);
  float r = 0.0f, g = 0.0f, b = 0.0f;
  if (space == 4.0f) {
    float s = c.y / a, l = c.z / a;
    r = hsl_channel(0.0f, c.x, s, l);
    g = hsl_channel(8.0f, c.x, s, l);
    b = hsl_channel(4.0f, c.x, s, l);
    return float4(saturate(r) * a, saturate(g) * a, saturate(b) * a, a);
  }
  if (space == 1.0f) {
    r = c.x / a;
    g = c.y / a;
    b = c.z / a;
  } else {
    float L = c.x / a, A = c.y / a, B = c.z / a;
    if (space == 3.0f) {
      float h = c.z * 0.0174532925f;
      A = c.y / a * cos(h);
      B = c.y / a * sin(h);
    }
    float l_ = L + 0.3963377774f * A + 0.2158037573f * B;
    float m_ = L - 0.1055613458f * A - 0.0638541728f * B;
    float s_ = L - 0.0894841775f * A - 1.2914855480f * B;
    float l3 = l_ * l_ * l_, m3 = m_ * m_ * m_, s3 = s_ * s_ * s_;
    r = 4.0767416621f * l3 - 3.3077115913f * m3 + 0.2309699292f * s3;
    g = -1.2684380046f * l3 + 2.6097574011f * m3 - 0.3413193965f * s3;
    b = -0.0041960863f * l3 - 0.7034186147f * m3 + 1.7076147010f * s3;
  }
  return float4(srgb_encode(saturate(r)) * a, srgb_encode(saturate(g)) * a, srgb_encode(saturate(b)) * a, a);
}
// Premultiplied color of a rect pixel: rect (x0, y0, x1, y1), corner radii, border width, color
// (premultiplied) and style (0 solid, border_pattern's otherwise: the fill shows between dashes),
// soft edge.
float4 rect_quad(float2 l, float4 rect, float4 radius, float4 fill, float4 border_color, float border, float softness,
                 float style, float transformed, float4 inv) {
  float2 half_size = float2(rect.z - rect.x, rect.w - rect.y) * 0.5f;
  float2 q = l - (float2(rect.x, rect.y) + half_size);
  float k = 1.0f;
  if (transformed > 0.0f) k = aa_scale(sd_box_normal(q, half_size, radius), inv);
  float4 bc = border_color;
  if (style > 0.0f && border > 0.0f)
    bc = lerp(fill, border_color, border_pattern(q, half_size, radius, border, style, transformed, inv));
  return rect_pixel(fill, bc, sd_box(q, half_size, radius), border, softness, k);
}

float local_mask_coverage(float2 l, float4 r, float4 radius, float4 inv) {
  float2 half_size = float2(r.z - r.x, r.w - r.y) * 0.5f;
  float2 p = l - (float2(r.x, r.y) + half_size);
  return saturate(0.5f - sd_box(p, half_size, radius) * aa_scale(sd_box_normal(p, half_size, radius), inv));
}

// Distance to the padding contour in device pixels. Test each corner against its own
// edges: an asymmetric inset can leave an arc wider than half the padding box.
float ellipse_distance(float2 l, float4 box, float4 rx, float4 ry, float4 inv) {
  float left = l.x - box.x, right = box.z - l.x, top = l.y - box.y, bottom = box.w - l.y;
  float d = max(-min(left, right) * aa_scale(float2(1.0f, 0.0f), inv),
                -min(top, bottom) * aa_scale(float2(0.0f, 1.0f), inv));
  for (int i = 0; i < 4; i++) {
    bool east = i == 1 || i == 2, south = i >= 2;
    float dx = rx.x - (east ? right : left), dy = ry.x - (south ? bottom : top);
    if (rx.x > 0.0f && ry.x > 0.0f && dx > 0.0f && dy > 0.0f) {
      float2 e = float2(dx / rx.x, dy / ry.x);
      float n = length(e);
      float2 g = float2((east ? e.x : -e.x) / rx.x, (south ? e.y : -e.y) / ry.x);
      float2 device_grad = float2(inv.x * g.x + inv.y * g.y, inv.z * g.x + inv.w * g.y);
      d = max(d, (n - 1.0f) * n / max(length(device_grad), 1e-20f));
    }
    rx = float4(rx.y, rx.z, rx.w, rx.x);
    ry = float4(ry.y, ry.z, ry.w, ry.x);
  }
  return d;
}

float4 ellipse_spread(float4 r, float g) {
  return float4(spread_radius(r.x, g), spread_radius(r.y, g), spread_radius(r.z, g), spread_radius(r.w, g));
}

float ellipse_row_inset(float u, float rx, float ry) {
  if (ry <= 0.0f || u >= ry) return 0.0f;
  float t = 1.0f - u / ry;
  return rx * (1.0f - sqrt(max(1.0f - t * t, 0.0f)));
}

// Centers whose whole +/-margin square lies inside the contour. Each corner
// cuts deepest at the end of the square nearest its edge. For a sharp mask,
// stay out of corner boxes entirely: its AA uses the approximate ellipse SDF.
float2 ellipse_interior_span(float y, float4 box, float4 rx, float4 ry, float margin, bool blurred) {
  float top = y - box.y - margin, bottom = box.w - y - margin;
  if (top < 0.0f || bottom < 0.0f) return float2(1.0f, 0.0f);
  float left = max(top < ry.x ? rx.x : 0.0f, bottom < ry.w ? rx.w : 0.0f);
  float right = max(top < ry.y ? rx.y : 0.0f, bottom < ry.z ? rx.z : 0.0f);
  if (blurred) {
    left = max(ellipse_row_inset(top, rx.x, ry.x), ellipse_row_inset(bottom, rx.w, ry.w));
    right = max(ellipse_row_inset(top, rx.y, ry.y), ellipse_row_inset(bottom, rx.z, ry.z));
  }
  return float2(box.x + left + margin, box.z - right - margin);
}

float ellipse_shadow(float2 l, float4 box, float4 rx, float4 ry, float4 sh, float inset, float cut, float4 inv) {
#ifdef IW_TEST_ELLIPSE_PIXEL
  IW_TEST_ELLIPSE_PIXEL();
#endif
  float cov = saturate(0.5f - ellipse_distance(l, box, rx, ry, inv) - cut);
  float mask = inset > 0.0f ? cov : 1.0f - cov;
  if (mask <= 0.0f) return 0.0f;
  float g = inset > 0.0f ? -sh.z : sh.z;
  float4 shape = float4(box.x + sh.x - g, box.y + sh.y - g, box.z + sh.x + g, box.w + sh.y + g);
  float v = 0.0f;
  if (shape.z > shape.x && shape.w > shape.y) {
    rx = ellipse_spread(rx, g);
    ry = ellipse_spread(ry, g);
    if (sh.w < 0.25f) v = saturate(0.5f - ellipse_distance(l, shape, rx, ry, inv));
    else {
      float2 inside = ellipse_interior_span(l.y, shape, rx, ry, 4.0f * sh.w, true);
      if (l.x >= inside.x && l.x <= inside.y) return inset > 0.0f ? 0.0f : mask;
      // Integrate the Gaussian exactly across each elliptical row and weight its vertical interval.
      float lo = max(shape.y, l.y - 4.0f * sh.w), hi = min(shape.w, l.y + 4.0f * sh.w);
      if (hi > lo) {
        float step_y = (hi - lo) / 24.0f, k = 0.70710678f / sh.w;
        float prev = erf_approx((lo - l.y) * k);
        for (int i = 0; i < 24; i++) {
#ifdef IW_TEST_ELLIPSE_STEP
          IW_TEST_ELLIPSE_STEP();
#endif
          float y = lo + (float(i) + 0.5f) * step_y;
          float t = y - shape.y, b = shape.w - y;
          float x0 = shape.x + max(ellipse_row_inset(t, rx.x, ry.x), ellipse_row_inset(b, rx.w, ry.w));
          float x1 = shape.z - max(ellipse_row_inset(t, rx.y, ry.y), ellipse_row_inset(b, rx.z, ry.z));
          float next = erf_approx((y + 0.5f * step_y - l.y) * k);
          v += max(0.0f, row_blur(l.x, -x0, x1, k)) * (0.5f * (next - prev));
          prev = next;
        }
      }
    }
  }
  return mask * (inset > 0.0f ? 1.0f - v : v);
}

// Coverage (0..1) of a box-shadow pixel. rect, radius: the box casting it. shadow: offset x, y,
// spread, sigma; reach: how far past the shape it still shows (shadow_reach times sigma, from the
// vertex stage). inset: 1 for inset shadows, 0 for outer ones. cut: device px the box shrinks by
// where it cuts outer shadows out (1 under an opaque background, whose antialiased edge then blends
// over the whole shadow: no seam of what is behind), 0 for inset ones. Only the blur's fringe is
// integrated: past reach outside the shape (the quad's corners), and 4 sigma inside the hole of an
// inset shadow, the result is known.
float shadow_quad(float2 l, float4 rect, float4 radius, float4 shadow, float reach, float inset, float cut,
                  float transformed, float4 inv) {
  float2 half_size = float2(rect.z - rect.x, rect.w - rect.y) * 0.5f;
  float2 p = l - (float2(rect.x, rect.y) + half_size);
  float k = 1.0f;
  if (transformed > 0.0f) k = aa_scale(sd_box_normal(p, half_size, radius), inv);
  float box = saturate(0.5f - sd_box(p, half_size, radius) * k - cut);
  // Outer shadows show outside the box only, inset ones inside it.
  if (inset > 0.0f ? box <= 0.0f : box >= 1.0f) return 0.0f;
  float g = inset > 0.0f ? -shadow.z : shadow.z;
  float2 sb = float2(half_size.x + g, half_size.y + g);
  float2 sp = float2(p.x - shadow.x, p.y - shadow.y);
  float v = 0.0f;
  if (sb.x > 0.0f && sb.y > 0.0f) {
    float4 sr = float4(spread_radius(radius.x, g), spread_radius(radius.y, g), spread_radius(radius.z, g),
                       spread_radius(radius.w, g));
    float sd = sd_box(sp, sb, sr);
    if (shadow.w < 0.25f) v = saturate(0.5f - sd * k);  // no blur (rings): an antialiased edge
    else if (sd >= reach) v = 0.0f;  // below half a level
    else if (inset > 0.0f && sd <= -4.0f * shadow.w) v = 1.0f;  // deep inside the hole: no shadow
    else v = blurred_box(sp, sb, sr, shadow.w);
  }
  return inset > 0.0f ? (1.0f - v) * box : v * (1.0f - box);
}

// Antialiased coverage of the quad rect at l: the edges of transformed images.
float rect_coverage(float2 l, float4 rect, float4 inv) {
  float2 half_size = float2(rect.z - rect.x, rect.w - rect.y) * 0.5f;
  float2 q = l - (float2(rect.x, rect.y) + half_size);
  float4 square = float4(0.0f, 0.0f, 0.0f, 0.0f);
  return saturate(0.5f - sd_box(q, half_size, square) * aa_scale(sd_box_normal(q, half_size, square), inv));
}
