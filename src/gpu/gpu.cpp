#include "gpu/contour.h"

namespace iw::gpu {

void (*init_step_hook)(Str step) = nullptr;

void DrawList::side_border(Rect box, const f32 (&width)[4], const Color (&colors)[4], const f32 (&radius)[4],
                           BorderStyle style) {
  u16 mask = 0;
  Color color = {};
  bool mixed = false, visible = false;
  for (u32 i = 0; i < 4; i++) {
    if (width[i] <= 0) continue;
    if (!mask) color = colors[i];
    mixed |= colors[i] != color;
    visible |= colors[i].a != 0;
    mask |= (u16)(1u << i);
  }
  if (!visible) return;
  Quad& q = rect(box, color);
  q.kind = QuadBorder;
  q.u0 = fx(width[0]); q.v0 = fx(width[1]); q.u1 = fx(width[2]); q.softness = fx(width[3]);
  for (u32 i = 0; i < 4; i++) q.radius[i] = fx(radius[i]);
  q.border = (u16)(16 * style + mask);
  if (mixed) {
    // Reuse the frame's effect-color buffer; store premultiplied sRGB so the
    // coverage-weighted sum composites exactly once, including translucent joins.
    IW_CHECK(gradients.len < 0xFFFF);
    Gradient& g = gradients.push({});
    for (u32 i = 0; i < 4; i++) {
      f32* c = g.stops[i].color;
      c[3] = colors[i].a / 255.0f;
      f32 k = c[3] / 255.0f;
      c[0] = colors[i].r * k; c[1] = colors[i].g * k; c[2] = colors[i].b * k;
    }
    q.v1 = (u16)gradients.len;
  }
  batches.last().needs |= NeedsEffects | NeedsSideBorder;
}

void DrawList::reset() {
  quads.clear();
  batches.clear();
  clips.clear();
  gradients.clear();
  layers.clear();
  damage.clear();
  move = {};
  clips.push({{-1e7f, -1e7f, 1e7f, 1e7f}, {0, 0, 0, 0}});
  batches.push({0, 0, 0});
  clip = 0;
  transforms = false;
  layer = kNoLayer;
}

// A layer's batches start at a batch of their own: the last one when it has no quads yet.
void DrawList::push_layer(Rect bounds, f32 opacity) {
  Batch& b = batches.last();
  if (b.first != quads.len) batches.push({quads.len, b.gray, b.image});
  Layer l;
  l.bounds = rect_cover(bounds);
  if (layer != kNoLayer) l.bounds = intersect(l.bounds, layers[layer].bounds);
  l.opacity = clamp(opacity, 0.0f, 1.0f);
  l.first_batch = batches.len - 1;
  l.parent = layer;
  layers.push(l);
  layer = layers.len - 1;
}

void DrawList::pop_layer() {
  IW_CHECK(layer != kNoLayer);
  u32 i = layer;
  Layer& l = layers[i];
  layer = l.parent;
  if (batches[l.first_batch].first == quads.len) {  // no quads: no layer (nor the empty ones in it)
    layers.resize(i);
    return;
  }
  Batch& b = batches.last();
  if (b.first != quads.len) batches.push({quads.len, b.gray, b.image});
  layers[i].end_batch = batches.len - 1;
  layers[i].end_layer = layers.len;
}

namespace {

constexpr u32 kNoRegionSet = 0xFFFFFFFF;

// plan_frame: the batches between layers, and each layer that meets its enclosing region set,
// recursively (layers nest as deep as paint nests group opacity).
struct FramePlanner {
  const DrawList& dl;
  FramePlan& p;

  // A region set of the rects of set `outer` cut to r, or kNoRegionSet when none remains.
  u32 cut(u32 outer, RectI r) {
    RegionSet s;
    s.first = p.rects.len;
    for (u32 i = 0; i < p.sets[outer].count; i++) {
      RectI c = intersect(p.rects[p.sets[outer].first + i], r);
      if (c.empty()) continue;
      p.rects.push(c);
      s.bounds = unite(s.bounds, c);
    }
    s.count = p.rects.len - s.first;
    if (!s.count) return kNoRegionSet;
    p.sets.push(s);
    return p.sets.len - 1;
  }

  void batches(u32 a, u32 b, u32 set) {
    if (a >= b) return;
    if (p.steps.len) {
      DrawStep& last = p.steps.last();
      if (last.kind == StepBatches && last.set == set && last.b == a) {
        last.b = b;
        return;
      }
    }
    p.steps.push({StepBatches, a, b, set, 0});
  }

  void range(u32 b0, u32 b1, u32 l0, u32 l1, u32 set, u32 level) {
    u32 b = b0;
    for (u32 li = l0; li < l1;) {
      const Layer& l = dl.layers[li];
      IW_CHECK(l.end_layer > li && l.first_batch >= b && l.end_batch <= b1);
      batches(b, l.first_batch, set);
      u32 inner = l.opacity > 0 ? cut(set, l.bounds) : kNoRegionSet;
      if (inner != kNoRegionSet) {
        p.depth = max(p.depth, level + 1);
        RectI r = p.sets[inner].bounds;
        Quad q = {.x0 = (f32)r.x0, .y0 = (f32)r.y0, .x1 = (f32)r.x1, .y1 = (f32)r.y1, .u0 = 0, .v0 = 0,
                  .u1 = (u16)r.w(), .v1 = (u16)r.h(), .color = with_alpha(rgb(0xFFFFFF), l.opacity), .clip = 0,
                  .kind = QuadImage};
        p.composites.push(q);
        u32 composite = p.composites.len - 1;
        p.steps.push({StepLayerBegin, li, composite, inner, set});
        range(l.first_batch, l.end_batch, li + 1, l.end_layer, inner, level + 1);
        p.steps.push({StepLayerEnd, li, composite, inner, set});
      }
      b = l.end_batch;
      li = l.end_layer;
    }
    batches(b, b1, set);
  }
};

}  // namespace

void plan_frame(const DrawList& dl, const RectI* damage, u32 n, FramePlan* plan) {
  IW_CHECK(n > 0 && dl.layer == kNoLayer);  // every layer popped
  plan->steps.clear();
  plan->sets.clear();
  plan->rects.clear();
  plan->composites.clear();
  plan->depth = 0;
  RegionSet all;
  all.count = n;
  for (u32 i = 0; i < n; i++) all.bounds = unite(all.bounds, damage[i]);
  plan->rects.append(damage, n);
  plan->sets.push(all);
  FramePlanner fp{dl, *plan};
  fp.range(0, dl.batches.len, 0, dl.layers.len, 0, 0);
}

namespace {

// Gradient stops in their interpolation space (Gradient): sRGB to linear light, Oklab (Björn
// Ottosson's) and its polar form, HSL.
IW_INLINE f32 to_linear(f32 c) { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
// Linear light to sRGB, extended to values outside 0..1 (mirrored below 0) for exact colors.
IW_INLINE f32 to_srgb_extended(f32 c) {
  f32 m = fabsf(c), e = m <= 0.0031308f ? 12.92f * m : 1.055f * powf(m, 1 / 2.4f) - 0.055f;
  return c < 0 ? -e : e;
}

// The components of c (straight alpha) in space: hue (polar spaces: first in HSL, last in Oklch,
// degrees) and whether c has one (achromatic colors have none).
struct SpaceColor {
  f32 v[3];
  bool hueless = false;
};

SpaceColor to_space(const GradientStop& st, GradientSpace space) {
  Color c = st.color;
  f32 r = c.r / 255.0f, g = c.g / 255.0f, b = c.b / 255.0f;
  SpaceColor o;
  // An exact color outside the gamut: its linear light, unclipped.
  f32 lin[3] = {0, 0, 0};
  if (st.oklab && space != SpaceHsl) {
    f32 L = st.oklab[0], A = st.oklab[1], B = st.oklab[2];
    f32 l = L + 0.3963377774f * A + 0.2158037573f * B, m = L - 0.1055613458f * A - 0.0638541728f * B;
    f32 s = L - 0.0894841775f * A - 1.2914855480f * B;
    l = l * l * l, m = m * m * m, s = s * s * s;
    lin[0] = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
    lin[1] = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
    lin[2] = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
  } else if (space != SpaceSrgb && space != SpaceHsl) {
    lin[0] = to_linear(r), lin[1] = to_linear(g), lin[2] = to_linear(b);
  }
  switch (space) {
    case SpaceSrgb:
      if (st.oklab) o = {{to_srgb_extended(lin[0]), to_srgb_extended(lin[1]), to_srgb_extended(lin[2])}};
      else o = {{r, g, b}};
      break;
    case SpaceSrgbLinear: o = {{lin[0], lin[1], lin[2]}}; break;
    case SpaceOklab:
    case SpaceOklch: {
      f32 L, A, B;
      if (st.oklab) {
        L = st.oklab[0], A = st.oklab[1], B = st.oklab[2];
      } else {
        f32 l = cbrtf(0.4122214708f * lin[0] + 0.5363325363f * lin[1] + 0.0514459929f * lin[2]);
        f32 m = cbrtf(0.2119034982f * lin[0] + 0.6806995451f * lin[1] + 0.1073969566f * lin[2]);
        f32 s = cbrtf(0.0883024619f * lin[0] + 0.2817188376f * lin[1] + 0.6299787005f * lin[2]);
        L = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
        A = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
        B = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
      }
      if (space == SpaceOklab) {
        o = {{L, A, B}};
        break;
      }
      f32 C = sqrtf(A * A + B * B), h = atan2f(B, A) * (180.0f / 3.14159265f);
      o = {{L, C, h < 0 ? h + 360 : h}};
      o.hueless = C < 2e-4f;  // grays come out of the float math a hair off zero chroma
      break;
    }
    case SpaceHsl: {
      f32 mx = max(max(r, g), b), mn = min(min(r, g), b), d = mx - mn, l = (mx + mn) * 0.5f, h = 0, s = 0;
      if (d > 0) {
        s = (l == 0 || l == 1) ? 0 : (mx - l) / min(l, 1 - l);
        if (mx == r) h = (g - b) / d + (g < b ? 6 : 0);
        else if (mx == g) h = (b - r) / d + 2;
        else h = (r - g) / d + 4;
        h *= 60;
      }
      o = {{h, s, l}};
      o.hueless = s <= 0;
      break;
    }
  }
  if (c.a == 0) o.hueless = true;  // transparent: rgba(0, 0, 0, 0)
  return o;
}

}  // namespace

u16 DrawList::add_gradient(GradientKind kind, const f32 (&geom)[4], Slice<const GradientStop> stops,
                           GradientSpace space, GradientHue hue) {
  IW_CHECK(stops.len >= 1 && stops.len <= kGradientStops && gradients.len < 0xFFFF);
  Gradient& g = gradients.push({});
  for (u32 i = 0; i < 4; i++) g.geom[i] = geom[i];
  g.kind = (f32)kind;
  g.space = (f32)space;
  bool polar = space == SpaceOklch || space == SpaceHsl;
  u32 hue_at = space == SpaceHsl ? 0 : 2;  // the hue's component
  SpaceColor sc[kGradientStops];
  for (u32 i = 0; i < stops.len; i++) sc[i] = to_space(stops[i], space);
  // A hueless stop takes the hue of its neighbor on each side (the nearest stops with one): when
  // they differ it becomes two stops at its position, one per side.
  auto side_hue = [&](u32 i, i32 dir, f32* out) {
    for (i32 k = (i32)i + dir; k >= 0 && k < (i32)stops.len; k += dir)
      if (!sc[k].hueless) return (*out = sc[k].v[hue_at]), true;
    return false;
  };
  u32 n = 0;
  f32 last = -1e30f;
  auto emit = [&](u32 i, f32 h) {
    if (n == kGradientStops) return;
    Gradient::Stop& st = g.stops[n++];
    f32 a = stops[i].color.a / 255.0f;
    for (u32 k = 0; k < 3; k++) st.color[k] = sc[i].v[k] * a;  // premultiplied...
    if (polar) st.color[hue_at] = h;                            // ... but the hue
    st.color[3] = a;
    st.pos = last = max(stops[i].pos, last);  // CSS: a stop before the one ahead of it moves up to it
  };
  for (u32 i = 0; i < stops.len; i++) {
    if (!polar || !sc[i].hueless) {
      emit(i, sc[i].v[hue_at]);
      continue;
    }
    f32 left = 0, right = 0;
    bool l = side_hue(i, -1, &left), r = side_hue(i, 1, &right);
    if (!l) left = r ? right : 0;
    if (!r) right = left;
    emit(i, left);
    if (right != left) emit(i, right);
  }
  // Hue interpolation: each hue unwrapped against the stop before it (CSS Color 4, 12.4).
  if (polar) {
    for (u32 i = 1; i < n; i++) {
      f32 prev = g.stops[i - 1].color[hue_at], h = g.stops[i].color[hue_at];
      f32 d = h - (prev - 360.0f * floorf(prev / 360.0f));  // in (-360, 360)
      switch (hue) {
        case HueShorter: d = d > 180 ? d - 360 : (d < -180 ? d + 360 : d); break;
        case HueLonger: d = (d > 0 && d < 180) ? d - 360 : ((d > -180 && d <= 0) ? d + 360 : d); break;
        case HueIncreasing: d = d < 0 ? d + 360 : d; break;
        case HueDecreasing: d = d > 0 ? d - 360 : d; break;
      }
      g.stops[i].color[hue_at] = prev + d;
    }
  }
  g.count = (f32)n;
  for (u32 i = n; i < kGradientStops; i++) g.stops[i] = g.stops[n - 1];
  return (u16)(gradients.len - 1);
}

u16 DrawList::linear_gradient(Rect box, f32 angle, Slice<const GradientStop> stops, GradientSpace space,
                              GradientHue hue) {
  f32 a = angle * (3.14159265f / 180.0f), dx = sinf(a), dy = -cosf(a);
  f32 hw = (box.x1 - box.x0) * 0.5f, hh = (box.y1 - box.y0) * 0.5f;
  f32 half = max(fabsf(hw * dx) + fabsf(hh * dy), 1e-6f);  // half the gradient line
  f32 cx = box.x0 + hw, cy = box.y0 + hh;
  const f32 geom[4] = {cx - dx * half, cy - dy * half, dx / (2 * half), dy / (2 * half)};
  return add_gradient(GradientLinear, geom, stops, space, hue);
}

u16 DrawList::radial_gradient(V2 center, V2 radius, Slice<const GradientStop> stops, GradientSpace space,
                              GradientHue hue) {
  const f32 geom[4] = {center.x, center.y, 1 / max(radius.x, 1e-6f), 1 / max(radius.y, 1e-6f)};
  return add_gradient(GradientRadial, geom, stops, space, hue);
}

u16 DrawList::conic_gradient(V2 center, f32 from, Slice<const GradientStop> stops, GradientSpace space,
                             GradientHue hue) {
  f32 turns = from / 360.0f;
  const f32 geom[4] = {center.x, center.y, turns - floorf(turns), 0};
  return add_gradient(GradientConic, geom, stops, space, hue);
}
u16 DrawList::add_clip(Rect r, f32 radius) {
  return add_clip(r, CornerRadii::circular(radius, radius, radius, radius));
}

// Two adjacent clip-bank records: local bounds and x radii, then inverse linear map and y radii.
// The last two floats hold the parent index in the first record and translation in the second.
u16 detail::store_contour(DrawList& dl, Rect box, const CornerRadii& r, const gfx::Xform& m, u16 parent) {
  auto& clips = dl.clips;
  IW_CHECK(clips.len + 2 < 0xFFFF);
  u16 index = (u16)clips.len;
  f32 det = m.a * m.d - m.b * m.c;
  Clip x{box, {r.tl.x, r.tr.x, r.br.x, r.bl.x}};
  x.contour = (f32)parent;
  Clip y{{}, {r.tl.y, r.tr.y, r.br.y, r.bl.y}};
  if (fabsf(det) > 1e-12f) y.rect = {m.d / det, -m.b / det, -m.c / det, m.a / det};
  y.contour = m.e;
  y.reserved = m.f;
  clips.push(x);
  clips.push(y);
  dl.transforms = true;
  return index;
}

u16 DrawList::add_clip(Rect r, const CornerRadii& radius) {
  IW_CHECK(clips.len < 0xFFFF && clip < clips.len);
  gfx::Xform m = clips[clip].transform;
  Clip c{r, {}, m};
  if (radius.elliptical()) c.contour = detail::store_contour(*this, r, radius, {}, 0);
  else {
    c.radius[0] = radius.tl.x; c.radius[1] = radius.tr.x;
    c.radius[2] = radius.br.x; c.radius[3] = radius.bl.x;
  }
  clips.push(c);
  return (u16)(clips.len - 1);
}

u16 DrawList::add_transform(const gfx::Xform& m) {
  IW_CHECK(clips.len < 0xFFFF && clip < clips.len);
  Clip c = clips[clip];
  c.transform = m;
  clips.push(c);
  transforms = transforms || !is_identity(m);
  return (u16)(clips.len - 1);
}

// A batch switches texture in place while it has no quads yet, or when it never used that slot
// (rects need no texture), so text interleaved with rects stays one batch per atlas.
void DrawList::use_gray(Texture t) {
  Batch& b = batches.last();
  if (b.gray == t) return;
  if (b.gray == 0 || b.first == quads.len) {
    b.gray = t;
    return;
  }
  batches.push({quads.len, t, b.image});
}

void DrawList::use_image(Texture t) {
  Batch& b = batches.last();
  if (b.image == t) return;
  if (b.image == 0 || b.first == quads.len) {
    b.image = t;
    return;
  }
  batches.push({quads.len, b.gray, t});
}

u32 merge_damage(Slice<const RectI> in, RectI bounds, RectI* out, u32 max) {
  IW_CHECK(max > 0);
  u32 n = 0;
  for (RectI r : in) {
    r = intersect(r, bounds);
    if (r.empty()) continue;
    for (;;) {
      bool merged = false;
      for (u32 i = 0; i < n; i++) {
        if (overlaps(out[i], r)) {
          r = unite(out[i], r);
          out[i] = out[--n];
          merged = true;
          break;
        }
      }
      if (merged) continue;  // the union may now overlap other rects
      if (n < max) break;
      // Too many rects: merge into the one whose union wastes the least area.
      u32 best = 0;
      i64 best_waste = INT64_MAX;
      for (u32 i = 0; i < n; i++) {
        i64 waste = unite(out[i], r).area() - out[i].area();
        if (waste < best_waste) {
          best_waste = waste;
          best = i;
        }
      }
      r = unite(out[best], r);
      out[best] = out[--n];
    }
    out[n++] = r;
  }
  return n;
}

// The same extents the shaders rasterize (quad_math.h quad_extent), through the transform.
Rect quad_bounds(const Quad& q, const Clip& c) {
  const gfx::Xform& m = c.transform;
  bool identity = is_identity(m);
  f32 aa = 1;  // one device px in the quad's space, at most
  if (!identity) {
    f32 det = m.a * m.d - m.b * m.c, p = m.a * m.a + m.b * m.b + m.c * m.c + m.d * m.d;
    if (!(fabsf(det) > 1e-12f)) return {};
    aa = sqrtf(0.5f * (p + sqrtf(max(p * p - 4 * det * det, 0.0f)))) / fabsf(det);
  }
  Rect r = {q.x0, q.y0, q.x1, q.y1};
  f32 pad = 0;
  switch (q.kind) {
    case QuadRect:
      pad = aa + (f32)q.softness / 16.0f;
      break;
    case QuadGlyph:
      if (!identity)
        pad = 0.5f * max((q.x1 - q.x0) / max((f32)q.u1 - (f32)q.u0, 1.0f), (q.y1 - q.y0) / max((f32)q.v1 - (f32)q.v0, 1.0f));
      break;
    case QuadImage:
      if (!identity) pad = aa;
      break;
    case QuadShadow: {
      f32 g = from_sfx(q.u1), ox = from_sfx(q.u0), oy = from_sfx(q.v0), sigma = (f32)q.softness / 32.0f;
      r = {r.x0 + ox - g, r.y0 + oy - g, r.x1 + ox + g, r.y1 + oy + g};
      if (r.empty()) return {};
      f32 a = (f32)q.color.a;  // 255 alpha: the reach of quad_math.h's shadow_reach
      pad = aa + (sigma >= 0.25f && a > 1.0f ? min(3.0f, sqrtf(2.0f * logf(a))) * sigma : 0.0f);
      break;
    }
    case QuadBorder:
    case QuadInsetShadow:
      pad = aa;
      break;
    default:
      return {};
  }
  r = inset(r, -pad);
  if (!identity) {
    V2 corners[4] = {gfx::apply(m, {r.x0, r.y0}), gfx::apply(m, {r.x1, r.y0}), gfx::apply(m, {r.x0, r.y1}),
                     gfx::apply(m, {r.x1, r.y1})};
    r = {corners[0].x, corners[0].y, corners[0].x, corners[0].y};
    for (V2 v : corners) r = {min(r.x0, v.x), min(r.y0, v.y), max(r.x1, v.x), max(r.y1, v.y)};
  }
  return intersect(r, c.rect);
}

u8 batch_needs(const DrawList& dl, Array<u8>* clip_flags, Array<u8>* needs) {
  needs->clear();
  needs->resize(dl.batches.len);
  // Transform entries, flagged by index (none: only the batches' shadow marks count).
  u8 clip_needs = 0;
  if (dl.transforms || IW_DEBUG) {
    clip_flags->clear();
    clip_flags->resize(dl.clips.len);
    for (u32 i = 0; i < dl.clips.len; i++) {
      bool turned = !is_identity(dl.clips[i].transform);
      u8 flags = turned ? NeedsTransforms : 0;
      if (dl.clips[i].contour) flags |= NeedsEffects | NeedsSideBorder;
      (*clip_flags)[i] = flags;
      clip_needs |= flags;
    }
    IW_ASSERT(!clip_needs || dl.transforms);
  }
  u8 all = 0;
  for (u32 b = 0; b < dl.batches.len; b++) {
    u8 n = dl.batches[b].needs;
    u32 end = b + 1 < dl.batches.len ? dl.batches[b + 1].first : dl.quads.len;
    if (clip_needs) {
      const u8* flags = clip_flags->data;
      for (u32 k = dl.batches[b].first; k < end; k++) {
        n |= flags[dl.quads[k].clip];
        if ((n & clip_needs) == clip_needs) break;
      }
    }
#if IW_DEBUG
    for (u32 k = dl.batches[b].first; k < end; k++) {
      const Quad& q = dl.quads[k];
      // a shadow not made by shadow(), a patterned border not made by bordered(), a gradient fill
      // not made by fill_gradient() or fill_glyph_gradient()
      bool effects = q.kind >= QuadShadow || (q.kind == QuadRect && (q.u0 != BorderSolid || q.v0 != 0)) ||
                     (q.kind == QuadGlyph && q.border != 0);
      IW_ASSERT(!effects || (n & NeedsEffects));
      IW_ASSERT(q.kind != QuadBorder || (n & NeedsSideBorder));
      IW_ASSERT(!(q.kind == QuadRect && q.v0 > dl.gradients.len));
      IW_ASSERT(!(q.kind == QuadGlyph && q.border > dl.gradients.len));
      IW_ASSERT(!(q.kind == QuadBorder && q.v1 > dl.gradients.len));
    }
#endif
    (*needs)[b] = n;
    all |= n;
  }
  return all;
}

#if !IW_OS_WINDOWS
// Direct3D 11 exists on Windows only (gpu_d3d11.cpp); elsewhere it reports itself unavailable.
D3D11Device* d3d11_create_device(const D3D11Options&, String* err) {
  err->append("Direct3D 11 is available on Windows only");
  return nullptr;
}
void d3d11_destroy_device(D3D11Device*) {}
Backend* create_d3d11_backend(D3D11Device*, void*, String* err) {
  err->append("Direct3D 11 is available on Windows only");
  return nullptr;
}
#endif

#if !IW_OS_MACOS
// Metal exists on macOS only (gpu_metal.mm).
Backend* create_metal_backend(void*, String* err) {
  err->append("Metal is available on macOS only");
  return nullptr;
}
#else
// OpenGL is not used on macOS (deprecated there; Metal is the backend).
Backend* create_gl_backend(void*, const GLOptions&, String* err) {
  err->append("OpenGL is not used on macOS");
  return nullptr;
}
#endif

}  // namespace iw::gpu
