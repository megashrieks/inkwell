// HLSL (shader model 4.0, so feature level 10.0 hardware works too) uber-shader for quads: the
// D3D11 twin of quad.glsl, with the same math (quad_math.h). build.bat compiles the vertex shader
// variants (vs_main, vs_plain) and the pixel shader variants below with
// fxc into headers (build\<config>\gen\quad_*.h) that gpu_d3d11.cpp includes, so no shader compiler
// runs at startup.
#define IW_HLSL 1
#include "quad_math.h"

cbuffer Frame : register(b0) {
  float2 u_scale;   // 2 / width, -2 / height of the target
  float2 u_origin;  // device px of the target's top-left pixel: 0 for the canvas, a layer's region
};
Texture2D<float> u_gray : register(t0);
Texture2D<float4> u_image : register(t1);
Buffer<float4> u_clips : register(t2);  // four texels per clip entry: rect, corner radii, (a, b, c, d), (e, f)
Buffer<float4> u_gradients : register(t3);  // 34 texels per gradient (gpu::Gradient)
SamplerState u_linear : register(s0);

struct Instance {
  float4 rect : RECT;
  uint4 uv : UV;
  float4 color : COLOR0;
  float4 border_color : COLOR1;
  uint4 radius : RADIUS;
  uint4 params : PARAMS;  // border, softness (12.4), clip index, kind
};

// What the plain variants pass on (vs_plain to ps_plain and ps_effects): untransformed quads.
struct VaryingsPlain {
  float4 pos : SV_Position;
  nointerpolation float4 rect : RECT;
  nointerpolation float4 color : COLOR0;
  nointerpolation float4 extra : COLOR1;  // rect: border color; image: uv clamp rect; shadow: offset, spread, sigma
  nointerpolation float4 radius : RADIUS;
  nointerpolation float4 clip_rect : CLIP0;
  nointerpolation float4 clip_radius : CLIP1;
  nointerpolation float4 params : PARAMS;  // border, softness (shadows: their reach), kind, transformed
  nointerpolation float2 paint : PAINT;    // rect: border style, gradient + 1; glyph: layer count, gradient + 1
  float2 uv : TEXCOORD0;
};
// And with the transform (vs_main to ps_main).
struct Varyings {
  VaryingsPlain v;
  nointerpolation float4 inv : INV;      // the transform: inverse linear part
  nointerpolation float2 xlate : XLATE;  // and translation
  nointerpolation float contour : MASK;
};

// Signed 12.4 fixed point in a u16 attribute.
float sfx(uint v) { return (v >= 32768u ? (float)v - 65536.0f : (float)v) * 0.0625f; }

// A quad's vertex. transforms: a literal, false in vs_plain, which draws the batches whose quads'
// clips all have the identity transform (batch_needs): it loads no transform and passes none on.
Varyings vertex_out(Instance a, uint vertex, bool transforms) {
  float2 corner = float2((float)(vertex & 1u), (float)(vertex >> 1u));
  float kind = (float)a.params.w;
  float softness = (float)a.params.y * 0.0625f;
  int ci = (int)a.params.z * 4;
  float4 clip = u_clips.Load(ci);
  float4 m = float4(1.0f, 0.0f, 0.0f, 1.0f);
  float2 t = float2(0.0f, 0.0f);
  if (transforms) {
    m = u_clips.Load(ci + 2);
    t = u_clips.Load(ci + 3).xy;
  }
  bool identity = !transforms || (all(m == float4(1.0f, 0.0f, 0.0f, 1.0f)) && all(t == float2(0.0f, 0.0f)));
  float aa = identity ? 1.0f : aa_extent(m);
  float4 sh = float4(sfx(a.uv.x), sfx(a.uv.y), sfx(a.uv.z), (float)a.params.y * 0.03125f);
  float2 uv0 = (float2)a.uv.xy, uv1 = (float2)a.uv.zw;
  float2 texel = (a.rect.zw - a.rect.xy) / max(uv1 - uv0, 1.0f);
  float4 g = quad_extent(a.rect, kind, kind == 0.0f ? softness : 0.0f, sh, a.color.a, aa, identity ? 0.0f : 1.0f, texel);
  float2 local = lerp(g.xy, g.zw, corner);
  float2 pos;
  if (identity) {
    pos = clamp(local, clip.xy, max(clip.xy, clip.zw));
    local = pos;
  } else {
    pos = float2(m.x * local.x + m.z * local.y + t.x, m.y * local.x + m.w * local.y + t.y);  // singular: no area
  }
  float2 f = (local - a.rect.xy) / max(a.rect.zw - a.rect.xy, 1e-6f);
  float2 tex = float2(1.0f, 1.0f);
  uint w, h;
  if (kind == 1.0f) {
    u_gray.GetDimensions(w, h);
    tex = float2((float)w, (float)h);
  } else if (kind == 2.0f) {
    u_image.GetDimensions(w, h);
    tex = float2((float)w, (float)h);
  }
  Varyings o;
  o.v.pos = float4((pos - u_origin) * u_scale + float2(-1.0f, 1.0f), 0.0f, 1.0f);
  o.v.rect = a.rect;
  o.v.color = float4(a.color.rgb * a.color.a, a.color.a);
  if (kind == 0.0f) o.v.extra = float4(a.border_color.rgb * a.border_color.a, a.border_color.a);
  else if (kind == 2.0f) o.v.extra = float4((uv0 + 0.5f) / tex, (uv1 - 0.5f) / tex);
  else o.v.extra = sh;
  o.v.radius = (float4)a.radius * 0.0625f;
  o.v.clip_rect = clip;
  o.v.clip_radius = u_clips.Load(ci + 1);
  float reach = shadow_reach(a.color.a) * sh.w;  // shadows: the fringe's width outside their shape
  o.v.params = float4((float)a.params.x * 0.0625f, kind >= 3.0f ? reach : softness, kind, identity ? 0.0f : 1.0f);
  if (transforms && kind == 2.0f && a.params.x != 0u) {
    int mi = (int)a.params.x * 4;
    float4 mask = u_clips.Load(mi);
    o.v.color.xyz = mask.xyz;  // an image uses only alpha; params.y is unused too
    o.v.params.y = mask.w;
    o.v.radius = u_clips.Load(mi + 1);
  }
  // Only rects and glyphs read both lanes. Shadows and side borders set their own index below.
  o.v.paint = kind == 0.0f ? (float2)a.uv.xy : (float2)a.params.yx;
  if (kind == 5.0f) o.v.paint.y = (float)a.uv.w;
  o.v.uv = lerp(uv0, uv1, f) / tex;
  o.inv = float4(1.0f, 0.0f, 0.0f, 1.0f);
  o.xlate = t;
  o.contour = transforms ? u_clips.Load(ci + 3).z : 0.0f;
  if (transforms && (kind == 3.0f || kind == 4.0f)) o.v.paint.y = (float)a.uv.w;
  if (transforms) o.inv = float4(m.w, -m.y, -m.z, m.x) / (m.x * m.w - m.y * m.z);
  return o;
}
Varyings vs_main(Instance a, uint vertex : SV_VertexID) { return vertex_out(a, vertex, true); }
VaryingsPlain vs_plain(Instance a, uint vertex : SV_VertexID) { return vertex_out(a, vertex, false).v; }

// The color at t of the n stops from texel b of u_gradients: the first stop's, blended toward
// each next one in turn (stop_blend), in the gradient's color space.
float4 gradient_at(int b, int n, float t, float aa) {
  float pa = u_gradients.Load(b + 3).x;
  float4 c = u_gradients.Load(b + 2);
  [loop] for (int i = 1; i < n; i++) {
    float pb = u_gradients.Load(b + 3 + 2 * i).x;
    float f = stop_blend(t, pa, pb, aa);
    if (f <= 0.0f) break;  // positions ascend: no later stop counts either
    c = lerp(c, u_gradients.Load(b + 2 + 2 * i), f);
    pa = pb;
  }
  return c;
}

// A rect's gradient fill at l (gpu::Gradient g of u_gradients), premultiplied sRGB. A conic
// gradient's seam (where its last stop meets its first) blends the colors on both sides over aa.
float4 gradient_fill(float2 l, float g) {
  int b = (int)g * 34;
  float4 head = u_gradients.Load(b + 1);  // kind, count, space
  int n = (int)head.y;
  float mask = 1.0f;
  if (head.w != 0.0) {
    if (head.w == 2.0) {
      float4 a = u_gradients.Load(b + 7), row = u_gradients.Load(b + 9);
      l = float2(dot(a.yz, l) + a.w, dot(row.yz, l) + row.w);
    }
    float4 x = u_gradients.Load(b + 3), y = u_gradients.Load(b + 5);
    l.x = gradient_offset(l.x, x.y, x.w);
    l.y = gradient_offset(l.y, y.y, y.w);
    mask = l.x >= 0.0 && l.x < x.z && l.y >= 0.0 && l.y < y.z ? 1.0f : 0.0f;
    l.x += x.y;
    l.y += y.y;
  }
  // Keep the geometry row out of FXC's live registers while mapping a tiled glyph.
  float4 geom = u_gradients.Load(b);
  float t = gradient_t(l, geom, head.x), aa = gradient_unit(l, geom, head.x);
  float4 c = gradient_at(b, n, t, aa);
  float seam = head.x == 2.0f ? seam_weight(t, aa) : 0.0f;
  if (seam > 0.0f) c = lerp(c, gradient_at(b, n, t < 0.5f ? t + 1.0f : t - 1.0f, aa), seam);
  return gradient_rgb(c, head.z) * mask;
}

// One pixel. effects (shadows, dashed and dotted borders, gradients), transforms: literals per entry
// point, so each variant compiles without the code for what it does not draw. Backends draw each
// batch with the cheapest variant that covers its quads (batch_needs): ps_plain (rects, glyphs,
// images) costs what quads cost before effects and transforms existed. In ps_main the transform is
// a run-time choice per quad (turned): one copy of each quad kind's code.
float4 shade(VaryingsPlain v, float4 inv, float2 xlate, bool effects, bool transforms, bool side_border, float contour) {
  float2 p = v.pos.xy + u_origin;  // the pixel center, device px
  float kind = v.params.z;
  float turned = 0.0f;
  if (transforms) turned = v.params.w;
  float2 l = p;  // the quad's space
  if (turned > 0.0f) l = to_local(p, inv, xlate);
  float4 c = float4(0.0f, 0.0f, 0.0f, 0.0f);
  if (kind <= 1.0f) {
    // Both rects and glyphs can use a gradient. Keep one FXC-inlined stop traversal per variant.
    float4 fill = v.color;
    if (effects && v.paint.y > 0.0f) {
      bool composed = kind == 1.0f && v.paint.x > 0.0f;
      int count = composed ? int(v.paint.x) : 1;
      [loop] for (int i = 0; i < count; i++) {
        float4 layer = gradient_fill(l, v.paint.y - 1.0f + float(i));
        fill = composed ? background_over(layer, fill) : layer;
      }
      if (composed) fill *= v.radius.w * (1.0 / 256.0);
    }
    if (kind == 0.0f)
      c = rect_quad(l, v.rect, v.radius, fill, v.extra, v.params.x, v.params.y, effects ? v.paint.x : 0.0f, turned, inv);
    else c = fill * u_gray.SampleLevel(u_linear, v.uv, 0.0f);
  } else if (kind == 2.0f) {
    if (turned > 0.0f) {  // inside the texel rect, antialiased edges
      c = u_image.SampleLevel(u_linear, min(max(v.uv, v.extra.xy), v.extra.zw), 0.0f) *
          (v.color.a * rect_coverage(l, v.rect, inv));
      if (v.params.x > 0.0f) c *= local_mask_coverage(l, float4(v.color.xyz, v.params.y), v.radius, inv);
    } else {
      c = u_image.SampleLevel(u_linear, v.uv, 0.0f) * v.color.a;
    }
  } else if (effects && kind <= 4.0f) {
    float cov;
    if (side_border && v.paint.y > 0.0) {
      float4 ry = u_clips.Load(int(v.paint.y) * 4 + 1);
      cov = ellipse_shadow(l, v.rect, v.radius, ry, v.extra, kind == 4.0 ? 1.0 : 0.0, v.params.x, inv);
    } else cov = shadow_quad(l, v.rect, v.radius, v.extra, v.params.y, kind == 4.0f ? 1.0f : 0.0f, v.params.x, turned, inv);
    if (cov <= 0.0f) discard;  // the box interior of outer shadows: no blending either
    c = v.color * cov;
  } else if (side_border && kind == 5.0f) {
    float4 w = border_weights(l, v.rect, v.radius, v.extra, v.params.x * 16.0f, turned, inv, v.paint.y > 0.0f);
    if (v.paint.y == 0.0f) c = v.color * w.x;
    else {
      int b = (int(v.paint.y)-1)*34+2;
      c = 0.0f;
      if (w.x > 0.0f) c = u_gradients.Load(b) * w.x;
      if (w.y > 0.0f) c += u_gradients.Load(b+2) * w.y;
      if (w.z > 0.0f) c += u_gradients.Load(b+4) * w.z;
      if (w.w > 0.0f) c += u_gradients.Load(b+6) * w.w;
    }
  }
  if (turned > 0.0f) c *= clip_rect_test(p, v.clip_rect);  // the clip rect, which cannot clamp a turned quad
  if (any(v.clip_radius != 0.0f)) c *= clip_coverage(p, v.clip_rect, v.clip_radius);
  if (side_border) {
    for (int i = int(contour); i > 0; ) {
      int b = 4 * i;
      float4 local_inv = u_clips.Load(b + 4);
      float2 local = to_local(p, local_inv, u_clips.Load(b + 7).zw);
      c *= saturate(0.5f - ellipse_distance(local, u_clips.Load(b), u_clips.Load(b + 1), u_clips.Load(b + 5), local_inv));
      i = int(u_clips.Load(b + 3).z);
    }
  }
  return c;
}
static const float4 kIdentityInv = float4(1.0f, 0.0f, 0.0f, 1.0f);
float4 ps_plain(VaryingsPlain v) : SV_Target { return shade(v, kIdentityInv, float2(0.0f, 0.0f), false, false, false, 0.0f); }
float4 ps_effects(VaryingsPlain v) : SV_Target { return shade(v, kIdentityInv, float2(0.0f, 0.0f), true, false, false, 0.0f); }
float4 ps_main(Varyings v) : SV_Target { return shade(v.v, v.inv, v.xlate, true, true, false, 0.0f); }
float4 ps_side_border(Varyings v) : SV_Target { return shade(v.v, v.inv, v.xlate, true, true, true, v.contour); }
