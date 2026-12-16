#pragma once
#include "text/glyph_atlas.h"

namespace iw::text::detail {

enum class MaskOutline { Failed, Empty, Ink };
struct PreparedMask {
  gfx::Xform matrix;
  GlyphBitmap bitmap;
};

// Separates outline failure from a successfully empty device-pixel footprint.
// On Ink, path and plan stay paired until the caller fills or discards the mask.
MaskOutline prepare_mask(gfx::Path& path, const Font& face, u16 glyph, u32 quarter_px,
                         u32 sub, u32 style, i32 plot_side, PreparedMask& plan);
bool fill_mask(GlyphAtlas& atlas, const gfx::Path& path, const PreparedMask& plan, u32 style, GlyphBitmap& out);

}  // namespace iw::text::detail
