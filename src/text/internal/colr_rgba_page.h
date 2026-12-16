#pragma once
#include "text/colr_v0_private.h"
#include "text/internal/color_glyph_page.h"
#include "text/internal/glyph_mask.h"

namespace iw::text::detail {

struct ColrPageRequest {
  // Unique on this page to the immutable face/tables, glyph, palette, foreground,
  // size, subpixel phase, synthesis and cell. Pen position on screen is not part of it.
  u64 key;
  RectI cell;  // device pixels relative to the snapped pen, not a crop
  u16 glyph, palette;
  Color foreground;
  f32 px;
  u32 sub = 0;
  u8 synth = 0;
};

// Reuse this workspace across color requests. It never uses the destination
// backend for baking or retains a face, table span or page. The caller owns advance.
class ColrPageBaker {
 public:
  ColrPageBaker() = default;
  ColrPageBaker(const ColrPageBaker&) = delete;
  ColrPageBaker& operator=(const ColrPageBaker&) = delete;
  ~ColrPageBaker() {
    if (cpu_) {
      atlas_destroy(&masks_);
      heap_delete(cpu_);
    }
  }

  // True with empty texels means handled without ink. False leaves the page
  // untouched: use the ordinary glyph. Draw a nonempty result at pen + cell.
  // Baked pixels are composed on transparent. Blending that 8-bit result over
  // another backdrop may round differently from blending each layer over it.
  bool bake(ColorGlyphPage& page, const Font& face, Slice<const u8> colr, Slice<const u8> cpal,
            const ColrPageRequest& g, RectI* texels) {
    *texels = {};
    constexpr i32 limit = ColorGlyphPage::side - 2;
    const i64 w = (i64)g.cell.x1 - g.cell.x0, h = (i64)g.cell.y1 - g.cell.y0;
    if (w <= 0 || w > limit || h <= 0 || h > limit || !(g.px > 0 && g.px <= limit) ||
        g.sub >= kSubpixel || (g.synth & ~(GlyphBold | GlyphOblique))) return false;
    *texels = page.find(g.key);
    if (!texels->empty()) return true;
    if (!colr.data || !cpal.data) return false;

    const V2i size{(i32)w, (i32)h};
    auto stack = ColrLayers::find(colr, cpal, face.num_glyphs, g.glyph, g.palette, 32);
    ColrLayer layer;
    if (!stack.next(g.foreground, &layer)) return false;
    const u32 quarter_px = (u32)(g.px * 4 + 0.5f);
    bool drawing = false;
    do {
      if (!layer.ink.a) continue;
      const u32 style = glyph_style(g.synth, layer.ink);
      // Only this bake's layers can share masks. Face, size, phase and synth
      // are fixed here; the per-layer luminance bucket is not.
      const u64 mask_key = (u64)layer.glyph << 8 | style;
      GlyphBitmap bitmap;
      if (const GlyphBitmap* hit = drawing ? atlas_find(&masks_, mask_key) : nullptr) {
        bitmap = *hit;
      } else {
        PreparedMask plan;
        const auto result = prepare_mask(masks_.path, face, layer.glyph, quarter_px, g.sub,
                                         style, ColorGlyphPage::side, plan);
        if (result == MaskOutline::Failed) return false;
        if (result == MaskOutline::Empty) continue;
        const auto& b = plan.bitmap;
        RectI ink{b.ox, b.oy, b.ox + b.dw, b.oy + b.dh};
        if (!(intersect(ink, g.cell) == ink)) return false;
        if (!drawing) {
          // A full page must still handle a legitimate inkless stack. Only
          // probe once the first real layer is known, before filling any mask.
          if (!page.can_fit(size)) return false;
          if (!cpu_) {
            cpu_ = gpu::create_cpu_backend(nullptr, {.threads = 1});
            atlas_init(&masks_, ColorGlyphPage::side, ColorGlyphPage::side);
            atlas_upload(&masks_, cpu_);
          } else {
            atlas_clear(&masks_);
          }
          atlas_begin_frame(&masks_);
          draw_.reset();
          drawing = true;
        }
        if (!fill_mask(masks_, masks_.path, plan, style, bitmap) || masks_.redraw) return false;
        atlas_remember(&masks_, mask_key, bitmap);
      }
      draw_.glyph(glyph_rect(bitmap, -(f32)g.cell.x0, -(f32)g.cell.y0),
                  glyph_texels(bitmap), layer.ink, masks_.texture);
    } while (stack.next(g.foreground, &layer));
    if (!drawing) return true;
    const RectI area{0, 0, size.x, size.y};
    atlas_upload(&masks_, cpu_);
    cpu_->resize(size);
    draw_.clear = {};
    draw_.damage.push(area);
    cpu_->render(draw_);
    ArenaScope scope(scratch());
    const usize bytes = (usize)(w * h * 4);
    u8* pixels = arena_array<u8>(scope.arena, bytes);
    if (!cpu_->read_pixels(area, pixels)) return false;
#ifdef IW_TEST_COLR_READBACK
    IW_TEST_COLR_READBACK(bytes);
#endif
    *texels = page.insert(g.key, size, {pixels, bytes});
    return !texels->empty();
  }

 private:
  friend struct ColrPageBakerTestAccess;
  gpu::Backend* cpu_ = nullptr;
  GlyphAtlas masks_;
  gpu::DrawList draw_;
};

}  // namespace iw::text::detail
