#pragma once
// Renderer interface. The UI hands the backend one DrawList per frame: instanced quads (rounded
// rects with borders and soft edges, CSS box shadows, glyphs, images), each with a clip and an
// optional affine transform, grouped into batches by texture, plus the damaged regions. Backends
// keep a persistent canvas, redraw only the damaged regions into it and present. The interface is
// per frame, not per quad, so its virtual calls cost nothing measurable.
#include "base/base.h"
#include "gfx/path.h"  // gfx::Xform

namespace iw::gpu {

using Texture = u32;  // backend handle, 0 = none

enum class TexFormat : u8 { R8, RGBA8 };

// 12.4 fixed point (1/16 px) for radii, border widths, softness and blur.
IW_INLINE u16 fx(f32 v) { return (u16)clamp(v * 16.0f + 0.5f, 0.0f, 65535.0f); }
// Signed 12.4 fixed point in a u16 field (two's complement), for shadow offsets and spread.
IW_INLINE u16 sfx(f32 v) {
  f32 s = floorf(v * 16.0f + 0.5f);
  return s == s ? (u16)(i16)clamp(s, -32768.0f, 32767.0f) : (u16)0;
}
IW_INLINE f32 from_sfx(u16 v) { return (f32)(i16)v * (1.0f / 16.0f); }

enum QuadKind : u16 {
  QuadRect = 0,
  QuadGlyph = 1,
  QuadImage = 2,
  QuadShadow = 3,       // CSS box-shadow, outer (DrawList::shadow)
  QuadInsetShadow = 4,  // CSS box-shadow, inset
  QuadBorder = 5,       // asymmetric border, single color or four premultiplied side colors
};

// CSS border-style of a rect's border (Quad::u0), drawn as Chrome draws it (DrawList::bordered).
enum BorderStyle : u16 { BorderSolid = 0, BorderDashed = 1, BorderDotted = 2 };

// One shader instance, 48 bytes: 100k quads upload as 4.8 MB. Coordinates are device pixels (y
// down), or the quad's own space when its clip entry has a transform (Clip::transform).
//   Rect: a box with per-corner radii, an inner border (u0: its BorderStyle) and an optional soft
//     edge, filled with color or, when v0 is not 0, with the gradient DrawList::gradients[v0 - 1]
//     (DrawList::fill_gradient).
//   Glyph: R8 coverage from the batch's gray texture (u0..v1), tinted by color or, when border is
//     not 0, by the gradient DrawList::gradients[border - 1]. For background-clip: text with
//     multiple paints or opacity, softness counts consecutive gradients over color. radius[3]
//     holds their final opacity in units of 1/4096, reusing an otherwise unused glyph attribute.
//   Image: premultiplied RGBA texels from the batch's image texture (u0..v1), times color.a.
//   Shadow, InsetShadow: CSS box-shadow cast by the box x0..y1 with corners radius (border box for
//     outer shadows, padding box for inset ones): u0, v0 hold the offset and u1 the spread (signed
//     12.4, sfx), softness the blur radius (sigma = blur / 2), color the shadow color, border the
//     device px the box shrinks by where it cuts an outer shadow out (DrawList::shadow's opaque).
//   Border: the outer box and radii, u0/v0/u1/softness its top/right/bottom/left widths (12.4).
//     These fields reuse the four shadow varyings: no new vertex work on ordinary quads.
//     border = 16 * BorderStyle + side mask (top = 1, right = 2, bottom = 4, left = 8).
//     v1 is zero for a single color, or one plus the four-color palette in gradients.
struct Quad {
  f32 x0, y0, x1, y1;
  u16 u0, v0, u1, v1;  // texel rect in the batch texture (glyph: gray atlas, image: image); shadows: see above
  Color color;         // rect fill, glyph tint, image alpha, shadow color (straight alpha)
  Color border_color;
  u16 radius[4];  // 12.4, corners: top-left, top-right, bottom-right, bottom-left
  u16 border;     // 12.4 border width (rects), cut-out inset (shadows); image: optional local mask clip index
  u16 softness;   // rect/shadow: 12.4 blur; gradient glyph: 0 for one tint, else layer count over color
  u16 clip;       // index into DrawList::clips: the quad's clip and transform
  u16 kind;       // QuadKind
};
static_assert(sizeof(Quad) == 48, "the vertex layout depends on the 48 byte Quad");

struct CornerRadii {
  V2 tl, tr, br, bl;
  static constexpr CornerRadii circular(f32 tl, f32 tr, f32 br, f32 bl) {
    return {{tl, tl}, {tr, tr}, {br, br}, {bl, bl}};
  }
  constexpr bool elliptical() const { return tl.x != tl.y || tr.x != tr.y || br.x != br.y || bl.x != bl.y; }
};

// The state a quad refers to (Quad::clip): a clip and a transform.
//
// The clip is an axis-aligned rect with rounded corners in device px, never transformed: a quad
// under a rotation is still clipped by an axis-aligned rect, so a clip inside a transformed subtree
// is given as the device px bounds of the transformed clip rect (exact for translations and scales).
//
// The transform maps the quad's own coordinates to device px. Rects, borders and shadows are
// evaluated in the quad's space (exact under rotation, scale and skew) and antialiased in device
// px; glyphs and images sample bilinearly through the transform, with antialiased edges (glyphs
// fade through the zero texels the atlas keeps around each glyph). Identity is the fast path:
// quads are in device px and nothing changes from untransformed drawing.
//
// An elliptical padding clip additionally references its local contour and transform in the clip
// bank, so rotation and skew do not turn it into an axis-aligned rounded rectangle.
// Animating a transform rewrites one 64-byte entry per frame: the quads and textures stay the same.
struct Clip {
  Rect rect;                  // device px
  f32 radius[4];              // rounded clip corners (tl, tr, br, bl), device px
  gfx::Xform transform = {};  // the quad's space to device px (CSS matrix(a, b, c, d, e, f) order)
  f32 contour = 0, reserved = 0;  // optional clip-bank contour index, zero on the circular path
};
static_assert(sizeof(Clip) == 64, "clip entries upload as four RGBA32F texels");

IW_INLINE bool is_identity(const gfx::Xform& m) {
  return m.a == 1 && m.b == 0 && m.c == 0 && m.d == 1 && m.e == 0 && m.f == 0;
}

// What a batch's quads need from the pixel shader beyond plain rects, glyphs and images. Backends
// draw a batch with the cheapest shader variant that covers it (batch_needs), so frames without
// effects (shadows, dashed and dotted borders, gradients) or transforms cost what they did before
// either existed.
enum BatchNeeds : u8 { NeedsEffects = 1, NeedsTransforms = 2, NeedsSideBorder = 4 };

// A batch can mix any quad kinds and transforms. Only the last variant carries the side-border math.
enum QuadShader : u8 { ShaderPlain, ShaderEffects, ShaderTransform, ShaderSideBorder, QuadShaderCount };
constexpr QuadShader quad_shader(u8 needs) {
  return needs & NeedsSideBorder ? ShaderSideBorder : needs & NeedsTransforms ? ShaderTransform :
         needs & NeedsEffects ? ShaderEffects : ShaderPlain;
}

// Quads [first, next batch first) share their textures.
struct Batch {
  u32 first;
  Texture gray;
  Texture image;
  u8 needs = 0;  // NeedsEffects: it has shadows, patterned borders or gradients (the DrawList methods mark it)
};

// A color stop of a gradient: pos where the gradient's t reaches it (0 the start of a linear
// gradient's line, a radial gradient's center or a conic gradient's start angle; 1 the line's end,
// the ending shape or a full turn).
struct GradientStop {
  f32 pos;
  Color color;
  // Optional: the color's exact Oklab (l, a, b) when it lies outside the sRGB gamut, which color
  // clips (an oklch() of a wider gamut). Interpolation in sRGB, linear sRGB, Oklab and Oklch then
  // starts from the exact color, as browsers do; read by add_gradient only.
  const f32* oklab = nullptr;
};

// CSS gradient kinds (linear-gradient(), radial-gradient(), conic-gradient()).
enum GradientKind : u8 { GradientLinear = 0, GradientRadial = 1, GradientConic = 2 };
// The color space gradient colors interpolate in (CSS <color-interpolation-method>). Polar spaces
// (oklch, hsl) interpolate their hue the GradientHue way.
enum GradientSpace : u8 { SpaceSrgb = 0, SpaceSrgbLinear = 1, SpaceOklab = 2, SpaceOklch = 3, SpaceHsl = 4 };
enum GradientHue : u8 { HueShorter, HueLonger, HueIncreasing, HueDecreasing };

// A gradient as the shaders read it (DrawList::gradients, 34 RGBA32F texels each):
//   geom, in the quad's space (device px, or its own space under a transform), what t is at a
//     point l: linear: dot(l - start, v), the gradient line's start (x, y) and its direction over
//     its length (z, w); radial: |(l - center) * (z, w)|, the center (x, y) and the reciprocals of
//     the ending shape's radii; conic: the angle of l around the center (x, y), clockwise from up
//     in turns, minus the start angle z (turns), wrapped into [0, 1).
//   kind (GradientKind), count (stops used), space (GradientSpace).
//   stops: positions ascending, colors in the interpolation space with premultiplied alpha (the
//     hue of polar spaces is not premultiplied, as CSS interpolates it), hues unwrapped for the
//     hue interpolation method. A pixel's color is the straight interpolation of the stops around
//     its t, converted to premultiplied sRGB (gradient_rgb in quad_math.h): exact in every space.
constexpr u32 kGradientStops = 16;
struct Gradient {
  f32 geom[4];
  f32 kind, count, space, tiled;
  struct Stop {
    f32 color[4];
    f32 pos, tile[3];  // 0,1: x/y origin, extent, period (0: no repeat); 2,3: optional glyph-to-owner affine rows
  } stops[kGradientStops];
};
static_assert(sizeof(Gradient) == 544, "gradient entries upload as 34 RGBA32F texels");
constexpr u32 kGradientTexels = (u32)sizeof(Gradient) / 16;

// A group of quads composited at once (DrawList::push_layer): CSS group opacity. The quads of
// batches [first_batch, end_batch) draw into an offscreen target, which then blends over what is
// below at opacity, so the group's quads do not show through each other where they overlap.
constexpr u32 kNoLayer = 0xFFFFFFFF;
// Layer targets are allocated in steps of this many px (both sides), so a growing group reuses one.
constexpr usize kLayerStep = 64;
struct Layer {
  RectI bounds;       // device px the group can touch (cut to the enclosing layer's bounds)
  f32 opacity = 1;    // 0..1
  u32 first_batch = 0;
  u32 end_batch = 0;
  u32 end_layer = 0;  // the layers nested in this one are (its index, end_layer)
  u32 parent = kNoLayer;
};

// One frame of drawing. Reused every frame (reset keeps the capacity), so steady-state frames do
// not allocate. Paint order is list order.
//
//   dl.reset();
//   dl.shadow(card, 12, {0, 4}, 6, -1, rgba(0x0000001A), false, true);  // shadow-md's first layer, outer,
//   dl.rounded(card, rgb(0xFFFFFF), 12);                                 // under the opaque card
//   u16 saved = dl.clip;
//   dl.clip = dl.add_transform(spin);  // a spinner: quads in its own space, rotated by spin
//   dl.rounded(spinner_rect, rgb(0x3B82F6), 8);
//   dl.clip = saved;
//   const gpu::GradientStop stops[] = {{0, rgb(0x6366F1)}, {1, rgb(0xEC4899)}};
//   u16 g = dl.linear_gradient(banner, 90, Slice<const gpu::GradientStop>(stops, 2), gpu::SpaceOklab);  // bg-linear-to-r
//   dl.fill_gradient(dl.rounded(banner, {}, 12), g);
//   dl.push_layer(popover_bounds, 0.5f);  // a popover fading in: its quads composite at once
//   dl.rounded(popover, rgb(0xFFFFFF), 8);
//   dl.glyph(...);                        // its text does not show its background through
//   dl.pop_layer();
//
// Shadow quads come from shadow(), dashed or dotted borders from bordered() and gradient fills from
// fill_gradient() and fill_glyph_gradient(), which mark their batch (Batch::needs), and transforms from add_transform(),
// which sets transforms: backends pick shader variants from those marks instead of scanning every
// quad of every frame (debug builds check the marks against the quads).

// Pixels of the last frame moving within the canvas before the frame draws (DrawList::move, for
// backends whose moves_pixels() is true): a scrolled container's content, so only the strip it
// uncovers is drawn. Device px: with rect cut to the canvas, every pixel p of rect whose source
// p - delta lies in rect too takes that source's last value; the rest of rect must be in the
// damage. Backends present rect with the damage. An empty rect moves nothing.
struct PixelMove {
  RectI rect;
  V2i delta;
};

struct DrawList {
  Array<Quad> quads;
  Array<Batch> batches;
  Array<Clip> clips;          // clips[0]: no clip, identity transform
  Array<Gradient> gradients;  // fills of rects (Quad::v0 - 1)
  Array<Layer> layers;        // in push order: a layer before the layers nested in it
  Array<RectI> damage;        // device px. Only these regions are redrawn; quads may be culled to them.
  PixelMove move;             // before drawing (Backend::moves_pixels); reset() clears it
  Color clear = rgb(0x000000);
  u16 clip = 0;             // clips index applied to new quads (their clip and transform)
  bool transforms = false;  // some clip needs an affine transform or an elliptical contour
  u32 layer = kNoLayer;     // the innermost open layer (push_layer)

  void reset();
  // Group opacity: the quads added until the matching pop_layer composite at once at opacity, as
  // CSS opacity paints an element's subtree, so overlapping quads of the group do not show through
  // each other. bounds: device px the group can touch (it is cut to the enclosing layer's), whole
  // pixels from rect_cover. Backends draw the group into an offscreen target where it meets the
  // damage, then blend that over what is below. Layers nest; opacity 1 needs none, and quads that
  // cannot overlap (one rect) can take the opacity in their colors instead, which costs nothing.
  // Each layer starts and ends a batch. A layer without quads is dropped.
  void push_layer(Rect bounds, f32 opacity);
  void pop_layer();
  // A clip entry with rect r (device px) and rounded corners, and the transform of the current
  // entry (clips[clip]), so clips inside a transformed subtree stay transformed. Returns its index:
  // assign it to clip.
  u16 add_clip(Rect r, f32 radius = 0);
  // dl.add_clip({0, 30, 64, 64}, CornerRadii{.tl = {32, 2}});
  u16 add_clip(Rect r, const CornerRadii& radii);
  // A clip entry with the current entry's clip and transform m, which replaces the current
  // transform (compose nested ones with gfx::compose). Returns its index: assign it to clip.
  u16 add_transform(const gfx::Xform& m);
  void use_gray(Texture t);
  void use_image(Texture t);

  // A CSS gradient for fill_gradient: geom in the quad's space (see Gradient), 1 to kGradientStops
  // stops (resolve CSS's omitted positions first; a position before an earlier one moves up to it),
  // interpolated in space (the compiler's bg-linear-*, bg-radial and bg-conic ask for Oklab, CSS
  // interpolates legacy colors in sRGB), hues the hue way. An achromatic stop (gray, transparent)
  // has no hue in polar spaces: it takes the hue of the stop on each side, as CSS's missing
  // components do. Returns the entry for fill_gradient.
  u16 add_gradient(GradientKind kind, const f32 (&geom)[4], Slice<const GradientStop> stops,
                   GradientSpace space = SpaceSrgb, GradientHue hue = HueShorter);
  // CSS linear-gradient(<angle>) over box: angle in degrees (0 points up, 90 right, clockwise), the
  // gradient line through the box's center, as long as the box is along it.
  u16 linear_gradient(Rect box, f32 angle, Slice<const GradientStop> stops, GradientSpace space = SpaceSrgb,
                      GradientHue hue = HueShorter);
  // CSS radial-gradient(): the ending shape's center and radii.
  u16 radial_gradient(V2 center, V2 radius, Slice<const GradientStop> stops, GradientSpace space = SpaceSrgb,
                      GradientHue hue = HueShorter);
  // CSS conic-gradient(from <angle> at <center>): angle in degrees.
  u16 conic_gradient(V2 center, f32 from, Slice<const GradientStop> stops, GradientSpace space = SpaceSrgb,
                     GradientHue hue = HueShorter);
  // Fills rect q, the last quad added, with gradient g (add_gradient) instead of its color.
  Quad& fill_gradient(Quad& q, u16 g) {
    q.v0 = (u16)(g + 1);
    batches.last().needs |= NeedsEffects;
    return q;
  }
  // A glyph quad (just pushed) tinted by gradient g instead of its color, at each pixel.
  Quad& fill_glyph_gradient(Quad& q, u16 g) {
    q.border = (u16)(g + 1);
    batches.last().needs |= NeedsEffects;
    return q;
  }
  // The glyph quads from quads[first] on (a text just drawn) tinted by gradient g.
  void fill_glyphs_gradient(u32 first, u16 g) {
    for (u32 i = first; i < quads.len; i++)
      if (quads[i].kind == QuadGlyph) quads[i].border = (u16)(g + 1);
    for (u32 b = batches.len; b-- > 0;) {
      batches[b].needs |= NeedsEffects;
      if (batches[b].first <= first) break;
    }
  }

  // dl.shadow({0, 30, 64, 64}, CornerRadii{.tl = {32, 2}}, {}, 0, 1, rgb(0x008000), true);
  // CSS box-shadow (`[inset] x y blur spread color`) cast by box (device px, or the quad's space
  // under a transform) with corner radii (tl, tr, br, bl): outer shadows take the border box,
  // inset ones the padding box (radii inside the border). The shadow shape is the box moved by
  // offset and grown by spread (shrunk for inset shadows), corner radii grown as CSS specifies,
  // blurred by a Gaussian with sigma = blur / 2. Outer shadows paint only outside the box (CSS
  // clips them out under the element, so transparent elements show none under them), inset ones
  // only inside it. Rings (ring-2: 0 0 0 2px) are outer shadows without blur.
  // opaque (outer shadows): the element covers its border box with opaque paint drawn after the
  // shadow (an opaque background, as browsers decide it). The cut-out then shrinks by a device
  // pixel, hidden under that paint, so the box's antialiased edge blends over the whole shadow
  // instead of letting a seam of what is behind show through (Chrome does the same).
  Quad& shadow(Rect box, const CornerRadii& radius, V2 offset, f32 blur, f32 spread, Color c, bool inset = false,
               bool opaque = false) {
    batches.last().needs |= NeedsEffects;
    Quad& q = *quads.push_uninit(1);
    q = {.x0 = box.x0, .y0 = box.y0, .x1 = box.x1, .y1 = box.y1, .u0 = sfx(offset.x), .v0 = sfx(offset.y),
         .u1 = sfx(spread), .color = c, .radius = {fx(radius.tl.x), fx(radius.tr.x), fx(radius.br.x), fx(radius.bl.x)},
         .border = (u16)(opaque && !inset ? 16 : 0), .softness = fx(blur), .clip = clip,
         .kind = inset ? QuadInsetShadow : QuadShadow};
    if (radius.elliptical()) {
      IW_CHECK(clips.len < 0xFFFF);
      q.v1 = (u16)clips.len;
      clips.push({{}, {radius.tl.y, radius.tr.y, radius.br.y, radius.bl.y}});
      batches.last().needs |= NeedsSideBorder;
    }
    return q;
  }
  Quad& shadow(Rect box, f32 radius, V2 offset, f32 blur, f32 spread, Color c, bool inset = false, bool opaque = false) {
    return shadow(box, CornerRadii::circular(radius, radius, radius, radius), offset, blur, spread, c, inset, opaque);
  }

  Quad& rect(Rect r, Color c) {
    Quad& q = *quads.push_uninit(1);
    q = {.x0 = r.x0, .y0 = r.y0, .x1 = r.x1, .y1 = r.y1, .color = c, .clip = clip, .kind = QuadRect};
    return q;
  }
  Quad& rounded(Rect r, Color c, f32 radius) {
    Quad& q = rect(r, c);
    u16 v = fx(radius);
    q.radius[0] = q.radius[1] = q.radius[2] = q.radius[3] = v;
    return q;
  }
  // A box filled with fill, corner radii (tl, tr, br, bl), and an inner border border px wide in
  // border_color, solid, dashed or dotted as Chrome draws CSS border-style: dashes three widths
  // long with gaps of two (two and one from 3 px wide), dots a width across and apart (round from
  // 3 px wide), gaps fitted so each side, or a rounded outline as a whole, takes whole dashes. The
  // fill shows between dashes.
  Quad& bordered(Rect r, Color fill, const f32 (&radius)[4], f32 border, Color border_color,
                 BorderStyle style = BorderSolid) {
    if (style != BorderSolid) batches.last().needs |= NeedsEffects;
    Quad& q = rect(r, fill);
    for (u32 i = 0; i < 4; i++) q.radius[i] = fx(radius[i]);
    q.border = fx(border);
    q.border_color = border_color;
    q.u0 = (u16)style;
    return q;
  }
  // One asymmetric border, widths/colors in top, right, bottom, left order.
  // dl.side_border(box, widths, colors, radii, BorderSolid);
  void side_border(Rect box, const f32 (&width)[4], const Color (&colors)[4], const f32 (&radius)[4], BorderStyle style);
  // src is a texel rect in atlas (a dst larger than src scales with linear filtering).
  Quad& glyph(Rect dst, RectI src, Color c, Texture atlas) {
    use_gray(atlas);
    Quad& q = *quads.push_uninit(1);
    q = {.x0 = dst.x0, .y0 = dst.y0, .x1 = dst.x1, .y1 = dst.y1,
         .u0 = (u16)src.x0, .v0 = (u16)src.y0, .u1 = (u16)src.x1, .v1 = (u16)src.y1,
         .color = c, .clip = clip, .kind = QuadGlyph};
    return q;
  }
  // Image texels are premultiplied RGBA.
  Quad& image(Rect dst, RectI src, Texture t, f32 alpha = 1) {
    use_image(t);
    Quad& q = *quads.push_uninit(1);
    q = {.x0 = dst.x0, .y0 = dst.y0, .x1 = dst.x1, .y1 = dst.y1,
         .u0 = (u16)src.x0, .v0 = (u16)src.y0, .u1 = (u16)src.x1, .v1 = (u16)src.y1,
         .color = with_alpha(rgb(0xFFFFFF), alpha), .clip = clip, .kind = QuadImage};
    return q;
  }
};

// Group opacity (DrawList::push_layer). CSS opacity below 1 composites an element's whole subtree
// at once, so its children do not show through each other; multiplying each quad's alpha instead
// is wrong wherever the subtree overlaps itself (a fading popover's text over its own background).
//
// Draw list: push_layer and pop_layer end the current batch (no batch spans a layer edge) and
// record the layer's batches, bounds and opacity; nesting is the parent chain. The quads in between
// stay ordinary device px quads, so paint code, quad_bounds, culling and damage do not change.
//
// Backends draw a frame as plan_frame lays it out: batches in list order, and per layer its
// region, the layer's bounds cut to the damage (and the enclosing layer's region), which gets a
// render target from a pool the backend keeps (sizes rounded up to kLayerStep, reused across frames, so
// steady state allocates nothing), cleared to transparent. The frame constants carry an origin, the
// region's top-left, so vertex positions and pixel centers stay in device px (SV_Position,
// gl_FragCoord and [[position]] plus the origin) and quad_math.h does not change; the layer's
// quads draw with their usual batches and variants. At the layer's end the enclosing target comes
// back and one more quad composites the region (FramePlan::composites: premultiplied texels at
// whole pixels, so filtering returns them exactly, times the opacity). Nested layers stack
// targets; the CPU rasterizer does the same with pooled scratch canvases.
//
// Cost: per drawn layer a target switch, a clear of its region and one textured quad over it, for
// as long as the opacity animates (a popover fading in for 150 ms draws its area twice), nothing
// at rest: a layer that misses the damage is skipped whole. Under a transform (zoom-in-95 with
// fade-in-0) the layer takes the device bounds of the transformed box and its quads keep their
// transform.

// Merges damage into at most max disjoint rects inside bounds. Overlapping rects must be merged:
// each rect redraws every batch, so an overlap would blend translucent quads twice.
// Backends merge DrawList::damage with max = kMaxDamageRects. Merging is idempotent, so an app that
// culls quads against damage merges first and culls against the result (merged rects can grow).
constexpr u32 kMaxDamageRects = 8;
u32 merge_damage(Slice<const RectI> in, RectI bounds, RectI* out, u32 max);

// How a backend draws a frame (plan_frame): steps in list order, each drawing in a region set
// (disjoint rects, device px): the merged damage, or a layer's bounds cut to its enclosing set.
enum StepKind : u8 {
  StepBatches,     // batches [a, b) into the current target, scissored to each rect of the set
  StepLayerBegin,  // layer a: a target covering its set's bounds, cleared to transparent in its rects
  StepLayerEnd,    // layer a: back to the enclosing target (set `outer`), FramePlan::composites[b] blends it
};
struct DrawStep {
  StepKind kind = StepBatches;
  u32 a = 0, b = 0;
  u32 set = 0;    // FramePlan::sets
  u32 outer = 0;  // layer steps: the set of the target the layer composites into
};
struct RegionSet {
  u32 first = 0, count = 0;  // FramePlan::rects
  RectI bounds;              // their union: what a layer's target covers (its origin is bounds.x0, y0)
};
struct FramePlan {
  Array<DrawStep> steps;
  Array<RegionSet> sets;   // sets[0]: the damage
  Array<RectI> rects;
  Array<Quad> composites;  // per drawn layer: an image quad over its set's bounds (texels from 0, 0)
  u32 depth = 0;           // the most layers open at once
};
// Lays out the frame of dl over the merged damage rects (n > 0). Layers that miss the damage are
// left out with their quads. Reuse one plan across frames: steady state allocates nothing.
void plan_frame(const DrawList& dl, const RectI* damage, u32 n, FramePlan* plan);

// Device px a quad can touch: its shape plus antialiasing, soft edge and shadow offset, spread and
// blur, through its entry's transform, cut to the entry's clip rect. Empty when it draws nothing.
// Paint code damages and culls with it.
Rect quad_bounds(const Quad& q, const Clip& c);

// For backends: what each batch's quads need (BatchNeeds), into needs (one per batch); returns the
// union. Shadows come from the batches' marks. Transforms, only in frames with transform entries
// (animations), from a pass over the quads until each batch shows one; clip_flags is scratch.
u8 batch_needs(const DrawList& dl, Array<u8>* clip_flags, Array<u8>* needs);

struct Stats {
  f64 cpu_ms = 0;   // render(): upload + command submission
  f64 swap_ms = 0;  // present call (blocks on vsync when the queue is full)
  f64 gpu_ms = -1;  // GPU time of the most recent finished frame, -1 if unknown
  u32 quads = 0, batches = 0, draw_calls = 0, damage_rects = 0;
  u64 damage_px = 0;
  u32 layers = 0;  // layer targets held (group opacity), after render() or trim()
};

struct Timing {
  Str name;
  f64 ms;
};
// Called after each init_timings() step (device, pipeline, swap chain) on the thread that ran it,
// for memory reports that attribute driver memory to steps (perf::mem_checkpoint). Null: nothing.
extern void (*init_step_hook)(Str step);

// GPU memory the driver charges to this process (Direct3D 11: IDXGIAdapter3::QueryVideoMemoryInfo),
// bytes; zero when the backend cannot tell. On integrated GPUs "local" is system memory too.
struct GpuMemory {
  u64 local = 0, local_budget = 0;          // the adapter's own memory segment group
  u64 non_local = 0, non_local_budget = 0;  // system memory the GPU reads through the bus
};

struct Backend {
  virtual ~Backend() = default;
  virtual Str name() = 0;    // "OpenGL 4.6.0 NVIDIA 566.14 (compat)"
  virtual Str device() = 0;  // GPU name
  virtual Slice<const Timing> init_timings() = 0;

  virtual Texture texture_create(i32 w, i32 h, TexFormat format) = 0;  // contents start zeroed
  // Copies an image to rect r of t: pixels is the image's first texel (the one for r.x0, r.y0),
  // rows stride texels apart (stride >= r.w()). Only r.w() x r.h() texels are read: for a rect of
  // a larger image, pass the address of its texel (r.x0, r.y0) and the image's width.
  virtual void texture_update(Texture t, RectI r, const void* pixels, i32 stride) = 0;
  virtual void texture_destroy(Texture t) = 0;
  // A texture texture_create returned that turned out to have no storage (a render thread creates
  // it later: out of memory, a size the driver refuses), one per call, 0 when there is none. It
  // draws nothing and stays valid until destroyed as usual. Always 0 elsewhere (texture_create
  // returns 0 at once).
  virtual Texture texture_failed() { return 0; }
  // texture_failed may have one to hand back: a load, not a call, so frames ask texture_failed only
  // then (a render thread sets it before its ready callback runs; texture_failed clears it with the
  // last one, which is 0 when that texture was destroyed meanwhile). Always false elsewhere.
  bool texture_failures_pending() const { return __atomic_load_n(&failures_pending_, __ATOMIC_ACQUIRE); }

  // Sets the drawable size. Canvas contents are undefined afterwards: damage everything.
  virtual void resize(V2i size_px) = 0;
  // Redraws the damaged regions and presents. Does nothing (no present) without damage.
  virtual void render(const DrawList& dl) = 0;
  // Reads canvas pixels (premultiplied RGBA8, rows top-down) for screenshot tests. Returns false
  // when the backend has no readable canvas (a window's swap chain).
  virtual bool read_pixels(RectI r, u8* rgba) = 0;
  virtual const Stats& stats() = 0;
  // May recreate the swap chain buffers (D3D11 uses a third one without vsync): damage everything
  // afterwards, like after resize.
  virtual void set_vsync(bool on) = 0;
  // Blocks until the GPU is idle and refreshes stats().gpu_ms (benchmarks).
  virtual void finish() = 0;
  // The GPU device was removed or reset (driver update, TDR): render() does nothing anymore and the
  // app recreates the backend and its textures.
  virtual bool device_lost() { return false; }
  // Memory reports (perf/memory.h): what the driver charges to this process.
  virtual GpuMemory memory() { return {}; }
  // It applies DrawList::move, and moving pixels costs it less than drawing them again (paint asks
  // for moves only then): the CPU rasterizer, Direct3D 11 swap chains (on present) and Direct3D 11
  // on WARP. Every Direct3D 11 and OpenGL backend applies a move it is given (tests): on Iris Xe,
  // copying a scrolled list twice was no faster than drawing it again (D3D11 offscreen, OpenGL).
  virtual bool moves_pixels() { return false; }
  // Nothing follows until input (the app went idle): releases what only a later frame would reuse,
  // the layer targets (group opacity), which frames otherwise release a second after their last use.
  virtual void trim() {}

  // render for a dl rebuilt from reset() every frame (the runtime's paint). A render thread
  // (create_render_thread) takes dl's buffers instead of copying them and hands back an older
  // frame's (the caller resets them anyway). Elsewhere: render.
  virtual void submit(DrawList& dl) { render(dl); }
  // A render thread sends the calls queued since the last frame (texture work after it, trim)
  // without waiting for them; the runtime calls it at the end of each frame. Nothing elsewhere.
  virtual void flush() {}
  // A frame made now would show at once. False while a render thread still has the last frame on
  // its way to the screen: the app waits (rather than queue a frame behind it with older input)
  // until RenderThreadOptions::ready runs. Always true for backends that render on the caller's thread.
  virtual bool ready() { return true; }
  // For render threads, after each frame: blocks at most ms until the swap chain takes another
  // frame without waiting (Direct3D 11 with vsync: the frame latency waitable), so a frame made
  // after it shows on the next refresh. False: the display did not take it in time (the render
  // thread asks again later; ready() stays false meanwhile). True at once after a frame that
  // presented nothing (its upload or present failed: the display has nothing to take), and elsewhere.
  virtual bool wait_frame(u32 ms) {
    (void)ms;
    return true;
  }

 protected:
  // texture_failures_pending: set (an atomic store, from any thread) by a backend whose creates
  // fail after texture_create returned, cleared by its texture_failed once it handed back the last.
  bool failures_pending_ = false;
};

// A thread of its own for backend b (D3D11 windows, SurfaceOptions::render_thread): the caller's
// calls queue for it and return, frames hand over their draw list (submit swaps its buffers: no
// copy, no allocation once warm), texture uploads are copied, and the thread uploads, draws,
// presents and waits for the display. The caller's thread then never waits for the driver (shader
// first use, a busy GPU, vsync) except:
//   - finish, read_pixels and memory wait for everything queued before them;
//   - the first frame after resize waits (sleeping, woken as it is drawn) at most 2 ms for its
//     present, so no frame shows at the old size after the window has the new one when the thread
//     presents that fast (a 0.5 ms present returns on screen; a 5 ms one returns after the wait
//     and shows when done);
//   - submit and flush wait when two packets are queued already (ready() keeps apps from that).
// While it waits, the caller's thread answers the messages sent to its windows (a present or a
// resize may send the window one and wait for the answer). A handler run then may call the
// wrapper: ready() is false until the wait ends (the ready callback follows), flush leaves the
// work for the next one, and finish, read_pixels and memory return at once (nothing, false, the
// last memory measured); a frame from there is a bug (debug builds assert). So do the three in
// a handler of a message the render thread sent (it waits for the answer, so they cannot wait
// for it). The handler may destroy the wrapper: the waiting call returns at once and the thread
// ends as it returns (from a handler of a message the thread sent, the thread is let go and frees
// itself once answered); the ready callback never runs once the destruction started.
// A display that does not take a frame in time (wait_frame false) keeps ready() false: the thread
// asks it again while idle and runs the ready callback once it did.
// Texture handles are the wrapper's, valid at once, and texture_update checks its rect against
// the size they were created with; b's failures to create one (out of memory) leave the handle
// drawing nothing and come back from texture_failed (texture_failures_pending turns true first,
// the ready callback runs after them), a lost device's do not. Sizes over kRenderThreadMaxTexture
// return 0.
// Takes ownership of b, created on the calling thread, which must not use b anymore (b's context
// moves to the new thread: OpenGL's cannot, so this is for Direct3D 11 and the CPU rasterizer).
// Debug builds panic when a thread other than the creating one calls the wrapper.
// Cost: one thread, two more draw lists' capacity, a few us per frame to hand over.
//
//   gpu::Backend* b = gpu::create_render_thread(gpu::create_d3d11_backend(device, hwnd, &err),
//                                               {.ready = [w] { post_frame_request(w); }});
//   if (b->ready()) { paint(&dl); b->submit(dl); b->flush(); }  // else: the frame after ready runs
//   heap_delete(b);  // joins the thread; b's backend is destroyed on it
constexpr i32 kRenderThreadMaxTexture = 16384;
struct RenderThreadOptions {
  // Runs on the render thread when it can take a frame again after ready() returned false, when
  // the device was lost (device_lost() turned true: the app's next frame finds out) and when a
  // texture could not be created (texture_failed). It must not call the wrapper: post to the
  // app's thread from it. (After a ready() a handler got during one of the wrapper's waits, it may
  // run on the caller's thread as the wait ends.)
  Fn<void()> ready;
};
Backend* create_render_thread(Backend* b, const RenderThreadOptions& options = {});

struct GLOptions {
  bool debug = IW_DEBUG;  // debug context + debug message callback
  bool core = IW_DEBUG;   // always create a 3.3 core context (otherwise reuse the first context if it is 3.3+)
  // A folder (created when missing) where the compiled programs are kept between runs, when the
  // driver can hand them out (ARB_get_program_binary): later starts load them instead of compiling
  // GLSL. Empty: compile every time.
  Str cache_dir;
};
// native_window: HWND on Windows, X11Native on Linux, or null for an offscreen canvas (tests: a
// hidden window or a pbuffer carries the context; fails without an X display). Returns null and
// sets err on failure.
Backend* create_gl_backend(void* native_window, const GLOptions& options, String* err);

struct CpuOptions {
  bool reference = false;  // no fast paths: the exact per-pixel math everywhere (differential tests)
  // Frames damaging at least split_px pixels raster in row bands on this many threads (the
  // calling one included); 0 picks one per CPU, up to 8. Helpers grow with the number of bands,
  // park between jobs and join at backend destruction. Unavailable helpers fall back to fewer threads.
  u32 threads = 0;
  u64 split_px = 512 * 1024;
};
// CPU rasterizer with the semantics and pixel math of the GPU backends (shared quad_math.h).
// render requires the calling thread's default round-to-nearest mode (FE_TONEAREST) for pixel
// snapping. Restore it after calculations that change rounding. Helpers set it once at startup.
// native_window: HWND to present to with GDI, or null for an offscreen canvas (tests). Never fails.
// On Windows a window's frame is drawn and presented in bands of about 1 MB: there is no canvas
// to read back (read_pixels returns false).
Backend* create_cpu_backend(void* native_window, const CpuOptions& options = {});

struct D3D11Options {
  bool debug = IW_DEBUG;  // the debug layer, when installed (Windows optional feature "Graphics Tools")
  bool warp = false;      // the software rasterizer (WARP) instead of the GPU
  // DXGI adapter index (IDXGIFactory1::EnumAdapters1 order), -1 = the default adapter. An index
  // past the last adapter fails (tests and benchmarks reach every GPU of a hybrid laptop with it).
  i32 adapter = -1;
  // False: D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS, the driver submits on the
  // calling thread instead of its own worker threads. On Iris Xe: 10 MB less private memory and
  // 19 MB less commit (the workers' command buffer heaps), less CPU in all, the GPU done as soon,
  // but each frame's render() takes about 0.4 ms longer on the calling thread.
  bool driver_threads = true;
  // Tests: a Direct3D 11 device over a Direct3D 12 one (11 on 12), which d3d11_remove_device can
  // remove as a driver update or a GPU reset does.
  bool removable = false;
};
struct D3D11Device;
// Loads d3d11.dll and creates the device and every pipeline object: the slow part of D3D11 startup
// (driver loading), safe on any thread. Falls back to WARP when no GPU device can be created.
// Returns null and sets err on failure.
D3D11Device* d3d11_create_device(const D3D11Options& options, String* err);
// For a device that never reached create_d3d11_backend.
void d3d11_destroy_device(D3D11Device* device);
// Takes ownership of device (destroyed on failure too). native_window: HWND, whose swap chain is
// created on the calling thread (it must own the window), or null for an offscreen canvas (tests).
Backend* create_d3d11_backend(D3D11Device* device, void* native_window, String* err);
// Tests: removes the device of b, a create_d3d11_backend backend over a D3D11Options::removable
// device (every later call sees DXGI_ERROR_DEVICE_REMOVED). False when it cannot (before Windows
// 10 1809).
bool d3d11_remove_device(Backend* b);

// Metal (macOS). native_window: what platform::window_native returns (main thread), or null for an
// offscreen canvas (tests). Returns null and sets err on failure (other platforms always fail).
Backend* create_metal_backend(void* native_window, String* err);

}  // namespace iw::gpu
