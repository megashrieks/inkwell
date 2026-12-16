// Metal Shading Language uber-shader for quads: the Metal twin of quad.glsl and quad.hlsl, with
// the same math (quad_math.h). build.sh compiles it into a metallib at build time (xcrun metal),
// which gpu_metal.mm embeds: no shader compiler runs at startup.
#include <metal_stdlib>
using namespace metal;
#define lerp mix
#include "quad_math.h"

// gpu::Quad, 48 bytes.
struct Quad {
  float4 rect;
  ushort4 uv;
  uchar4 color;
  uchar4 border_color;
  ushort4 radius;
  ushort4 params;  // border, softness (12.4 fixed point), clip index, kind
};

struct Frame {
  float2 scale;   // 2 / width, -2 / height of the target
  float2 origin;  // device px of the target's top-left pixel: 0 for the canvas, a layer's region
};

struct Varyings {
  float4 pos [[position]];
  float4 rect [[flat]];
  float4 color [[flat]];
  float4 extra [[flat]];  // rect: border color; image: uv clamp rect; shadow: offset, spread, sigma
  float4 radius [[flat]];
  float4 clip_rect [[flat]];
  float4 clip_radius [[flat]];
  float contour [[flat]];
  float4 params [[flat]];  // border, softness (shadows: their reach), kind, transformed
  float4 inv [[flat]];     // the transform: inverse linear part
  float2 xlate [[flat]];   // and translation
  float2 paint [[flat]];   // rect: border style (0 solid, 1 dashed, 2 dotted), gradient + 1; glyph: 0, gradient + 1
  float2 uv;
};

// Signed 12.4 fixed point in a u16 field.
float sfx(uint v) { return (v >= 32768u ? float(v) - 65536.0f : float(v)) * 0.0625f; }

// clips: four texels per clip entry: rect, corner radii, (a, b, c, d), (e, f).
vertex Varyings vs_main(uint vid [[vertex_id]], uint iid [[instance_id]], const device Quad* quads [[buffer(0)]],
                        const device float4* clips [[buffer(1)]], constant Frame& frame [[buffer(2)]],
                        texture2d<float> gray [[texture(0)]], texture2d<float> image [[texture(1)]]) {
  Quad a = quads[iid];
  float2 corner = float2(float(vid & 1u), float(vid >> 1u));
  float kind = float(a.params.w);
  float softness = float(a.params.y) * 0.0625f;
  uint ci = uint(a.params.z) * 4u;
  float4 clip = clips[ci];
  float4 m = clips[ci + 2u];
  float2 t = clips[ci + 3u].xy;
  bool identity = all(m == float4(1.0f, 0.0f, 0.0f, 1.0f)) && all(t == float2(0.0f));
  float aa = identity ? 1.0f : aa_extent(m);
  float4 sh = float4(sfx(a.uv.x), sfx(a.uv.y), sfx(a.uv.z), float(a.params.y) * 0.03125f);
  float2 uv0 = float2(a.uv.xy), uv1 = float2(a.uv.zw);
  float2 texel = (a.rect.zw - a.rect.xy) / max(uv1 - uv0, float2(1.0f));
  float4 g = quad_extent(a.rect, kind, kind == 0.0f ? softness : 0.0f, sh, float(a.color.a) / 255.0f, aa, identity ? 0.0f : 1.0f, texel);
  float2 local = mix(g.xy, g.zw, corner);
  float2 pos;
  if (identity) {
    pos = clamp(local, clip.xy, max(clip.xy, clip.zw));
    local = pos;
  } else {
    pos = float2(m.x * local.x + m.z * local.y + t.x, m.y * local.x + m.w * local.y + t.y);  // singular: no area
  }
  float2 f = (local - a.rect.xy) / max(a.rect.zw - a.rect.xy, float2(1e-6f));
  float2 tex = float2(1.0f);
  if (kind == 1.0f) tex = float2(float(gray.get_width()), float(gray.get_height()));
  else if (kind == 2.0f) tex = float2(float(image.get_width()), float(image.get_height()));
  Varyings o;
  o.pos = float4((pos - frame.origin) * frame.scale + float2(-1.0f, 1.0f), 0.0f, 1.0f);
  o.rect = a.rect;
  float4 c = float4(a.color) / 255.0f;
  o.color = float4(c.rgb * c.a, c.a);
  if (kind == 0.0f) {
    float4 b = float4(a.border_color) / 255.0f;
    o.extra = float4(b.rgb * b.a, b.a);
  } else if (kind == 2.0f) {
    o.extra = float4((uv0 + 0.5f) / tex, (uv1 - 0.5f) / tex);
  } else {
    o.extra = sh;
  }
  o.radius = float4(a.radius) * 0.0625f;
  o.clip_rect = clip;
  o.clip_radius = clips[ci + 1u];
  o.contour = clips[ci + 3u].z;
  o.params = float4(float(a.params.x) * 0.0625f, kind >= 3.0f ? shadow_reach(c.a) * sh.w : softness, kind,
                    identity ? 0.0f : 1.0f);  // shadows: the fringe's width outside their shape
  if (kind == 2.0f && a.params.x != 0u) {
    uint mi = uint(a.params.x) * 4u;
    float4 mask = clips[mi];
    o.color.xyz = mask.xyz;
    o.params.y = mask.w;
    o.radius = clips[mi + 1u];
  }
  o.inv = float4(m.w, -m.y, -m.z, m.x) / (m.x * m.w - m.y * m.z);
  o.xlate = t;
  o.paint = kind == 0.0f ? float2(a.uv.xy) : kind == 1.0f ? float2(float(a.params.y), float(a.params.x)) : float2(0.0f);
  if (kind >= 3.0f) o.paint.y = float(a.uv.w);
  o.uv = mix(uv0, uv1, f) / tex;
  return o;
}

// The color at t of the n stops of gradient e (34 float4: its geometry, head, then stops): the
// first stop's, blended toward each next one in turn (stop_blend), in the gradient's color space.
static float4 gradient_at(const device float4* e, int n, float t, float aa) {
  float4 c = e[2];
  float pa = e[3].x;
  for (int i = 1; i < n; i++) {
    float pb = e[3 + 2 * i].x;
    float f = stop_blend(t, pa, pb, aa);
    if (f <= 0.0f) break;  // positions ascend: no later stop counts either
    c = mix(c, e[2 + 2 * i], f);
    pa = pb;
  }
  return c;
}

// A rect's gradient fill at l (gpu::Gradient g of gradients), premultiplied sRGB. A conic
// gradient's seam (where its last stop meets its first) blends the colors on both sides over aa.
static float4 gradient_fill(float2 l, float g, const device float4* gradients) {
  const device float4* e = gradients + uint(g) * 34u;
  float4 head = e[1];  // kind, count, space
  int n = int(head.y);
  if (head.w != 0.0) {
    if (head.w == 2.0) {
      float4 a = e[7], row = e[9];
      l = float2(dot(a.yz, l) + a.w, dot(row.yz, l) + row.w);
    }
    float4 x = e[3], y = e[5];
    l.x = gradient_offset(l.x, x.y, x.w);
    l.y = gradient_offset(l.y, y.y, y.w);
    if (l.x < 0.0 || l.x >= x.z || l.y < 0.0 || l.y >= y.z) return float4(0.0f);
    l.x += x.y;
    l.y += y.y;
  }
  float t = gradient_t(l, e[0], head.x), aa = gradient_unit(l, e[0], head.x);
  float4 c = gradient_at(e, n, t, aa);
  float seam = head.x == 2.0f ? seam_weight(t, aa) : 0.0f;
  if (seam > 0.0f) c = mix(c, gradient_at(e, n, t < 0.5f ? t + 1.0f : t - 1.0f, aa), seam);
  return gradient_rgb(c, head.z);
}

// One pixel. effects (shadows, dashed and dotted borders, gradients), transforms: literals per
// fragment function, so each variant compiles without the code for what it does not draw
// (gpu_metal.mm draws each batch with the cheapest one that covers its quads, batch_needs). In
// ps_main the transform is a run-time choice per quad (turned): one copy of each quad kind's code.
// Alpha -1 asks the fragment function to discard.
static float4 shade(Varyings v, texture2d<float> gray, texture2d<float> image, const device float4* gradients,
                    float2 origin, bool effects, bool transforms, bool side_border, const device float4* clips = nullptr) {
  constexpr sampler linear_clamp(filter::linear, address::clamp_to_edge);
  float2 p = v.pos.xy + origin;  // the pixel center, device px
  float kind = v.params.z;
  float turned = 0.0f;
  if (transforms) turned = v.params.w;
  float2 l = p;  // the quad's space
  if (turned > 0.0f) l = to_local(p, v.inv, v.xlate);
  float4 c = float4(0.0f);
  if (kind == 0.0f) {
    float4 fill = v.color;
    float style = 0.0f;
    if (effects) {
      if (v.paint.y > 0.0f) fill = gradient_fill(l, v.paint.y - 1.0f, gradients);
      style = v.paint.x;
    }
    c = rect_quad(l, v.rect, v.radius, fill, v.extra, v.params.x, v.params.y, style, turned, v.inv);
  } else if (kind == 1.0f) {
    float4 tint = v.color;
    if (effects && v.paint.y > 0.0f) {
      float4 under = tint;
      tint = gradient_fill(l, v.paint.y - 1.0f, gradients);
      if (v.paint.x > 0.0f) {
        tint = background_over(tint, under);
        for (int i = 1; i < int(v.paint.x); i++) {
          float4 layer = gradient_fill(l, v.paint.y - 1.0f + float(i), gradients);
          tint = background_over(layer, tint);
        }
        tint *= v.radius.w * (1.0 / 256.0);
      }
    }
    c = tint * gray.sample(linear_clamp, v.uv, level(0.0f)).r;
  } else if (kind == 2.0f) {
    if (turned > 0.0f) {  // inside the texel rect, antialiased edges
      c = image.sample(linear_clamp, min(max(v.uv, v.extra.xy), v.extra.zw), level(0.0f)) *
          (v.color.a * rect_coverage(l, v.rect, v.inv));
      if (v.params.x > 0.0f) c *= local_mask_coverage(l, float4(v.color.xyz, v.params.y), v.radius, v.inv);
    } else {
      c = image.sample(linear_clamp, v.uv, level(0.0f)) * v.color.a;
    }
  } else if (effects && kind <= 4.0f) {
    float cov;
    if (side_border && v.paint.y > 0.0f) {
      float4 ry = clips[int(v.paint.y) * 4 + 1];
      cov = ellipse_shadow(l, v.rect, v.radius, ry, v.extra, kind == 4.0f ? 1.0f : 0.0f, v.params.x, v.inv);
    } else cov = shadow_quad(l, v.rect, v.radius, v.extra, v.params.y, kind == 4.0f ? 1.0f : 0.0f, v.params.x, turned, v.inv);
    if (cov <= 0.0f) return float4(-1.0f);  // the box interior of outer shadows: no blending either
    c = v.color * cov;
  } else if (side_border && kind == 5.0f) {
    float4 w = border_weights(l, v.rect, v.radius, v.extra, v.params.x * 16.0f, turned, v.inv, v.paint.y > 0.0f);
    if (v.paint.y == 0.0f) c = v.color * w.x;
    else {
      const device float4* cols = gradients + (uint(v.paint.y)-1)*34+2;
      c = float4(0.0f);
      if (w.x > 0.0f) c = cols[0] * w.x;
      if (w.y > 0.0f) c += cols[2] * w.y;
      if (w.z > 0.0f) c += cols[4] * w.z;
      if (w.w > 0.0f) c += cols[6] * w.w;
    }
  }
  if (turned > 0.0f) c *= clip_rect_test(p, v.clip_rect);  // the clip rect, which cannot clamp a turned quad
  if (any(v.clip_radius != 0.0f)) c *= clip_coverage(p, v.clip_rect, v.clip_radius);
  if (side_border) {
    for (int i = int(v.contour); i > 0; ) {
      int b = 4 * i;
      float4 local_inv = clips[b + 4];
      float2 local = to_local(p, local_inv, clips[b + 7].zw);
      c *= saturate(0.5f - ellipse_distance(local, clips[b], clips[b + 1], clips[b + 5], local_inv));
      i = int(clips[b + 3].z);
    }
  }
  return c;
}
// frame: the target's (its origin), at buffer 1.
fragment float4 ps_plain(Varyings v [[stage_in]], texture2d<float> gray [[texture(0)]],
                         texture2d<float> image [[texture(1)]], constant Frame& frame [[buffer(1)]]) {
  return shade(v, gray, image, nullptr, frame.origin, false, false, false);
}

fragment float4 ps_effects(Varyings v [[stage_in]], texture2d<float> gray [[texture(0)]],
                           texture2d<float> image [[texture(1)]], const device float4* gradients [[buffer(0)]],
                           constant Frame& frame [[buffer(1)]]) {
  float4 c = shade(v, gray, image, gradients, frame.origin, true, false, false);
  if (c.w < 0.0f) discard_fragment();
  return c;
}

fragment float4 ps_main(Varyings v [[stage_in]], texture2d<float> gray [[texture(0)]],
                        texture2d<float> image [[texture(1)]], const device float4* gradients [[buffer(0)]],
                        constant Frame& frame [[buffer(1)]]) {
  float4 c = shade(v, gray, image, gradients, frame.origin, true, true, false);
  if (c.w < 0.0f) discard_fragment();
  return c;
}

fragment float4 ps_side_border(Varyings v [[stage_in]], texture2d<float> gray [[texture(0)]],
                               texture2d<float> image [[texture(1)]], const device float4* gradients [[buffer(0)]],
                               constant Frame& frame [[buffer(1)]], const device float4* clips [[buffer(2)]]) {
  float4 c = shade(v, gray, image, gradients, frame.origin, true, true, true, clips);
  if (c.w < 0.0f) discard_fragment();
  return c;
}
