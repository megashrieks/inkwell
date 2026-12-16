#pragma once
#include "text/colr_v0_private.h"
#include "text/glyph_atlas.h"

namespace iw::text::detail {

// Private CPU draw-list path. Table spans belong to this face. The caller owns
// advance, placement, atlas texture creation, upload and redraw. False leaves list and atlas
// untouched: emit the ordinary monochrome glyph instead.
inline bool emit_colr_cpu(gpu::DrawList* dl, GlyphAtlas* atlas, const Font& face,
                          Slice<const u8> colr, Slice<const u8> cpal, u16 glyph, u16 palette,
                          Color foreground, f32 px, u32 sub, u8 synth, V2 pen) {
  // Bound both validation work and emitted masks before painting any prefix.
  auto stack = ColrLayers::find(colr, cpal, face.num_glyphs, glyph, palette, 32);
  ColrLayer layer;
  if (!stack.next(foreground, &layer)) return false;
  do {
    if (!layer.ink.a) continue;
    GlyphBitmap b;
    atlas_glyph(atlas, face, layer.glyph, px, sub, &b, glyph_style(synth, layer.ink));
    if (b.w) dl->glyph(glyph_rect(b, pen.x, pen.y), glyph_texels(b), layer.ink, atlas->texture);
  } while (stack.next(foreground, &layer));
  return true;
}

}  // namespace iw::text::detail
