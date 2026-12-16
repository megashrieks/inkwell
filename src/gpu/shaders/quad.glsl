// GLSL 330 uber-shader for quads. The GL backend compiles the vertex stage once and the fragment
// stage for each variant (effects, transforms, side borders), prepending, in order:
// "#version 330 core", the stage (IW_VERTEX or IW_FRAGMENT and the variant), HLSL-style type
// aliases and quad_math.h. Rects: rounded box SDF with per-corner radii, border and soft edge.
// Glyphs: tinted coverage from the R8 atlas. Images: premultiplied texels. Shadows: CSS box-shadow.
// Effects (IW_EFFECTS): shadows, dashed and dotted borders, gradients (u_gradients).
// Every quad has a rounded clip and an affine transform (four texels per clip entry in u_clips).
#ifdef IW_VERTEX

layout(location = 0) in vec4 a_rect;
layout(location = 1) in vec4 a_uv;
layout(location = 2) in vec4 a_color;
layout(location = 3) in vec4 a_border_color;
layout(location = 4) in vec4 a_radius;
layout(location = 5) in vec4 a_params;  // border, softness (12.4), clip index, kind
uniform vec4 u_frame;                   // 2 / width, 2 / height of the target, device px of its first pixel (layers)
uniform sampler2D u_gray;
uniform sampler2D u_image;
uniform samplerBuffer u_clips;
flat out vec4 v_rect;
flat out vec4 v_color;
flat out vec4 v_extra;  // rect: border color; image: uv clamp rect; shadow: offset, spread, sigma
flat out vec4 v_radius;
flat out vec4 v_clip_rect;
flat out vec4 v_clip_radius;
flat out float v_contour;
flat out vec4 v_params;  // border, softness (shadows: their reach), kind, transformed
flat out vec4 v_inv;     // the transform: inverse linear part
flat out vec2 v_xlate;   // and translation
flat out vec2 v_paint;   // rect: border style (0 solid, 1 dashed, 2 dotted), gradient + 1; glyph: 0, gradient + 1
out vec2 v_uv;
out vec2 v_pos;  // device px

// Signed 12.4 fixed point in a u16 attribute.
float sfx(float v) { return (v >= 32768.0 ? v - 65536.0 : v) * 0.0625; }

void main() {
  vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
  float kind = a_params.w;
  float softness = a_params.y * 0.0625;
  int ci = int(a_params.z) * 4;
  vec4 clip = texelFetch(u_clips, ci);
  vec4 m = texelFetch(u_clips, ci + 2);
  vec2 t = texelFetch(u_clips, ci + 3).xy;
  bool identity = m == vec4(1.0, 0.0, 0.0, 1.0) && t == vec2(0.0);
  float aa = identity ? 1.0 : aa_extent(m);
  vec4 sh = vec4(sfx(a_uv.x), sfx(a_uv.y), sfx(a_uv.z), a_params.y * 0.03125);
  vec2 texel = (a_rect.zw - a_rect.xy) / max(a_uv.zw - a_uv.xy, vec2(1.0));
  vec4 g = quad_extent(a_rect, kind, kind == 0.0 ? softness : 0.0, sh, a_color.a, aa, identity ? 0.0 : 1.0, texel);
  vec2 local = mix(g.xy, g.zw, corner);
  vec2 pos;
  if (identity) {
    pos = clamp(local, clip.xy, max(clip.xy, clip.zw));
    local = pos;
  } else {
    pos = vec2(m.x * local.x + m.z * local.y + t.x, m.y * local.x + m.w * local.y + t.y);  // singular: no area
  }
  vec2 f = (local - a_rect.xy) / max(a_rect.zw - a_rect.xy, vec2(1e-6));
  vec2 tex = vec2(1.0);
  if (kind == 1.0) tex = vec2(textureSize(u_gray, 0));
  else if (kind == 2.0) tex = vec2(textureSize(u_image, 0));
  v_rect = a_rect;
  v_color = vec4(a_color.rgb * a_color.a, a_color.a);
  if (kind == 0.0) v_extra = vec4(a_border_color.rgb * a_border_color.a, a_border_color.a);
  else if (kind == 2.0) v_extra = vec4((a_uv.xy + 0.5) / tex, (a_uv.zw - 0.5) / tex);
  else v_extra = sh;
  v_radius = a_radius * 0.0625;
  v_clip_rect = clip;
  v_clip_radius = texelFetch(u_clips, ci + 1);
  v_contour = texelFetch(u_clips, ci + 3).z;
  float reach = shadow_reach(a_color.a) * sh.w;  // shadows: the fringe's width outside their shape
  v_params = vec4(a_params.x * 0.0625, kind >= 3.0 ? reach : softness, kind, identity ? 0.0 : 1.0);
  if (kind == 2.0 && a_params.x != 0.0) {
    int mi = int(a_params.x) * 4;
    vec4 mask = texelFetch(u_clips, mi);
    v_color.xyz = mask.xyz;
    v_params.y = mask.w;
    v_radius = texelFetch(u_clips, mi + 1);
  }
  v_inv = vec4(m.w, -m.y, -m.z, m.x) / (m.x * m.w - m.y * m.z);
  v_xlate = t;
  v_paint = kind == 0.0 ? a_uv.xy : kind == 1.0 ? vec2(a_params.y, a_params.x) : vec2(0.0);
  if (kind >= 3.0) v_paint.y = a_uv.w;
  v_uv = mix(a_uv.xy, a_uv.zw, f) / tex;
  v_pos = pos;
  gl_Position = vec4((pos - u_frame.zw) * u_frame.xy - vec2(1.0), 0.0, 1.0);  // device rows are window rows (gpu_gl.cpp)
}

#else

flat in vec4 v_rect;
flat in vec4 v_color;
flat in vec4 v_extra;
flat in vec4 v_radius;
flat in vec4 v_clip_rect;
flat in vec4 v_clip_radius;
flat in float v_contour;
uniform samplerBuffer u_clips;
flat in vec4 v_params;
flat in vec4 v_inv;
flat in vec2 v_xlate;
flat in vec2 v_paint;
in vec2 v_uv;
in vec2 v_pos;
uniform vec4 u_frame;
uniform sampler2D u_gray;
uniform sampler2D u_image;
uniform samplerBuffer u_gradients;  // 34 texels per gradient (gpu::Gradient)
out vec4 o_color;

// The color at t of the n stops from texel b of u_gradients: the first stop's, blended toward
// each next one in turn (stop_blend), in the gradient's color space.
vec4 gradient_at(int b, int n, float t, float aa) {
  vec4 c = texelFetch(u_gradients, b + 2);
  float pa = texelFetch(u_gradients, b + 3).x;
  for (int i = 1; i < n; i++) {
    float pb = texelFetch(u_gradients, b + 3 + 2 * i).x;
    float f = stop_blend(t, pa, pb, aa);
    if (f <= 0.0) break;  // positions ascend: no later stop counts either
    c = mix(c, texelFetch(u_gradients, b + 2 + 2 * i), f);
    pa = pb;
  }
  return c;
}

// A rect's gradient fill at l (gpu::Gradient g of u_gradients), premultiplied sRGB. A conic
// gradient's seam (where its last stop meets its first) blends the colors on both sides over aa.
vec4 gradient_fill(vec2 l, float g) {
  int b = int(g) * 34;
  vec4 geom = texelFetch(u_gradients, b);
  vec4 head = texelFetch(u_gradients, b + 1);  // kind, count, space
  int n = int(head.y);
  if (head.w != 0.0) {
    if (head.w == 2.0) {
      vec4 a = texelFetch(u_gradients, b + 7), row = texelFetch(u_gradients, b + 9);
      l = vec2(dot(a.yz, l) + a.w, dot(row.yz, l) + row.w);
    }
    vec4 x = texelFetch(u_gradients, b + 3), y = texelFetch(u_gradients, b + 5);
    l.x = gradient_offset(l.x, x.y, x.w);
    l.y = gradient_offset(l.y, y.y, y.w);
    if (l.x < 0.0 || l.x >= x.z || l.y < 0.0 || l.y >= y.z) return vec4(0.0);
    l.x += x.y;
    l.y += y.y;
  }
  float t = gradient_t(l, geom, head.x), aa = gradient_unit(l, geom, head.x);
  vec4 c = gradient_at(b, n, t, aa);
  float seam = head.x == 2.0 ? seam_weight(t, aa) : 0.0;
  if (seam > 0.0) c = mix(c, gradient_at(b, n, t < 0.5 ? t + 1.0 : t - 1.0, aa), seam);
  return gradient_rgb(c, head.z);
}

// One pixel. effects, transforms: literals per program (IW_EFFECTS and IW_TRANSFORMS from the
// prelude), so each variant compiles without the code for what it does not draw. The backend
// draws each batch with the cheapest program that covers its quads (batch_needs). With transforms
// the transform is a run-time choice per quad (turned): one copy of each quad kind's code.
vec4 shade(vec2 p, bool effects, bool transforms) {
  float kind = v_params.z;
  float turned = 0.0;
  if (transforms) turned = v_params.w;
  vec2 l = p;  // the quad's space
  if (turned > 0.0) l = to_local(p, v_inv, v_xlate);
  vec4 c = vec4(0.0);
  if (kind == 0.0) {
    vec4 fill = v_color;
    float style = 0.0;
    if (effects) {
      if (v_paint.y > 0.0) fill = gradient_fill(l, v_paint.y - 1.0);
      style = v_paint.x;
    }
    c = rect_quad(l, v_rect, v_radius, fill, v_extra, v_params.x, v_params.y, style, turned, v_inv);
  } else if (kind == 1.0) {
    vec4 tint = v_color;
    if (effects && v_paint.y > 0.0) {
      vec4 under = tint;
      tint = gradient_fill(l, v_paint.y - 1.0);
      if (v_paint.x > 0.0) {
        tint = background_over(tint, under);
        for (int i = 1; i < int(v_paint.x); i++) {
          vec4 layer = gradient_fill(l, v_paint.y - 1.0 + float(i));
          tint = background_over(layer, tint);
        }
        tint *= v_radius.w * (1.0 / 256.0);
      }
    }
    c = tint * texture(u_gray, v_uv).r;
  } else if (kind == 2.0) {
    if (turned > 0.0) {  // inside the texel rect, antialiased edges
      c = texture(u_image, min(max(v_uv, v_extra.xy), v_extra.zw)) * (v_color.a * rect_coverage(l, v_rect, v_inv));
      if (v_params.x > 0.0) c *= local_mask_coverage(l, vec4(v_color.xyz, v_params.y), v_radius, v_inv);
    } else {
      c = texture(u_image, v_uv) * v_color.a;
    }
  } else if (effects && kind <= 4.0) {
    float cov;
    if (IW_SIDE_BORDER && v_paint.y > 0.0) {
      vec4 ry = texelFetch(u_clips, int(v_paint.y) * 4 + 1);
      cov = ellipse_shadow(l, v_rect, v_radius, ry, v_extra, kind == 4.0 ? 1.0 : 0.0, v_params.x, v_inv);
    } else cov = shadow_quad(l, v_rect, v_radius, v_extra, v_params.y, kind == 4.0 ? 1.0 : 0.0, v_params.x, turned, v_inv);
    if (cov <= 0.0) discard;  // the box interior of outer shadows: no blending either
    c = v_color * cov;
  } else if (IW_SIDE_BORDER && kind == 5.0) {
    vec4 w = border_weights(l, v_rect, v_radius, v_extra, v_params.x * 16.0, turned, v_inv, v_paint.y > 0.0);
    if (v_paint.y == 0.0) c = v_color * w.x;
    else {
      int b = (int(v_paint.y)-1)*34+2;
      c = vec4(0.0);
      if (w.x > 0.0) c = texelFetch(u_gradients,b) * w.x;
      if (w.y > 0.0) c += texelFetch(u_gradients,b+2) * w.y;
      if (w.z > 0.0) c += texelFetch(u_gradients,b+4) * w.z;
      if (w.w > 0.0) c += texelFetch(u_gradients,b+6) * w.w;
    }
  }
  if (turned > 0.0) c *= clip_rect_test(p, v_clip_rect);  // the clip rect, which cannot clamp a turned quad
  if (v_clip_radius != vec4(0.0)) c *= clip_coverage(p, v_clip_rect, v_clip_radius);
  if (IW_SIDE_BORDER) {
    for (int i = int(v_contour); i > 0; ) {
      int b = 4 * i;
      vec4 local_inv = texelFetch(u_clips, b + 4);
      vec2 local = to_local(p, local_inv, texelFetch(u_clips, b + 7).zw);
      c *= saturate(0.5f - ellipse_distance(local, texelFetch(u_clips, b), texelFetch(u_clips, b + 1), texelFetch(u_clips, b + 5), local_inv));
      i = int(texelFetch(u_clips, b + 3).z);
    }
  }
  return c;
}
void main() {
  // The pixel center (device px): interpolated for untransformed quads (gl_FragCoord costs Intel's
  // GL driver 3% on small quads), exact for transformed ones, whose clip rect test sits on pixel
  // centers.
  vec2 p = IW_TRANSFORMS ? gl_FragCoord.xy + u_frame.zw : v_pos;
  o_color = shade(p, IW_EFFECTS, IW_TRANSFORMS);
}

#endif
