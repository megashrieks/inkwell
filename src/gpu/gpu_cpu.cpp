// CPU raster backend: the draw list semantics of the GPU backends and the same pixel math
// (gpu/shaders/quad_math.h compiled as C++), into a premultiplied BGRA canvas.
//
// Uses: the first frame while a GPU backend initializes on another thread, headless screenshot
// tests, and the reference for backend parity tests. It is not the no-GPU fallback (D3D11 WARP
// is), so it is fast where UI frames spend their pixels (solid spans, 1:1 glyph blits) and exact
// everywhere else (the shader's SDF math on every edge pixel).
//
// The first damaged frame allocates the retained canvas at the latest requested size.
// Windows: the canvas is a DIB section, presented with BitBlt to the window DC. X11: the canvas is
// plain memory, presented through the platform's put_image (XPutImage).
#include "gpu/cpu_sample_internal.h"
#include "gpu/layer_pool.h"
#include "base/parked_pool.h"
#include "platform/native.h"
#include <fenv.h>

#if IW_OS_WINDOWS
#include "gpu/surface_d3d11_internal.h"
#include <windows.h>
#endif

namespace iw::gpu {

// The shading language subset quad_math.h is written in.
namespace sl {
struct float2 {
  f32 x, y;
  constexpr float2(f32 x_, f32 y_) : x(x_), y(y_) {}
};
struct float4 {
  f32 x, y, z, w;
  float4() = default;
  constexpr float4(f32 x_, f32 y_, f32 z_, f32 w_) : x(x_), y(y_), z(z_), w(w_) {}
};
IW_INLINE float2 operator+(float2 a, float2 b) { return {a.x + b.x, a.y + b.y}; }
IW_INLINE float2 operator-(float2 a, float2 b) { return {a.x - b.x, a.y - b.y}; }
IW_INLINE float2 operator+(float2 a, f32 s) { return {a.x + s, a.y + s}; }
IW_INLINE float2 operator*(float2 a, f32 s) { return {a.x * s, a.y * s}; }
IW_INLINE float4 operator*(float4 a, f32 s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
IW_INLINE float4 operator+(float4 a, float4 b) { return {a.x+b.x, a.y+b.y, a.z+b.z, a.w+b.w}; }
IW_INLINE f32 min(f32 a, f32 b) { return b < a ? b : a; }
IW_INLINE f32 max(f32 a, f32 b) { return a < b ? b : a; }
IW_INLINE f32 clamp(f32 v, f32 lo, f32 hi) { return v > lo ? (v < hi ? v : hi) : lo; }
IW_INLINE float2 max(float2 a, f32 b) { return {max(a.x, b), max(a.y, b)}; }
IW_INLINE f32 abs(f32 a) { return fabsf(a); }
IW_INLINE float2 abs(float2 a) { return {fabsf(a.x), fabsf(a.y)}; }
IW_INLINE f32 floor(f32 a) { return floorf(a); }
IW_INLINE f32 sqrt(f32 a) { return sqrtf(a); }
IW_INLINE f32 exp(f32 a) { return expf(a); }
IW_INLINE f32 log(f32 a) { return logf(a); }
IW_INLINE f32 atan2(f32 y, f32 x) { return atan2f(y, x); }
IW_INLINE f32 sin(f32 a) { return sinf(a); }
IW_INLINE f32 cos(f32 a) { return cosf(a); }
IW_INLINE f32 length(float2 a) { return sqrtf(a.x * a.x + a.y * a.y); }
IW_INLINE f32 saturate(f32 v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }
IW_INLINE f32 smoothstep(f32 e0, f32 e1, f32 x) {
  f32 t = saturate((x - e0) / (e1 - e0));
  return t * t * (3.0f - 2.0f * t);
}
IW_INLINE float4 lerp(float4 a, float4 b, f32 t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
}
#include "gpu/shaders/quad_math.h"
}  // namespace sl

namespace {

constexpr f32 kFx = 1.0f / 16.0f;  // 12.4 fixed point

// Canvas pixels are premultiplied BGRA in a u32 (0xAARRGGBB), what GDI and DXGI call B8G8R8A8.

// round(a * b / 255) for a, b in 0..255.
IW_INLINE u32 mul255(u32 a, u32 b) {
  u32 t = a * b + 128;
  return (t + (t >> 8)) >> 8;
}

// Every channel times k / 255, rounded; two channels per multiply.
IW_INLINE u32 scale(u32 px, u32 k) {
  u32 rb = (px & 0x00FF00FFu) * k + 0x00800080u;
  rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
  u32 ag = ((px >> 8) & 0x00FF00FFu) * k + 0x00800080u;
  ag = (ag + ((ag >> 8) & 0x00FF00FFu)) & 0xFF00FF00u;
  return rb | ag;
}

// Premultiplied src over dst. Cannot overflow: src channels never exceed src alpha.
IW_INLINE u32 over(u32 dst, u32 src) { return src + scale(dst, 255 - (src >> 24)); }

// Premultiplied float color (0..1) over dst, rounded once like a UNORM render target.
IW_INLINE u32 over_float(u32 dst, sl::float4 c) {
  f32 ia = 1.0f - c.w;
  auto ch = [ia](f32 s, u32 d) -> u32 {
    f32 v = s * 255.0f + (f32)d * ia + 0.5f;
    return v > 0.0f ? (v < 255.0f ? (u32)v : 255u) : 0u;
  };
  return (ch(c.w, dst >> 24) << 24) | (ch(c.x, (dst >> 16) & 255) << 16) | (ch(c.y, (dst >> 8) & 255) << 8) |
         ch(c.z, dst & 255);
}

IW_INLINE u32 premultiply(Color c) {
  return ((u32)c.a << 24) | (mul255(c.r, c.a) << 16) | (mul255(c.g, c.a) << 8) | mul255(c.b, c.a);
}

// What the vertex shaders hand the fragment shaders: straight alpha to premultiplied, in float.
IW_INLINE sl::float4 premultiply_f(Color c) {
  f32 a = cpu_detail::unorm8(c.a);
  return {cpu_detail::unorm8(c.r) * a, cpu_detail::unorm8(c.g) * a, cpu_detail::unorm8(c.b) * a, a};
}

// First pixel whose center is at or right of v, clamped to [lo, hi] before conversion.
// The D3D/GL rasterization rule covers pixel centers in [a, b), so a quad spanning [a, b) covers
// pixels [first_px(a), first_px(b)). Non-finite inputs return lo.
IW_INLINE i32 first_px_clamped(f32 v, i32 lo, i32 hi) {
  f32 c = ceilf(v - 0.5f);
  if (!(c > (f32)lo)) return lo;
  if (!(c < (f32)hi)) return hi;
  return (i32)c;
}

IW_INLINE i32 floor_clamped(f32 v, i32 lo, i32 hi) {
  f32 f = floorf(v);
  if (!(f > (f32)lo)) return lo;
  if (!(f < (f32)hi)) return hi;
  return (i32)f;
}

IW_INLINE bool finite4(sl::float4 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z) && isfinite(v.w); }

// GPU rasterizers snap vertex positions to fixed point before testing pixel centers: 8 fraction
// bits in D3D10+ (16.8), round to nearest even. An edge at 23.5004 snaps to 23.5 and no longer
// covers the pixel centered there.
IW_INLINE f32 snap(f32 v) { return rintf(v * 256.0f) * (1.0f / 256.0f); }

// Half extent at row offset hy (from the center) of the region inside a rounded box (half size b,
// corner radius rad for this quadrant) by at least m. Negative when the row has none.
IW_INLINE f32 inner_half_width(sl::float2 b, f32 rad, f32 m, f32 hy) {
  f32 qy = hy - b.y + rad;
  if (qy <= 0.0f) return b.x - m;  // beside the corner arcs: straight edges
  f32 t = rad - m;
  if (t < qy) return -1.0f;
  return b.x - rad + sqrtf(t * t - qy * qy);
}

// Pixels [*x0, *x1) of the row centered at fy, clamped to [lo, hi], that lie inside the rounded
// box (center c, half size b, radii r) by at least m, where sd_box <= -m. One pixel tighter per
// side than the exact solution, so float rounding never puts an edge pixel in the span.
void inner_span(sl::float2 c, sl::float2 b, sl::float4 r, f32 m, f32 fy, i32 lo, i32 hi, i32* x0, i32* x1) {
  *x0 = *x1 = lo;
  if (lo >= hi) return;
  f32 py = fy - c.y, hy = fabsf(py);
  if (!(hy <= b.y - m)) return;
  f32 lim = sl::min(b.x, b.y);
  f32 rl = sl::min(py < 0.0f ? r.x : r.w, lim), rr = sl::min(py < 0.0f ? r.y : r.z, lim);
  f32 lx = inner_half_width(b, rl, m, hy), rx = inner_half_width(b, rr, m, hy);
  if (!(lx > 0.0f && rx > 0.0f)) return;  // the quadrants meet at the center column
  f32 left = c.x - lx, right = c.x + rx;
  if (!(left < right)) return;
  *x0 = first_px_clamped(left, lo - 1, hi - 1) + 1;
  *x1 = floor_clamped(right - 0.5f, lo, hi);
}

IW_INLINE void fill_span(u32* p, i32 n, u32 v) {
  for (i32 i = 0; i < n; i++) p[i] = v;
}

IW_INLINE void blend_span(u32* p, i32 n, u32 src) {
  for (i32 i = 0; i < n; i++) p[i] = over(p[i], src);
}

struct CpuTexture {
  u8* pixels;  // R8: coverage; RGBA8: premultiplied r, g, b, a
  i32 w, h;
  TexFormat format;
};

// Bilinear sample at texel coordinates (u, v) (texel centers at +0.5), clamped to the edge, like
// a GPU sampler with linear filtering. Returns 0..255 per channel as a BGRA pixel for RGBA8 and
// coverage in the low byte for R8.
u32 sample(const CpuTexture& t, f32 u, f32 v) {
  cpu_detail::BilinearTaps b = cpu_detail::bilinear_taps(t.w, t.h, u, v);
  const u8* p = t.pixels;
  if (t.format == TexFormat::R8) {
    f32 s = p[b.i00] * b.w00 + p[b.i10] * b.w10 + p[b.i01] * b.w01 + p[b.i11] * b.w11;
    return min((u32)(s + 0.5f), 255u);
  }
  const u8* q00 = p + b.i00 * 4;
  const u8* q10 = p + b.i10 * 4;
  const u8* q01 = p + b.i01 * 4;
  const u8* q11 = p + b.i11 * 4;
  u32 out = 0;
  for (u32 c = 0; c < 4; c++) {
    f32 s = q00[c] * b.w00 + q10[c] * b.w10 + q01[c] * b.w01 + q11[c] * b.w11;
    u32 v8 = min((u32)(s + 0.5f), 255u);
    static const u32 kShift[4] = {16, 8, 0, 24};  // r, g, b, a into BGRA
    out |= v8 << kShift[c];
  }
  return out;
}

// Bilinear sample like sample(), not rounded: premultiplied r, g, b, a in 0..1 (R8: (r, 0, 0, 1)
// like the GPU backends' hardware R8 format), for the per-pixel float paths.
sl::float4 sample_f(const CpuTexture& t, f32 u, f32 v) {
  cpu_detail::BilinearTaps b = cpu_detail::bilinear_taps(t.w, t.h, u, v);
  const u8* p = t.pixels;
  if (t.format == TexFormat::R8) {
    f32 s = (p[b.i00] * b.w00 + p[b.i10] * b.w10 + p[b.i01] * b.w01 + p[b.i11] * b.w11) * (1.0f / 255.0f);
    return {s, 0.0f, 0.0f, 1.0f};
  }
  const u8* q00 = p + b.i00 * 4;
  const u8* q10 = p + b.i10 * 4;
  const u8* q01 = p + b.i01 * 4;
  const u8* q11 = p + b.i11 * 4;
  f32 c[4];
  for (u32 i = 0; i < 4; i++) c[i] = (q00[i] * b.w00 + q10[i] * b.w10 + q01[i] * b.w01 + q11[i] * b.w11) * (1.0f / 255.0f);
  return {c[0], c[1], c[2], c[3]};
}

// One region of the canvas or of a layer's scratch canvas: every quad is scissored to it. px holds
// device pixel (ox, oy) first, rows stride pixels apart.
struct Target {
  u32* px;
  i32 stride;
  RectI r;  // device px
  i32 ox = 0, oy = 0;
  // Row y: its element [x - ox] is device pixel x.
  IW_INLINE u32* row(i32 y) const { return px + (usize)(y - oy) * (usize)stride; }
};

IW_INLINE sl::float4 radii(const Quad& q) {
  return {(f32)q.radius[0] * kFx, (f32)q.radius[1] * kFx, (f32)q.radius[2] * kFx, (f32)q.radius[3] * kFx};
}

// What the vertex shaders hand shadow pixels: offset x, y, spread, sigma (blur / 2).
IW_INLINE sl::float4 shadow_params(const Quad& q) {
  return {from_sfx(q.u0), from_sfx(q.v0), from_sfx(q.u1), (f32)q.softness * (0.5f / 16.0f)};
}

struct Rasterizer {
  bool reference;  // no fast paths: the SDF on every pixel, every texel bilinear
  const Gradient* gradients = nullptr;  // the frame's (DrawList::gradients)
  u32 gradient_count = 0;
  const Clip* clips = nullptr;

  // The shaders' gradient_at and gradient_fill: the premultiplied fill of gradient gi + 1 (a rect's
  // v0, a glyph's border) at l (the quad's space).
  static sl::float4 gradient_at(const Gradient& g, f32 t, f32 aa) {
    auto f4 = [](const f32* v) { return sl::float4(v[0], v[1], v[2], v[3]); };
    sl::float4 c = f4(g.stops[0].color);
    f32 pa = g.stops[0].pos;
    for (u32 i = 1; i < (u32)g.count; i++) {
      f32 pb = g.stops[i].pos;
      f32 f = sl::stop_blend(t, pa, pb, aa);
      if (f <= 0.0f) break;
      c = sl::lerp(c, f4(g.stops[i].color), f);
      pa = pb;
    }
    return c;
  }
  sl::float4 gradient_fill(u32 gi, sl::float2 l) const {
    IW_ASSERT(gi >= 1 && gi <= gradient_count);
    const Gradient& g = gradients[gi - 1];
    if (g.tiled) {
      if (g.tiled == 2) {
        const f32 *a = g.stops[2].tile, *b = g.stops[3].tile;
        l = {a[0] * l.x + a[1] * l.y + a[2], b[0] * l.x + b[1] * l.y + b[2]};
      }
      const f32 *x = g.stops[0].tile, *y = g.stops[1].tile;
      l.x = sl::gradient_offset(l.x, x[0], x[2]);
      l.y = sl::gradient_offset(l.y, y[0], y[2]);
      if (l.x < 0 || l.x >= x[1] || l.y < 0 || l.y >= y[1]) return sl::float4(0, 0, 0, 0);
      l.x += x[0], l.y += y[0];
    }
    sl::float4 geom(g.geom[0], g.geom[1], g.geom[2], g.geom[3]);
    f32 t = sl::gradient_t(l, geom, g.kind), aa = sl::gradient_unit(l, geom, g.kind);
    sl::float4 c = gradient_at(g, t, aa);
    f32 seam = g.kind == 2.0f ? sl::seam_weight(t, aa) : 0.0f;
    if (seam > 0.0f) c = sl::lerp(c, gradient_at(g, t < 0.5f ? t + 1.0f : t - 1.0f, aa), seam);
    return sl::gradient_rgb(c, g.space);
  }

  sl::float4 glyph_fill(const Quad& q, sl::float2 l) const {
    if (!q.softness) return gradient_fill(q.border, l);
    sl::float4 fill = premultiply_f(q.color);
    for (u32 i = 0; i < q.softness; i++) {
      sl::float4 layer = gradient_fill(q.border + i, l);
      fill = sl::background_over(layer, fill);
    }
    return fill * (q.radius[3] * (1.0f / 4096.0f));
  }

  // Pixels whose centers the rasterized rect g of an untransformed quad covers: g with each corner
  // clamped into the clip rect, like the vertex shaders do, snapped like GPU vertices, cut to the
  // target.
  static bool pixel_range(const Target& t, sl::float4 g, const Clip& clip, RectI* out) {
    if (!finite4(g) || !finite4(clip_rect(clip))) return false;
    f32 cx1 = sl::max(clip.rect.x0, clip.rect.x1), cy1 = sl::max(clip.rect.y0, clip.rect.y1);
    f32 ax0 = snap(clamp(g.x, clip.rect.x0, cx1)), ax1 = snap(clamp(g.z, clip.rect.x0, cx1));
    f32 ay0 = snap(clamp(g.y, clip.rect.y0, cy1)), ay1 = snap(clamp(g.w, clip.rect.y0, cy1));
    *out = {first_px_clamped(ax0, t.r.x0, t.r.x1), first_px_clamped(ay0, t.r.y0, t.r.y1), first_px_clamped(ax1, t.r.x0, t.r.x1),
            first_px_clamped(ay1, t.r.y0, t.r.y1)};
    return !out->empty();
  }

  static bool rounded(const Clip& c) { return c.contour || c.radius[0] || c.radius[1] || c.radius[2] || c.radius[3]; }
  static sl::float4 clip_rect(const Clip& c) { return {c.rect.x0, c.rect.y0, c.rect.x1, c.rect.y1}; }
  static sl::float4 clip_radius(const Clip& c) { return {c.radius[0], c.radius[1], c.radius[2], c.radius[3]}; }

  f32 clip_sample(const Clip& clip, sl::float2 p, sl::float4 box, sl::float4 radius) const {
    if (!clip.contour) return sl::clip_coverage(p, box, radius);
    f32 v = 1;
    if (radius.x || radius.y || radius.z || radius.w) v = sl::clip_coverage(p, box, radius);
    for (u16 i = (u16)clip.contour; i && v > 0;) {
      const auto& x = clips[i];
      const auto& y = clips[i + 1];
      auto inv = clip_rect(y);
      auto local = sl::to_local(p, inv, {y.contour, y.reserved});
      v *= sl::saturate(0.5f - sl::ellipse_distance(local, clip_rect(x), clip_radius(x), clip_radius(y), inv));
      i = (u16)x.contour;
    }
    return v;
  }

  // Keep the solid span even under a wide elliptical clip. A row more than half a
  // device pixel from a corner's entire bounding box needs no samples of that corner.
  void contour_span(u16 index, f32 y, i32* lo, i32* hi) const {
    while (index && *lo < *hi) {
      const auto& x = clips[index];
      const auto& axes = clips[index + 1];
      auto inv = clip_rect(axes);
      if (inv.y != 0 || inv.z != 0 || inv.x <= 0 || inv.w <= 0) { *hi = *lo; break; }
      f32 local_y = (y - axes.reserved) * inv.w;
      f32 top = local_y - x.rect.y0, bottom = x.rect.y1 - local_y;
      f32 dy = 0.5f * inv.w;
      if (!(top >= dy && bottom >= dy)) {
        *hi = *lo;
        break;
      }
      f32 left = max(top < axes.radius[0] + dy ? x.radius[0] : 0.0f,
                     bottom < axes.radius[3] + dy ? x.radius[3] : 0.0f);
      f32 right = max(top < axes.radius[1] + dy ? x.radius[1] : 0.0f,
                      bottom < axes.radius[2] + dy ? x.radius[2] : 0.0f);
      f32 lx = (x.rect.x0 + left) / inv.x + axes.contour + 0.5f;
      f32 rx = (x.rect.x1 - right) / inv.x + axes.contour - 0.5f;
      if (!(lx < rx)) {
        *hi = *lo;
        break;
      }
      *lo = first_px_clamped(lx, *lo, *hi);
      *hi = first_px_clamped(rx, *lo, *hi);
      index = (u16)x.contour;
    }
  }

  void rect(const Target& t, const Quad& q, const Clip& clip) const {
    f32 soft = (f32)q.softness * kFx, border = (f32)q.border * kFx;
    sl::float4 box = {q.x0, q.y0, q.x1, q.y1}, none = {0, 0, 0, 0};
    RectI pr;
    if (!pixel_range(t, sl::quad_extent(box, 0.0f, soft, none, 1.0f, 1.0f, 0.0f, sl::float2(0, 0)), clip, &pr)) return;
    sl::float4 fill = premultiply_f(q.color), bcol = premultiply_f(q.border_color), radius = radii(q);
    sl::float2 half = sl::float2(q.x1 - q.x0, q.y1 - q.y0) * 0.5f;
    sl::float2 center = sl::float2(q.x0, q.y0) + half;
    bool round_clip = rounded(clip);
    sl::float4 crect = clip_rect(clip), cradius = clip_radius(clip);
    sl::float2 chalf = sl::float2(crect.z - crect.x, crect.w - crect.y) * 0.5f;
    sl::float2 ccenter = sl::float2(crect.x, crect.y) + chalf;
    // Inside the box by m: full coverage and the plain fill color.
    f32 m = sl::max(soft > 0.0f ? soft : 0.5f, border > 0.0f ? border + 0.5f : 0.0f);
    u32 solid = premultiply(q.color);
    bool opaque = (solid >> 24) == 255;
    f32 style = border > 0.0f ? (f32)q.u0 : 0.0f;  // dashed or dotted border: the pattern per pixel
    bool gradient = q.v0 != 0;                      // a gradient fill: its color per pixel

    for (i32 y = pr.y0; y < pr.y1; y++) {
      u32* row = t.row(y);
      i32 ox = t.ox;
      f32 fy = (f32)y + 0.5f;
      i32 ia = pr.x0, ib = pr.x0;
      if (!reference) {
        inner_span(center, half, radius, m, fy, pr.x0, pr.x1, &ia, &ib);
        if (round_clip && ia < ib) {
          i32 ca, cb;
          inner_span(ccenter, chalf, cradius, 0.5f, fy, ia, ib, &ca, &cb);
          ia = ca;
          ib = cb;
          if (clip.contour) contour_span((u16)clip.contour, fy, &ia, &ib);
        }
      }
      ia = clamp(ia, pr.x0, pr.x1);
      ib = clamp(ib, ia, pr.x1);
      if (ia == ib) ia = ib = pr.x1;  // no span: every pixel is an edge pixel
      auto edge = [&](i32 x) {
        sl::float2 p((f32)x + 0.5f, fy);
        sl::float4 f = gradient ? gradient_fill(q.v0, p) : fill;
        sl::float4 bc = bcol;
        if (style > 0.0f)
          bc = sl::lerp(f, bcol, sl::border_pattern(p - center, half, radius, border, style, 0.0f, {1, 0, 0, 1}));
        sl::float4 c = sl::rect_pixel(f, bc, sl::sd_box(p - center, half, radius), border, soft, 1.0f);
        if (round_clip) c = c * clip_sample(clip, p, crect, cradius);
        if (c.w > 0.0f) row[x - ox] = over_float(row[x - ox], c);
      };
      for (i32 x = pr.x0; x < ia; x++) edge(x);
      if (gradient) {
        for (i32 x = ia; x < ib; x++) row[x - ox] = over_float(row[x - ox], gradient_fill(q.v0, sl::float2((f32)x + 0.5f, fy)));
      } else if (opaque) fill_span(row + (ia - ox), ib - ia, solid);
      else if (solid) blend_span(row + (ia - ox), ib - ia, solid);
      for (i32 x = ib; x < pr.x1; x++) edge(x);
    }
  }

  // Box shadows: the shared shadow math on every pixel of the blur band. Outer shadows skip the
  // box interior (cut out), inset ones the middle of the hole (no shadow there).
  void shadow(const Target& t, const Quad& q, const Clip& clip) const {
    f32 inset = q.kind == QuadInsetShadow ? 1.0f : 0.0f, cut = (f32)q.border * kFx;
    sl::float4 box = {q.x0, q.y0, q.x1, q.y1}, sh = shadow_params(q), radius = radii(q), unit = {1, 0, 0, 1};
    sl::float4 g = sl::quad_extent(box, (f32)q.kind, 0.0f, sh, (f32)q.color.a / 255.0f, 1.0f, 0.0f, sl::float2(0, 0));
    RectI pr;
    if (!(g.x < g.z && g.y < g.w) || !pixel_range(t, g, clip, &pr)) return;
    sl::float4 color = premultiply_f(q.color);
    f32 reach = sl::shadow_reach(color.w) * sh.w;
    bool round_clip = rounded(clip);
    sl::float4 crect = clip_rect(clip), cradius = clip_radius(clip);
    // The pixels that come out 0: inside the box by half a pixel plus the cut-out inset (outer),
    // inside the hole by 4 sigma (inset, half a pixel without blur).
    sl::float2 half = sl::float2(q.x1 - q.x0, q.y1 - q.y0) * 0.5f;
    sl::float2 center = sl::float2(q.x0, q.y0) + half;
    sl::float4 skip_radius = radius;
    sl::float4 skip_y, skip_box = box;
    f32 skip_m = 0.5f + cut;
    if (inset > 0.0f) {
      f32 grow = -sh.z;
      center = center + sl::float2(sh.x, sh.y);
      half = half + grow;
      skip_radius = {sl::spread_radius(radius.x, grow), sl::spread_radius(radius.y, grow),
                     sl::spread_radius(radius.z, grow), sl::spread_radius(radius.w, grow)};
      skip_m = sh.w >= 0.25f ? 4.0f * sh.w : 0.5f;
    }
    if (q.v1) {
      skip_y = clip_radius(clips[q.v1]);
      if (inset > 0.0f) {
        skip_y = sl::ellipse_spread(skip_y, -sh.z);
        skip_box = {box.x + sh.x + sh.z, box.y + sh.y + sh.z, box.z + sh.x - sh.z, box.w + sh.y - sh.z};
      }
    }
    for (i32 y = pr.y0; y < pr.y1; y++) {
      u32* row = t.row(y);
      i32 ox = t.ox;
      f32 fy = (f32)y + 0.5f;
      i32 ia = pr.x0, ib = pr.x0;
      if (!reference && half.x > 0.0f && half.y > 0.0f) {
        if (q.v1) {
          auto span = sl::ellipse_interior_span(fy, skip_box, skip_radius, skip_y, skip_m, inset > 0 && sh.w >= 0.25f);
          if (span.x < span.y) {
            ia = first_px_clamped(span.x, pr.x0, pr.x1);
            ib = first_px_clamped(span.y, ia, pr.x1);
          }
        } else inner_span(center, half, skip_radius, skip_m, fy, pr.x0, pr.x1, &ia, &ib);
      }
      ia = clamp(ia, pr.x0, pr.x1);
      ib = clamp(ib, ia, pr.x1);
      if (ia == ib) ia = ib = pr.x1;
      auto px = [&](i32 x) {
        sl::float2 p((f32)x + 0.5f, fy);
        f32 v = q.v1 ? sl::ellipse_shadow(p, box, radius, clip_radius(clips[q.v1]), sh, inset, cut, unit)
                     : sl::shadow_quad(p, box, radius, sh, reach, inset, cut, 0.0f, unit);
        if (!(v > 0.0f)) return;
        sl::float4 c = color * v;
        if (round_clip) c = c * clip_sample(clip, p, crect, cradius);
        if (c.w > 0.0f) row[x - ox] = over_float(row[x - ox], c);
      };
      for (i32 x = pr.x0; x < ia; x++) px(x);
      for (i32 x = ib; x < pr.x1; x++) px(x);
    }
  }

  sl::float4 border_pixel(const Quad& q, sl::float2 p, sl::float4 box, sl::float4 radius, sl::float4 sh,
                          sl::float4 color, f32 turned, sl::float4 inv) const {
    sl::float4 v = sl::border_weights(p, box, radius, sh, (f32)q.border, turned, inv, q.v1 != 0);
    if (!q.v1) return color * v.x;
    const auto& stops = gradients[q.v1 - 1].stops;
    auto stop = [&](u32 i) { auto c = stops[i].color; return sl::float4(c[0],c[1],c[2],c[3]); };
    sl::float4 out(0,0,0,0);
    if (v.x > 0) out = stop(0) * v.x;
    if (v.y > 0) out = out + stop(1) * v.y;
    if (v.z > 0) out = out + stop(2) * v.z;
    if (v.w > 0) out = out + stop(3) * v.w;
    return out;
  }

  // Identity asymmetric border. The middle of a padding row cannot contribute,
  // even with a rounded ancestor clip. Return the number of edge samples for the
  // raster work regression test (unused and optimized away in the render loop).
  u64 border(const Target& t, const Quad& q, const Clip& clip) const {
    sl::float4 box = {q.x0, q.y0, q.x1, q.y1}, r = radii(q), sh = shadow_params(q);
    RectI pr;
    if (!pixel_range(t, sl::grow(box, {1, 1}), clip, &pr)) return 0;
    sl::float4 color = premultiply_f(q.color), cr = clip_rect(clip), rr = clip_radius(clip);
    bool round_clip = rounded(clip);
    f32 top = q.u0 * kFx, right = q.v0 * kFx, bottom = q.u1 * kFx, left = q.softness * kFx;
    f32 lim = min(q.x1 - q.x0, q.y1 - q.y0) * 0.5f;
    // Distance from a vertical edge to the first certainly empty padding pixel.
    // A circle inset by the larger adjacent width fits inside the padding ellipse.
    auto skip_start = [lim](f32 dy, f32 rad, f32 wx, f32 wy) {
      rad = min(rad, lim);
      f32 ey = rad - dy;
      if (ey <= 0) return wx + 0.5f;
      f32 hole = rad - max(wx, wy) - 0.5f;
      if (hole <= ey) return max(wx + 0.5f, rad);
      return max(wx + 0.5f, rad - sqrtf(hole * hole - ey * ey));
    };
    u64 samples = 0;
    for (i32 y = pr.y0; y < pr.y1; y++) {
      f32 fy = (f32)y + 0.5f;
      i32 lo = pr.x1, hi = pr.x1;
      if (!reference && fy >= q.y0 + top + 0.5f && fy <= q.y1 - bottom - 0.5f) {
        bool upper = fy < (q.y0 + q.y1) * 0.5f;
        f32 dy = upper ? fy - q.y0 : q.y1 - fy, wy = upper ? top : bottom;
        f32 x0 = q.x0 + skip_start(dy, upper ? r.x : r.w, left, wy);
        f32 x1 = q.x1 - skip_start(dy, upper ? r.y : r.z, right, wy);
        if (x0 < x1) {
          lo = first_px_clamped(x0, pr.x0, pr.x1);
          hi = first_px_clamped(x1, lo, pr.x1);
        }
      }
      samples += (u32)(pr.w() - (hi - lo));
      u32* row = t.row(y);
      auto edge = [&](i32 x) {
        sl::float2 p((f32)x + 0.5f, fy);
        sl::float4 out = border_pixel(q, p, box, r, sh, color, 0.0f, {1, 0, 0, 1});
        if (round_clip) out = out * clip_sample(clip, p, cr, rr);
        if (out.w > 0) row[x - t.ox] = over_float(row[x - t.ox], out);
      };
      for (i32 x = pr.x0; x < lo; x++) edge(x);
      for (i32 x = hi; x < pr.x1; x++) edge(x);
    }
    return samples;
  }

  // Any quad under a transform: the shaders' math on every pixel of the transformed extent, no
  // fast paths (transformed quads are few: animations, spinners, chevrons). tex: the glyph or image
  // texture.
  void transformed(const Target& t, const Quad& q, const Clip& clip, const CpuTexture* tex, const Clip* mask) const {
    const gfx::Xform& m = clip.transform;
    f32 aa = sl::aa_extent({m.a, m.b, m.c, m.d});
    if (!(aa > 0.0f) || !isfinite(aa)) return;  // singular or non-finite: nothing to draw
    f32 det = m.a * m.d - m.b * m.c;
    if (!(det != 0.0f) || !isfinite(det)) return;
    sl::float4 inv = {m.d / det, -m.b / det, -m.c / det, m.a / det};
    sl::float2 xlate(m.e, m.f);
    if (!finite4(inv) || !isfinite(xlate.x) || !isfinite(xlate.y) || !finite4(clip_rect(clip))) return;
    sl::float4 box = {q.x0, q.y0, q.x1, q.y1}, sh = shadow_params(q), radius = radii(q);
    if (!finite4(box)) return;
    f32 soft = (f32)q.softness * kFx, border = (f32)q.border * kFx;
    f32 qw = q.x1 - q.x0, qh = q.y1 - q.y0, sw = (f32)q.u1 - (f32)q.u0, shh = (f32)q.v1 - (f32)q.v0;
    sl::float2 texel(qw / sl::max(sw, 1.0f), qh / sl::max(shh, 1.0f));
    sl::float4 g = sl::quad_extent(box, (f32)q.kind, q.kind == QuadRect ? soft : 0.0f, sh, (f32)q.color.a / 255.0f, aa, 1.0f, texel);
    if (!(g.x < g.z && g.y < g.w) || !finite4(g)) return;
    // Device bounds of the extent (pixels outside the extent itself are skipped below), cut to the
    // clip rect the way the shaders' clip_rect_test cuts.
    V2 c[4] = {gfx::apply(m, {g.x, g.y}), gfx::apply(m, {g.z, g.y}), gfx::apply(m, {g.x, g.w}), gfx::apply(m, {g.z, g.w})};
    for (V2 v : c)
      if (isnan(v.x) || isnan(v.y)) return;
    Rect b = {c[0].x, c[0].y, c[0].x, c[0].y};
    for (V2 v : c) b = {sl::min(b.x0, v.x), sl::min(b.y0, v.y), sl::max(b.x1, v.x), sl::max(b.y1, v.y)};
    RectI pr = {first_px_clamped(b.x0, t.r.x0 + 1, t.r.x1 + 1) - 1, first_px_clamped(b.y0, t.r.y0 + 1, t.r.y1 + 1) - 1,
                first_px_clamped(b.x1, t.r.x0 - 1, t.r.x1 - 1) + 1, first_px_clamped(b.y1, t.r.y0 - 1, t.r.y1 - 1) + 1};
    RectI cr = {
        first_px_clamped(sl::snap256(clip.rect.x0), t.r.x0, t.r.x1), first_px_clamped(sl::snap256(clip.rect.y0), t.r.y0, t.r.y1),
        first_px_clamped(sl::snap256(clip.rect.x1), t.r.x0, t.r.x1), first_px_clamped(sl::snap256(clip.rect.y1), t.r.y0, t.r.y1)};
    pr = intersect(pr, cr);
    if (pr.empty()) return;
    sl::float4 color = premultiply_f(q.color), bcol = premultiply_f(q.border_color);
    f32 alpha = (f32)q.color.a / 255.0f, inset = q.kind == QuadInsetShadow ? 1.0f : 0.0f;
    bool round_clip = rounded(clip);
    sl::float4 crect = clip_rect(clip), cradius = clip_radius(clip);
    for (i32 y = pr.y0; y < pr.y1; y++) {
      u32* row = t.row(y);
      i32 ox = t.ox;
      for (i32 x = pr.x0; x < pr.x1; x++) {
        sl::float2 p((f32)x + 0.5f, (f32)y + 0.5f);
        sl::float2 l = sl::to_local(p, inv, xlate);
        if (!(l.x >= g.x && l.x <= g.z && l.y >= g.y && l.y <= g.w)) continue;  // outside the quad
        sl::float4 out;
        if (q.kind == QuadRect) {
          out = sl::rect_quad(l, box, radius, q.v0 ? gradient_fill(q.v0, l) : color, bcol, border, soft, (f32)q.u0, 1.0f, inv);
        } else if (q.kind == QuadShadow || q.kind == QuadInsetShadow) {
          out = color * (q.v1 ? sl::ellipse_shadow(l, box, radius, clip_radius(clips[q.v1]), sh, inset, border, inv)
                              : sl::shadow_quad(l, box, radius, sh, sl::shadow_reach(alpha) * sh.w, inset, border, 1.0f, inv));
        } else if (q.kind == QuadBorder) {
          out = border_pixel(q, l, box, radius, sh, color, 1.0f, inv);
        } else {
          f32 u = (f32)q.u0 + sw * ((l.x - q.x0) / sl::max(qw, 1e-6f));
          f32 v = (f32)q.v0 + shh * ((l.y - q.y0) / sl::max(qh, 1e-6f));
          if (q.kind == QuadGlyph) {
            out = (q.border ? glyph_fill(q, l) : color) * sample_f(*tex, u, v).x;
          } else {
            // Images sample inside their texel rect (no neighbors) and get antialiased edges.
            u = sl::min(sl::max(u, (f32)q.u0 + 0.5f), (f32)q.u1 - 0.5f);
            v = sl::min(sl::max(v, (f32)q.v0 + 0.5f), (f32)q.v1 - 0.5f);
            out = sample_f(*tex, u, v) * (alpha * sl::rect_coverage(l, box, inv));
            if (mask) out = out * sl::local_mask_coverage(l, clip_rect(*mask), clip_radius(*mask), inv);
          }
        }
        if (round_clip) out = out * clip_sample(clip, p, crect, cradius);
        if (out.w > 0.0f) row[x - ox] = over_float(row[x - ox], out);
      }
    }
  }

  // Glyphs filled with a gradient (background-clip: text): the coverage times the gradient at
  // each pixel.
  void gradient_glyph(const Target& t, const Quad& q, const Clip& clip, const CpuTexture& tex) const {
    RectI pr;
    if (!pixel_range(t, {q.x0, q.y0, q.x1, q.y1}, clip, &pr)) return;
    bool round_clip = rounded(clip);
    sl::float4 crect = clip_rect(clip), cradius = clip_radius(clip);
    f32 qw = q.x1 - q.x0, qh = q.y1 - q.y0, sw = (f32)q.u1 - (f32)q.u0, sh = (f32)q.v1 - (f32)q.v0;
    for (i32 y = pr.y0; y < pr.y1; y++) {
      u32* row = t.row(y);
      i32 ox = t.ox;
      f32 fy = (f32)y + 0.5f;
      f32 v = (f32)q.v0 + sh * ((fy - q.y0) / sl::max(qh, 1e-6f));
      for (i32 x = pr.x0; x < pr.x1; x++) {
        f32 fx = (f32)x + 0.5f;
        f32 u = (f32)q.u0 + sw * ((fx - q.x0) / sl::max(qw, 1e-6f));
        f32 k = sample_f(tex, u, v).x;
        if (!(k > 0.0f)) continue;
        sl::float2 p(fx, fy);
        sl::float4 c = glyph_fill(q, p) * k;
        if (round_clip) c = c * clip_sample(clip, p, crect, cradius);
        if (c.w > 0.0f) row[x - ox] = over_float(row[x - ox], c);
      }
    }
  }

  // Glyphs (R8 coverage tinted by the quad color) and images (premultiplied texels times the
  // quad alpha).
  void textured(const Target& t, const Quad& q, const Clip& clip, const CpuTexture& tex) const {
    bool glyph = q.kind == QuadGlyph;
    if (glyph && q.border) return gradient_glyph(t, q, clip, tex);
    RectI pr;
    if (!pixel_range(t, {q.x0, q.y0, q.x1, q.y1}, clip, &pr)) return;
    u32 tint = premultiply(q.color);
    u32 alpha = q.color.a;
    bool round_clip = rounded(clip);
    sl::float4 crect = clip_rect(clip), cradius = clip_radius(clip);
    f32 qw = q.x1 - q.x0, qh = q.y1 - q.y0;
    i32 sw = (i32)q.u1 - (i32)q.u0, sh = (i32)q.v1 - (i32)q.v0;
    // 1:1 at whole pixels: every pixel center lands on a texel center, the sample is the texel.
    bool direct = !reference && !round_clip && tex.format == (glyph ? TexFormat::R8 : TexFormat::RGBA8) && q.x0 == floorf(q.x0) &&
                  q.y0 == floorf(q.y0) && qw == (f32)sw && qh == (f32)sh && q.u1 <= tex.w && q.v1 <= tex.h;
    bool r8_as_image = !glyph && tex.format == TexFormat::R8;
    bool rgba_as_glyph = glyph && tex.format == TexFormat::RGBA8;
    for (i32 y = pr.y0; y < pr.y1; y++) {
      u32* row = t.row(y);
      i32 ox = t.ox;
      if (direct) {
        i32 ty = (i32)q.v0 + (y - (i32)q.y0), dx = (i32)q.u0 - (i32)q.x0;
        if (glyph) {
          const u8* cov = tex.pixels + (usize)ty * (usize)tex.w;
          for (i32 x = pr.x0; x < pr.x1; x++) {
            u32 k = cov[x + dx];
            if (k) row[x - ox] = over(row[x - ox], k == 255 ? tint : scale(tint, k));
          }
        } else {
          const u8* src = tex.pixels + (usize)ty * (usize)tex.w * 4;
          for (i32 x = pr.x0; x < pr.x1; x++) {
            const u8* s = src + (usize)(x + dx) * 4;
            u32 v = ((u32)s[3] << 24) | ((u32)s[0] << 16) | ((u32)s[1] << 8) | s[2];
            if (v) row[x - ox] = over(row[x - ox], alpha == 255 ? v : scale(v, alpha));
          }
        }
        continue;
      }
      f32 fy = (f32)y + 0.5f;
      f32 v = (f32)q.v0 + (f32)sh * ((fy - q.y0) / sl::max(qh, 1e-6f));
      for (i32 x = pr.x0; x < pr.x1; x++) {
        f32 fx = (f32)x + 0.5f;
        f32 u = (f32)q.u0 + (f32)sw * ((fx - q.x0) / sl::max(qw, 1e-6f));
        u32 s = sample(tex, u, v);
        if (r8_as_image) s = 0xFF000000u | (s << 16);  // R8 hardware layout: (r, 0, 0, 1)
        else if (rgba_as_glyph) s = (s >> 16) & 255u;  // glyph coverage reads the red channel
        u32 src = glyph ? scale(tint, s) : (alpha == 255 ? s : scale(s, alpha));
        if (round_clip) {
          f32 k = clip_sample(clip, sl::float2(fx, fy), crect, cradius);
          src = scale(src, (u32)(k * 255.0f + 0.5f));
        }
        if (src) row[x - ox] = over(row[x - ox], src);
      }
    }
  }
};

// A layer's scratch canvas (group opacity), pooled across frames.
struct CpuLayer : LayerSlot {
  u32* px = nullptr;
  explicit operator bool() const { return px != nullptr; }
};

// Where the steps of a frame draw: the canvas or a layer's scratch canvas.
struct CpuSurface {
  u32* px;
  i32 stride;
  i32 ox, oy;  // device px of px[0]
  u32 layer;   // CpuBackend::layers index, kNoLayer for the canvas
};

constexpr u64 kCpuLayerKeepNs = 1'000'000'000;  // a scratch canvas unused this long is freed
constexpr u32 kMaxRasterThreads = 8;
constexpr u32 kBandsPerThread = 2;  // threads take bands in turn: uneven content evens out
constexpr i32 kBandMinRows = 16;

struct CpuBackend final : Backend {
  void* window = nullptr;
  Rasterizer raster{};
  u32* px = nullptr;  // canvas, rows top-down
  i32 stride = 0;     // pixels per row
  V2i size, alloc;
  Array<CpuTexture> textures;  // handle = index + 1, pixels null = free slot
  LayerPool<CpuLayer> layers;
  FramePlan plan;
  Stats st;
  u32 threads = 1;  // CpuOptions::threads, resolved
  ParkedPool* pool = nullptr;
  u64 split_px = 0;
  // A frame rasters in bands of full-width rows, each on one thread with its own target stack and
  // scratch canvases (acquired before the threads start: the pool is not shared between them).
  const DrawList* frame = nullptr;
  u32 clear_color = 0;
  u32 workers = 1;
  u32 layer_steps = 0;          // StepLayerBegin steps in plan
  Array<RectI> bands;
  Array<u32> band_layers;       // per band, per layer step: its scratch canvas, kNoLayer if it misses the band
  Array<u32> band_used;         // scratch canvases a band released for its own reuse
  Array<u32> band_open;
  Array<CpuSurface> surfaces;   // per band: plan.depth + 1 target stack entries
#if IW_OS_WINDOWS
  HDC mem_dc = nullptr;
  HBITMAP dib = nullptr;
  HGDIOBJ old_bitmap = nullptr;
#endif

  ~CpuBackend() override {
    heap_delete(pool);
    for (CpuTexture& t : textures) heap_free(t.pixels);
    layers.clear(*this);
    free_canvas();
#if IW_OS_WINDOWS
    if (mem_dc) DeleteDC(mem_dc);
#endif
  }

  Str name() override { return raster.reference ? Str("CPU raster (reference)") : Str("CPU raster"); }
  Str device() override {
    if (!window) return "offscreen";
#if IW_OS_WINDOWS
    return "GDI";
#elif IW_OS_MACOS
    return "Core Animation";
#else
    return "X11";
#endif
  }
  Slice<const Timing> init_timings() override { return {}; }
  const Stats& stats() override { return st; }
  void set_vsync(bool) override {}

  void free_canvas() {
#if IW_OS_WINDOWS
    if (dib) {
      SelectObject(mem_dc, old_bitmap);
      DeleteObject(dib);
      dib = nullptr;
      px = nullptr;
    }
#endif
    heap_free(px);
    px = nullptr;
  }

  CpuTexture& tex(Texture h) {
    IW_CHECK(h && h <= textures.len && textures[h - 1].pixels);
    return textures[h - 1];
  }

  Texture texture_create(i32 w, i32 h, TexFormat format) override {
    IW_CHECK(w > 0 && h > 0);
    usize bpp = format == TexFormat::R8 ? 1 : 4;
    CpuTexture t = {(u8*)heap_alloc_zero((usize)w * (usize)h * bpp), w, h, format};
    for (u32 i = 0; i < textures.len; i++) {
      if (!textures[i].pixels) {
        textures[i] = t;
        return i + 1;
      }
    }
    textures.push(t);
    return textures.len;
  }

  void texture_update(Texture handle, RectI r, const void* pixels, i32 src_stride) override {
    CpuTexture& t = tex(handle);
    if (r.empty()) return;
    IW_CHECK(r.x0 >= 0 && r.y0 >= 0 && r.x1 <= t.w && r.y1 <= t.h && src_stride >= r.w());
    usize bpp = t.format == TexFormat::R8 ? 1 : 4;
    for (i32 y = r.y0; y < r.y1; y++) {
      const u8* src = (const u8*)pixels + (usize)(y - r.y0) * (usize)src_stride * bpp;
      memcpy(t.pixels + ((usize)y * (usize)t.w + (usize)r.x0) * bpp, src, (usize)r.w() * bpp);
    }
  }

  void texture_destroy(Texture handle) override {
    if (!handle) return;
    CpuTexture& t = tex(handle);
    heap_free(t.pixels);
    t = {};
  }

  void resize(V2i s) override {
    size = {max(s.x, 0), max(s.y, 0)};
    // Startup can resize several times before anything is painted.
    if (px && (size.x > alloc.x || size.y > alloc.y)) grow_canvas();
  }

  void grow_canvas() {
    alloc = {max(alloc.x, size.x), max(alloc.y, size.y)};
    free_canvas();
    stride = alloc.x;
#if IW_OS_WINDOWS
    if (window) {
      BITMAPINFO bmi = {};
      bmi.bmiHeader.biSize = sizeof bmi.bmiHeader;
      bmi.bmiHeader.biWidth = alloc.x;
      bmi.bmiHeader.biHeight = -alloc.y;  // top-down
      bmi.bmiHeader.biPlanes = 1;
      bmi.bmiHeader.biBitCount = 32;
      bmi.bmiHeader.biCompression = BI_RGB;
      void* bits = nullptr;
      dib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
      IW_CHECK(dib && bits);
      if (!mem_dc) mem_dc = CreateCompatibleDC(nullptr);
      HGDIOBJ prev = SelectObject(mem_dc, dib);
      if (!old_bitmap) old_bitmap = prev;
      px = (u32*)bits;
      return;
    }
#endif
    px = (u32*)heap_alloc_zero((usize)alloc.x * (usize)alloc.y * 4);
  }

  void layer_free(CpuLayer& l) {
    heap_free(l.px);
    l = {};
  }

  bool layer_create(CpuLayer& l) {
    l.px = (u32*)heap_alloc((usize)l.w * (usize)l.h * 4);
    return true;
  }

  void trim() override {
    layers.trim(*this, 0, 0);
    st.layers = 0;
  }

  void draw_batches(const DrawList& dl, const Target& t, u32 first, u32 end_batch) {
    for (u32 b = first; b < end_batch; b++) {
      const Batch& batch = dl.batches[b];
      u32 end = b + 1 < dl.batches.len ? dl.batches[b + 1].first : dl.quads.len;
      const CpuTexture* gray = batch.gray ? &tex(batch.gray) : nullptr;
      const CpuTexture* image = batch.image ? &tex(batch.image) : nullptr;
      for (u32 k = batch.first; k < end; k++) {
        const Quad& q = dl.quads[k];
        IW_ASSERT(q.clip < dl.clips.len);
        const Clip& clip = dl.clips[q.clip];
        // A glyph without an atlas samples zero coverage, an image without a texture nothing.
        const CpuTexture* src = q.kind == QuadGlyph ? gray : (q.kind == QuadImage ? image : nullptr);
        if ((q.kind == QuadGlyph || q.kind == QuadImage) && !src) continue;
        if (!is_identity(clip.transform))
          raster.transformed(t, q, clip, src, q.kind == QuadImage && q.border ? &dl.clips[q.border] : nullptr);
        else if (q.kind == QuadRect) raster.rect(t, q, clip);
        else if (src) raster.textured(t, q, clip, *src);
        else if (q.kind == QuadShadow || q.kind == QuadInsetShadow) raster.shadow(t, q, clip);
        else if (q.kind == QuadBorder) raster.border(t, q, clip);
      }
    }
  }

  // A layer's pixels in rect r over the surface below, times alpha (0..255): the composite quad the
  // GPU backends draw, premultiplied texels at whole pixels.
  static void composite(const CpuSurface& dst, const CpuSurface& src, RectI r, u32 alpha) {
    for (i32 y = r.y0; y < r.y1; y++) {
      u32* d = dst.px + (usize)(y - dst.oy) * (usize)dst.stride + (r.x0 - dst.ox);
      const u32* s = src.px + (usize)(y - src.oy) * (usize)src.stride + (r.x0 - src.ox);
      for (i32 x = 0; x < r.w(); x++) {
        u32 v = s[x];
        if (v) d[x] = over(d[x], alpha == 255 ? v : scale(v, alpha));
      }
    }
  }

  bool moves_pixels() override { return true; }

  // DrawList::move: row by row, in the order that reads each row before it is overwritten.
  void move_pixels(const PixelMove& m) {
    RectI r = intersect(m.rect, {0, 0, size.x, size.y});
    i32 dx = m.delta.x, dy = m.delta.y;
    if (r.empty() || (!dx && !dy) || dx <= -r.w() || dx >= r.w() || dy <= -r.h() || dy >= r.h()) return;
    RectI src = {r.x0 - min(dx, 0), r.y0 - min(dy, 0), r.x1 - max(dx, 0), r.y1 - max(dy, 0)};
    usize w = (usize)src.w() * sizeof(u32);
    for (i32 k = 0; k < src.h(); k++) {
      i32 y = dy > 0 ? src.y1 - 1 - k : src.y0 + k;
      memmove(px + (usize)(y + dy) * (usize)stride + (src.x0 + dx), px + (usize)y * (usize)stride + src.x0, w);
    }
  }

  // Splits the frame into bands (one when it is small) and gives each band its scratch canvases:
  // the order one thread would acquire and release them, a band reusing only its own.
  void split(u64 damage_px, u64 now) {
    workers = damage_px >= split_px ? threads : 1;
    bands.clear();
    const RegionSet& damage = plan.sets[0];
    if (workers > 1) {
      i32 y0 = damage.bounds.y0, rows = damage.bounds.h();
      i32 h = max((rows + (i32)(workers * kBandsPerThread) - 1) / (i32)(workers * kBandsPerThread), kBandMinRows);
      for (i32 y = y0; y < damage.bounds.y1; y += h) bands.push({0, y, size.x, min(y + h, damage.bounds.y1)});
      workers = min(workers, bands.len);
    }
    if (workers <= 1) {
      workers = 1;
      bands.clear();
      bands.push({0, 0, size.x, size.y});
    }
    layer_steps = 0;
    for (const DrawStep& s : plan.steps) layer_steps += s.kind == StepLayerBegin;
    band_layers.resize(bands.len * layer_steps);
    surfaces.resize(bands.len * (plan.depth + 1));
    band_open.resize(plan.depth);
    u32* open = band_open.data;
    for (u32 bi = 0; bi < bands.len; bi++) {
      u32* lay = band_layers.data + bi * layer_steps;
      u32 k = 0, top = 0;
      band_used.clear();
      for (const DrawStep& s : plan.steps) {
        if (s.kind == StepLayerBegin) {
          RectI r = intersect(plan.sets[s.set].bounds, bands[bi]);
          u32 li = r.empty() ? kNoLayer : layers.acquire(*this, r.w(), r.h(), now);
          lay[k++] = li;
          open[top++] = li;
        } else if (s.kind != StepBatches) {
          u32 li = open[--top];
          if (li != kNoLayer) {
            layers.release(li);
            band_used.push(li);
          }
        }
      }
      for (u32 li : band_used) layers.reserve(li);  // another band's thread may not share them
    }
  }

  // Draws band bi of the frame: its rows of the clear and of every step.
  void run_band(u32 bi) {
    const DrawList& dl = *frame;
    const RectI band = bands[bi];
    const u32* lay = band_layers.data + bi * layer_steps;
    CpuSurface* stack = surfaces.data + bi * (plan.depth + 1);
    u32 top = 0, k = 0;
    stack[0] = {px, stride, 0, 0, kNoLayer};
    const RegionSet& damage = plan.sets[0];
    for (u32 i = 0; i < damage.count; i++) {
      RectI r = intersect(plan.rects[damage.first + i], band);
      for (i32 y = r.y0; y < r.y1; y++) fill_span(px + (usize)y * (usize)stride + r.x0, r.w(), clear_color);
    }
    for (const DrawStep& s : plan.steps) {
      const RegionSet& set = plan.sets[s.set];
      if (s.kind == StepBatches) {
        const CpuSurface& cs = stack[top];
        for (u32 i = 0; i < set.count; i++) {
          RectI r = intersect(plan.rects[set.first + i], band);
          if (!r.empty()) draw_batches(dl, {cs.px, cs.stride, r, cs.ox, cs.oy}, s.a, s.b);
        }
      } else if (s.kind == StepLayerBegin) {
        u32 li = lay[k++];
        CpuSurface cs = {nullptr, 0, 0, 0, kNoLayer};  // the layer misses the band: nothing draws to it
        if (li != kNoLayer) {
          RectI lb = intersect(set.bounds, band);
          cs = {layers[li].px, layers[li].w, lb.x0, lb.y0, li};
          for (u32 i = 0; i < set.count; i++) {
            RectI r = intersect(plan.rects[set.first + i], band);
            for (i32 y = r.y0; y < r.y1; y++)
              fill_span(cs.px + (usize)(y - cs.oy) * (usize)cs.stride + (r.x0 - cs.ox), r.w(), 0);
          }
        }
        stack[++top] = cs;
      } else {
        const CpuSurface& src = stack[top--];
        u32 alpha = plan.composites[s.b].color.a;
        for (u32 i = 0; i < set.count; i++) {
          RectI r = intersect(plan.rects[set.first + i], band);
          if (!r.empty()) composite(stack[top], src, r, alpha);
        }
      }
    }
  }

  void render(const DrawList& dl) override {
    IW_ASSERT(fegetround() == FE_TONEAREST && "CPU raster requires round-to-nearest: call fesetround(FE_TONEAREST) before render");
    u64 t0 = time_ns();
    RectI rects[kMaxDamageRects + 1];
    u32 n = merge_damage(dl.damage.slice(), {0, 0, size.x, size.y}, rects, kMaxDamageRects);
    if (n == 0) return;
    IW_ASSERT(dl.clips.len > 0 && dl.batches.len > 0);
#if IW_OS_WINDOWS
    if (dib) GdiFlush();  // GDI may still be reading the canvas
#endif
    if (!px) grow_canvas();
    move_pixels(dl.move);
    clear_color = premultiply(dl.clear);
    raster.clips = dl.clips.data;
    raster.gradients = dl.gradients.data;
    raster.gradient_count = dl.gradients.len;
    u64 damage_px = 0;
    for (u32 i = 0; i < n; i++) damage_px += (u64)rects[i].area();
    plan_frame(dl, rects, n, &plan);
    layers.trim(*this, t0);
    frame = &dl;
    split(damage_px, t0);
    if (workers > 1) {
      if (!pool) pool = heap_new<ParkedPool>(ParkedPool::Options{
          .threads = threads, .stack_reserve = 256 * 1024, .name = "iw raster",
          .init_worker = [] { IW_CHECK(fesetround(FE_TONEAREST) == 0); }});
      pool->run(bands.len, [this](u32 bi) { run_band(bi); });
    } else {
      run_band(0);
    }
    for (u32 li : band_layers)
      if (li != kNoLayer) layers.release(li);
    frame = nullptr;
    st.cpu_ms = ms_since(t0);
    u64 t1 = time_ns();
    RectI moved = intersect(dl.move.rect, {0, 0, size.x, size.y});
    if (!moved.empty()) rects[n] = moved;
    present(rects, n + (moved.empty() ? 0 : 1));
    st.swap_ms = ms_since(t1);
    st.quads = dl.quads.len;
    st.batches = dl.batches.len;
    st.draw_calls = 0;
    st.damage_rects = n;
    st.damage_px = damage_px;
    st.layers = layers.count();
  }

  void present(const RectI* rects, u32 n) {
#if IW_OS_WINDOWS
    if (!window || !dib) return;
    HDC dc = GetDC((HWND)window);
    for (u32 i = 0; i < n; i++) {
      const RectI& r = rects[i];
      BitBlt(dc, r.x0, r.y0, r.w(), r.h(), mem_dc, r.x0, r.y0, SRCCOPY);
    }
    GdiFlush();
    ReleaseDC((HWND)window, dc);
#elif IW_OS_LINUX
    const X11Native* x = (const X11Native*)window;
    if (!x || !x->put_image) return;
    for (u32 i = 0; i < n; i++) x->put_image(x, px, stride, rects[i].x0, rects[i].y0, rects[i].w(), rects[i].h());
#elif IW_OS_MACOS
    (void)rects;
    (void)n;
    const MacNative* m = (const MacNative*)window;
    if (m && m->put_image) m->put_image(m, px, stride, size.x, size.y);  // layer contents: the whole canvas
#else
    (void)rects;
    (void)n;
#endif
  }

  // Premultiplied RGBA8, rows top-down.
  bool read_pixels(RectI r, u8* rgba) override {
    if (r.empty() || r.x0 < 0 || r.y0 < 0 || r.x1 > size.x || r.y1 > size.y) return false;
    if (!px) {
      memset(rgba, 0, (usize)r.w() * (usize)r.h() * 4);
      return true;
    }
#if IW_OS_WINDOWS
    if (dib) GdiFlush();
#endif
    for (i32 y = r.y0; y < r.y1; y++) {
      const u32* src = px + (usize)y * (usize)stride + r.x0;
      u8* o = rgba + (usize)(y - r.y0) * (usize)r.w() * 4;
      for (i32 x = 0; x < r.w(); x++) {
        u32 v = src[x];
        o[x * 4 + 0] = (u8)(v >> 16);
        o[x * 4 + 1] = (u8)(v >> 8);
        o[x * 4 + 2] = (u8)v;
        o[x * 4 + 3] = (u8)(v >> 24);
      }
    }
    return true;
  }

  void finish() override {}
};

}  // namespace

Backend* create_cpu_backend(void* native_window, const CpuOptions& options) {
  CpuBackend* b = heap_new<CpuBackend>();
  b->window = native_window;
  b->raster.reference = options.reference;
  b->threads = options.threads ? min(options.threads, kMaxRasterThreads) : min(cpu_count(), kMaxRasterThreads);
  b->split_px = options.split_px;
  return b;
}

#if IW_OS_WINDOWS
V2i surface_detail::cpu_layer_hint(Backend* cpu) {
  const FramePlan& plan = static_cast<CpuBackend*>(cpu)->plan;
  V2i largest;
  for (const DrawStep& step : plan.steps) {
    if (step.kind != StepLayerBegin) continue;
    const RectI r = plan.sets[step.set].bounds;
    if ((i64)r.w() * r.h() > (i64)largest.x * largest.y) largest = {r.w(), r.h()};
  }
  return largest;
}
#endif

}  // namespace iw::gpu
