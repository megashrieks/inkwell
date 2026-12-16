// gpu: draw list batching and damage merging (backend independent, no GPU needed).
#include "test.h"
#include "codec/png.h"
#include "gpu/cpu_sample_internal.h"
#include "gpu/gpu.h"
#include "gpu/layer_pool.h"
#include "gpu/metal_move_internal.h"
#include "gpu_canvas.h"
#if IW_OS_WINDOWS
#include "gpu/surface.h"
#include "gpu/surface_d3d11_internal.h"
#endif
#if !IW_OS_MACOS
#include "gpu/gl_api.h"
#include "platform/platform.h"
#if IW_OS_WINDOWS
#include <direct.h>
#include <process.h>
#else
#include <unistd.h>
#endif
#endif
#include <fenv.h>

namespace iw::test_gpu {

using gpu::DrawList;
gpu::CornerRadii circular_radii(const f32 (&r)[4]) {
  return gpu::CornerRadii::circular(r[0], r[1], r[2], r[3]);
}

TEST(drawlist_batches_by_texture) {
  DrawList dl;
  dl.reset();
  Color c = rgb(0x336699);
  dl.rect({0, 0, 10, 10}, c);
  dl.glyph({0, 0, 8, 8}, {0, 0, 8, 8}, c, 5);  // rects use no texture: the batch takes the atlas
  dl.rect({0, 0, 10, 10}, c);
  dl.image({0, 0, 8, 8}, {0, 0, 8, 8}, 9);     // and the first image
  dl.glyph({0, 0, 8, 8}, {0, 0, 8, 8}, c, 5);
  EXPECT_EQ(dl.batches.len, 1);
  dl.image({0, 0, 8, 8}, {0, 0, 8, 8}, 10);    // another image: new batch, same atlas
  dl.glyph({0, 0, 8, 8}, {0, 0, 8, 8}, c, 6);  // another atlas: new batch, same image
  REQUIRE_EQ(dl.batches.len, 3);
  EXPECT(dl.batches[0].first == 0 && dl.batches[0].gray == 5 && dl.batches[0].image == 9);
  EXPECT(dl.batches[1].first == 5 && dl.batches[1].gray == 5 && dl.batches[1].image == 10);
  EXPECT(dl.batches[2].first == 6 && dl.batches[2].gray == 6 && dl.batches[2].image == 10);
  dl.use_gray(7);
  dl.use_image(8);  // the new batch has no quads yet: switched in place
  REQUIRE_EQ(dl.batches.len, 4);
  EXPECT(dl.batches[3].first == 7 && dl.batches[3].gray == 7 && dl.batches[3].image == 8);

  dl.reset();  // reused every frame
  EXPECT(dl.quads.len == 0 && dl.batches.len == 1 && dl.clips.len == 1 && dl.clip == 0);
}

TEST(drawlist_clips_and_radii) {
  DrawList dl;
  dl.reset();
  u16 clip = dl.add_clip({10, 10, 50, 50}, 4);
  EXPECT_EQ(clip, 1);
  dl.clip = clip;
  gpu::Quad& q = dl.rounded({0, 0, 20, 20}, rgb(0xFFFFFF), 6.5f);
  EXPECT_EQ(q.clip, 1);
  EXPECT_EQ(q.radius[2], 104);  // 12.4 fixed point
  dl.clip = 0;
  EXPECT_EQ(dl.rect({0, 0, 1, 1}, rgb(0)).clip, 0);
}

// Shader variants per batch: shadows from the marks shadow() leaves on its batch, transforms from
// the quads (only in frames with transform entries).
TEST(drawlist_batch_needs) {
  DrawList dl;
  dl.reset();
  Color c = rgb(0x336699);
  dl.rect({0, 0, 10, 10}, c);
  dl.glyph({0, 0, 8, 8}, {0, 0, 8, 8}, c, 1);
  dl.glyph({0, 0, 8, 8}, {0, 0, 8, 8}, c, 2);
  dl.shadow({0, 0, 10, 10}, 2, {0, 1}, 3, 0, c);
  dl.glyph({0, 0, 8, 8}, {0, 0, 8, 8}, c, 3);
  u16 turned = dl.add_transform({0, 1, -1, 0, 10, 0});
  EXPECT(dl.transforms);
  dl.rect({0, 0, 10, 10}, c);
  dl.clip = turned;
  dl.rect({0, 0, 10, 10}, c);
  REQUIRE_EQ(dl.batches.len, 3);
  Array<u8> flags, needs;
  EXPECT_EQ(gpu::batch_needs(dl, &flags, &needs), gpu::NeedsEffects | gpu::NeedsTransforms);
  REQUIRE_EQ(needs.len, 3);
  EXPECT(needs[0] == 0 && needs[1] == gpu::NeedsEffects && needs[2] == gpu::NeedsTransforms);
  EXPECT_EQ(gpu::quad_shader(needs[2]), gpu::ShaderTransform);
  const f32 widths[] = {2, 0, 4, 3}, radii[] = {0, 0, 0, 0};
  const Color colors[] = {c, c, c, c};
  dl.side_border({0, 0, 10, 10}, widths, colors, radii, gpu::BorderSolid);
  dl.clip = 0;
  dl.glyph({0, 0, 8, 8}, {0, 0, 8, 8}, c, 4);
  dl.side_border({0, 0, 10, 10}, widths, colors, radii, gpu::BorderDashed);
  dl.glyph({0, 0, 8, 8}, {0, 0, 8, 8}, c, 5);
  gpu::batch_needs(dl, &flags, &needs);
  REQUIRE_EQ(needs.len, 5);
  EXPECT_EQ(gpu::quad_shader(needs[0]), gpu::ShaderPlain);
  EXPECT_EQ(gpu::quad_shader(needs[1]), gpu::ShaderEffects);
  EXPECT_EQ(gpu::quad_shader(needs[2]), gpu::ShaderSideBorder);
  EXPECT_EQ(gpu::quad_shader(needs[3]), gpu::ShaderSideBorder);
  EXPECT_EQ(gpu::quad_shader(needs[4]), gpu::ShaderPlain);
  dl.reset();
  EXPECT(!dl.transforms && dl.batches[0].needs == 0);
}

template<usize N> u32 merge(const RectI (&in)[N], RectI* out, u32 limit, RectI bounds = {0, 0, 1000, 1000}) {
  return gpu::merge_damage(Slice<const RectI>(in, N), bounds, out, limit);
}

TEST(merge_damage_examples) {
  RectI out[8];
  {
    const RectI in[] = {{0, 0, 10, 10}, {5, 5, 15, 15}};
    REQUIRE_EQ(merge(in, out, 8), 1);
    EXPECT_EQ(out[0], (RectI{0, 0, 15, 15}));
  }
  {  // a union can reach a rect that neither part touched
    const RectI in[] = {{0, 0, 10, 10}, {20, 0, 30, 10}, {8, 0, 22, 10}};
    REQUIRE_EQ(merge(in, out, 8), 1);
    EXPECT_EQ(out[0], (RectI{0, 0, 30, 10}));
  }
  {  // touching is not overlapping
    const RectI in[] = {{0, 0, 10, 10}, {10, 0, 20, 10}};
    EXPECT_EQ(merge(in, out, 8), 2);
  }
  {  // clipped to bounds; empty results dropped
    const RectI in[] = {{-5, -5, 5, 5}, {200, 200, 300, 300}, {3, 3, 3, 9}};
    REQUIRE_EQ(merge(in, out, 8, {0, 0, 100, 100}), 1);
    EXPECT_EQ(out[0], (RectI{0, 0, 5, 5}));
  }
  {  // over the limit: joins the rect whose union wastes the least area
    const RectI in[] = {{0, 0, 10, 10}, {12, 0, 22, 10}, {80, 80, 90, 90}};
    REQUIRE_EQ(merge(in, out, 2), 2);
    EXPECT_EQ(out[0], (RectI{0, 0, 10, 10}));
    EXPECT_EQ(out[1], (RectI{12, 0, 90, 90}));
  }
}

// Random damage on a 64 x 64 grid: at most `limit` disjoint, non-empty rects inside bounds that
// cover every damaged pixel, and merging the result again changes nothing.
TEST(merge_damage_properties) {
  constexpr i32 kGrid = 64;
  Rng rng;
  rng.state = 3;
  RectI in[16], out[8], again[8];
  u8 grid[kGrid * kGrid];
  u32 failures = 0;
  for (u32 trial = 0; trial < 1000 && failures < 5; trial++) {
    u32 n = 1 + rng.below(16), limit = 1 + rng.below(8);
    RectI bounds = {(i32)rng.below(8), (i32)rng.below(8), kGrid - (i32)rng.below(8), kGrid - (i32)rng.below(8)};
    for (u32 i = 0; i < n; i++) {
      i32 x = (i32)rng.below(kGrid + 8) - 4, y = (i32)rng.below(kGrid + 8) - 4;
      in[i] = {x, y, x + (i32)rng.below(24), y + (i32)rng.below(24)};  // some empty, some outside
    }
    u32 m = gpu::merge_damage(Slice<const RectI>(in, n), bounds, out, limit);

    bool shape = m <= limit;
    for (u32 i = 0; i < m; i++) {
      shape = shape && !out[i].empty() && intersect(out[i], bounds) == out[i];
      for (u32 j = i + 1; j < m; j++) shape = shape && !overlaps(out[i], out[j]);
    }
    memset(grid, 0, sizeof grid);
    auto paint = [&](RectI r, u8 bit) {
      for (i32 y = r.y0; y < r.y1; y++)
        for (i32 x = r.x0; x < r.x1; x++) grid[y * kGrid + x] |= bit;
    };
    for (u32 i = 0; i < n; i++) paint(intersect(in[i], bounds), 1);
    for (u32 i = 0; i < m; i++) paint(out[i], 2);
    u32 uncovered = 0;
    for (u8 v : grid) uncovered += v == 1;
    u32 m2 = gpu::merge_damage(Slice<const RectI>(out, m), bounds, again, limit);
    bool stable = m2 == m && memcmp(again, out, m * sizeof(RectI)) == 0;

    if (!shape || uncovered || !stable) {
      failures++;
      test::fail(__FILE__, __LINE__, "trial %u (%u rects, limit %u): valid shape %d, %u pixels uncovered, idempotent %d",
           trial, n, limit, (int)shape, uncovered, (int)stable);
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Backends rendering offscreen: CPU raster (no window, no GPU) and D3D11 (hardware and WARP)

// Random draw lists over a fixed gray atlas and image: rects with radii, borders (solid, dashed,
// dotted), softness and translucency, box shadows (outer, inset, rings), rounded and plain clips,
// glyphs and images at whole and fractional positions, quads under random transforms (rotation,
// scale, skew), sometimes partial damage. Every canvas given to init gets the same textures (same
// handles).
struct Scene {
  // The gray atlas is 4 x 4 cells of 8 x 8 texels: glyphs of 6 x 6 random coverage, each in a ring
  // of zeros, as glyph atlases keep around every glyph.
  static constexpr i32 kAtlas = 32, kCell = 8, kImage = 16;
  Rng rng;
  gpu::Texture gray = 0, image = 0;

  void init(Slice<Canvas* const> canvases, u64 seed) {
    rng.state = seed;
    u8 atlas[kAtlas * kAtlas];
    for (i32 i = 0; i < kAtlas * kAtlas; i++) {
      i32 cx = i % kAtlas % kCell, cy = i / kAtlas % kCell;
      bool ring = cx == 0 || cy == 0 || cx == kCell - 1 || cy == kCell - 1;
      u8 v = rng.below(3) == 0 ? 255 : (u8)rng.below(256);
      atlas[i] = ring ? 0 : v;
    }
    u8 rgba[kImage * kImage * 4];
    for (u32 i = 0; i < kImage * kImage; i++) {
      u8 a = (u8)rng.below(256);
      for (u32 c = 0; c < 3; c++) rgba[i * 4 + c] = (u8)rng.below(a + 1u);  // premultiplied: rgb <= a
      rgba[i * 4 + 3] = a;
    }
    for (Canvas* c : canvases) {
      gray = c->backend->texture_create(kAtlas, kAtlas, gpu::TexFormat::R8);
      c->backend->texture_update(gray, {0, 0, kAtlas, kAtlas}, atlas, kAtlas);
      image = c->backend->texture_create(kImage, kImage, gpu::TexFormat::RGBA8);
      c->backend->texture_update(image, {0, 0, kImage, kImage}, rgba, kImage);
    }
  }

  Color color() { return rgba((rng.next() & 0xFFFFFF00u) | (rng.below(4) == 0 ? 255u : rng.below(256))); }
  f32 coord(f32 lo, f32 hi) { return rng.below(2) ? rng.range(lo, hi) : floorf(rng.range(lo, hi)); }

  // Rotation (a quarter of them by whole quarter turns: axis-aligned), scale (sometimes per axis),
  // sometimes skew, around a point of the canvas, then a move.
  gfx::Xform transform(f32 w, f32 h) {
    f32 angle = rng.below(4) == 0 ? (f32)rng.below(4) * 1.5707963f : rng.range(0, 6.2831853f);
    f32 sx = rng.range(0.5f, 2), sy = rng.below(2) ? sx : rng.range(0.5f, 2);
    f32 skew = rng.below(4) == 0 ? rng.range(-0.6f, 0.6f) : 0;
    f32 cs = cosf(angle), sn = sinf(angle);
    gfx::Xform m = {cs * sx, sn * sx, cs * skew * sy - sn * sy, sn * skew * sy + cs * sy, 0, 0};  // rotate(skew(scale))
    V2 c = {rng.range(0, w), rng.range(0, h)}, d = {rng.range(-8, 8), rng.range(-8, 8)};
    m.e = c.x + d.x - (m.a * c.x + m.c * c.y);
    m.f = c.y + d.y - (m.b * c.x + m.d * c.y);
    return m;
  }

  void build(DrawList& dl, i32 w, i32 h) {
    dl.reset();
    dl.clear = rgb(rng.next());
    u32 n = 1 + rng.below(6);
    u32 open = 0;  // layers pushed and not popped yet
    for (u32 i = 0; i < n; i++) {
      // Group opacity around some quads: nested up to three deep, usually over the whole canvas,
      // sometimes cut to a part of it (the group's quads outside are dropped), at any opacity.
      if (open < 3 && rng.below(5) == 0) {
        Rect b = {-8, -8, (f32)w + 8, (f32)h + 8};
        if (rng.below(3) == 0) {
          f32 x = coord(-4, (f32)w), y = coord(-4, (f32)h);
          b = {x, y, x + coord(1, (f32)w), y + coord(1, (f32)h)};
        }
        f32 opacity = rng.below(4) == 0 ? (f32)rng.below(2) : rng.unit();
        dl.push_layer(b, opacity);
        open++;
      } else if (open && rng.below(4) == 0) {
        dl.pop_layer();
        open--;
      }
      dl.clip = 0;
      if (rng.below(3) == 0) {
        f32 x = coord(-4, (f32)w), y = coord(-4, (f32)h);
        dl.clip = dl.add_clip({x, y, x + coord(4, (f32)w), y + coord(4, (f32)h)}, rng.below(2) ? rng.range(0, 12) : 0);
      }
      if (rng.below(4) == 0) dl.clip = dl.add_transform(transform((f32)w, (f32)h));
      f32 x = coord(-8, (f32)w), y = coord(-8, (f32)h);
      u32 kind = rng.below(6);
      if (kind <= 1) {
        Rect r = {x, y, x + coord(0.5f, 32), y + coord(0.5f, 32)};
        Color fill = color();
        f32 radius[4];
        for (f32& v : radius) v = rng.below(2) ? rng.range(0, 14) : 0;
        f32 border = 0;
        Color border_color = {};
        gpu::BorderStyle style = gpu::BorderSolid;
        if (rng.below(3) == 0) {
          border = rng.range(0.5f, 4);
          border_color = color();
          style = (gpu::BorderStyle)rng.below(3);  // solid, dashed or dotted
        }
        gpu::Quad& q = dl.bordered(r, fill, radius, border, border_color, style);
        if (rng.below(5) == 0) q.softness = gpu::fx(rng.range(0.5f, 6));
        if (rng.below(4) == 0) {  // a gradient fill: 1 to 5 stops, some at one position (hard stops)
          gpu::GradientStop stops[5];
          f32 labs[5][3];
          u32 count = 1 + rng.below(5);
          f32 pos = rng.range(-0.2f, 0.5f);
          for (u32 k = 0; k < count; k++) {
            Color c = rng.below(6) == 0 ? rgba(0x00000000) : color();  // transparent: no hue in polar spaces
            stops[k] = {pos, c};
            if (rng.below(4) == 0) {  // an exact color, mostly outside sRGB (c stands for it clipped)
              labs[k][0] = rng.range(0.3f, 0.95f), labs[k][1] = rng.range(-0.3f, 0.3f), labs[k][2] = rng.range(-0.3f, 0.3f);
              stops[k].oklab = labs[k];
            }
            pos += rng.below(4) == 0 ? 0.0f : rng.range(0.0f, 0.5f);
          }
          Slice<const gpu::GradientStop> list(stops, count);
          auto space = (gpu::GradientSpace)rng.below(5);
          auto hue = (gpu::GradientHue)rng.below(4);
          V2 center = {coord(r.x0 - 8, r.x1 + 8), coord(r.y0 - 8, r.y1 + 8)};
          u16 g = 0;
          switch (rng.below(3)) {
            case 0: g = dl.linear_gradient(r, rng.range(0, 360), list, space, hue); break;
            case 1: g = dl.radial_gradient(center, {rng.range(0.5f, 40), rng.range(0.5f, 40)}, list, space, hue); break;
            default: g = dl.conic_gradient(center, rng.range(-360, 360), list, space, hue); break;
          }
          dl.fill_gradient(q, g);
        }
      } else if (kind <= 3) {
        bool glyph = kind == 2;
        i32 u0, v0, sw, sh;
        if (glyph) {  // a glyph: one of the atlas cells' content, inside its ring of zeros
          u0 = kCell * (i32)rng.below(kAtlas / kCell) + 1;
          v0 = kCell * (i32)rng.below(kAtlas / kCell) + 1;
          sw = sh = kCell - 2;
        } else {
          u0 = (i32)rng.below(kImage - 1);
          v0 = (i32)rng.below(kImage - 1);
          sw = 1 + (i32)rng.below((u32)(kImage - u0));
          sh = 1 + (i32)rng.below((u32)(kImage - v0));
        }
        bool direct = rng.below(2);  // 1:1 at whole pixels, the CPU fast path
        Rect dst = direct ? Rect{floorf(x), floorf(y), floorf(x) + (f32)sw, floorf(y) + (f32)sh}
                          : Rect{x, y, x + coord(1, 40), y + coord(1, 40)};
        RectI src = {u0, v0, u0 + sw, v0 + sh};
        if (glyph) {
          gpu::Quad& q = dl.glyph(dst, src, color(), gray);
          if (rng.below(4) == 0) {  // filled with a gradient (background-clip: text)
            const gpu::GradientStop stops[] = {{0, color()}, {rng.range(0.3f, 1), color()}};
            dl.fill_glyph_gradient(q, dl.linear_gradient(dst, rng.range(0, 360), Slice<const gpu::GradientStop>(stops, 2), gpu::SpaceOklab));
          }
        } else {
          gpu::Quad& q = dl.image(dst, src, image, rng.unit());
          if (!gpu::is_identity(dl.clips[q.clip].transform) && !direct) {
            // The local mask of a transformed, rounded Img whose object-fit box overflows.
            gpu::Clip mask{};
            mask.rect = {dst.x0, dst.y0, dst.x1, dst.y0 + dst.h() * 0.75f};
            for (f32& radius : mask.radius) radius = min(dst.w(), dst.h()) * 0.25f;
            q.border = (u16)dl.clips.len;
            dl.clips.push(mask);
          }
        }
      } else {
        f32 radius[4];
        for (f32& r : radius) r = rng.below(2) ? rng.range(0, 12) : 0;
        f32 blur = rng.below(4) == 0 ? 0 : rng.range(0.5f, 16);
        f32 spread = rng.below(2) ? rng.range(-4, 6) : 0;
        Rect box = {x, y, x + coord(1, 32), y + coord(1, 32)};
        V2 offset = {rng.range(-6, 6), rng.range(-6, 6)};
        Color c = color();
        bool opaque = rng.below(2);
        dl.shadow(box, circular_radii(radius), offset, blur, spread, c, kind == 5, opaque);
      }
    }
    for (; open; open--) dl.pop_layer();
    if (rng.below(2)) {
      i32 dx = (i32)rng.below((u32)w), dy = (i32)rng.below((u32)h);
      dl.damage.push({dx, dy, dx + 1 + (i32)rng.below((u32)w), dy + 1 + (i32)rng.below((u32)h)});
    }
  }
};

// Prints a draw list, for parity failures: one line per quad, then the clips and damage.
void dump(const DrawList& dl) {
  for (u32 b = 0; b < dl.batches.len; b++) {
    u32 end = b + 1 < dl.batches.len ? dl.batches[b + 1].first : dl.quads.len;
    printf("  batch %u: gray %u image %u\n", b, dl.batches[b].gray, dl.batches[b].image);
    for (u32 i = dl.batches[b].first; i < end; i++) {
      const gpu::Quad& q = dl.quads[i];
      printf("    quad %u kind %u rect [%g %g %g %g] uv [%u %u %u %u] color %02x%02x%02x%02x border %g/%02x%02x%02x%02x "
             "radius %g %g %g %g softness %g clip %u\n",
             i, q.kind, (f64)q.x0, (f64)q.y0, (f64)q.x1, (f64)q.y1, q.u0, q.v0, q.u1, q.v1, q.color.r, q.color.g,
             q.color.b, q.color.a, q.border / 16.0, q.border_color.r, q.border_color.g, q.border_color.b,
             q.border_color.a, q.radius[0] / 16.0, q.radius[1] / 16.0, q.radius[2] / 16.0, q.radius[3] / 16.0,
             q.softness / 16.0, q.clip);
    }
  }
  for (u32 i = 1; i < dl.clips.len; i++) {
    const gpu::Clip& c = dl.clips[i];
    const gfx::Xform& m = c.transform;
    printf("  clip %u [%g %g %g %g] radius %g %g %g %g transform [%g %g %g %g %g %g]\n", i, (f64)c.rect.x0,
           (f64)c.rect.y0, (f64)c.rect.x1, (f64)c.rect.y1, (f64)c.radius[0], (f64)c.radius[1], (f64)c.radius[2],
           (f64)c.radius[3], (f64)m.a, (f64)m.b, (f64)m.c, (f64)m.d, (f64)m.e, (f64)m.f);
  }
  for (RectI r : dl.damage) printf("  damage [%d %d %d %d]\n", r.x0, r.y0, r.x1, r.y1);
  for (u32 i = 0; i < dl.gradients.len; i++) {
    const gpu::Gradient& g = dl.gradients[i];
    printf("  gradient %u: kind %g space %g geom %g %g %g %g\n", i, (f64)g.kind, (f64)g.space, (f64)g.geom[0],
           (f64)g.geom[1], (f64)g.geom[2], (f64)g.geom[3]);
    for (u32 k = 0; k < (u32)g.count; k++)
      printf("    stop %g: %g %g %g %g\n", (f64)g.stops[k].pos, (f64)g.stops[k].color[0], (f64)g.stops[k].color[1],
             (f64)g.stops[k].color[2], (f64)g.stops[k].color[3]);
  }
  for (const gpu::Layer& l : dl.layers)
    printf("  layer [%d %d %d %d] opacity %g batches [%u %u) parent %d\n", l.bounds.x0, l.bounds.y0, l.bounds.x1,
           l.bounds.y1, (f64)l.opacity, l.first_batch, l.end_batch, (i32)l.parent);
}
Diff compare_region(const Canvas& a, const Canvas& b, RectI region, u32 tolerance) {
  Diff d;
  for (i32 y = region.y0; y < region.y1; y++) {
    for (i32 x = region.x0; x < region.x1; x++) {
      Color p = a.at(x, y), q = b.at(x, y);
      u32 m = (u32)max(max(abs((i32)p.r - q.r), abs((i32)p.g - q.g)), max(abs((i32)p.b - q.b), abs((i32)p.a - q.a)));
      if (m > tolerance) d.over++;
      if (m > d.worst) {
        d.worst = m;
        d.x = x;
        d.y = y;
      }
    }
  }
  return d;
}
Diff compare(const Canvas& a, const Canvas& b, u32 tolerance) {
  return compare_region(a, b, {0, 0, a.w, a.h}, tolerance);
}

// Pixel centers 0.25 inside an edge get 75% coverage (0.75 * 255 = 191.25), 0.5 inside 100%.
TEST(cpu_raster_antialiased_edges) {
  Canvas c(32, 24);
  DrawList dl;
  dl.reset();
  dl.rect({4.25f, 2, 12, 10}, rgb(0xFFFFFF));
  dl.rounded({16, 4, 32, 20}, rgb(0xFFFFFF), 8);  // a circle
  c.render(dl);
  EXPECT_EQ(c.at(8, 5), rgb(0xFFFFFF));
  EXPECT_EQ(c.at(4, 5), rgb(0xBFBFBF));
  EXPECT_EQ(c.at(3, 5), rgb(0x000000));
  EXPECT_EQ(c.at(11, 5), rgb(0xFFFFFF));
  EXPECT_EQ(c.at(12, 5), rgb(0x000000));
  EXPECT_EQ(c.at(4, 2), rgb(0xBFBFBF));  // corner pixel: the nearer edge wins
  EXPECT_EQ(c.at(8, 1), rgb(0x000000));
  // Circle of radius 8 around (24, 12): pixel (18, 6) has its center 7.778 from it, 0.222 inside.
  EXPECT_EQ(c.at(18, 6), rgb(0xB8B8B8));
  EXPECT_EQ(c.at(17, 5), rgb(0x000000));
  EXPECT_EQ(c.at(19, 6), rgb(0xFFFFFF));
  EXPECT_EQ(c.at(24, 12), rgb(0xFFFFFF));
}

TEST(cpu_raster_defers_canvas_until_first_damage) {
  gpu::Backend* b = gpu::create_cpu_backend(nullptr);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x123456);
  dl.damage.push({8, 8, 16, 16});
  u64 before = heap_alloc_count();
  b->resize({3840, 2160});
  b->resize({8, 8});
  b->render(dl);  // Damage misses the final startup size.
  Color pixel = rgb(0xFFFFFF);
  EXPECT(b->read_pixels({7, 7, 8, 8}, (u8*)&pixel));
  EXPECT_EQ(pixel, Color{});
  EXPECT_EQ(heap_alloc_count(), before);

  dl.damage[0] = {7, 7, 8, 8};
  b->render(dl);
  EXPECT(b->read_pixels({7, 7, 8, 8}, (u8*)&pixel));
  EXPECT_EQ(pixel, dl.clear);
  EXPECT(b->read_pixels({0, 0, 1, 1}, (u8*)&pixel));
  EXPECT_EQ(pixel, Color{});
  heap_delete(b);
}

TEST(cpu_raster_redraws_only_damage) {
  Canvas c(16, 16);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x102030);
  c.render(dl);
  dl.reset();
  dl.clear = rgb(0xFFFFFF);
  dl.damage.push({4, 4, 8, 8});
  dl.rect({0, 0, 16, 16}, rgb(0xFF0000));
  c.render(dl);
  EXPECT_EQ(c.at(5, 5), rgb(0xFF0000));
  EXPECT_EQ(c.at(3, 5), rgb(0x102030));
  EXPECT_EQ(c.at(8, 8), rgb(0x102030));
}

TEST(cpu_raster_glyph_tint) {
  Canvas c(8, 8);
  const u8 coverage[4] = {0, 128, 255, 64};
  gpu::Texture atlas = c.backend->texture_create(4, 1, gpu::TexFormat::R8);
  c.backend->texture_update(atlas, {0, 0, 4, 1}, coverage, 4);
  DrawList dl;
  dl.reset();
  dl.glyph({2, 3, 6, 4}, {0, 0, 4, 1}, rgba(0xFF000080), atlas);  // half transparent red
  c.render(dl);
  EXPECT_EQ(c.at(2, 3), rgb(0x000000));
  EXPECT_EQ(c.at(3, 3), rgb(0x400000));  // 128 * 128/255 = 64.25
  EXPECT_EQ(c.at(4, 3), rgb(0x800000));
  EXPECT_EQ(c.at(5, 3), rgb(0x200000));  // 128 * 64/255 = 32.1
  EXPECT_EQ(c.at(4, 2), rgb(0x000000));
}

// The fast paths (solid interior spans, 1:1 texel blits) against the reference mode, which runs
// the shader math on every pixel. Rounding once (float) or twice (8-bit premultiply, then blend)
// differs by at most 1 per blend: translucent quads stacked over one reach 2. Logic errors (a
// wrong span or texel) show up far above that.
TEST(cpu_raster_fast_paths_match_reference) {
  constexpr i32 W = 48, H = 40;
  Canvas fast(W, H), ref(W, H, true);
  Canvas* both[] = {&fast, &ref};
  Scene scene;
  scene.init(Slice<Canvas* const>(both, 2), 11);
  u32 failures = 0;
  for (u32 trial = 0; trial < 400 && failures < 3; trial++) {
    DrawList dl;
    scene.build(dl, W, H);
    fast.render(dl);
    ref.render(dl);
    Diff d = compare(fast, ref, 2);
    if (d.over) {
      failures++;
      test::fail(__FILE__, __LINE__, "trial %u: %u pixels differ by more than 2, worst %u at (%d, %d)", trial, d.over,
                 d.worst, d.x, d.y);
    }
  }
}

// Large frames raster in row bands on several threads, each with its own scratch canvases for
// layers: the pixels match one thread's exactly (every frame splits here, into 16-row bands).
TEST(cpu_raster_bands_match_one_thread) {
  constexpr i32 W = 96, H = 80;
  Canvas one(gpu::create_cpu_backend(nullptr, {.threads = 1}), W, H);
  Canvas bands(gpu::create_cpu_backend(nullptr, {.threads = 3, .split_px = 0}), W, H);
  Canvas* both[] = {&one, &bands};
  Scene scene;
  scene.init(Slice<Canvas* const>(both, 2), 23);
  u32 failures = 0;
  for (u32 trial = 0; trial < 300 && failures < 3; trial++) {
    DrawList dl;
    scene.build(dl, W, H);
    one.render(dl);
    bands.render(dl);
    Diff d = compare(bands, one, 0);
    if (d.over) {
      failures++;
      test::fail(__FILE__, __LINE__, "trial %u: %u pixels differ, worst %u at (%d, %d)", trial, d.over, d.worst, d.x, d.y);
    }
  }
}

TEST(cpu_raster_large_and_small_frames_share_parked_workers) {
  constexpr i32 W = 1024, H = 529; // exceeds the default split threshold, with uneven bands
  Canvas one(gpu::create_cpu_backend(nullptr, {.threads = 1}), W, H);
  Canvas many(gpu::create_cpu_backend(nullptr, {.threads = 8}), W, H);
  DrawList dl;
  dl.reset();
  dl.rect({9, 7, 777, 501}, rgb(0x334455));
  for (u32 i = 0; i < 8; ++i) {
    dl.clear = i & 1 ? rgb(0x123456) : rgb(0x654321);
    dl.damage.clear();
    dl.damage.push(i % 3 == 1 ? RectI{7, 30, 881, 81} : RectI{0, 0, W, H});
    one.render(dl);
    u64 before = heap_alloc_count();
    many.render(dl);
    if (i > 2) EXPECT_EQ(heap_alloc_count(), before);
    EXPECT_EQ(memcmp(one.px.data, many.px.data, one.px.len), 0);
  }
}

#if IW_DEBUG
int raster_rounding_probe() {
  Canvas canvas(gpu::create_cpu_backend(nullptr, {.threads = 2, .split_px = 0}), 40, 64);
  DrawList dl;
  dl.reset();
  dl.rect({0, 0, 23.5004f, 64}, rgb(0xffffff));
  canvas.render(dl);  // warm the helpers at round-to-nearest
  if (fesetround(FE_UPWARD) != 0) return 2;
  set_panic_hook([](const char* message) {
    _Exit(strstr(message, "CPU raster requires round-to-nearest") ? 0 : 3);
  });
  canvas.render(dl);
  return 4;  // did not assert
}
#endif

// ---------------------------------------------------------------------------------------------
// Group opacity (layers)

TEST(layer_pool_reuse_trim_and_teardown) {
  struct Target : gpu::LayerSlot {
    u32 id = 0;
    explicit operator bool() const { return id != 0; }
  };
  struct Owner {
    u32 created = 0, freed = 0;
    bool fail = false;
    bool layer_create(Target& l) {
      if (fail) return false;
      l.id = ++created;
      return true;
    }
    void layer_free(Target& l) {
      freed |= 1u << l.id;
      l = {};
    }
  } owner;
  gpu::LayerPool<Target> pool;
  u32 large = pool.acquire(owner, 130, 65, 1);
  u32 small = pool.acquire(owner, 65, 1, 2);
  REQUIRE(large != small);
  EXPECT_EQ(pool[small].w, 128);
  EXPECT_EQ(pool[small].h, 64);
  pool.release(large);
  pool.release(small);
  EXPECT_EQ(pool.acquire(owner, 127, 64, 10), small);  // smallest fit, not first fit
  pool.trim(owner, 11, 10);
  EXPECT_EQ(owner.freed, 1u << 1);
  owner.fail = true;
  EXPECT_EQ(pool.acquire(owner, 1, 1, 12), gpu::kNoLayer);  // small is busy
  EXPECT_EQ(pool.count(), 1u);
  owner.fail = false;
  EXPECT_EQ(pool.acquire(owner, 1, 1, 13), large);  // recycle the hole, keep small's index stable
  pool.release(small);
  pool.trim(owner, 19, 10);
  EXPECT_EQ(owner.freed, 1u << 1);  // reuse refreshed the timestamp
  pool.trim(owner, 20, 10);
  EXPECT_EQ(owner.freed, (1u << 1) | (1u << 2));
  pool.trim(owner, 0, 0);
  EXPECT_EQ(pool.count(), 1u);  // even a forced trim leaves the busy target alone
  pool.clear(owner);
  EXPECT_EQ(owner.freed, (1u << 1) | (1u << 2) | (1u << 3));

  Target warm;
  warm.w = warm.h = 64;
  warm.id = 4;
  pool.adopt_first(warm, 100);
  EXPECT(!warm);
  pool.trim(owner, 109, 10);
  owner.fail = true;
  u32 reused = pool.acquire(owner, 63, 64, 110);
  REQUIRE(reused != gpu::kNoLayer);
  EXPECT_EQ(pool[reused].id, 4u);
  pool.release(reused);
  pool.trim(owner, 120, 10);
  EXPECT_EQ(owner.freed, (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4));
}

// Two overlapping opaque quads in a layer at 0.5 composite at once: where they overlap the upper
// one shows at half (one quad at 0.5), not over the lower one (each quad's alpha times 0.5 would
// mix in the lower quad). Nested layers multiply.
TEST(layer_group_opacity) {
  Canvas c(40, 20);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x000000);
  dl.push_layer({0, 0, 40, 20}, 0.5f);
  dl.rect({0, 0, 20, 20}, rgb(0xFF0000));
  dl.rect({10, 0, 30, 20}, rgb(0x00FF00));
  dl.push_layer({0, 0, 40, 20}, 0.5f);
  dl.rect({25, 0, 40, 20}, rgb(0x0000FF));
  dl.pop_layer();
  dl.pop_layer();
  EXPECT_EQ(dl.layers.len, 2u);
  c.render(dl);
  EXPECT_EQ(c.at(5, 5), rgb(0x800000));   // red at half
  EXPECT_EQ(c.at(15, 5), rgb(0x008000));  // green at half: no red shows through it
  EXPECT_EQ(c.at(27, 5), rgb(0x004040));  // the inner group (blue at half) over green, then all at half
  EXPECT_EQ(c.at(35, 5), rgb(0x000040));  // blue at half of half
}

// A layer is redrawn only where it meets the damage, and layers outside it are skipped whole.
TEST(layer_redraws_only_damage) {
  Canvas c(32, 16);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0xFFFFFF);
  dl.push_layer({0, 0, 32, 16}, 1.0f);
  dl.rect({0, 0, 32, 16}, rgb(0x000000));
  dl.pop_layer();
  c.render(dl);
  dl.reset();
  dl.clear = rgb(0xFFFFFF);
  dl.damage.push({8, 4, 16, 12});
  dl.push_layer({0, 0, 32, 16}, 0.5f);
  dl.rect({0, 0, 32, 16}, rgb(0x000000));
  dl.pop_layer();
  dl.push_layer({20, 0, 32, 16}, 0.5f);  // misses the damage
  dl.rect({20, 0, 32, 16}, rgb(0xFF0000));
  dl.pop_layer();
  gpu::FramePlan plan;
  RectI damage = {8, 4, 16, 12};
  gpu::plan_frame(dl, &damage, 1, &plan);
  EXPECT_EQ(plan.composites.len, 1u);  // the second layer misses the damage
  EXPECT_EQ(plan.depth, 1u);
  EXPECT(plan.steps[0].kind == gpu::StepLayerBegin);
  EXPECT_EQ(plan.sets[plan.steps[0].set].bounds, damage);
  c.render(dl);
  EXPECT_EQ(c.at(10, 6), rgb(0x7F7F7F));  // inside the damage: the layer at half (128) over white
  EXPECT_EQ(c.at(4, 6), rgb(0x000000));   // outside: the last frame
  EXPECT_EQ(c.at(24, 6), rgb(0x000000));
  // An empty layer is dropped; steady state allocates nothing.
  dl.push_layer({0, 0, 8, 8}, 0.5f);
  dl.pop_layer();
  EXPECT_EQ(dl.layers.len, 2u);
  c.render(dl);
  u64 before = heap_alloc_count();
  c.render(dl);
  EXPECT_EQ(heap_alloc_count(), before);
}

#if IW_OS_WINDOWS
TEST(d3d_trim_adopted_layer_before_first_render) {
  String err;
  gpu::D3D11Device* device = gpu::d3d11_create_device({.warp = true}, &err);
  REQUIRE(device);
  gpu::surface_detail::warm_layer(device, {1024, 1024});
  gpu::Backend* b = gpu::create_d3d11_backend(device, nullptr, &err);
  REQUIRE(b);
  EXPECT_EQ(b->stats().layers, 1u);
  b->trim();
  EXPECT_EQ(b->stats().layers, 0u);
  heap_delete(b);
}

TEST(d3d_full_background_preserves_coverage_and_draw_order) {
  String err;
  gpu::D3D11Device* device = gpu::d3d11_create_device({.warp = true}, &err);
  REQUIRE(device);
  gpu::Backend* b = gpu::create_d3d11_backend(device, nullptr, &err);
  REQUIRE(b);
  Canvas c(b, 320, 300), cpu(320, 300);
  DrawList dl;
  dl.reset();
  dl.rect({8, 4, 304, 292}, rgb(0x173859));
  dl.rect({12, 8, 24, 16}, rgb(0xB87733));
  dl.side_border({30, 20, 50, 40}, {4, 0, 0, 0}, {rgb(0x55AA11), {}, {}, {}}, {}, gpu::BorderSolid);
  c.render(dl);
  cpu.render(dl);
  EXPECT_EQ(memcmp(c.px.data, cpu.px.data, cpu.px.len), 0);
  EXPECT_EQ(c.at(7, 6), dl.clear);
  EXPECT_EQ(c.at(8, 6), rgb(0x173859));
  EXPECT_EQ(c.at(13, 9), rgb(0xB87733));
  EXPECT_EQ(c.at(35, 21), rgb(0x55AA11));
  EXPECT_EQ(c.backend->stats().draw_calls, 1u);

  dl.reset();
  dl.rect({8, 4, 304, 292}, rgb(0x336699));
  c.render(dl);
  EXPECT_EQ(c.backend->stats().draw_calls, 0u);
  EXPECT_EQ(c.at(8, 6), rgb(0x336699));
  cpu.render(dl);
  EXPECT_EQ(memcmp(c.px.data, cpu.px.data, cpu.px.len), 0);

  dl.quads[0].color = rgb(0x517293);
  dl.damage.clear();
  dl.damage.push({16, 12, 24, 20});
  c.render(dl);
  cpu.render(dl);
  EXPECT_EQ(c.backend->stats().draw_calls, 1u);
  EXPECT_EQ(memcmp(c.px.data, cpu.px.data, cpu.px.len), 0);

  dl.damage.clear();
  dl.quads[0].color = rgb(0x336699);
  dl.quads[0].x0 = 8.5f;  // a half-covered edge must still blend
  c.render(dl);
  EXPECT_EQ(c.backend->stats().draw_calls, 1u);
  EXPECT(c.at(8, 6) != rgb(0x336699));
}

TEST(d3d_handoff_only_warms_visible_cpu_layers) {
  Canvas cpu(96, 80);
  DrawList dl;
  dl.reset();
  dl.push_layer({0, 0, 32, 32}, 0.5f);
  dl.rect({0, 0, 32, 32}, rgb(0x112233));
  dl.pop_layer();
  dl.damage.push({16, 16, 80, 80});
  cpu.render(dl);
  EXPECT((gpu::surface_detail::cpu_layer_hint(cpu.backend) == V2i{16, 16}));

  dl.damage.clear();
  dl.damage.push({40, 40, 80, 80});
  cpu.render(dl);
  EXPECT(gpu::surface_detail::cpu_layer_hint(cpu.backend) == V2i{});
}

// Without a render thread the app's thread renders, so the device keeps the driver's worker
// threads: without them each frame's render() would also run the driver's submit work there.
TEST(d3d_surface_without_render_thread_keeps_driver_threads) {
  EXPECT(gpu::surface_detail::use_driver_threads({.render_thread = false}));
}

// The default saves the driver's memory where the render thread does the submit work; On and Off
// hold with and without the render thread.
TEST(d3d_surface_driver_threads_follow_the_render_thread_unless_set) {
  using gpu::DriverThreads;
  EXPECT(!gpu::surface_detail::use_driver_threads({}));
  EXPECT(gpu::surface_detail::use_driver_threads({.render_thread = true, .driver_threads = DriverThreads::On}));
  EXPECT(gpu::surface_detail::use_driver_threads({.render_thread = false, .driver_threads = DriverThreads::On}));
  EXPECT(!gpu::surface_detail::use_driver_threads({.render_thread = true, .driver_threads = DriverThreads::Off}));
  EXPECT(!gpu::surface_detail::use_driver_threads({.render_thread = false, .driver_threads = DriverThreads::Off}));
}
#endif

// ---------------------------------------------------------------------------------------------
// Moving pixels (DrawList::move)

// A scrolled list's frame: a static frame around a clipped region whose bands, glyph-like
// rounded rects and a gradient scroll by offset.
void scrolled_list(DrawList& dl, V2i offset, RectI region) {
  dl.clear = rgb(0xF4F4F5);
  dl.rect({0, 0, 64, 4}, rgb(0x18181B));
  const f32 square[4] = {};
  dl.bordered({(f32)region.x0 - 2, (f32)region.y0 - 2, (f32)region.x1 + 2, (f32)region.y1 + 2}, Color{}, square, 2,
              rgb(0x3B82F6));
  dl.clip = dl.add_clip({(f32)region.x0, (f32)region.y0, (f32)region.x1, (f32)region.y1});
  for (i32 i = 0; i < 24; i++) {
    f32 y = (f32)(i * 5 - offset.y + region.y0), x = (f32)(region.x0 - offset.x);
    dl.rect({x, y, x + 80, y + 3}, rgb(0x101010u * (u32)(i % 15) + 0x0A0400u));
    dl.rounded({x + 3 + (f32)(i % 7), y + 0.5f, x + 9 + (f32)(i % 7), y + 4.5f}, rgba(0xFFFFFFB0), 1.5f);
  }
  const gpu::GradientStop stops[] = {{0, rgb(0xEC4899)}, {1, rgb(0x6366F1)}};
  Rect g = {(f32)(region.x0 + 30 - offset.x), (f32)(region.y0 + 50 - offset.y), (f32)(region.x0 + 44 - offset.x),
            (f32)(region.y0 + 90 - offset.y)};
  dl.fill_gradient(dl.rounded(g, {}, 3), dl.linear_gradient(g, 180, Slice<const gpu::GradientStop>(stops, 2), gpu::SpaceOklab));
  dl.clip = 0;
}

// The pixels a backend moves plus the strip it draws are the pixels of drawing the scrolled frame
// whole (on the CPU rasterizer), for moves in every direction, partly off the canvas too.
void check_moves(gpu::Backend* b) {
  constexpr i32 W = 64, H = 48;
  Canvas c(b, W, H), ref(W, H), no_move(W, H);
  struct Case {
    RectI region;
    V2i from, to;
  } cases[] = {
      {{8, 8, 56, 42}, {0, 0}, {0, 7}},     // scrolled down: the content moves up
      {{8, 8, 56, 42}, {0, 7}, {0, 2}},     // up
      {{8, 8, 56, 42}, {0, 2}, {3, 2}},     // sideways
      {{8, 8, 56, 42}, {3, 2}, {1, 6}},     // both
      {{8, 8, 70, 60}, {1, 6}, {1, 30}},    // off the canvas, a long way
      {{-8, 8, 50, 42}, {2, 2}, {7, 2}},    // negative origin must not reach a blit
  };
  for (const Case& k : cases) {
    V2i delta = {k.from.x - k.to.x, k.from.y - k.to.y};
    bool diagonal = delta.x && delta.y;
    DrawList dl;
    dl.reset();
    scrolled_list(dl, k.from, k.region);
    c.render(dl);
    if (diagonal) no_move.render(dl);
    // The move, and the damage: what it uncovers in the region (on the canvas).
    RectI r = intersect(k.region, {0, 0, W, H});
    dl.reset();
    dl.move = {k.region, delta};
    if (delta.y < 0) dl.damage.push({r.x0, r.y1 + delta.y, r.x1, r.y1});
    if (delta.y > 0) dl.damage.push({r.x0, r.y0, r.x1, r.y0 + delta.y});
    i32 y0 = r.y0 + max(delta.y, 0), y1 = r.y1 + min(delta.y, 0);
    if (delta.x < 0) dl.damage.push({r.x1 + delta.x, y0, r.x1, y1});
    if (delta.x > 0) dl.damage.push({r.x0, y0, r.x0 + delta.x, y1});
    scrolled_list(dl, k.to, k.region);
    c.render(dl);
    DrawList full;
    full.reset();
    scrolled_list(full, k.to, k.region);
    ref.render(full);
    if (diagonal) {
      EXPECT_EQ(b->stats().damage_px, 252);  // 48 x 4 bottom strip, 2 x 30 side strip
      dl.move = {};
      no_move.render(dl);
      EXPECT(compare(no_move, ref, 1).over > 0);
    }
    Diff d = compare(c, ref, 1);
    EXPECTF(!d.over, "%.*s, region (%d, %d, %d, %d) from (%d, %d) to (%d, %d): %u pixels differ, worst %u at (%d, %d)",
            (int)b->device().len(), b->device().ptr, r.x0, r.y0, r.x1, r.y1, k.from.x, k.from.y, k.to.x, k.to.y, d.over,
            d.worst, d.x, d.y);
  }
}

TEST(gpu_moves_pixels_cpu) {
  check_moves(gpu::create_cpu_backend(nullptr));
}

TEST(gpu_move_plan_clips_both_metal_blits) {
  constexpr V2i size = {64, 48};
  struct Case {
    gpu::PixelMove move;
    RectI src, dst;
  } cases[] = {
      {{{8, 8, 70, 60}, {0, -24}}, {8, 32, 64, 48}, {8, 8, 64, 24}},
      {{{-8, -9, 40, 35}, {3, 5}}, {0, 0, 37, 30}, {3, 5, 40, 35}},
  };
  for (const Case& k : cases) {
    u32 copies = 0;
    auto scratch = [&](i32 w, i32 h) {
      EXPECT(w == k.src.w() && h == k.src.h());
      return 0u;
    };
    auto copy = [&](u32 from, RectI src, u32 to, V2i dst) {
      RectI tmp = {0, 0, k.src.w(), k.src.h()};
      EXPECT_EQ(from, copies == 0 ? gpu::kNoLayer : 0u);
      EXPECT_EQ(to, copies == 0 ? 0u : gpu::kNoLayer);
      EXPECT_EQ(src, copies == 0 ? k.src : tmp);
      EXPECT_EQ((RectI{dst.x, dst.y, dst.x + src.w(), dst.y + src.h()}), copies == 0 ? tmp : k.dst);
      ++copies;
    };
    gpu::metal_detail::encode_move(k.move, size, scratch, copy);
    EXPECT_EQ(copies, 2);
  }
}

TEST(gpu_move_plan_refused_metal_scratch) {
  constexpr i32 W = 15, H = 12;
  RectI r = {2, 1, W - 1, H - 2};
  const V2i shifts[] = {{0, -2}, {0, 3}, {4, 0}, {-4, 0}, {2, -3}, {-2, 3}};
  for (V2i d : shifts) {
    i32 canvas[H][W], expected[H][W];
    for (i32 y = 0; y < H; ++y)
      for (i32 x = 0; x < W; ++x) canvas[y][x] = expected[y][x] = y * W + x;
    // Independent full redraw; only the exposed pixels have draw commands after the move.
    for (i32 y = r.y0; y < r.y1; ++y)
      for (i32 x = r.x0; x < r.x1; ++x) expected[y][x] = (y - d.y) * W + x - d.x;
    u32 refusals = 0;
    auto refuse = [&](i32, i32) {
      ++refusals;
      return gpu::kNoLayer;
    };
    auto copy = [&](u32 from, RectI src, u32 to, V2i dst) {
      RectI out = {dst.x, dst.y, dst.x + src.w(), dst.y + src.h()};
      REQUIRE(from == gpu::kNoLayer && to == gpu::kNoLayer && !overlaps(src, out));
      REQUIRE(intersect(src, r) == src && intersect(out, r) == out);
      for (i32 y = 0; y < src.h(); ++y)
        memcpy(&canvas[dst.y + y][dst.x], &canvas[src.y0 + y][src.x0], (usize)src.w() * sizeof(i32));
    };
    gpu::metal_detail::encode_move({r, d}, {W, H}, refuse, copy);
    for (i32 y = r.y0; y < r.y1; ++y)
      for (i32 x = r.x0; x < r.x1; ++x)
        if (x - d.x < r.x0 || x - d.x >= r.x1 || y - d.y < r.y0 || y - d.y >= r.y1)
          canvas[y][x] = expected[y][x];
    EXPECT_EQ(refusals, 1);
    EXPECTF(!memcmp(canvas, expected, sizeof canvas), "scratch refused, shift (%d, %d)", d.x, d.y);
  }
}
#if IW_OS_WINDOWS
TEST(gpu_moves_pixels_d3d11) {
  for (i32 adapter = -2;; adapter++) {  // WARP, then every adapter
    if (adapter == -1) continue;
    String err;
    gpu::D3D11Device* device =
        gpu::d3d11_create_device({.debug = false, .warp = adapter == -2, .adapter = adapter < 0 ? -1 : adapter}, &err);
    gpu::Backend* b = device ? gpu::create_d3d11_backend(device, nullptr, &err) : nullptr;
    if (!b) break;
    if (adapter >= 0 && find(b->device(), Str("Basic Render")) >= 0) {
      heap_delete(b);
      continue;
    }
    EXPECT(b->moves_pixels() == (adapter == -2));
    check_moves(b);  // hardware adapters too: the same copies, never asked for by paint
  }
}
#endif

// ---------------------------------------------------------------------------------------------
// Transforms

// Rotation by deg degrees (clockwise on screen: y points down) and scale s around c, then a move by d.
gfx::Xform rotation(V2 c, f32 deg, f32 s = 1, V2 d = {}) {
  f32 r = deg * (3.14159265f / 180.0f), cs = cosf(r) * s, sn = sinf(r) * s;
  return {cs, sn, -sn, cs, c.x + d.x - (cs * c.x - sn * c.y), c.y + d.y - (sn * c.x + cs * c.y)};
}

// Rects keep their exact shape under transforms: a rect drawn turned, mirrored or scaled matches
// the rect drawn untransformed where the transform puts it, radii and border width included.
TEST(transform_rects_match_untransformed) {
  constexpr i32 W = 48, H = 40;
  struct Case {
    const char* name;
    gfx::Xform m;
    Rect local, device;
    f32 radius[4], device_radius[4];
    f32 border, device_border;
  };
  V2 c = {22.25f, 19.5f};
  const Case cases[] = {
      {"quarter turn", rotation(c, 90), {10.25f, 14.5f, 34.25f, 24.5f}, {17.25f, 7.5f, 27.25f, 31.5f}, {1, 2, 3, 4},
       {4, 1, 2, 3}, 1.5f, 1.5f},
      {"half turn", rotation(c, 180), {10.25f, 14.5f, 34.25f, 24.5f}, {10.25f, 14.5f, 34.25f, 24.5f}, {1, 2, 3, 4},
       {3, 4, 1, 2}, 1.5f, 1.5f},
      {"mirror", {-1, 0, 0, 1, 48, 0}, {10.25f, 14.5f, 34.25f, 24.5f}, {13.75f, 14.5f, 37.75f, 24.5f}, {1, 2, 3, 4},
       {2, 1, 4, 3}, 1.5f, 1.5f},
      {"scale 2", {2, 0, 0, 2, 3, 2}, {4.5f, 3.25f, 14.5f, 12.25f}, {12, 8.5f, 32, 26.5f}, {2, 2, 2, 2}, {4, 4, 4, 4}, 1, 2},
      {"scale 2 by 1", {2, 0, 0, 1, 0, 0}, {5, 6.5f, 15.5f, 20}, {10, 6.5f, 31, 20}, {0, 0, 0, 0}, {0, 0, 0, 0}, 0, 0},
  };
  Canvas a(W, H, true), b(W, H, true);
  for (const Case& k : cases) {
    auto draw = [&](Canvas& canvas, Rect r, const f32 (&radius)[4], f32 border, const gfx::Xform* m) {
      DrawList dl;
      dl.reset();
      dl.clear = rgb(0x101010);
      if (m) dl.clip = dl.add_transform(*m);
      gpu::Quad& q = dl.rect(r, rgba(0x3366CCE0));
      for (u32 i = 0; i < 4; i++) q.radius[i] = gpu::fx(radius[i]);
      q.border = gpu::fx(border);
      q.border_color = rgb(0xF0A030);
      canvas.render(dl);
    };
    draw(a, k.local, k.radius, k.border, &k.m);
    draw(b, k.device, k.device_radius, k.device_border, nullptr);
    Diff d = compare(a, b, 1);
    EXPECTF(d.over == 0, "%s: %u pixels differ by more than 1, worst %u at (%d, %d)", k.name, d.over, d.worst, d.x, d.y);
  }
}

// Pixel centers 0.1 px inside the edge of a square turned by 45 degrees get 60% coverage.
TEST(transform_turned_square_coverage) {
  Canvas c(64, 64, true);
  DrawList dl;
  dl.reset();
  dl.clip = dl.add_transform(rotation({32, 32}, 45));
  dl.rect({22, 22, 42, 42}, rgb(0xFFFFFF));
  c.render(dl);
  // The diamond |dx| + |dy| <= 10 sqrt(2) around (32, 32): the center of pixel (45, 32) is
  // (13.5 + 0.5) / sqrt(2) - 10 = -0.1005 px from its edge, 0.6005 * 255 = 153.1.
  EXPECT_EQ(c.at(45, 32), rgb(0x999999));
  EXPECT_EQ(c.at(32, 18), rgb(0x999999));
  EXPECT_EQ(c.at(32, 17), rgb(0x000000));
  EXPECT_EQ(c.at(32, 32), rgb(0xFFFFFF));
  EXPECT_EQ(c.at(22, 22), rgb(0x000000));  // a corner before the turn
}

// Quarter and half turns at whole pixels put every pixel center on a texel center: glyphs and
// images come out as exact turned copies, edges included (half a texel of the zero ring around
// the glyph, a pixel of antialiasing around the image, both empty).
TEST(transform_textured_exact_turns) {
  Canvas c(32, 24, true);
  u8 atlas[8 * 6] = {};  // a 6 x 4 glyph inside a zero ring, as the glyph atlas keeps them
  for (i32 y = 0; y < 4; y++)
    for (i32 x = 0; x < 6; x++) atlas[(y + 1) * 8 + x + 1] = (u8)(30 * y + 20 * x + 15);
  gpu::Texture gray = c.backend->texture_create(8, 6, gpu::TexFormat::R8);
  c.backend->texture_update(gray, {0, 0, 8, 6}, atlas, 8);
  u8 rgba[2 * 4 * 4];  // a 2 x 4 opaque image
  for (i32 v = 0; v < 4; v++)
    for (i32 u = 0; u < 2; u++) {
      u8* p = &rgba[(v * 2 + u) * 4];
      p[0] = (u8)(40 + 60 * u);
      p[1] = (u8)(30 + 50 * v);
      p[2] = 200;
      p[3] = 255;
    }
  gpu::Texture image = c.backend->texture_create(2, 4, gpu::TexFormat::RGBA8);
  c.backend->texture_update(image, {0, 0, 2, 4}, rgba, 2);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x000000);
  dl.clip = dl.add_transform(rotation({7, 6}, 180));
  dl.glyph({4, 4, 10, 8}, {1, 1, 7, 5}, rgb(0xFFFFFF), gray);
  dl.clip = dl.add_transform(rotation({21, 6}, 90));
  dl.image({20, 4, 22, 8}, {0, 0, 2, 4}, image);
  c.render(dl);
  for (i32 y = 0; y < 24; y++) {
    for (i32 x = 0; x < 32; x++) {
      Color want = rgb(0x000000);
      if (x >= 4 && x < 10 && y >= 4 && y < 8) {  // half turn: pixel (4 + i, 4 + j) shows glyph texel (5 - i, 3 - j)
        u8 v = atlas[(3 - (y - 4) + 1) * 8 + (5 - (x - 4)) + 1];
        want = {v, v, v, 255};
      } else if (x >= 19 && x < 23 && y >= 5 && y < 7) {  // quarter turn: (19 + i, 5 + j) shows texel (j, 3 - i)
        const u8* p = &rgba[((3 - (x - 19)) * 2 + (y - 5)) * 4];
        want = {p[0], p[1], p[2], 255};
      }
      EXPECTF(c.at(x, y) == want, "pixel (%d, %d): %02x%02x%02x%02x, want %02x%02x%02x%02x", x, y, c.at(x, y).r,
              c.at(x, y).g, c.at(x, y).b, c.at(x, y).a, want.r, want.g, want.b, want.a);
    }
  }
}

// Clips stay axis-aligned rects in device px: a turned quad covering the clip rect fills exactly
// the pixels whose centers are inside it.
TEST(transform_clip_stays_axis_aligned) {
  Canvas c(48, 48, true);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x000000);
  dl.clip = dl.add_clip({8, 8, 30.5f, 40});
  dl.clip = dl.add_transform(rotation({24, 24}, 30));  // keeps the clip
  EXPECT(dl.clips[dl.clip].rect == (Rect{8, 8, 30.5f, 40}));
  dl.rect({-6, -6, 54, 54}, rgb(0xFFFFFF));
  c.render(dl);
  for (i32 y = 0; y < 48; y++)
    for (i32 x = 0; x < 48; x++) {
      bool inside = x >= 8 && x < 30 && y >= 8 && y < 40;
      EXPECTF(c.at(x, y) == (inside ? rgb(0xFFFFFF) : rgb(0x000000)), "pixel (%d, %d)", x, y);
    }
  // A clip added under a transform keeps the transform.
  u16 inner = dl.add_clip({10, 10, 20, 20}, 3);
  EXPECT(dl.clips[inner].transform.a == dl.clips[dl.clip].transform.a && dl.clips[inner].radius[2] == 3);
}

// A transform without area (scale 0, as zoom animations start) draws nothing.
TEST(transform_singular_draws_nothing) {
  Canvas c(32, 32, true);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x123456);
  dl.clip = dl.add_transform({0, 0, 0, 1, 16, 0});
  dl.rounded({4, 4, 28, 28}, rgb(0xFFFFFF), 4);
  dl.shadow({4, 4, 28, 28}, 4, {0, 2}, 6, 0, rgb(0xFFFFFF));
  c.render(dl);
  for (i32 y = 0; y < 32; y++)
    for (i32 x = 0; x < 32; x++) EXPECTF(c.at(x, y) == rgb(0x123456), "pixel (%d, %d)", x, y);
  EXPECT(gpu::quad_bounds(dl.quads[0], dl.clips[dl.clip]).empty());
}

// quad_bounds covers every pixel a quad changes, for every kind, clip and transform (paint code
// damages and culls with it).
TEST(quad_bounds_contain_drawn_pixels) {
  constexpr i32 W = 64, H = 48;
  Canvas c(W, H, true);
  Canvas* one[] = {&c};
  Scene scene;
  scene.init(Slice<Canvas* const>(one, 1), 21);
  u32 failures = 0;
  for (u32 trial = 0; trial < 300 && failures < 3; trial++) {
    DrawList dl;
    scene.build(dl, W, H);
    for (u32 b = 0; b < dl.batches.len; b++) {
      u32 end = b + 1 < dl.batches.len ? dl.batches[b + 1].first : dl.quads.len;
      for (u32 i = dl.batches[b].first; i < end; i++) {
        const gpu::Quad& q = dl.quads[i];
        DrawList alone;
        alone.reset();
        alone.clear = rgba(0x00000000);
        alone.clips.clear();
        alone.clips.append(dl.clips.data, dl.clips.len);
        alone.gradients.append(dl.gradients.data, dl.gradients.len);
        alone.transforms = dl.transforms;
        alone.batches[0] = {0, dl.batches[b].gray, dl.batches[b].image, dl.batches[b].needs};
        alone.quads.push(q);
        c.render(alone);
        RectI cover = rect_cover(gpu::quad_bounds(q, dl.clips[q.clip]));
        for (i32 y = 0; y < H && failures < 3; y++)
          for (i32 x = 0; x < W; x++) {
            if (c.at(x, y) == rgba(0x00000000)) continue;
            if (x >= cover.x0 && x < cover.x1 && y >= cover.y0 && y < cover.y1) continue;
            failures++;
            test::fail(__FILE__, __LINE__, "trial %u quad %u (kind %u): pixel (%d, %d) outside its bounds [%d %d %d %d]",
                       trial, i, q.kind, x, y, cover.x0, cover.y0, cover.x1, cover.y1);
            dump(dl);
            break;
          }
      }
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Box shadows against an independent numeric reference

// A rounded box: center, half size, corner radii (tl, tr, br, bl), each at most min(bx, by).
struct RoundBox {
  f64 cx, cy, bx, by;
  f64 r[4];
};

f64 sd_round_box(const RoundBox& b, f64 px, f64 py) {
  f64 x = px - b.cx, y = py - b.cy;
  f64 rad = x < 0 ? (y < 0 ? b.r[0] : b.r[3]) : (y < 0 ? b.r[1] : b.r[2]);
  f64 qx = fabs(x) - b.bx + rad, qy = fabs(y) - b.by + rad;
  return fmin(fmax(qx, qy), 0.0) + sqrt(fmax(qx, 0.0) * fmax(qx, 0.0) + fmax(qy, 0.0) * fmax(qy, 0.0)) - rad;
}

// The CSS spread rule for shadow corners (Backgrounds 3, 7.1.1), written from the spec.
f64 css_spread_radius(f64 r, f64 spread) {
  if (spread <= 0) return fmax(r + spread, 0.0);
  if (r >= spread) return r + spread;
  f64 t = r / spread - 1;
  return r + spread * (1 + t * t * t);
}

// The box convolved with a Gaussian of standard deviation sigma, at p: exact across each row (the
// normal distribution through the C library's erf, in double), composite Simpson down the rows
// within 8 sigma of p, split where the corner arcs start (the integrand has kinks there).
f64 blurred_reference(const RoundBox& b, f64 px, f64 py, f64 sigma) {
  f64 cuts[8];
  u32 n = 0;
  f64 lo = fmax(-b.by, py - b.cy - 8 * sigma), hi = fmin(b.by, py - b.cy + 8 * sigma);
  if (!(hi > lo)) return 0;
  cuts[n++] = lo;
  cuts[n++] = hi;
  for (u32 i = 0; i < 4; i++) {
    f64 t = (i < 2 ? -1 : 1) * (b.by - b.r[i]);
    if (t > lo && t < hi) cuts[n++] = t;
  }
  for (u32 i = 1; i < n; i++)
    for (u32 j = i; j > 0 && cuts[j - 1] > cuts[j]; j--) swap(cuts[j - 1], cuts[j]);
  const f64 k = 1 / (sigma * 1.4142135623730951);
  f64 total = 0;
  for (u32 s = 0; s + 1 < n; s++) {
    constexpr u32 kPanels = 64;
    f64 a = cuts[s], h = (cuts[s + 1] - a) / kPanels, sum = 0;
    if (!(h > 0)) continue;
    for (u32 i = 0; i <= kPanels; i++) {
      f64 t = a + h * i;  // the row, from the center
      auto extent = [&](f64 rad) {
        f64 d = b.by - rad - fabs(t);
        return d >= 0 ? b.bx : b.bx - rad + sqrt(fmax(rad * rad - d * d, 0.0));
      };
      f64 left = extent(t < 0 ? b.r[0] : b.r[3]), right = extent(t < 0 ? b.r[1] : b.r[2]);
      f64 x = px - b.cx, dy = py - b.cy - t;
      f64 across = 0.5 * (erf((x + left) * k) - erf((x - right) * k));
      sum += (i == 0 || i == kPanels ? 1 : (i % 2 ? 4 : 2)) * across * exp(-dy * dy / (2 * sigma * sigma));
    }
    total += sum * h / 3;
  }
  return total / (sigma * 2.5066282746310002);
}

// Box shadows against the exact Gaussian convolution of the CSS shadow shape (blurred_reference),
// white on black so a pixel is the shadow's coverage. Pixels within half a pixel of the box edge,
// where the antialiased cut-out mixes in, are left out; the box interior (outer shadows) and the
// outside (inset ones) must stay exactly black.
TEST(shadow_matches_numeric_reference) {
  struct Case {
    Rect box;
    f32 radius[4];
    V2 offset;
    f32 blur, spread;
    bool inset;
  };
  const Case cases[] = {
      {{21, 22, 51, 42}, {0, 0, 0, 0}, {0, 0}, 6, 0, false},          // sharp box
      {{21, 22, 51, 42}, {6, 6, 6, 6}, {2, 3}, 6, 0, false},          // rounded, moved
      {{26, 22, 46, 42}, {10, 10, 10, 10}, {0, 0}, 4, 2, false},      // a circle, spread
      {{16, 27, 56, 37}, {0, 8, 2, 5}, {-3, 1}, 10, -2, false},        // mixed corners, negative spread
      {{24, 24, 48, 40}, {2, 2, 2, 2}, {0, 2}, 2, 4, false},           // spread past the radius: CSS's cubic rule
      {{21, 22, 51, 42}, {6, 6, 6, 6}, {0, 4}, 24, 0, false},         // sigma 12, larger than the box
      {{30, 28, 42, 36}, {3, 3, 3, 3}, {1, 1}, 1, 0, false},           // sigma 0.5
      {{21, 22, 51, 42}, {6, 6, 6, 6}, {0, 0}, 0, 3, false},           // a ring: no blur
      {{16, 17, 56, 47}, {8, 8, 8, 8}, {0, 2}, 6, 0, true},            // inset
      {{16, 17, 56, 47}, {0, 12, 4, 6}, {2, -2}, 10, 3, true},         // inset, mixed corners, spread
      {{16, 17, 56, 47}, {4, 4, 4, 4}, {0, 0}, 0, 2, true},            // inset ring
      {{21, 17, 51, 47}, {15, 15, 15, 15}, {0, 0}, 16, -3, true},      // inset, the hole grows: cubic rule
      {{20.3f, 17.6f, 51.7f, 40.1f}, {5.5f, 5.5f, 5.5f, 5.5f}, {1.25f, 2.5f}, 7, 1.5f, false},  // fractional
      // Corners small next to the blur (fewer samples along their rows): the compiler's shadows on
      // rounded boxes.
      {{21, 12, 51, 32}, {6, 6, 6, 6}, {0, 20}, 25, -5, false},     // shadow-xl, rounded-md: radius 1, sigma 12.5
      {{16, 12, 56, 37}, {8, 8, 8, 8}, {0, 10}, 15, -3, false},     // shadow-lg, rounded-lg: radius 5, sigma 7.5
      {{21, 22, 51, 42}, {12, 12, 12, 12}, {0, 4}, 6, -1, false},   // shadow-md, rounded-xl: radius 11, sigma 3
      {{21, 22, 51, 42}, {4, 4, 4, 4}, {0, 0}, 20, 0, false},       // radius 4, sigma 10
      {{21, 22, 51, 42}, {2, 2, 2, 2}, {0, 0}, 8, 0, false},        // radius 2, sigma 4
      {{21, 22, 51, 42}, {3, 1, 6, 0}, {1, 1}, 12, 0, false},       // mixed small corners, sigma 6
      {{16, 17, 56, 47}, {6, 6, 6, 6}, {0, 2}, 30, 0, true},        // inset, radius 6, sigma 15
  };
  constexpr i32 W = 72, H = 64;
  Canvas c(W, H, true);
  f64 worst = 0;
  for (u32 ci = 0; ci < IW_COUNT(cases); ci++) {
    const Case& k = cases[ci];
    DrawList dl;
    dl.reset();
    dl.clear = rgb(0x000000);
    const gpu::Quad& q = dl.shadow(k.box, circular_radii(k.radius), k.offset, k.blur, k.spread, rgb(0xFFFFFF), k.inset);
    c.render(dl);
    // The quad's values (fixed point), the box, and the shape that casts the shadow.
    f64 ox = gpu::from_sfx(q.u0), oy = gpu::from_sfx(q.v0), spread = gpu::from_sfx(q.u1), sigma = q.softness / 32.0;
    RoundBox box = {(q.x0 + q.x1) * 0.5, (q.y0 + q.y1) * 0.5, (q.x1 - q.x0) * 0.5, (q.y1 - q.y0) * 0.5, {}};
    f64 grow = k.inset ? -spread : spread;
    RoundBox shape = {box.cx + ox, box.cy + oy, box.bx + grow, box.by + grow, {}};
    for (u32 i = 0; i < 4; i++) {
      box.r[i] = fmin(q.radius[i] / 16.0, fmin(box.bx, box.by));
      shape.r[i] = fmin(css_spread_radius(q.radius[i] / 16.0, grow), fmin(shape.bx, shape.by));
    }
    f64 case_worst = 0;
    for (i32 y = 0; y < H; y++) {
      for (i32 x = 0; x < W; x++) {
        f64 px = x + 0.5, py = y + 0.5;
        f64 edge = sd_round_box(box, px, py);
        if (fabs(edge) < 0.5) continue;
        f64 v = 0;
        if (k.inset ? edge < 0 : edge > 0) {
          if (shape.bx > 0 && shape.by > 0)
            v = sigma >= 0.25 ? blurred_reference(shape, px, py, sigma)
                              : fmin(fmax(0.5 - sd_round_box(shape, px, py), 0.0), 1.0);
          if (k.inset) v = 1 - v;
        }
        f64 err = fabs(c.at(x, y).r - v * 255);
        case_worst = fmax(case_worst, err);
        if (err > 2.5) {
          test::fail(__FILE__, __LINE__, "case %u: pixel (%d, %d) is %u, the exact shadow %.2f", ci, x, y, c.at(x, y).r,
                     v * 255);
          y = H;
          break;
        }
      }
    }
    worst = fmax(worst, case_worst);
    if (test::verbose()) printf("  shadow case %2u: worst error %.2f levels of 255\n", ci, case_worst);
  }
  if (test::verbose()) printf("  shadows vs the exact Gaussian: worst error %.2f levels of 255\n", worst);
}

// A ring (ring-2: box-shadow 0 0 0 2px) is the band between the box and the box grown by 2 px: the
// same pixels as a transparent rect of the grown box with a 2 px border.
TEST(shadow_ring_matches_border) {
  Canvas a(48, 40, true), b(48, 40, true);
  Rect box = {10.5f, 8.25f, 37.5f, 30.25f};
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x202020);
  dl.shadow(box, 6, {0, 0}, 0, 2, rgb(0x3B82F6));
  a.render(dl);
  dl.reset();
  dl.clear = rgb(0x202020);
  gpu::Quad& q = dl.rounded(inset(box, -2), rgba(0x00000000), 8);
  q.border = gpu::fx(2);
  q.border_color = rgb(0x3B82F6);
  b.render(dl);
  Diff d = compare(a, b, 1);
  EXPECTF(d.over == 0, "%u pixels differ by more than 1, worst %u at (%d, %d)", d.over, d.worst, d.x, d.y);
}

// Under an opaque element the cut-out shrinks by a device px: a black ring around a black box at
// fractional coordinates, turned or not, leaves no lighter seam where the box's antialiased edge
// meets the ring (the exact cut-out lets a quarter of the white page through there).
TEST(shadow_opaque_cutout_has_no_seam) {
  constexpr i32 W = 48, H = 40;
  Canvas c(W, H);
  struct Case {
    gfx::Xform m, inverse;
  };
  const Case cases[] = {{{1, 0, 0, 1, 0, 0}, {1, 0, 0, 1, 0, 0}}, {rotation({24, 20}, 30), rotation({24, 20}, -30)},
                        {rotation({24, 20}, 0, 0.6f), rotation({24, 20}, 0, 1 / 0.6f)}};
  for (const Case& k : cases) {
    DrawList dl;
    dl.reset();
    dl.clear = rgb(0xFFFFFF);
    dl.clip = dl.add_transform(k.m);
    Rect box = {12.3f, 10.6f, 35.7f, 29.2f};
    dl.shadow(box, 5, {0, 0}, 0, 3, rgb(0x000000), false, true);
    dl.rounded(box, rgb(0x000000), 5);
    c.render(dl);
    RoundBox ring = {24, 19.9, 11.7 + 3, 9.3 + 3, {8, 8, 8, 8}};
    u32 worst = 0;
    for (i32 y = 0; y < H; y++) {
      for (i32 x = 0; x < W; x++) {
        V2 l = gfx::apply(k.inverse, {(f32)x + 0.5f, (f32)y + 0.5f});
        f64 scale = sqrt(fabs(k.m.a * k.m.d - k.m.b * k.m.c));
        if (sd_round_box(ring, l.x, l.y) * scale < -0.75) worst = max(worst, (u32)c.at(x, y).r);
      }
    }
    EXPECTF(worst <= 1, "transform [%g %g %g %g]: a pixel inside the ring is %u, not black", (f64)k.m.a, (f64)k.m.b,
            (f64)k.m.c, (f64)k.m.d, worst);
  }
}

// Shadows live in the quad's space: a turned or scaled shadow matches the shadow of the box the
// transform makes (offset, radii, blur and spread transformed along).
TEST(shadow_under_transform) {
  struct Case {
    const char* name;
    gfx::Xform m;
    Rect box, device_box;
    f32 radius[4], device_radius[4];
    V2 offset, device_offset;
    f32 blur, device_blur, spread, device_spread;
    bool inset;
  };
  const Case cases[] = {
      {"quarter turn", rotation({24, 20}, 90), {14, 14, 34, 26}, {18, 10, 30, 30}, {2, 4, 6, 8}, {8, 2, 4, 6}, {3, 1},
       {-1, 3}, 6, 6, 1, 1, false},
      {"quarter turn, inset", rotation({24, 20}, 90), {10, 12, 38, 28}, {16, 6, 32, 34}, {2, 4, 6, 8}, {8, 2, 4, 6},
       {3, 1}, {-1, 3}, 6, 6, 1, 1, true},
      {"scale 2", {2, 0, 0, 2, 0, 0}, {6, 5, 18, 15}, {12, 10, 36, 30}, {3, 3, 3, 3}, {6, 6, 6, 6}, {1, 2}, {2, 4}, 4, 8,
       0.5f, 1, false},
  };
  Canvas a(48, 40, true), b(48, 40, true);
  for (const Case& k : cases) {
    DrawList dl;
    dl.reset();
    dl.clear = rgb(0xF0F0F0);
    dl.clip = dl.add_transform(k.m);
    dl.shadow(k.box, circular_radii(k.radius), k.offset, k.blur, k.spread, rgba(0x102040C0), k.inset);
    a.render(dl);
    dl.reset();
    dl.clear = rgb(0xF0F0F0);
    dl.shadow(k.device_box, circular_radii(k.device_radius), k.device_offset, k.device_blur, k.device_spread, rgba(0x102040C0), k.inset);
    b.render(dl);
    Diff d = compare(a, b, 2);
    EXPECTF(d.over == 0, "%s: %u pixels differ by more than 2, worst %u at (%d, %d)", k.name, d.over, d.worst, d.x, d.y);
  }
}

// ---------------------------------------------------------------------------------------------
// Box shadows against a browser

// tests/data/shadows.png: tests/data/shadows.html as Edge renders it (tools/edge_reference.ps1,
// Skia on the CPU). The elements below are that page's, painted the way CSS paints them: outer
// shadow, background, inset shadow, with transforms around the box center (transform-origin 50%).
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"  // Apple clang 17 embeds bytes past 127 as negative values
const u8 kEdgeShadows[] = {
#embed "data/shadows.png"
};
#pragma clang diagnostic pop

struct HtmlBox {
  const char* name;
  Rect box;
  f32 radius[4];
  Color background;  // alpha 0: transparent
  V2 offset;
  f32 blur, spread;
  Color shadow;
  bool inset = false;
  f32 rotate = 0, scale = 1;
};

// The page drawn with the CPU rasterizer matches Edge: blur (sigma = blur / 2), offsets, spread
// and its corner radii, the cut-out under the element (exact under a transparent one, a pixel in
// under an opaque one, as Chrome does), inset shadows, and shadows under rotation and scale. The
// shadows' own pixels hold within a few levels; pixels near hard edges, which Skia antialiases its
// own way, get a looser bound. Shadow geometry stays on whole device px except under the rotation:
// Skia's blurred rounded rects (nine-patches) land on whole pixels, ours where they are.
TEST(shadow_matches_edge) {
  const HtmlBox boxes[] = {
      {"card", {30, 30, 150, 100}, {12, 12, 12, 12}, rgb(0xFFFFFF), {0, 6}, 12, -2, rgba(0x00000080)},
      {"transparent box", {190, 30, 290, 100}, {8, 8, 8, 8}, rgba(0), {0, 8}, 20, 0, rgba(0x1E3CC899)},
      {"ring", {340, 40, 440, 90}, {6, 6, 6, 6}, rgb(0xE5E7EB), {0, 0}, 0, 3, rgb(0x3B82F6)},
      {"inset", {30, 150, 170, 230}, {16, 16, 16, 16}, rgb(0xF3F4F6), {0, 4}, 12, 0, rgba(0x00000073), true},
      {"spread past the radius", {220, 160, 280, 200}, {2, 2, 2, 2}, rgb(0xFFFFFF), {0, 0}, 6, 10, rgba(0xDC262680)},
      {"mixed corners", {340, 150, 440, 230}, {0, 24, 8, 30}, rgb(0xFFFFFF), {-6, 10}, 16, 2, rgba(0x00000066)},
      {"rotated", {60, 270, 160, 320}, {10, 10, 10, 10}, rgb(0x10B981), {0, 6}, 10, 0, rgba(0x00000080), false, 20},
      {"scaled", {220, 270, 320, 320}, {10, 10, 10, 10}, rgb(0x6366F1), {0, 5}, 10, 0, rgba(0x00000080), false, 0, 0.8f},
      {"large blur", {350, 270, 430, 320}, {8, 8, 8, 8}, rgb(0xFFFFFF), {0, 20}, 40, -10, rgba(0x000000B3)},
  };
  codec::Image ref;
  REQUIRE(codec::png_decode(Slice<const u8>(kEdgeShadows, sizeof kEdgeShadows), &ref) == codec::PngError::None);
  REQUIRE(ref.w == 480 && ref.h == 400);
  Canvas c(ref.w, ref.h);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0xFFFFFF);
  Rect reach[IW_COUNT(boxes)];
  for (u32 i = 0; i < IW_COUNT(boxes); i++) {
    const HtmlBox& b = boxes[i];
    V2 center = {(b.box.x0 + b.box.x1) * 0.5f, (b.box.y0 + b.box.y1) * 0.5f};
    dl.clip = b.rotate != 0 || b.scale != 1 ? dl.add_transform(rotation(center, b.rotate, b.scale)) : 0;
    bool opaque = b.background.a == 255;
    if (!b.inset) reach[i] = gpu::quad_bounds(dl.shadow(b.box, circular_radii(b.radius), b.offset, b.blur, b.spread, b.shadow, false, opaque), dl.clips[dl.clip]);
    if (b.background.a) {
      gpu::Quad& q = dl.rect(b.box, b.background);
      for (u32 k = 0; k < 4; k++) q.radius[k] = gpu::fx(b.radius[k]);
      if (b.inset) reach[i] = gpu::quad_bounds(q, dl.clips[dl.clip]);
    }
    if (b.inset) dl.shadow(b.box, circular_radii(b.radius), b.offset, b.blur, b.spread, b.shadow, true);
  }
  c.render(dl);

  // The pixels each element's shadow reaches.
  auto each_pixel = [&](u32 i, auto&& f) {
    RectI r = {max((i32)floorf(reach[i].x0), 0), max((i32)floorf(reach[i].y0), 0), min((i32)ceilf(reach[i].x1), ref.w),
               min((i32)ceilf(reach[i].y1), ref.h)};
    for (i32 y = r.y0; y < r.y1; y++)
      for (i32 x = r.x0; x < r.x1; x++) f(x, y);
  };
  auto diff = [&](i32 x, i32 y) {
    const u8* p = &ref.rgba[(u32)((y * ref.w + x) * 4)];
    Color q = c.at(x, y);
    return (u32)max(max(abs((i32)p[0] - q.r), abs((i32)p[1] - q.g)), abs((i32)p[2] - q.b));
  };
  // Pixels within a device px of a hard edge (an element's outline, a ring's outer edge), whose
  // antialiasing is Skia's own.
  Array<u8> near_edge;
  near_edge.resize((u32)(ref.w * ref.h));
  memset(near_edge.data, 0, near_edge.len);
  for (u32 i = 0; i < IW_COUNT(boxes); i++) {
    const HtmlBox& b = boxes[i];
    RoundBox box = {(b.box.x0 + b.box.x1) * 0.5, (b.box.y0 + b.box.y1) * 0.5, (b.box.x1 - b.box.x0) * 0.5,
                    (b.box.y1 - b.box.y0) * 0.5, {b.radius[0], b.radius[1], b.radius[2], b.radius[3]}};
    RoundBox ring = {box.cx, box.cy, box.bx + b.spread, box.by + b.spread, {}};
    for (u32 k = 0; k < 4; k++) ring.r[k] = css_spread_radius(b.radius[k], b.spread);
    f64 turn = b.rotate * (3.141592653589793 / 180), cs = cos(turn), sn = sin(turn);
    each_pixel(i, [&](i32 x, i32 y) {
      // The pixel center in the element's own space (before its transform).
      f64 dx = x + 0.5 - box.cx, dy = y + 0.5 - box.cy;
      f64 lx = box.cx + (cs * dx + sn * dy) / b.scale, ly = box.cy + (cs * dy - sn * dx) / b.scale;
      f64 d = fabs(sd_round_box(box, lx, ly));
      if (b.blur == 0) d = fmin(d, fabs(sd_round_box(ring, lx, ly)));
      if (d * b.scale < 1) near_edge[(u32)(y * ref.w + x)] = 1;
    });
  }

  struct Stats {
    u32 worst = 0, over = 0, n = 0;
    f64 sum = 0;
    i32 x = 0, y = 0;
    void add(u32 d, u32 tolerance, i32 px, i32 py) {
      n++;
      sum += d;
      if (d > tolerance) over++;
      if (d > worst) {
        worst = d;
        x = px;
        y = py;
      }
    }
    f64 mean() const { return n ? sum / n : 0.0; }
  };
  // Skia blurs large sigmas with three box blurs (a few levels off a Gaussian) and flattens corner
  // arcs into curves it rasterizes with its own coverage (up to 55 levels off the exact arcs ours
  // follow, on the corner pixels of a ring).
  constexpr u32 kShadowTolerance = 5, kEdgeTolerance = 64;
  constexpr f64 kEdgeMean = 6;
  for (u32 i = 0; i < IW_COUNT(boxes); i++) {
    Stats shadow, edge;
    each_pixel(i, [&](i32 x, i32 y) {
      if (near_edge[(u32)(y * ref.w + x)]) edge.add(diff(x, y), kEdgeTolerance, x, y);
      else shadow.add(diff(x, y), kShadowTolerance, x, y);
    });
    const char* name = boxes[i].name;
    if (test::verbose())
      printf("  %-22s shadow: worst %2u at (%3d, %3d), mean %.2f; edges: worst %2u at (%3d, %3d), mean %.2f\n", name,
             shadow.worst, shadow.x, shadow.y, shadow.mean(), edge.worst, edge.x, edge.y, edge.mean());
    EXPECTF(shadow.over == 0, "%s: %u shadow pixels differ by more than %u, worst %u at (%d, %d)", name, shadow.over,
            kShadowTolerance, shadow.worst, shadow.x, shadow.y);
    EXPECTF(edge.over == 0 && edge.mean() <= kEdgeMean, "%s: %u edge pixels differ by more than %u, worst %u at (%d, %d), "
            "mean %.2f", name, edge.over, kEdgeTolerance, edge.worst, edge.x, edge.y, edge.mean());
  }
  // Away from every element both are white.
  Stats outside;
  for (i32 y = 0; y < ref.h; y++) {
    for (i32 x = 0; x < ref.w; x++) {
      bool inside = false;
      for (const Rect& r : reach) inside = inside || (x + 1 > r.x0 && x < r.x1 && y + 1 > r.y0 && y < r.y1);
      if (!inside) outside.add(diff(x, y), 0, x, y);
    }
  }
  EXPECTF(outside.over == 0, "%u pixels away from the elements differ, worst %u at (%d, %d)", outside.over,
          outside.worst, outside.x, outside.y);
}

// ---------------------------------------------------------------------------------------------
// Dashed and dotted borders

// tests/data/borders.png: tests/data/borders.html as Edge renders it (tools/edge_reference.ps1).
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"  // Apple clang 17 embeds bytes past 127 as negative values
const u8 kEdgeBorders[] = {
#embed "data/borders.png"
};
#pragma clang diagnostic pop

// The page's boxes drawn with the CPU rasterizer against Edge. Square boxes, dashed and dotted per
// side, match pixel for pixel but for antialiasing. Rounded outlines are one dashed path in both,
// with the same dash and dot sizes, but Skia measures and phases the path its own way: dashes there
// sit up to a pixel or two from Edge's (up to 10% of the border's pixels then differ by more than
// half), so the bound is on that share: a solid border, or the pattern of a border twice as wide,
// puts 30 to 60% off.
TEST(border_patterns_match_edge) {
  struct Box {
    Rect r;
    f32 radius, width;
    gpu::BorderStyle style;
  };
  const Box boxes[] = {
      {{20, 20, 220, 120}, 8, 1, gpu::BorderDashed},    {{260, 20, 460, 120}, 12, 2, gpu::BorderDashed},
      {{20, 150, 220, 250}, 0, 1, gpu::BorderDashed},   {{260, 150, 460, 250}, 16, 4, gpu::BorderDashed},
      {{20, 280, 220, 380}, 12, 2, gpu::BorderDotted},  {{260, 280, 460, 380}, 16, 4, gpu::BorderDotted},
      {{20, 410, 220, 510}, 0, 1, gpu::BorderDotted},   {{260, 410, 460, 510}, 0, 3, gpu::BorderDashed},
  };
  codec::Image ref;
  REQUIRE(codec::png_decode(Slice<const u8>(kEdgeBorders, sizeof kEdgeBorders), &ref) == codec::PngError::None);
  REQUIRE(ref.w == 480 && ref.h == 530);
  Canvas c(ref.w, ref.h);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0xFFFFFF);
  for (const Box& b : boxes) {
    const f32 radii[4] = {b.radius, b.radius, b.radius, b.radius};
    dl.bordered(b.r, rgba(0), radii, b.width, rgb(0x000000), b.style);
  }
  c.render(dl);
  for (const Box& b : boxes) {
    // The border's pixels: centers inside its band.
    RoundBox box = {(b.r.x0 + b.r.x1) * 0.5, (b.r.y0 + b.r.y1) * 0.5, (b.r.x1 - b.r.x0) * 0.5, (b.r.y1 - b.r.y0) * 0.5,
                    {b.radius, b.radius, b.radius, b.radius}};
    u32 worst = 0, over = 0, n = 0;
    for (i32 y = (i32)b.r.y0 - 1; y < (i32)b.r.y1 + 1; y++) {
      for (i32 x = (i32)b.r.x0 - 1; x < (i32)b.r.x1 + 1; x++) {
        f64 d = sd_round_box(box, x + 0.5, y + 0.5);
        if (d > 0 || d < -b.width) continue;
        u32 off = (u32)abs((i32)ref.rgba[(u32)((y * ref.w + x) * 4)] - (i32)c.at(x, y).r);
        worst = max(worst, off);
        over += off > 128;
        n++;
      }
    }
    const char* style = b.style == gpu::BorderDashed ? "dashed" : "dotted";
    f64 share = (f64)over / n;
    if (test::verbose())
      printf("  %g px %s, radius %2g: worst %3u, %4.1f%% of %4u border pixels off by more than half\n", (f64)b.width,
             style, (f64)b.radius, worst, share * 100, n);
    if (b.radius == 0) {
      EXPECTF(worst <= 32, "%g px %s, square: worst %u", (f64)b.width, style, worst);
    } else {
      EXPECTF(share <= 0.15, "%g px %s, radius %g: %.1f%% of the border pixels off by more than half", (f64)b.width,
              style, (f64)b.radius, share * 100);
    }
  }
}
// ---------------------------------------------------------------------------------------------
// Linear gradients

// tests/data/gradients.png: tests/data/gradients.html as Edge renders it (tools/edge_reference.ps1).
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"  // Apple clang 17 embeds bytes past 127 as negative values
const u8 kEdgeGradients[] = {
#embed "data/gradients.png"
};
#pragma clang diagnostic pop

// The page's gradients drawn with the CPU rasterizer against Edge: angles (the gradient line
// through the center, as long as the box is along it), stop positions, transparent stops
// (premultiplied interpolation), hard stops, Oklab interpolation (stops in between). Pixels near
// the boxes' edges, which both antialias their own way, are left out.
TEST(gradients_match_edge) {
  struct Box {
    Rect r;
    f32 radius, angle;
    bool oklab;
    u32 n;
    gpu::GradientStop stops[5];
  };
  const Box boxes[] = {
      {{20, 20, 220, 80}, 8, 90, false, 2, {{0, rgb(0xEF4444)}, {1, rgb(0x3B82F6)}}},
      {{260, 20, 460, 80}, 0, 180, false, 3, {{0, rgb(0x10B981)}, {0.5f, rgb(0xF59E0B)}, {1, rgb(0x8B5CF6)}}},
      {{20, 100, 220, 160}, 0, 135, false, 2, {{0, rgba(0x00000000)}, {1, rgba(0x00000099)}}},
      {{260, 100, 460, 160}, 12, 90, true, 2, {{0, rgb(0xEF4444)}, {1, rgb(0x3B82F6)}}},
      {{20, 180, 220, 240}, 0, 45, false, 5,
       {{0, rgb(0xFFFFFF)}, {0.3f, rgb(0xFFFFFF)}, {0.3f, rgb(0x6366F1)}, {0.7f, rgb(0x6366F1)}, {0.7f, rgb(0xFFFFFF)}}},
      {{260, 180, 460, 240}, 0, 90, true, 3, {{0, rgb(0x6366F1)}, {0.5f, rgb(0xA855F7)}, {1, rgb(0xEC4899)}}},
      {{20, 260, 80, 410}, 0, 20, false, 2, {{0, rgb(0x0EA5E9)}, {1, rgb(0xF43F5E)}}},
      {{260, 260, 460, 320}, 0, 0, false, 2, {{0.2f, rgb(0xDC2626)}, {0.8f, rgb(0x2563EB)}}},
  };
  codec::Image ref;
  REQUIRE(codec::png_decode(Slice<const u8>(kEdgeGradients, sizeof kEdgeGradients), &ref) == codec::PngError::None);
  REQUIRE(ref.w == 480 && ref.h == 430);
  Canvas c(ref.w, ref.h);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0xFFFFFF);
  for (const Box& b : boxes) {
    u16 g = dl.linear_gradient(b.r, b.angle, Slice<const gpu::GradientStop>(b.stops, b.n),
                               b.oklab ? gpu::SpaceOklab : gpu::SpaceSrgb);
    dl.fill_gradient(dl.rounded(b.r, {}, b.radius), g);
  }
  c.render(dl);
  for (const Box& b : boxes) {
    RoundBox box = {(b.r.x0 + b.r.x1) * 0.5, (b.r.y0 + b.r.y1) * 0.5, (b.r.x1 - b.r.x0) * 0.5, (b.r.y1 - b.r.y0) * 0.5,
                    {b.radius, b.radius, b.radius, b.radius}};
    u32 worst = 0, n = 0;
    f64 sum = 0;
    i32 wx = 0, wy = 0;
    for (i32 y = (i32)b.r.y0; y < (i32)b.r.y1; y++) {
      for (i32 x = (i32)b.r.x0; x < (i32)b.r.x1; x++) {
        if (sd_round_box(box, x + 0.5, y + 0.5) > -1.5) continue;
        const u8* p = &ref.rgba[(u32)((y * ref.w + x) * 4)];
        Color q = c.at(x, y);
        u32 d = (u32)max(max(abs((i32)p[0] - q.r), abs((i32)p[1] - q.g)), abs((i32)p[2] - q.b));
        if (d > worst) {
          worst = d;
          wx = x;
          wy = y;
        }
        sum += d;
        n++;
      }
    }
    if (test::verbose())
      printf("  %3g deg, %u stops%s: worst %3u at (%3d, %3d), mean %.2f\n", (f64)b.angle, b.n, b.oklab ? ", oklab" : "",
             worst, wx, wy, sum / n);
    // Every space interpolates exactly (Oklab too); hard stops: antialiased here, not in Skia, so
    // the pixels on the edge are up to half off.
    bool hard = false;
    for (u32 i = 1; i < b.n; i++) hard = hard || b.stops[i].pos == b.stops[i - 1].pos;
    u32 limit = hard ? 128 : 2;
    EXPECTF(worst <= limit && sum / n < 1, "%g deg, %u stops: worst %u at (%d, %d), mean %.2f", (f64)b.angle, b.n, worst, wx,
            wy, sum / n);
  }
}
// A GPU backend (offscreen) against the CPU rasterizer: the same scenes must give the same pixels up
// to float precision and texture filtering. Takes ownership of b.
void check_parity(gpu::Backend* b, u64 seed, u32 trials = 200) {
  constexpr i32 W = 64, H = 48;
  // 8-bit rounding once (GPU) vs twice (CPU) gives 2; GPUs filter with 8-bit fixed point weights, so
  // a scaled texture blended over another one reaches 3 (seen in 3000 scenes). Logic errors (a pixel
  // covered on one side only, a wrong texel) show up as 17 to 76.
  constexpr u32 kTolerance = 3;
  Canvas gpu(b, W, H), cpu(W, H);
  Canvas* both[] = {&gpu, &cpu};
  Scene scene;
  scene.init(Slice<Canvas* const>(both, 2), seed);
  DrawList start;  // a full redraw first: canvases start undefined (Backend::resize)
  start.reset();
  gpu.render(start);
  cpu.render(start);
  u32 failures = 0;
  for (u32 trial = 0; trial < trials && failures < 3; trial++) {
    DrawList dl;
    scene.build(dl, W, H);
    gpu.render(dl);
    cpu.render(dl);
    Diff d = compare(gpu, cpu, kTolerance);
    if (d.over) {
      failures++;
      Color g = gpu.at(d.x, d.y), c = cpu.at(d.x, d.y);
      test::fail(__FILE__, __LINE__, "%.*s, trial %u: %u pixels differ by more than %u, worst %u at (%d, %d): gpu "
                 "%02x%02x%02x%02x cpu %02x%02x%02x%02x", (int)gpu.backend->device().len(), gpu.backend->device().ptr,
                 trial, d.over, kTolerance, d.worst, d.x, d.y, g.r, g.g, g.b, g.a, c.r, c.g, c.b, c.a);
      dump(dl);
    }
  }
}

#if IW_OS_WINDOWS
// On WARP (which every Windows has, so this runs without a GPU too) and on every GPU adapter: a
// hybrid laptop has two.
TEST(gpu_parity_d3d11) {
  for (i32 adapter = -2;; adapter++) {  // -2: WARP, then DXGI adapters 0, 1, ... until there are no more
    if (adapter == -1) continue;
    String err;
    gpu::D3D11Options options = {.debug = false, .warp = adapter == -2, .adapter = adapter < 0 ? -1 : adapter};
    gpu::D3D11Device* device = gpu::d3d11_create_device(options, &err);
    gpu::Backend* b = device ? gpu::create_d3d11_backend(device, nullptr, &err) : nullptr;
    if (!b) {
      if (adapter >= 1 && starts_with(err.str(), "no DXGI adapter")) break;
      test::fail(__FILE__, __LINE__, "D3D11 %s %d: %s", adapter == -2 ? "WARP" : "adapter", adapter, err.c_str());
      if (adapter >= 0) break;
      continue;
    }
    if (adapter >= 0 && find(b->device(), Str("Basic Render")) >= 0) {  // the software adapter: WARP again
      heap_delete(b);
      continue;
    }
    if (test::verbose()) printf("  %.*s: %.*s\n", (int)b->name().len(), b->name().ptr, (int)b->device().len(), b->device().ptr);
    check_parity(b, 5);
  }
}

// A device removal (driver update, GPU reset) between frames that use layers, gradients,
// transforms and every shader variant: the backend reports it and from then on does nothing
// (frames, texture calls, resizes, reads) without failing; then a new device draws what the CPU
// rasterizer draws, as after the surface's recovery (surface_check, surface_attach).
TEST(gpu_d3d11_device_removal) {
  constexpr i32 W = 64, H = 48;
  String err;
  gpu::D3D11Device* device = gpu::d3d11_create_device({.debug = false, .removable = true}, &err);
  gpu::Backend* b = device ? gpu::create_d3d11_backend(device, nullptr, &err) : nullptr;
  if (!b) return test::fail(__FILE__, __LINE__, "11 on 12: %s", err.c_str());
  EXPECT_EQ(b->texture_create(32768, 1, gpu::TexFormat::RGBA8), 0u);
  EXPECT(!b->device_lost());  // dimension rejection is not a device removal
  if (test::verbose()) printf("  %.*s: %.*s\n", (int)b->name().len(), b->name().ptr, (int)b->device().len(), b->device().ptr);
  {
    Canvas gpu(b, W, H), cpu(W, H);
    Canvas* both[] = {&gpu, &cpu};
    Scene scene;
    scene.init(Slice<Canvas* const>(both, 2), 9);
    DrawList dl;
    for (u32 trial = 0; trial < 20; trial++) {
      scene.build(dl, W, H);
      gpu.render(dl);
      cpu.render(dl);
      EXPECT_EQ(compare(gpu, cpu, 3).over, 0);
    }
    if (!gpu::d3d11_remove_device(b)) {
      return test::skip("no ID3D12Device5::RemoveDevice");
    }
    for (u32 trial = 0; trial < 20; trial++) {
      scene.build(dl, W, H);
      if (dl.damage.empty()) dl.damage.push({0, 0, W, H});
      b->render(dl);
      EXPECT(b->device_lost());
      EXPECT(!b->read_pixels({0, 0, W, H}, gpu.px.data));
    }
    gpu::Texture t = b->texture_create(8, 8, gpu::TexFormat::RGBA8);
    const u8 pixels[8 * 8 * 4] = {};
    b->texture_update(t, {0, 0, 8, 8}, pixels, 8);
    b->texture_destroy(t);
    b->resize({W * 2, H});
    b->render(dl);
    b->finish();
    EXPECT(!b->read_pixels({0, 0, W, H}, gpu.px.data));
  }
  device = gpu::d3d11_create_device({.debug = false}, &err);
  b = device ? gpu::create_d3d11_backend(device, nullptr, &err) : nullptr;
  if (!b) return test::fail(__FILE__, __LINE__, "D3D11: %s", err.c_str());
  check_parity(b, 9, 40);
}
#endif

// ---------------------------------------------------------------------------------------------
// Render thread (gpu.h create_render_thread)

}  // namespace iw::test_gpu
namespace iw::gpu::render_thread_detail {  // render_thread.cpp (later in the unity build)
const void* rt_this_thread();
u64 rt_staged_bytes(Backend* b);
u64 rt_wakes(Backend* b);
u64 rt_thread_allocs(Backend* b);
bool rt_resize_waits(Backend* b);
u64 rt_ui_blocks(Backend* b);
u64 rt_ui_pumps(Backend* b);
u64 rt_ui_spins(Backend* b);
u64 rt_set_resize_wait(Backend* b, u64 ns);
u64 rt_set_sync_spin(Backend* b, u64 ns);
u64 rt_ui_wakes(Backend* b);
}  // namespace iw::gpu::render_thread_detail
namespace iw::test_gpu {
using gpu::render_thread_detail::rt_this_thread;
using gpu::render_thread_detail::rt_staged_bytes;
using gpu::render_thread_detail::rt_wakes;
using gpu::render_thread_detail::rt_thread_allocs;
using gpu::render_thread_detail::rt_resize_waits;
using gpu::render_thread_detail::rt_ui_blocks;
using gpu::render_thread_detail::rt_ui_pumps;
using gpu::render_thread_detail::rt_ui_spins;
using gpu::render_thread_detail::rt_set_resize_wait;
using gpu::render_thread_detail::rt_set_sync_spin;
using gpu::render_thread_detail::rt_ui_wakes;

void rt_sleep_ms(u64 ms) {
  Mutex m;
  CondVar c;
  MutexLock l(m);
  // One clock sample per check: the one compared is the one subtracted (no underflow after a
  // preemption between two samples).
  for (u64 end = time_ns() + ms * 1000000, now; (now = time_ns()) < end;) cond_wait_for(&c, &m, end - now);
}

// Waits (at most the watchdog's time) until *v reaches want.
bool rt_wait_until(const u32* v, u32 want) {
  for (u64 end = time_ns() + test::kWatchdogNs; __atomic_load_n(v, __ATOMIC_ACQUIRE) < want;) {
    if (time_ns() >= end) return false;
    rt_sleep_ms(1);
  }
  return true;
}

// A backend that records what it is given and on which thread: every call must come from the
// render thread. Handles are 100 + the number of creates.
struct RtFake final : gpu::Backend {
  const void** died_on = nullptr;  // the destructor's thread goes here
  const void* thread = nullptr;    // the thread of the first call
  bool other_thread = false;       // a call came from another thread
  u32 renders = 0, creates = 0, destroys = 0, resizes = 0, waits = 0, trims = 0;  // atomic
  u32 render_ms = 0;               // each render takes this long
  u32 decline = 0;                 // this many creates fail next (0 returned, the device not lost)
  gpu::Texture last_gray = 0, last_image = 0;  // the last frame's first batch
  Array<u8> texels;                // the last update's rect, rows packed
  V2i size;
  Mutex mu;
  CondVar cv;
  bool hold = false;       // under mu: wait_frame blocks while set
  bool hold_render = false;  // under mu: render blocks while set
  bool hold_trim = false;  // under mu: trim blocks while set (trims_begun counts it in)
  u32 trims_begun = 0;     // atomic
  gpu::Stats st;

  void seen() {
    const void* t = rt_this_thread();
    if (!thread) thread = t;
    else if (t != thread) other_thread = true;
  }
  ~RtFake() override {
    seen();
    if (died_on) *died_on = rt_this_thread();
  }
  void bump(u32* v) { __atomic_add_fetch(v, 1u, __ATOMIC_ACQ_REL); }
  Str name() override { return "fake"; }
  Str device() override { return "fake device"; }
  Slice<const gpu::Timing> init_timings() override { return {}; }
  const gpu::Stats& stats() override { return st; }
  gpu::Texture texture_create(i32, i32, gpu::TexFormat) override {
    seen();
    if (decline) {
      decline--;
      return 0;
    }
    bump(&creates);
    return 100 + creates;
  }
  void texture_update(gpu::Texture, RectI r, const void* pixels, i32 stride) override {
    seen();
    texels.clear();
    const u8* p = (const u8*)pixels;
    for (i32 y = 0; y < r.h(); y++) texels.append(p + (usize)y * (usize)stride * 4, (u32)r.w() * 4);
  }
  void texture_destroy(gpu::Texture) override {
    seen();
    bump(&destroys);
  }
  void resize(V2i s) override {
    seen();
    size = s;
    bump(&resizes);
  }
  void render(const DrawList& dl) override {
    seen();
    if (render_ms) rt_sleep_ms(render_ms);
    {
      MutexLock l(mu);
      for (u64 end = time_ns() + test::kWatchdogNs, now; hold_render && (now = time_ns()) < end;)
        cond_wait_for(&cv, &mu, end - now);
    }
    if (dl.batches.len) {
      last_gray = dl.batches[0].gray;
      last_image = dl.batches[0].image;
    }
    if (dl.layers.len) st.layers = 1;  // its layer target stays until trim
    bump(&renders);
  }
  bool wait_frame(u32 ms) override {
    seen();
    MutexLock l(mu);
    for (u64 end = time_ns() + (u64)ms * 1000000, now; hold && (now = time_ns()) < end;) cond_wait_for(&cv, &mu, end - now);
    if (hold) return false;
    bump(&waits);
    return true;
  }
  void release() {
    {
      MutexLock l(mu);
      hold = hold_render = hold_trim = false;
    }
    cond_wake_all(&cv);
  }
  bool read_pixels(RectI, u8*) override { return true; }
  void set_vsync(bool) override { seen(); }
  void finish() override { seen(); }
  void trim() override {
    seen();
    bump(&trims_begun);
    {
      MutexLock l(mu);
      for (u64 end = time_ns() + test::kWatchdogNs, now; hold_trim && (now = time_ns()) < end;)
        cond_wait_for(&cv, &mu, end - now);
    }
    st.layers = 0;
    bump(&trims);
  }
};

DrawList rt_frame(gpu::Texture gray, gpu::Texture image) {
  DrawList dl;
  dl.reset();
  dl.glyph({0, 0, 4, 4}, {0, 0, 4, 4}, rgb(0x000000), gray);
  dl.image({4, 0, 8, 4}, {0, 0, 4, 4}, image, 1);
  dl.damage.push({0, 0, 8, 4});
  return dl;
}

// The CPU rasterizer behind a render thread draws what it draws directly, frames handed over
// (submit: the draw list's buffers swap with an older frame's) or copied (render).
TEST(render_thread_matches_its_backend) {
  constexpr i32 W = 64, H = 48;
  Canvas threaded(gpu::create_render_thread(gpu::create_cpu_backend(nullptr)), W, H), direct(W, H);
  EXPECT(threaded.backend->name() == direct.backend->name());
  Canvas* both[] = {&threaded, &direct};
  Scene scene;
  scene.init(Slice<Canvas* const>(both, 2), 21);
  DrawList dl;
  for (u32 trial = 0; trial < 60; trial++) {
    scene.build(dl, W, H);
    direct.render(dl);
    if (trial % 2) {
      threaded.render(dl);
    } else {
      threaded.backend->submit(dl);
      threaded.backend->flush();
      EXPECT(threaded.backend->read_pixels({0, 0, W, H}, threaded.px.data));
    }
    Diff d = compare(threaded, direct, 0);
    EXPECTF(d.over == 0, "trial %u: %u pixels differ, worst %u at (%d, %d)", trial, d.over, d.worst, d.x, d.y);
  }
}

// Once warm, frames with texture work allocate nothing on either thread.
TEST(render_thread_steady_state_allocates_nothing) {
  constexpr i32 W = 64, H = 48;
  gpu::Backend* b = gpu::create_render_thread(gpu::create_cpu_backend(nullptr, {.threads = 1}));
  Canvas c(b, W, H);
  Canvas* one[] = {&c};
  Scene scene;
  scene.init(Slice<Canvas* const>(one, 1), 5);
  u8 glyph[8 * 8 * 4] = {};
  DrawList dl;
  u64 ui = 0, thread = 0;
  for (u32 frame = 0; frame < 80; frame++) {
    if (frame % 7 == 0) b->finish();  // packets land in either slot (frames and flushes alternate)
    if (frame == 35) {  // after a finish: every packet before it is counted
      ui = heap_alloc_count();
      thread = rt_thread_allocs(b);
    }
    scene.rng.state = 77;  // the same frame every time
    scene.build(dl, W, H);
    dl.damage.clear();
    dl.damage.push({0, 0, W, H});
    glyph[frame % sizeof glyph] = (u8)frame;
    b->texture_update(scene.image, {1, 1, 3, 3}, glyph, 8);
    b->submit(dl);
    b->texture_update(scene.gray, {0, 0, 8, 8}, glyph, 8);  // after the frame: goes with flush
    b->flush();
  }
  b->finish();
  EXPECT_EQ(heap_alloc_count() - ui, 0u);
  EXPECT_EQ(rt_thread_allocs(b) - thread, 0u);
}

// Handles are the wrapper's: valid at once, reused after destroy, translated in frames; updates of
// part of a texture (a stride wider than the rect, a copy too large for the packet) arrive intact.
TEST(render_thread_textures) {
  RtFake* f = heap_new<RtFake>();
  const void* died_on = nullptr;
  f->died_on = &died_on;
  gpu::Backend* b = gpu::create_render_thread(f);
  gpu::Texture gray = b->texture_create(16, 16, gpu::TexFormat::RGBA8);
  gpu::Texture image = b->texture_create(400, 400, gpu::TexFormat::RGBA8);
  EXPECT_EQ(gray, 1u);
  EXPECT_EQ(image, 2u);
  EXPECT_EQ(b->texture_create(gpu::kRenderThreadMaxTexture + 1, 1, gpu::TexFormat::R8), 0u);
  Array<u8> src;
  constexpr i32 kStride = 401;
  src.resize(kStride * 400 * 4);
  for (u32 i = 0; i < src.len; i++) src[i] = (u8)(i * 7 + i / 251);
  const RectI rects[] = {{3, 2, 7, 5}, {1, 2, 400, 400}};  // 4 x 3 texels, then 1.4 MB
  for (RectI r : rects) {
    b->texture_update(image, r, src.data + ((usize)r.y0 * kStride + (usize)r.x0) * 4, kStride);
    b->finish();
    bool same = f->texels.len == (u32)(r.w() * r.h() * 4);
    for (i32 y = 0; same && y < r.h(); y++)
      same = memcmp(&f->texels[(u32)(y * r.w() * 4)], &src[(u32)(((r.y0 + y) * kStride + r.x0) * 4)], (usize)r.w() * 4) == 0;
    EXPECTF(same, "rect %d %d %d %d", r.x0, r.y0, r.x1, r.y1);
  }
  b->texture_destroy(gray);
  EXPECT_EQ(b->texture_create(8, 8, gpu::TexFormat::R8), 1u);  // the free handle
  DrawList dl = rt_frame(1, image);
  b->submit(dl);
  b->finish();
  EXPECT_EQ(f->last_gray, 103u);  // the third create
  EXPECT_EQ(f->last_image, 102u);
  EXPECT_EQ(f->creates, 3u);
  EXPECT_EQ(f->destroys, 1u);
  const void* render = f->thread;
  EXPECT(render && render != rt_this_thread());
  EXPECT(!f->other_thread);
  heap_delete(b);
  EXPECT(died_on == render);  // f is gone  // the backend is destroyed on its thread
}

// While a frame is on its way to the screen (wait_frame), ready() is false; the ready callback runs
// once when it can take one; an idle render thread does not wake.
TEST(render_thread_ready_after_present) {
  RtFake* f = heap_new<RtFake>();
  f->hold = true;
  static u32 calls;
  calls = 0;
  gpu::Backend* b = gpu::create_render_thread(f, {.ready = [] { __atomic_add_fetch(&calls, 1u, __ATOMIC_ACQ_REL); }});
  EXPECT(b->ready());
  DrawList dl = rt_frame(0, 0);
  b->submit(dl);
  EXPECT(!b->ready());
  EXPECT(rt_wait_until(&f->renders, 1));
  EXPECT(!b->ready());  // drawn, not presented
  EXPECT_EQ(__atomic_load_n(&calls, __ATOMIC_ACQUIRE), 0u);
  f->release();
  EXPECT(rt_wait_until(&calls, 1));
  EXPECT(b->ready());
  u64 wakes = rt_wakes(b);
  b->flush();  // nothing queued: nothing sent
  rt_sleep_ms(50);
  EXPECT_EQ(rt_wakes(b), wakes);
  EXPECT_EQ(__atomic_load_n(&calls, __ATOMIC_ACQUIRE), 1u);
  EXPECT_EQ(__atomic_load_n(&f->renders, __ATOMIC_ACQUIRE), 1u);
  EXPECT_EQ(__atomic_load_n(&f->waits, __ATOMIC_ACQUIRE), 1u);
  b->trim();  // sent with flush, without a frame
  b->flush();
  b->finish();
  EXPECT_EQ(f->trims, 1u);
  EXPECT_EQ(f->renders, 1u);
  heap_delete(b);
}

// A display that does not take the frame in time (wait_frame false) is not ready: ready() stays
// false and the callback waits until the thread, asking again while idle, finds it took the frame.
// The calls that wait for the thread do not wait for the display, nor does the destructor.
TEST(render_thread_display_timeout_is_not_ready) {
  RtFake* f = heap_new<RtFake>();
  f->hold = true;
  static u32 calls;
  calls = 0;
  gpu::Backend* b = gpu::create_render_thread(f, {.ready = [] { __atomic_add_fetch(&calls, 1u, __ATOMIC_ACQ_REL); }});
  DrawList dl = rt_frame(0, 0);
  b->submit(dl);
  EXPECT(!b->ready());
  rt_sleep_ms(300);  // past the thread's wait for the display
  EXPECT(!b->ready());
  EXPECT_EQ(__atomic_load_n(&calls, __ATOMIC_ACQUIRE), 0u);
  u64 t0 = time_ns();
  b->finish();
  EXPECTF(time_ns() - t0 < 200ull * 1000000, "finish took %llu ms", (unsigned long long)((time_ns() - t0) / 1000000));
  EXPECT(!b->ready());
  rt_sleep_ms(100);
  EXPECT_EQ(__atomic_load_n(&calls, __ATOMIC_ACQUIRE), 0u);
  f->release();
  EXPECT(rt_wait_until(&calls, 1));
  EXPECT(b->ready());
  rt_sleep_ms(50);
  EXPECT_EQ(__atomic_load_n(&calls, __ATOMIC_ACQUIRE), 1u);
  {
    MutexLock l(f->mu);
    f->hold = true;
  }
  dl = rt_frame(0, 0);
  b->submit(dl);
  rt_sleep_ms(150);
  EXPECT(!b->ready());
  t0 = time_ns();
  heap_delete(b);  // f->hold still set
  EXPECTF(time_ns() - t0 < 300ull * 1000000, "the destructor took %llu ms", (unsigned long long)((time_ns() - t0) / 1000000));
}

// A finish waits for the thread without sleeping while the thread is done within the spin (the
// spike's benchmark calls it after every frame: a woken UI thread may come back on another core,
// its caches cold, and the next frame's build pays for it). Past the spin it sleeps once: the
// thread wakes it when the packet it waits for is done, not at each step before (the frame drawn,
// the frame's packet done, the finish's packet drawn).
TEST(render_thread_finish_spins_then_sleeps_once) {
  RtFake* f = heap_new<RtFake>();
  f->render_ms = 20;
  gpu::Backend* b = gpu::create_render_thread(f);
  u64 spin = rt_set_sync_spin(b, test::kWatchdogNs);  // the frame is done within it
  DrawList dl = rt_frame(0, 0);
  u64 blocks = rt_ui_blocks(b), wakes = rt_ui_wakes(b);
  b->submit(dl);
  b->finish();
  EXPECTF(rt_ui_blocks(b) == blocks, "spinning: %llu blocking waits", (unsigned long long)(rt_ui_blocks(b) - blocks));
  EXPECTF(rt_ui_wakes(b) == wakes, "spinning: woken %llu times", (unsigned long long)(rt_ui_wakes(b) - wakes));
  rt_set_sync_spin(b, 0);  // sleeps at once
  dl = rt_frame(0, 0);
  blocks = rt_ui_blocks(b);
  wakes = rt_ui_wakes(b);
  b->submit(dl);
  b->finish();
  EXPECT(rt_ui_blocks(b) > blocks);
  EXPECTF(rt_ui_wakes(b) - wakes == 1, "sleeping: woken %llu times", (unsigned long long)(rt_ui_wakes(b) - wakes));
  EXPECT_EQ(__atomic_load_n(&f->renders, __ATOMIC_ACQUIRE), 2u);
  rt_set_sync_spin(b, spin);
  heap_delete(b);
}

// The first frame after a resize is drawn before submit returns (no frame shows at the old size
// after the window has the new one) when the thread draws it within the wait; the first frame of
// all does not wait (the GPU taking over). The UI thread sleeps through it instead of spinning: one
// blocking wait, woken as the frame is drawn, so two message checks at most (the sleep, and the
// check after it that drops a wake-up the sleep did not take), where a spin checked every 20 us
// (about 1000 times for this 20 ms frame) and took the core's cycles meanwhile. A frame the thread
// still holds after the wait (2 ms) follows on its own.
TEST(render_thread_resize_waits_for_its_frame) {
  RtFake* f = heap_new<RtFake>();
  f->render_ms = 20;
  gpu::Backend* b = gpu::create_render_thread(f);
  b->resize({100, 80});
  EXPECT(!rt_resize_waits(b));
  DrawList dl = rt_frame(0, 0);
  b->submit(dl);
  b->finish();
  u64 cap = rt_set_resize_wait(b, test::kWatchdogNs);  // each frame is drawn within it
  for (u32 i = 0; i < 3; i++) {
    b->resize({120 + (i32)i, 90});
    EXPECT(b->ready());
    dl = rt_frame(0, 0);
    u64 blocks = rt_ui_blocks(b), pumps = rt_ui_pumps(b);
    b->submit(dl);
    EXPECT_EQ(__atomic_load_n(&f->renders, __ATOMIC_ACQUIRE), 2 + i);
    EXPECTF(rt_ui_blocks(b) - blocks <= 1, "resize %u: %llu blocking waits", i, (unsigned long long)(rt_ui_blocks(b) - blocks));
    EXPECTF(rt_ui_pumps(b) - pumps <= 2, "resize %u: %llu message checks", i, (unsigned long long)(rt_ui_pumps(b) - pumps));
  }
  b->finish();
  EXPECT((f->size == V2i{122, 90}));
  rt_set_resize_wait(b, cap);
  {
    MutexLock l(f->mu);
    f->hold_render = true;
  }
  b->resize({130, 90});
  dl = rt_frame(0, 0);
  u64 blocks = rt_ui_blocks(b), pumps = rt_ui_pumps(b);
  u64 t0 = time_ns();
  b->submit(dl);  // returns after the wait: the thread holds the frame
  u64 waited = time_ns() - t0;
  EXPECTF(waited >= cap, "held: returned after %llu us", (unsigned long long)(waited / 1000));
  EXPECTF(rt_ui_blocks(b) - blocks <= 1, "held: %llu blocking waits", (unsigned long long)(rt_ui_blocks(b) - blocks));
  EXPECTF(rt_ui_pumps(b) - pumps <= 2, "held: %llu message checks", (unsigned long long)(rt_ui_pumps(b) - pumps));
  EXPECT_EQ(__atomic_load_n(&f->renders, __ATOMIC_ACQUIRE), 4u);
  f->release();
  b->finish();
  EXPECT_EQ(__atomic_load_n(&f->renders, __ATOMIC_ACQUIRE), 5u);
  EXPECT((f->size == V2i{130, 90}));
  heap_delete(b);
}

// Frames sent when ready() says so (as the apps send them) never spin the UI thread while the
// render thread draws: an ordinary frame takes a free slot and returns, a resized one sleeps until
// it is drawn (one blocking wait). A spin would keep the UI's core busy next to the thread's, and
// poll the line the thread stores count and drawn in (e.g. the spin a resized frame had before it
// slept: 28000 to 89000 checks through this test's 2 ms draws, now 0).
TEST(render_thread_frames_do_not_spin) {
  RtFake* f = heap_new<RtFake>();
  f->render_ms = 2;
  gpu::Backend* b = gpu::create_render_thread(f);
  b->resize({100, 80});
  DrawList dl = rt_frame(0, 0);
  b->submit(dl);
  b->finish();
  u64 cap = rt_set_resize_wait(b, test::kWatchdogNs);  // each resized frame is drawn within it
  for (u32 i = 0; i < 20; i++) {
    bool resize = i % 5 == 4;
    if (resize) b->resize({100 + (i32)i, 80});
    for (u64 end = time_ns() + test::kWatchdogNs; !b->ready() && time_ns() < end;) rt_sleep_ms(1);
    dl = rt_frame(0, 0);
    u64 spins = rt_ui_spins(b), blocks = rt_ui_blocks(b);
    b->submit(dl);
    EXPECTF(rt_ui_spins(b) == spins, "frame %u%s: %llu spin checks", i, resize ? " (resized)" : "",
            (unsigned long long)(rt_ui_spins(b) - spins));
    EXPECTF(rt_ui_blocks(b) - blocks <= (resize ? 1u : 0u), "frame %u%s: %llu blocking waits", i,
            resize ? " (resized)" : "", (unsigned long long)(rt_ui_blocks(b) - blocks));
  }
  b->finish();
  EXPECT_EQ(__atomic_load_n(&f->renders, __ATOMIC_ACQUIRE), 21u);
  rt_set_resize_wait(b, cap);
  heap_delete(b);
}

// Destroyed with frames queued and texture copies pending: the thread stops after the packet it
// is running, the backend is destroyed there, and the copies never sent are freed (ASan: no leak).
TEST(render_thread_shutdown_with_frames_queued) {
  RtFake* f = heap_new<RtFake>();
  f->render_ms = 20;
  const void* died_on = nullptr;
  f->died_on = &died_on;
  gpu::Backend* b = gpu::create_render_thread(f);
  gpu::Texture t = b->texture_create(400, 400, gpu::TexFormat::RGBA8);
  Array<u8> big;
  big.resize(400 * 400 * 4);
  DrawList dl = rt_frame(0, 0);
  b->submit(dl);
  b->texture_update(t, {0, 0, 400, 400}, big.data, 400);
  dl = rt_frame(0, 0);
  b->submit(dl);
  b->texture_update(t, {0, 0, 400, 400}, big.data, 400);  // staged, never sent
  heap_delete(b);
  EXPECT(died_on && died_on != rt_this_thread());
}

// An upload stages its own texels, packed: a 1 x 1024 strip at the right edge of a 4096 x 1024
// texture copies 4 KiB, as one at the left edge does (not the rows of the whole width up to it),
// and the backend gets the same texels.
TEST(render_thread_upload_stages_only_its_texels) {
  constexpr i32 W = 4096, H = 1024;
  RtFake* f = heap_new<RtFake>();
  gpu::Backend* b = gpu::create_render_thread(f);
  gpu::Texture t = b->texture_create(W, H, gpu::TexFormat::RGBA8);
  Array<u8> src;
  src.resize(W * H * 4);
  for (u32 i = 0; i < src.len; i++) src[i] = (u8)(i * 13 + i / 4093);
  const V2i at[] = {{0, 0}, {W - 1, 0}, {W - 1, 7}, {5, 7}};  // each strip's top texel
  for (V2i o : at) {
    i32 x = o.x, y0 = o.y, h = H - y0;
    u64 before = rt_staged_bytes(b);
    b->texture_update(t, {x, y0, x + 1, H}, src.data + ((usize)y0 * W + (usize)x) * 4, W);
    EXPECT_EQ(rt_staged_bytes(b) - before, (u64)h * 4);
    b->finish();
    bool same = f->texels.len == (u32)h * 4;
    for (i32 y = 0; same && y < h; y++) same = memcmp(&f->texels[(u32)y * 4], &src[((u32)(y0 + y) * W + (u32)x) * 4], 4) == 0;
    EXPECTF(same, "strip at (%d, %d)", x, y0);
  }
  heap_delete(b);
}

// A texture the backend could not create: the ready callback asks for a frame and texture_failed
// reports its handle once (texture_failures_pending says so until then). A failed handle destroyed
// meanwhile (its slot reused) is not reported.
TEST(render_thread_reports_failed_creates) {
  RtFake* f = heap_new<RtFake>();
  f->decline = 1;
  static u32 calls;
  calls = 0;
  gpu::Backend* b = gpu::create_render_thread(f, {.ready = [] { __atomic_add_fetch(&calls, 1u, __ATOMIC_ACQ_REL); }});
  gpu::Texture t = b->texture_create(16, 16, gpu::TexFormat::RGBA8);
  EXPECT(t != 0);
  EXPECT(!b->texture_failures_pending());
  u8 px[4 * 4 * 4] = {};
  b->texture_update(t, {0, 0, 4, 4}, px, 4);  // of a texture that is not there: nothing
  b->flush();
  EXPECT(rt_wait_until(&calls, 1));
  EXPECT(b->texture_failures_pending());
  EXPECT_EQ(b->texture_failed(), t);
  EXPECT(!b->texture_failures_pending());
  EXPECT_EQ(b->texture_failed(), 0u);
  b->texture_destroy(t);
  b->finish();
  f->decline = 1;  // read on the render thread: set while it is idle
  gpu::Texture u = b->texture_create(16, 16, gpu::TexFormat::RGBA8);
  b->texture_destroy(u);
  gpu::Texture v = b->texture_create(16, 16, gpu::TexFormat::RGBA8);
  EXPECT_EQ(u, v);  // the slot reused
  b->flush();
  b->finish();
  EXPECT(b->texture_failures_pending());  // u's failure, flagged before it is checked
  EXPECT_EQ(b->texture_failed(), 0u);     // u's failure: not v's
  EXPECT(!b->texture_failures_pending());
  EXPECT_EQ(f->creates, 1u);
  heap_delete(b);
}

// The stats a frame will have are there when it is handed over: the first frame through a layer
// counts its layer target before the render thread draws it (the runtime arms its idle trim from
// that frame). A trim counts once it ran: staged, or sent and still running, the target is there.
TEST(render_thread_stats_count_a_queued_layer) {
  RtFake* f = heap_new<RtFake>();
  f->render_ms = 30;
  gpu::Backend* b = gpu::create_render_thread(f);
  DrawList dl;
  dl.reset();
  dl.push_layer({0, 0, 8, 8}, 0.5f);
  dl.rect({0, 0, 8, 8}, rgb(0x336699));
  dl.pop_layer();
  dl.damage.push({0, 0, 8, 8});
  b->submit(dl);
  EXPECT_EQ(b->stats().layers, 1u);
  EXPECT_EQ(__atomic_load_n(&f->renders, __ATOMIC_ACQUIRE), 0u);  // not drawn yet
  b->finish();
  EXPECT_EQ(b->stats().layers, 1u);
  {
    MutexLock l(f->mu);
    f->hold_trim = true;
  }
  b->trim();
  EXPECT_EQ(b->stats().layers, 1u);  // staged
  b->flush();
  EXPECT(rt_wait_until(&f->trims_begun, 1));
  EXPECT_EQ(b->stats().layers, 1u);  // running
  f->release();
  b->finish();
  EXPECT_EQ(b->stats().layers, 0u);
  EXPECT_EQ(f->trims, 1u);
  heap_delete(b);
}

// Render threads come and go (a window each) without using up the profiler's thread slots: after
// more lifetimes than there are slots, a new thread still records.
TEST(render_thread_lifetimes_leave_the_profiler_slots) {
  for (u32 i = 0; i < 70; i++) heap_delete(gpu::create_render_thread(heap_new<RtFake>()));
  REQUIRE(profile_begin());
  thread_join(thread_start([] {
    profile_zone_begin("after");
    profile_zone_end();
  }, "profile after"));
  profile_end();
  EXPECT(profile_stats().events >= 2);
  profile_reset();
}

#if IW_DEBUG
// A call from a thread other than the creating one panics (debug builds).
int render_thread_misuse_probe() {
  gpu::Backend* b = gpu::create_render_thread(gpu::create_cpu_backend(nullptr));
  set_panic_hook([](const char* message) { _Exit(strstr(message, "called from a thread other than") ? 0 : 3); });
  Thread* other = thread_start([b] { b->trim(); }, "misuse");
  thread_join(other);
  return 4;  // did not panic
}
#endif

// An update whose rect leaves the texture panics in the caller's call, before a byte is read
// (the backend would read past the source's rows, or write past the texture).
int render_thread_rect_probe() {
  gpu::Backend* b = gpu::create_render_thread(gpu::create_cpu_backend(nullptr));
  gpu::Texture t = b->texture_create(16, 16, gpu::TexFormat::RGBA8);
  static u8 px[32 * 32 * 4];
  b->texture_update(t, {8, 8, 16, 16}, px, 32);  // inside: fine
  b->finish();
  set_panic_hook([](const char* message) { _Exit(strstr(message, "r.x1 <= x.w") ? 0 : 3); });
  b->texture_update(t, {8, 8, 24, 16}, px, 32);  // 8 texels past the right edge
  return 4;  // did not panic
}

#if IW_OS_WINDOWS
// WARP behind a render thread matches the CPU rasterizer.
TEST(render_thread_parity_d3d11) {
  String err;
  gpu::D3D11Device* device = gpu::d3d11_create_device({.debug = false, .warp = true}, &err);
  gpu::Backend* b = device ? gpu::create_d3d11_backend(device, nullptr, &err) : nullptr;
  if (!b) return test::fail(__FILE__, __LINE__, "WARP: %s", err.c_str());
  check_parity(gpu::create_render_thread(b), 13, 40);
}

// The device removed from another thread while frames are in flight: the wrapper reports it after
// the frame that found it (and calls ready), and from then on every call is harmless.
TEST(render_thread_device_removal) {
  constexpr i32 W = 64, H = 48;
  String err;
  gpu::D3D11Device* device = gpu::d3d11_create_device({.debug = false, .removable = true}, &err);
  gpu::Backend* inner = device ? gpu::create_d3d11_backend(device, nullptr, &err) : nullptr;
  if (!inner) return test::fail(__FILE__, __LINE__, "11 on 12: %s", err.c_str());
  static u32 calls;
  calls = 0;
  gpu::Backend* b = gpu::create_render_thread(inner, {.ready = [] { __atomic_add_fetch(&calls, 1u, __ATOMIC_ACQ_REL); }});
  Canvas gpu(b, W, H), cpu(W, H);
  Canvas* both[] = {&gpu, &cpu};
  Scene scene;
  scene.init(Slice<Canvas* const>(both, 2), 17);
  DrawList dl;
  for (u32 trial = 0; trial < 10; trial++) {
    scene.build(dl, W, H);
    gpu.render(dl);
    cpu.render(dl);
    EXPECT_EQ(compare(gpu, cpu, 3).over, 0);
  }
  bool removed = false;
  for (u32 trial = 0; trial < 20; trial++) {
    scene.build(dl, W, H);
    if (dl.damage.empty()) dl.damage.push({0, 0, W, H});
    b->submit(dl);
    if (trial == 3) removed = gpu::d3d11_remove_device(inner);  // the render thread may be drawing
    if (trial == 3 && !removed) break;
  }
  if (!removed) return test::skip("no ID3D12Device5::RemoveDevice");
  b->finish();
  EXPECT(b->device_lost());
  EXPECT(!b->read_pixels({0, 0, W, H}, gpu.px.data));
  EXPECT_EQ(b->texture_create(8, 8, gpu::TexFormat::RGBA8), 0u);
  const u8 pixels[8 * 8 * 4] = {};
  b->texture_update(0, {0, 0, 8, 8}, pixels, 8);
  b->texture_update(scene.image, {0, 0, 8, 8}, pixels, 8);
  b->texture_destroy(scene.gray);
  b->resize({W * 2, H});
  scene.build(dl, W, H);
  b->submit(dl);
  b->flush();
  b->finish();
  EXPECT(b->ready());
  EXPECT(b->device_lost());
  EXPECT(rt_wait_until(&calls, 1));  // the app hears of the loss without another frame
}
#endif

#if !IW_OS_MACOS
// An offscreen OpenGL backend: a hidden window on Windows, a pbuffer on X11. Null when there is
// none to test (no X display; Windows without a GPU driver, as on CI runners, has only GDI's
// OpenGL 1.1), which fails only for other reasons.
gpu::Backend* test_gl_backend(const gpu::GLOptions& options = {}) {
  String err;
  gpu::Backend* b = gpu::create_gl_backend(nullptr, options, &err);
  if (b) return b;
  Str why = err.str();
  bool unavailable = starts_with(why, "OpenGL 3.3 is not available (error ") ||
                     starts_with(why, "opengl32.dll is not available (error ") ||
                     starts_with(why, "no usable pixel format (error ") || why == "no X display" ||
                     why == "libGL.so.1 with GLX 1.3 is not available" || why == "GLX_ARB_create_context is missing" ||
                     why == "no GLX config renders to a pbuffer" || why == "OpenGL 3.3 core is not available";
  if (unavailable) test::skip(err.c_str());
  else test::fail(__FILE__, __LINE__, "OpenGL backend initialization failed: %s", err.c_str());
  return nullptr;
}

TEST(gpu_parity_gl) {
  gpu::Backend* b = test_gl_backend();
  if (!b) return;
  if (test::verbose()) printf("  %.*s: %.*s\n", (int)b->name().len(), b->name().ptr, (int)b->device().len(), b->device().ptr);
  check_parity(b, 5);
}

TEST(gpu_moves_pixels_gl) {
  gpu::Backend* b = test_gl_backend();
  if (!b) return;
  EXPECT(!b->moves_pixels());
  check_moves(b);  // applied when given, never asked for by paint
}

// Whether backend b loaded its programs from the cache (its init timings say which way it went).
bool gl_programs_cached(gpu::Backend* b) {
  for (const gpu::Timing& t : b->init_timings())
    if (t.name == "programs from cache") return true;
  return false;
}

// Query the current context, independently of whether the backend saved anything.
static i32 gl_binary_formats() {
  using namespace gl;
  GLint major, minor, count = 0;
  GetIntegerv(GL_MAJOR_VERSION, &major);
  GetIntegerv(GL_MINOR_VERSION, &minor);
  bool supported = major > 4 || (major == 4 && minor >= 1);
  if (!supported) {
    GLint n;
    GetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n && !supported; i++)
      supported = cstr((const char*)GetStringi(GL_EXTENSIONS, (GLuint)i)) == "GL_ARB_get_program_binary";
  }
  if (supported) GetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &count);
  return count;
}

static u64 g_gl_cache_dir_seq = 0;

struct TempCacheDir {
  String dir;
  String file;
  ~TempCacheDir() {
    if (file.len()) {
#if IW_OS_WINDOWS
      ArenaScope scope(scratch());
      _wremove(utf8_to_wide(scratch(), file.str()));
#else
      unlink(file.c_str());
#endif
    }
    if (dir.len()) {
#if IW_OS_WINDOWS
      ArenaScope scope(scratch());
      _wrmdir(utf8_to_wide(scratch(), dir.str()));
#else
      rmdir(dir.c_str());
#endif
    }
  }
};

// GLOptions::cache_dir: a backend writes the programs it compiled, the next one loads them and
// draws the same pixels; a damaged file is compiled over.
TEST(gpu_gl_program_cache) {
  TempCacheDir tmp;
  {
    ArenaScope scope(scratch());
    Str base = platform::known_folder(scratch(), platform::Folder::Temp);
    REQUIRE(base.len());
    while (base.len() > 1 && (base[base.len() - 1] == '/' || base[base.len() - 1] == '\\')) base = sub(base, 0, base.len() - 1);
#if IW_OS_WINDOWS
    u32 pid = (u32)_getpid();
#else
    u32 pid = (u32)getpid();
#endif
    u64 seq = __atomic_fetch_add(&g_gl_cache_dir_seq, 1, __ATOMIC_RELAXED);
    tmp.dir.append(base);
    tmp.dir.appendf("/inkwell_gl_program_cache_%u_%llu_%llu", pid, (unsigned long long)seq, (unsigned long long)time_ns());
  }
  gpu::GLOptions o;
  o.cache_dir = tmp.dir.str();
  REQUIRE(dir_create(o.cache_dir));
  tmp.file.appendf("%.*s/gl_programs.bin", (int)o.cache_dir.len(), o.cache_dir.ptr);
  REQUIRE(file_write(tmp.file.str(), "x", 1));  // no programs in it
  gpu::Backend* b = test_gl_backend(o);
  if (!b) return;
  EXPECT(!gl_programs_cached(b));
  i32 formats = gl_binary_formats();
  heap_delete(b);
  if (!formats) return test::skip("driver advertises no program binary formats");
  Array<u8> file;
  REQUIRE(file_read(tmp.file.str(), &file));
  REQUIRE(file.len > 1);
  b = test_gl_backend(o);
  REQUIRE(b);
  EXPECT(gl_programs_cached(b));
  check_parity(b, 7, 40);
  file.data[file.len / 2] ^= 0x5A;
  REQUIRE(file_write(tmp.file.str(), file.data, file.len));
  b = test_gl_backend(o);
  REQUIRE(b);
  EXPECT(!gl_programs_cached(b));
  heap_delete(b);
  b = test_gl_backend(o);
  REQUIRE(b);
  EXPECT(gl_programs_cached(b));  // written again
  heap_delete(b);
}

// Hook used only by the OpenGL backend included in the test unity build.
static thread_local int gl_fail_layer_alloc;
#define IW_TEST_GL_LAYER_ALLOC() (!(iw::test_gpu::gl_fail_layer_alloc > 0 && --iw::test_gpu::gl_fail_layer_alloc == 0))

// F9: zero-dimension resize on a fresh GL backend must not allocate a 0-sized canvas texture or panic.
TEST(gpu_gl_zero_dimension_resize) {
  gpu::Backend* b = test_gl_backend();
  if (!b) return;
  b->resize({100, 0});
  b->resize({0, 100});
  b->resize({0, 0});
  b->resize({-16, 64});
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x112233);
  dl.rect({0, 0, 32, 32}, rgb(0xFF0000));
  dl.damage.push({0, 0, 32, 32});
  b->render(dl);
  u8 px[4] = {};
  EXPECT(!b->read_pixels({0, 0, 1, 1}, px));
  b->resize({32, 32});
  b->render(dl);
  REQUIRE(b->read_pixels({0, 0, 1, 1}, px));
  EXPECT_EQ(px[0], 0xFF);
  EXPECT_EQ(px[1], 0x00);
  EXPECT_EQ(px[2], 0x00);
  EXPECT_EQ(px[3], 0xFF);
  heap_delete(b);
}

// F10: oversized GL canvas resize must not panic or corrupt the prior canvas.
TEST(gpu_gl_oversized_resize_recovery) {
  gpu::Backend* b = test_gl_backend();
  if (!b) return;
  b->resize({32, 32});
  DrawList dl;
  dl.reset();
  dl.rect({0, 0, 32, 32}, rgb(0xFF0000));
  dl.damage.push({0, 0, 32, 32});
  b->render(dl);
  u8 px[4] = {};
  REQUIRE(b->read_pixels({16, 16, 17, 17}, px));
  EXPECT_EQ(px[0], 0xFF);

  gl::GLint max_tex = 0;
  gl::GetIntegerv(gl::GL_MAX_TEXTURE_SIZE, &max_tex);
  REQUIRE(max_tex > 0);
  b->resize({max_tex + 256, 64});
  b->render(dl);
  EXPECT(!b->read_pixels({0, 0, 1, 1}, px));
  b->resize({INT32_MAX, 64});
  b->render(dl);
  EXPECT(!b->read_pixels({0, 0, 1, 1}, px));

  b->resize({32, 32});
  dl.reset();
  dl.rect({0, 0, 32, 32}, rgb(0x00FF00));
  dl.damage.push({0, 0, 32, 32});
  b->render(dl);
  REQUIRE(b->read_pixels({16, 16, 17, 17}, px));
  EXPECT_EQ(px[0], 0x00);
  EXPECT_EQ(px[1], 0xFF);
  EXPECT_EQ(px[2], 0x00);
  EXPECT_EQ(px[3], 0xFF);
  heap_delete(b);
}

// F10: failed GL layer allocation skips only its subtree without panicking or poisoning the pool.
TEST(gpu_gl_layer_alloc_failure_recovery) {
  gpu::Backend* b = test_gl_backend();
  if (!b) return;
  Canvas c(b, 16, 8);
  DrawList dl;
  dl.reset();
  dl.push_layer({0, 0, 16, 8}, 1);
  dl.rect({0, 0, 16, 8}, rgb(0xFF0000));
  dl.push_layer({0, 0, 12, 8}, 1);  // fail this allocation, not the enclosing layer's
  dl.rect({0, 0, 12, 8}, rgb(0x00FF00));
  dl.push_layer({0, 0, 4, 8}, 1);
  dl.rect({0, 0, 4, 8}, rgb(0xFFFFFF));
  dl.pop_layer();
  dl.pop_layer();
  dl.rect({12, 0, 16, 8}, rgb(0x0000FF));
  dl.pop_layer();
  gl_fail_layer_alloc = 2;
  c.render(dl);
  EXPECT_EQ(gl_fail_layer_alloc, 0);
  gl_fail_layer_alloc = 0;
  EXPECT_EQ(c.at(2, 4), rgb(0xFF0000));
  EXPECT_EQ(c.at(8, 4), rgb(0xFF0000));
  EXPECT_EQ(c.at(14, 4), rgb(0x0000FF));
  c.render(dl);  // the failed allocation did not poison the pool
  EXPECT_EQ(c.at(2, 4), rgb(0xFFFFFF));
  EXPECT_EQ(c.at(8, 4), rgb(0x00FF00));
  EXPECT_EQ(c.at(14, 4), rgb(0x0000FF));
}

// F10: GLBackend::move_pixels falls back to non-overlapping in-place strips when scratch alloc fails.
TEST(gpu_gl_moves_pixels_refused_scratch) {
  gpu::Backend* b = test_gl_backend();
  if (!b) return;
  constexpr i32 W = 20, H = 20;
  Canvas c(b, W, H), ref(W, H);
  DrawList dl;
  auto draw_grid = [&](i32 ox, i32 oy) {
    dl.reset();
    for (i32 y = 0; y < H; ++y)
      for (i32 x = 0; x < W; ++x)
        dl.rect({(f32)x, (f32)y, (f32)(x + 1), (f32)(y + 1)},
                rgb(((u32)((x + ox) & 0xF) << 19) | ((u32)((y + oy) & 0xF) << 11) | 0x40u));
  };
  const V2i deltas[] = {{0, -7}, {0, 6}, {-5, 0}, {4, 0}, {-5, -7}, {4, 6}, {-3, 5}, {6, -4}};
  for (V2i d : deltas) {
    draw_grid(0, 0);
    c.render(dl);
    ref.render(dl);
    dl.reset();
    dl.move = {{0, 0, W, H}, d};
    // Damage only the exposed strip(s); surviving pixels must come from the move.
    if (d.y < 0) dl.damage.push({0, H + d.y, W, H});
    else if (d.y > 0) dl.damage.push({0, 0, W, d.y});
    if (d.x < 0) dl.damage.push({W + d.x, 0, W, H});
    else if (d.x > 0) dl.damage.push({0, 0, d.x, H});
    dl.clear = rgb(0x123456);
    gl_fail_layer_alloc = 1;
    c.render(dl);
    EXPECT_EQ(gl_fail_layer_alloc, 0);
    gl_fail_layer_alloc = 0;
    ref.render(dl);
    Diff diff = compare(c, ref, 0);
    EXPECT_EQ(diff.over, 0);
  }
}
#endif

#if IW_OS_MACOS
// Hooks used only by the Metal backend included in the test unity build.
static thread_local int metal_fail_allocation, metal_fail_canvas, metal_passes, metal_missing_attachments;
#define IW_TEST_METAL_LAYER_TEXTURE(create)                                                                                      \
  (iw::test_gpu::metal_fail_allocation > 0 && --iw::test_gpu::metal_fail_allocation == 0 ? nil : (create))
#define IW_TEST_METAL_CANVAS_TEXTURE(create)                                                                                     \
  (iw::test_gpu::metal_fail_canvas > 0 && --iw::test_gpu::metal_fail_canvas == 0 ? nil : (create))
static void metal_observe_pass(bool has_attachment) {
  ++metal_passes;
  metal_missing_attachments += !has_attachment;
}
#define IW_TEST_METAL_PASS(texture) iw::test_gpu::metal_observe_pass((texture) != nil)

TEST(metal_nil_layer_skips_only_its_subtree) {
  String err;
  gpu::Backend* b = gpu::create_metal_backend(nullptr, &err);
  REQUIRE(b);
  Canvas c(b, 16, 8);
  DrawList dl;
  dl.reset();
  dl.push_layer({0, 0, 16, 8}, 1);
  dl.rect({0, 0, 16, 8}, rgb(0xFF0000));
  dl.push_layer({0, 0, 12, 8}, 1);  // fail this allocation, not the enclosing layer's
  dl.rect({0, 0, 12, 8}, rgb(0x00FF00));
  dl.push_layer({0, 0, 4, 8}, 1);
  dl.rect({0, 0, 4, 8}, rgb(0xFFFFFF));
  dl.pop_layer();
  dl.pop_layer();
  dl.rect({12, 0, 16, 8}, rgb(0x0000FF));
  dl.pop_layer();
  metal_fail_allocation = 2;
  metal_missing_attachments = metal_passes = 0;
  c.render(dl);
  EXPECT_EQ(metal_fail_allocation, 0);
  metal_fail_allocation = 0;
  EXPECT_EQ(metal_missing_attachments, 0);
  EXPECT_EQ(metal_passes, 3);  // canvas, enclosing layer, canvas again
  EXPECT_EQ(c.at(2, 4), rgb(0xFF0000));
  EXPECT_EQ(c.at(8, 4), rgb(0xFF0000));
  EXPECT_EQ(c.at(14, 4), rgb(0x0000FF));
  c.render(dl);  // the failed allocation did not poison the pool
  EXPECT_EQ(c.at(2, 4), rgb(0xFFFFFF));
  EXPECT_EQ(c.at(8, 4), rgb(0x00FF00));
}

TEST(metal_resize_overflow_and_failure_recovery) {
  String err;
  gpu::Backend* b = gpu::create_metal_backend(nullptr, &err);
  REQUIRE(b);
  DrawList dl;
  dl.reset();
  dl.rect({0, 0, 32, 32}, rgb(0xFF0000));
  dl.damage.push({0, 0, 32, 32});
  u8 px[4] = {};

  // Zero/negative dimensions on a fresh backend must not attempt a 0-sized canvas allocation.
  const V2i zero_sizes[] = {{100, 0}, {0, 100}, {0, 0}, {-16, 64}};
  metal_fail_canvas = 1;
  metal_passes = 0;
  for (V2i s : zero_sizes) {
    b->resize(s);
    b->render(dl);
    EXPECT(!b->read_pixels({0, 0, 1, 1}, px));
  }
  EXPECT_EQ(metal_fail_canvas, 1);
  metal_fail_canvas = 0;
  EXPECT_EQ(metal_passes, 0);

  b->resize({32, 32});
  b->render(dl);
  REQUIRE(b->read_pixels({16, 16, 17, 17}, px));
  EXPECT_EQ(px[0], 0xFF);

  // Zero-dimension resize with one large axis must not reallocate or clobber the existing canvas.
  const V2i zero_large[] = {{512, 0}, {0, 512}};
  metal_fail_canvas = 1;
  metal_passes = 0;
  for (V2i s : zero_large) {
    b->resize(s);
    b->render(dl);
    EXPECT(!b->read_pixels({0, 0, 1, 1}, px));
  }
  b->resize({32, 32});
  EXPECT_EQ(metal_fail_canvas, 1);
  metal_fail_canvas = 0;
  EXPECT_EQ(metal_passes, 0);
  memset(px, 0, sizeof px);
  REQUIRE(b->read_pixels({16, 16, 17, 17}, px));
  EXPECT_EQ(px[0], 0xFF);
  EXPECT_EQ(px[1], 0x00);
  EXPECT_EQ(px[2], 0x00);
  EXPECT_EQ(px[3], 0xFF);

  // Oversized resize overflowing 256-px align_up past INT32_MAX must preserve the canvas and
  // guard render()/read_pixels() while size exceeds canvas_size.
  metal_passes = 0;
  b->resize({INT32_MAX, 64});
  b->render(dl);
  EXPECT_EQ(metal_passes, 0);
  EXPECT(!b->read_pixels({0, 0, 1, 1}, px));

  // Failed canvas reallocation must preserve the previous canvas and guard render()/read_pixels().
  metal_fail_canvas = 1;
  metal_passes = 0;
  b->resize({512, 64});
  EXPECT_EQ(metal_fail_canvas, 0);
  metal_fail_canvas = 0;
  b->render(dl);
  EXPECT_EQ(metal_passes, 0);
  EXPECT(!b->read_pixels({0, 0, 1, 1}, px));

  // Shrinking back within the preserved canvas recovers cleanly.
  b->resize({32, 32});
  dl.reset();
  dl.rect({0, 0, 32, 32}, rgb(0x00FF00));
  dl.damage.push({0, 0, 32, 32});
  b->render(dl);
  REQUIRE(b->read_pixels({16, 16, 17, 17}, px));
  EXPECT_EQ(px[0], 0x00);
  EXPECT_EQ(px[1], 0xFF);
  EXPECT_EQ(px[2], 0x00);
  EXPECT_EQ(px[3], 0xFF);
  heap_delete(b);
}

TEST(gpu_parity_metal) {
  String err;
  gpu::Backend* b = gpu::create_metal_backend(nullptr, &err);
  REQUIRE(b);
  check_parity(b, 5);
}

TEST(gpu_moves_pixels_metal) {
  String err;
  gpu::Backend* b = gpu::create_metal_backend(nullptr, &err);
  REQUIRE(b);
  EXPECT(!b->moves_pixels());  // Paint still redraws until a native measurement justifies moving.
  check_moves(b);
}

TEST(gpu_moves_pixels_metal_refused_scratch) {
  String err;
  gpu::Backend* b = gpu::create_metal_backend(nullptr, &err);
  REQUIRE(b);
  constexpr i32 W = 8, H = 20, shift = 7;
  Canvas c(b, W, H), ref(W, H);
  DrawList dl;
  auto rows = [&](i32 start, i32 offset) {
    dl.reset();
    for (i32 y = start; y < H; ++y)
      dl.rect({0, (f32)y, W, (f32)(y + 1)}, rgb((u32)(y + offset) * 0x080808));
  };
  rows(0, 0);
  c.render(dl);
  rows(H - shift, shift);  // no quads at all for the surviving rows
  dl.damage.push({0, H - shift, W, H});
  dl.move = {{0, 0, W, H}, {0, -shift}};
  metal_fail_allocation = 1;
  c.render(dl);
  EXPECT_EQ(metal_fail_allocation, 0);
  metal_fail_allocation = 0;
  rows(0, shift);
  ref.render(dl);
  EXPECT_EQ(compare(c, ref, 0).over, 0);
}
#endif

// ---------------------------------------------------------------------------------------------
// Benchmarks: GPU time of shadows and transforms at 1920 x 1080 on every GPU backend, 20 frames per
// scene (median). They run with -v only (tests gpu_bench -v): parity tests cover correctness.

// Every GPU backend this machine has, offscreen. The caller deletes them.
u32 gpu_backends(gpu::Backend** out, u32 cap) {
  u32 n = 0;
  String err;
#if IW_OS_WINDOWS
  for (i32 adapter = 0; n < cap; adapter++) {
    err.clear();
    gpu::D3D11Device* device = gpu::d3d11_create_device({.debug = false, .adapter = adapter}, &err);
    if (!device) break;
    gpu::Backend* b = gpu::create_d3d11_backend(device, nullptr, &err);
    if (!b) continue;
    if (find(b->device(), Str("Basic Render")) >= 0) heap_delete(b);
    else out[n++] = b;
  }
#endif
#if IW_OS_MACOS
  if (gpu::Backend* b = gpu::create_metal_backend(nullptr, &err); b && n < cap) out[n++] = b;
#else
  if (gpu::Backend* b = gpu::create_gl_backend(nullptr, {.debug = false}, &err); b && n < cap) out[n++] = b;
#endif
  return n;
}

TEST(gpu_mixed_side_border_batch_parity) {
  DrawList dl;
  dl.reset();
  const f32 widths[] = {4, 1, 2, 3}, radii[] = {3, 3, 3, 3};
  const Color colors[] = {rgb(0xFF0000), rgb(0x00FF00), rgb(0x0000FF), rgb(0xFFFFFF)};
  dl.side_border({4, 4, 27, 24}, widths, colors, radii, gpu::BorderSolid);
  dl.shadow({40, 8, 52, 20}, 2, {3, 0}, 4, 2, rgb(0x00FF00));
  Rect local = {0, 4, 12, 24};
  const gpu::GradientStop stops[] = {{0, rgb(0xFF0000)}, {1, rgb(0x0000FF)}};
  dl.clip = dl.add_transform({2, 0, 0, 1, 68, 0});
  dl.fill_gradient(dl.rect(local, {}), dl.linear_gradient(local, 90, {stops, 2}));
  REQUIRE_EQ(dl.batches.len, 1);
  Canvas cpu(96, 32);
  cpu.render(dl);
  REQUIRE_EQ(cpu.at(14, 5), colors[0]);
  REQUIRE(cpu.at(53, 14).g > 64);  // the shadow is visible outside its source box
  REQUIRE(cpu.at(70, 14).r > 200 && cpu.at(89, 14).b > 200);

  gpu::Backend* backends[8];
  u32 n = gpu_backends(backends, IW_COUNT(backends) - 1);
#if IW_OS_WINDOWS
  String err;
  auto* device = gpu::d3d11_create_device({.debug = false, .warp = true}, &err);
  REQUIRE(device);
  auto* warp = gpu::create_d3d11_backend(device, nullptr, &err);
  REQUIRE(warp);
  backends[n++] = warp;
#endif
  if (!n) return test::skip("no offscreen GPU backend");
  const char* const regions[] = {"side border", "shadow", "transformed gradient"};
  for (u32 i = 0; i < n; i++) {
    Canvas actual(backends[i], cpu.w, cpu.h);
    actual.render(dl);
    for (i32 r = 0; r < 3; r++) {
      Diff d = compare_region(cpu, actual, {32*r, 0, 32*(r+1), cpu.h}, 2);
      EXPECTF(!d.over, "%.*s %s: %u pixels differ, worst %u at %d,%d",
              (int)backends[i]->name().len(), backends[i]->name().ptr, regions[r], d.over, d.worst, d.x, d.y);
    }
  }
}

// The grid of 10k boxes (100 x 100, overlapping) the benchmark scenes draw.
Rect bench_box(u32 i) {
  f32 x = (f32)(i % 100) * 19.2f, y = (f32)(i / 100) * 10.8f;
  return {x, y, x + 48, y + 24};
}

enum class BenchScene { Rects, TurnedRects, Shadows, BigShadows, Rings, SmallRects, Glyphs, LayeredRects, PopoverFade, Buttons, FadedButtons };

void bench_build(DrawList& dl, BenchScene s, gpu::Texture atlas = 0) {
  dl.reset();
  dl.clear = rgb(0xF4F4F5);
  if (s == BenchScene::LayeredRects) {  // the rect scene through one layer over the screen (group opacity)
    dl.damage.push({0, 0, 1920, 1080});
    dl.push_layer({0, 0, 1920, 1080}, 0.5f);
    for (u32 i = 0; i < 10000; i++) {
      gpu::Quad& q = dl.rounded(bench_box(i), rgb(0xFFFFFF), 6);
      q.border = gpu::fx(1);
      q.border_color = rgb(0xE4E4E7);
    }
    dl.pop_layer();
    return;
  }
  if (s == BenchScene::Buttons || s == BenchScene::FadedButtons) {  // 50 disabled buttons: through layers, or not
    dl.damage.push({0, 0, 1920, 1080});
    for (u32 i = 0; i < 50; i++) {
      f32 x = 40 + (f32)(i % 10) * 180, y = 40 + (f32)(i / 10) * 200;
      Rect b = {x, y, x + 150, y + 54};
      if (s == BenchScene::FadedButtons) dl.push_layer(b, 0.5f);
      dl.rounded(b, rgb(0x18181B), 9);
      dl.rounded({x + 20, y + 21, x + 130, y + 33}, rgb(0xFAFAFA), 2);
      if (s == BenchScene::FadedButtons) dl.pop_layer();
    }
    return;
  }
  if (s == BenchScene::PopoverFade) {  // a frame of a 400 x 300 popover fading in over the rects: its area only
    bench_build(dl, BenchScene::Rects);
    dl.damage.clear();
    Rect p = {760, 390, 1160, 690};
    dl.damage.push(rect_cover(p));
    dl.push_layer(p, 0.5f);
    dl.shadow(p, 8, {0, 4}, 6, -1, rgba(0x0000001A), false, true);
    gpu::Quad& q = dl.rounded(p, rgb(0xFFFFFF), 8);
    q.border = gpu::fx(1);
    q.border_color = rgb(0xE4E4E7);
    for (u32 i = 0; i < 48; i++) dl.rounded({p.x0 + 16, p.y0 + 16 + (f32)i * 5, p.x1 - 16, p.y0 + 19 + (f32)i * 5}, rgb(0x18181B), 1);
    dl.pop_layer();
    return;
  }
  dl.damage.push({0, 0, 1920, 1080});
  if (s == BenchScene::SmallRects) {  // the spike's rect scene: 100k translucent rounded rects, 6 to 30 px
    Rng rng;
    for (u32 i = 0; i < 100000; i++) {
      f32 x = rng.unit() * 1920, y = rng.unit() * 1080, w = rng.range(6, 30), h = w * rng.range(0.5f, 2);
      f32 alpha = rng.range(0.55f, 1), radius = rng.range(0, 0.5f) * min(w, h);
      dl.rounded({x, y, x + w, y + h}, with_alpha(rgb(0x5B8DEF), alpha), radius);
    }
    return;
  }
  if (s == BenchScene::Glyphs) {  // a screen of text: 30k 1:1 glyph quads at whole pixels
    for (u32 i = 0; i < 30000; i++) {
      f32 x = floorf((f32)(i % 200) * 9.5f), y = (f32)(i / 200) * 7;
      i32 u = (i32)(i * 9 % 248);
      dl.glyph({x, y, x + 8, y + 12}, {u, 0, u + 8, 12}, rgb(0x18181B), atlas);
    }
    return;
  }
  for (u32 i = 0; i < 10000; i++) {
    Rect r = bench_box(i);
    dl.clip = 0;
    switch (s) {
      case BenchScene::Rects:
      case BenchScene::TurnedRects: {
        if (s == BenchScene::TurnedRects)
          dl.clip = dl.add_transform(rotation({(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f}, (f32)(i * 7 % 360)));
        gpu::Quad& q = dl.rounded(r, rgb(0xFFFFFF), 6);
        q.border = gpu::fx(1);
        q.border_color = rgb(0xE4E4E7);
        break;
      }
      case BenchScene::Shadows: dl.shadow(r, 6, {0, 4}, 6, -1, rgba(0x0000001A)); break;   // shadow-md
      case BenchScene::BigShadows: dl.shadow(r, 6, {0, 20}, 25, -5, rgba(0x0000001A)); break;  // shadow-xl
      case BenchScene::Rings: dl.shadow(r, 6, {0, 0}, 0, 3, rgba(0x3B82F680)); break;  // focus ring
      case BenchScene::SmallRects:
      case BenchScene::Glyphs:
      case BenchScene::LayeredRects:
      case BenchScene::PopoverFade:
      case BenchScene::Buttons:
      case BenchScene::FadedButtons: break;
    }
  }
}

// F1: NaN in fixed-point / alpha conversion helpers must not cause float-cast-overflow UB.
TEST(gpu_fx_and_alpha_nan_safe) {
  EXPECT_EQ(gpu::fx(NAN), 0);
  EXPECT_EQ(gpu::sfx(NAN), 0);
  EXPECT_EQ(with_alpha(rgb(0xFF0000), NAN).a, 0);
}

// F1: non-finite quad, clip, or transform coordinates must be rejected with zero pixels touched and no UB.
TEST(gpu_cpu_nan_inputs_rejected) {
  Canvas c(64, 64);
  u8 rgba_data[8 * 8 * 4];
  memset(rgba_data, 0xFF, sizeof rgba_data);
  gpu::Texture rgba_tex = c.backend->texture_create(8, 8, gpu::TexFormat::RGBA8);
  c.backend->texture_update(rgba_tex, {0, 0, 8, 8}, rgba_data, 8);

  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x112233);
  dl.image({NAN, 0, 10, 10}, {0, 0, 8, 8}, rgba_tex);
  dl.rect({0, NAN, 10, 10}, rgb(0xFF0000));
  dl.rect({-INFINITY, 0, 10, 10}, rgb(0xFF0000));
  dl.shadow({NAN, 0, 10, 10}, 4, {0, 0}, 4, 0, rgb(0x00FF00));
  dl.clip = dl.add_clip({NAN, 0, 32, 32});
  dl.rect({0, 0, 32, 32}, rgb(0xFF0000));
  dl.clip = dl.add_transform({NAN, 0, 0, 1, 0, 0});
  dl.rect({0, 0, 32, 32}, rgb(0xFF0000));
  c.render(dl);
  EXPECT_EQ(c.at(4, 4), rgb(0x112233));
  EXPECT_EQ(c.at(16, 16), rgb(0x112233));
}

// F1: huge finite coordinates (> INT32_MAX) and non-finite/extreme UVs must not trigger
// float-cast-overflow UB or drop visible pixels under transformed, untransformed, or sampled paths.
TEST(gpu_cpu_huge_coords_no_overflow) {
  Canvas c(64, 64);
  u8 rgba_data[8 * 8 * 4];
  memset(rgba_data, 0xFF, sizeof rgba_data);
  gpu::Texture rgba_tex = c.backend->texture_create(8, 8, gpu::TexFormat::RGBA8);
  c.backend->texture_update(rgba_tex, {0, 0, 8, 8}, rgba_data, 8);
  u8 r8_data[8 * 8];
  memset(r8_data, 0xFF, sizeof r8_data);
  gpu::Texture r8_tex = c.backend->texture_create(8, 8, gpu::TexFormat::R8);
  c.backend->texture_update(r8_tex, {0, 0, 8, 8}, r8_data, 8);

  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x000000);
  dl.clip = dl.add_transform({1, 0, 0, 1, 0.5f, 0.0f});
  dl.rect({-3e9f, 32.0f, 3e9f, 64.0f}, rgb(0xFF0000));
  dl.rect({-10.0f, 56.0f, 3e9f, 64.0f}, rgb(0x00FF00));
  dl.clip = dl.add_clip({-3e9f, -3e9f, 3e9f, 3e9f}, gpu::CornerRadii{.tl = {8, 4}, .tr = {8, 4}, .br = {8, 4}, .bl = {8, 4}});
  dl.clip = dl.add_transform({1, 0, 0, 1, 0, 0});
  dl.rect({-3e9f, 0, 3e9f, 32}, rgb(0x224466));
  const f32 bw[4] = {2, 2, 2, 2};
  const Color bc[4] = {rgb(0xFF0000), rgb(0xFF0000), rgb(0xFF0000), rgb(0xFF0000)};
  const f32 br[4] = {4, 4, 4, 4};
  dl.side_border({-3e9f, 0, 3e9f, 32}, bw, bc, br, gpu::BorderSolid);
  dl.shadow({-3e9f, 0, 3e9f, 32}, gpu::CornerRadii{.tl = {8, 4}, .tr = {8, 4}, .br = {8, 4}, .bl = {8, 4}}, {0, 0}, 4, 0,
            rgba(0x00000040));
  c.render(dl);
  EXPECT_EQ(c.at(16, 16), rgb(0x224466));
  EXPECT_EQ(c.at(16, 48), rgb(0xFF0000));

  // Extreme / non-finite UV paths:
  // 1) Untransformed textured() where q.x1 - q.x0 overflows to +inf.
  // 2) Transformed QuadGlyph where l.x - q.x0 overflows to +inf, feeding u == +inf into sample_f().
  // 3) Transformed QuadGlyph under extreme downscale and upscale transforms into sample_f().
  dl.reset();
  dl.clear = rgb(0x000000);
  dl.image({-3e38f, 0, 3e38f, 16}, {0, 0, 8, 8}, rgba_tex);
  dl.glyph({-3e38f, 16, 3e38f, 32}, {0, 0, 8, 8}, rgb(0x00FF00), r8_tex);
  dl.clip = dl.add_transform({1, 0, 0, 1, -1.8e38f, 0});
  dl.glyph({-1.7e38f, 32, 1.7e38f, 48}, {0, 0, 8, 8}, rgb(0xFF0000), r8_tex);
  dl.clip = dl.add_transform({1e-11f, 0, 0, 1.0f, -1.8e27f, 0});
  dl.glyph({-1.7e38f, 48, 1.7e38f, 64}, {0, 0, 8, 8}, rgb(0x0000FF), r8_tex);
  c.render(dl);
  EXPECT_EQ(c.at(16, 8), rgb(0xFFFFFF));
  EXPECT_EQ(c.at(16, 24), rgb(0x00FF00));
  EXPECT_EQ(c.at(16, 40), rgb(0xFF0000));
  EXPECT_EQ(c.at(16, 56), rgb(0x0000FF));

  dl.reset();
  dl.clear = rgb(0x000000);
  dl.clip = dl.add_transform({1e9f, 0, 0, 1e9f, 0, 0});
  dl.glyph({0, 0, 8, 8}, {0, 0, 8, 8}, rgb(0xABCDEF), r8_tex);
  c.render(dl);
  EXPECT_EQ(c.at(16, 16), rgb(0xABCDEF));
}

static DrawList zero_width_stop_gradient_dl() {
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x000000);
  gpu::GradientStop stops[2] = {{0.0f, rgb(0xFF0000)}, {0.0f, rgb(0x0000FF)}};
  const f32 zero_lin[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  u16 g_lin = dl.add_gradient(gpu::GradientLinear, zero_lin, {stops, 2});
  dl.fill_gradient(dl.rect({0, 0, 16, 16}, {}), g_lin);
  const f32 zero_rad[4] = {24.0f, 8.0f, 0.0f, 0.0f};
  u16 g_rad = dl.add_gradient(gpu::GradientRadial, zero_rad, {stops, 2});
  dl.fill_gradient(dl.rect({16, 0, 32, 16}, {}), g_rad);
  // Distant conic center overflows length(l - center) to +inf so aa == 0; x = 8.5 puts pixel
  // (8, 24) directly on the seam (dx == 0 -> t == 0), covering seam_weight(0, 0).
  const f32 far_conic_seam[4] = {8.5f, 1e20f, 0.0f, 0.0f};
  u16 g_conic_seam = dl.add_gradient(gpu::GradientConic, far_conic_seam, {stops, 2});
  dl.fill_gradient(dl.rect({0, 16, 16, 32}, {}), g_conic_seam);
  const f32 far_conic[4] = {0.0f, 1e20f, 0.0f, 0.0f};
  u16 g_conic = dl.add_gradient(gpu::GradientConic, far_conic, {stops, 2});
  dl.fill_gradient(dl.rect({16, 16, 32, 32}, {}), g_conic);
  return dl;
}

// F2: coincident gradient stops with aa == 0 must not compute 0/0 = NaN in stop_blend/seam_weight.
TEST(gpu_gradient_zero_width_stops_no_nan) {
  Canvas c(32, 32);
  DrawList dl = zero_width_stop_gradient_dl();
  feclearexcept(FE_INVALID);
  c.render(dl);
  EXPECT_EQ(fetestexcept(FE_INVALID), 0);
  EXPECT_EQ(c.at(8, 8), rgb(0x0000FF));
  EXPECT_EQ(c.at(24, 8), rgb(0x0000FF));
  EXPECT_EQ(c.at(8, 24), rgb(0x0000FF));
  EXPECT_EQ(c.at(24, 24), rgb(0x0000FF));
}

#if !IW_OS_MACOS
TEST(gpu_gl_gradient_zero_width_stops_no_nan) {
  gpu::Backend* gl = test_gl_backend();
  if (!gl) return;
  Canvas glc(gl, 32, 32);
  DrawList dl = zero_width_stop_gradient_dl();
  glc.render(dl);
  EXPECT_EQ(glc.at(8, 8), rgb(0x0000FF));
  EXPECT_EQ(glc.at(24, 8), rgb(0x0000FF));
  EXPECT_EQ(glc.at(8, 24), rgb(0x0000FF));
  EXPECT_EQ(glc.at(24, 24), rgb(0x0000FF));
}
#endif

static void check_move_pixels_overflow_deltas(gpu::Backend* b) {
  Canvas c(b, 64, 64);
  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x112233);
  c.render(dl);
  const V2i extreme[] = {
      {INT32_MIN, 0}, {-2147483600, 0}, {0, INT32_MIN}, {INT32_MAX, INT32_MAX}, {INT32_MIN, INT32_MIN},
  };
  for (V2i d : extreme) {
    dl.reset();
    dl.clear = rgb(0x445566);
    dl.move = {{0, 0, 64, 64}, d};
    c.render(dl);
    EXPECT_EQ(c.at(32, 32), rgb(0x445566));
  }
}

// F3: extreme negative/positive move deltas must not overflow signed i32 in CPU or GL move_pixels.
TEST(gpu_move_pixels_overflow_deltas) { check_move_pixels_overflow_deltas(gpu::create_cpu_backend(nullptr)); }

#if !IW_OS_MACOS
TEST(gpu_gl_move_pixels_overflow_deltas) {
  gpu::Backend* gl = test_gl_backend();
  if (!gl) return;
  check_move_pixels_overflow_deltas(gl);
}
#endif

// F4: CpuBackend::textured direct 1:1, sampled, and transformed paths must treat R8 as (r, 0, 0, 1)
// when drawn as QuadImage and must not over-read R8 or misread RGBA8 drawn as QuadGlyph.
TEST(gpu_cpu_r8_texture_as_image) {
  Canvas c(32, 32);
  u8 r8_data[16 * 16];
  memset(r8_data, 0xCC, sizeof r8_data);
  gpu::Texture r8 = c.backend->texture_create(16, 16, gpu::TexFormat::R8);
  c.backend->texture_update(r8, {0, 0, 16, 16}, r8_data, 16);

  u8 rgba_data[16 * 16 * 4];
  for (u32 i = 0; i < 16 * 16; i++) {
    rgba_data[i * 4 + 0] = 0x80;  // R
    rgba_data[i * 4 + 1] = 0x00;  // G
    rgba_data[i * 4 + 2] = 0x00;  // B
    rgba_data[i * 4 + 3] = 0xFF;  // A
  }
  gpu::Texture rgba_t = c.backend->texture_create(16, 16, gpu::TexFormat::RGBA8);
  c.backend->texture_update(rgba_t, {0, 0, 16, 16}, rgba_data, 16);

  DrawList dl;
  dl.reset();
  dl.clear = rgb(0x102030);
  dl.image({0, 0, 16, 16}, {0, 0, 16, 16}, r8);
  dl.glyph({16, 0, 32, 16}, {0, 0, 16, 16}, rgb(0xFFFFFF), rgba_t);
  // Stretched 8x8 -> 16x16 forces sample() on R8 image; transformed forces sample_f().
  dl.image({16, 16, 32, 32}, {0, 0, 8, 8}, r8);
  dl.clip = dl.add_transform({1, 0, 0, 1, 0.5f, 0.0f});
  dl.image({0, 16, 16, 32}, {0, 0, 16, 16}, r8);
  c.render(dl);
  // R8 sampled as image matches GPU R8 hardware format (r, 0, 0, 1) -> premultiplied (0xCC, 0, 0, 0xFF).
  EXPECT_EQ(c.at(8, 8), rgb(0xCC0000));
  EXPECT_EQ(c.at(24, 24), rgb(0xCC0000));
  EXPECT_EQ(c.at(8, 24), rgb(0xCC0000));
  // RGBA8 sampled as glyph uses red channel (0x80) over 0x102030 at both 4-byte-aligned and
  // unaligned columns without over-read or channel carry.
  EXPECT_EQ(c.at(24, 8), rgb(0x889098));
  EXPECT_EQ(c.at(25, 8), rgb(0x889098));
}

// F5: bilinear tap indexing shared by sample() and sample_f() must use 64-bit arithmetic when
// ya * w >= 2^31 (and >= 2^32) and clamp non-finite/extreme UVs without allocating gigabytes.
TEST(gpu_cpu_large_r8_sample_index) {
  gpu::cpu_detail::BilinearTaps b = gpu::cpu_detail::bilinear_taps(65536, 32769, 2.0f, 32768.0f);
  EXPECT_EQ(b.i00, (usize)32767 * 65536 + 1);
  EXPECT_EQ(b.i10, (usize)32767 * 65536 + 2);
  EXPECT_EQ(b.i01, (usize)32768 * 65536 + 1);  // 0x80000001: overflows signed i32
  EXPECT_EQ(b.i11, (usize)32768 * 65536 + 2);
  EXPECT_EQ(b.w00, 0.25f);
  EXPECT_EQ(b.w10, 0.25f);
  EXPECT_EQ(b.w01, 0.25f);
  EXPECT_EQ(b.w11, 0.25f);

  gpu::cpu_detail::BilinearTaps b32 = gpu::cpu_detail::bilinear_taps(65536, 65537, 2.5f, 65536.5f);
  EXPECT_EQ(b32.i00, (usize)65536 * 65536 + 2);  // 0x100000002: overflows u32 as well
  EXPECT_EQ(b32.i11, (usize)65536 * 65536 + 3);

  gpu::cpu_detail::BilinearTaps bmax = gpu::cpu_detail::bilinear_taps(INT32_MAX, 1, INFINITY, 0.5f);
  EXPECT_EQ(bmax.i00, (usize)(INT32_MAX - 1));
  EXPECT_EQ(bmax.i11, (usize)(INT32_MAX - 1));

  const f32 extreme_uvs[] = {NAN, INFINITY, -INFINITY, 3e38f, -3e38f};
  for (f32 u : extreme_uvs) {
    for (f32 v : extreme_uvs) {
      gpu::cpu_detail::BilinearTaps t = gpu::cpu_detail::bilinear_taps(8, 8, u, v);
      EXPECT(t.i00 < 64 && t.i10 < 64 && t.i01 < 64 && t.i11 < 64);
      f32 sum = t.w00 + t.w10 + t.w01 + t.w11;
      EXPECT(isfinite(sum) && fabsf(sum - 1.0f) < 1e-5f);
    }
  }
}

// premultiply_f's channel scale without a division: the same f32 as the division, for every byte.
TEST(gpu_cpu_unorm8_matches_division) {
  volatile f32 k255 = 255.0f;  // divided at run time, as premultiply_f did
  for (u32 v = 0; v < 256; v++) {
    f32 want = (f32)v / k255, got = gpu::cpu_detail::unorm8(v);
    u32 want_bits, got_bits;
    memcpy(&want_bits, &want, sizeof(f32));
    memcpy(&got_bits, &got, sizeof(f32));
    EXPECT_EQ(got_bits, want_bits);
  }
}

// F6: unclosed push_layer() must panic in both Debug and Release instead of looping forever.
ISOLATED_TEST(gpu_plan_frame_unclosed_layer_panics) {
  DrawList dl;
  dl.reset();
  dl.push_layer({0, 0, 16, 16}, 0.0f);
  dl.rect({0, 0, 16, 16}, rgb(0xFF0000));
  gpu::FramePlan plan;
  RectI dmg = {0, 0, 16, 16};
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "dl.layer == kNoLayer") ? 0 : 1); });
  gpu::plan_frame(dl, &dmg, 1, &plan);
  EXPECT(false);
}

// F6: corrupt layer end_layer <= li must panic in FramePlanner::range() in both Debug and Release.
ISOLATED_TEST(gpu_plan_frame_corrupt_layer_end_panics) {
  DrawList dl;
  dl.reset();
  dl.push_layer({0, 0, 16, 16}, 0.0f);
  dl.rect({0, 0, 16, 16}, rgb(0xFF0000));
  dl.pop_layer();
  dl.layers[0].end_layer = 0;
  gpu::FramePlan plan;
  RectI dmg = {0, 0, 16, 16};
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "l.end_layer > li") ? 0 : 1); });
  gpu::plan_frame(dl, &dmg, 1, &plan);
  EXPECT(false);
}

TEST(gpu_bench_shadows_transforms) {
  if (!test::verbose()) return test::skip("benchmark requires -v");
  static const char* const kNames[] = {"10k rounded rects",       "10k turned rects",   "10k shadows (shadow-md)",
                                       "10k shadows (shadow-xl)", "10k rings (blur 0)", "100k small rects (spike)",
                                       "30k glyphs", "10k rects in a layer", "popover fade (400x300)",
                                       "50 buttons", "50 buttons in layers"};
  gpu::Backend* backends[8];
  u32 n = gpu_backends(backends, 8);
  constexpr u32 kFrames = 20, kWarmup = 2;
  DrawList dl;
  u8 coverage[256 * 16];
  for (u32 i = 0; i < IW_COUNT(coverage); i++) coverage[i] = (u8)(i * 37 % 251);
  for (u32 bi = 0; bi < n; bi++) {
    gpu::Backend* b = backends[bi];
    b->resize({1920, 1080});
    b->set_vsync(false);
    gpu::Texture atlas = b->texture_create(256, 16, gpu::TexFormat::R8);
    b->texture_update(atlas, {0, 0, 256, 16}, coverage, 256);
    printf("  %.*s, %.*s:\n", (int)b->name().len(), b->name().ptr, (int)b->device().len(), b->device().ptr);
    for (u32 s = 0; s < IW_COUNT(kNames); s++) {
      bench_build(dl, (BenchScene)s, atlas);
      f64 gpu_ms[kFrames], cpu_ms[kFrames];
      u32 got = 0;
      for (u32 f = 0; f < kFrames + kWarmup; f++) {
        b->render(dl);
        b->finish();
        if (f >= kWarmup && b->stats().gpu_ms >= 0) {
          gpu_ms[got] = b->stats().gpu_ms;
          cpu_ms[got++] = b->stats().cpu_ms;
        }
      }
      EXPECTF(!b->device_lost(), "%s: device lost", kNames[s]);
      if (got == 0) continue;
      for (u32 i = 1; i < got; i++)  // insertion sort, for the medians
        for (u32 j = i; j > 0 && gpu_ms[j - 1] > gpu_ms[j]; j--) swap(gpu_ms[j - 1], gpu_ms[j]);
      for (u32 i = 1; i < got; i++)
        for (u32 j = i; j > 0 && cpu_ms[j - 1] > cpu_ms[j]; j--) swap(cpu_ms[j - 1], cpu_ms[j]);
      printf("    %-26s gpu %7.3f ms (min %.3f)  cpu %.3f ms\n", kNames[s], gpu_ms[got / 2], gpu_ms[0], cpu_ms[got / 2]);
    }
    heap_delete(b);
  }
}
}  // namespace iw::test_gpu