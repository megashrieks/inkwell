#pragma once
#include "text/glyph_atlas.h"

namespace iw::text {

// One append-only RGBA8 glyph page. Each rect has its own one-texel clamp-to-edge
// border for bilinear sampling and stays valid until the page is destroyed.
// Construct only for color glyphs. First insertion allocates 256 KiB of CPU texels;
// first upload adds 256 KiB of backend texels, excluding packing and driver metadata.
// The backend must outlive the page, and the page must outlive rendering its draw lists.
class ColorGlyphPage {
 public:
  static constexpr i32 side = 256;
  explicit ColorGlyphPage(gpu::Backend& backend) : backend_(backend) {}
  ~ColorGlyphPage();
  ColorGlyphPage(const ColorGlyphPage&) = delete;
  ColorGlyphPage& operator=(const ColorGlyphPage&) = delete;

  // Probe before decoding. A key must distinguish all sources of different pixels
  // (e.g. face, format, strike and glyph). Missing keys have an empty rect.
  RectI find(u64 key) const;
  // Tests the same padded skyline as insertion, without allocating or reserving.
  bool can_fit(V2i size) const;
  // Existing keys return their rect without reading pixels. On a miss, copy tightly
  // packed, top-down premultiplied RGBA8 (up to 254 x 254). Invalid input or a
  // full page returns an empty rect without evicting earlier glyphs.
  RectI insert(u64 key, V2i size, Slice<const u8> premultiplied);
  // Flush pending texels once before drawing with DrawList::image. Zero on an
  // empty page or failed texture creation; a later upload can retry.
  gpu::Texture upload();

 private:
  gpu::Backend& backend_;
  gpu::Texture texture_ = 0;
  GlyphAtlas::Plot plot_;
  HashMap<u64, RectI> entries_;
  Array<u8> pixels_;
  RectI dirty_;
};

}  // namespace iw::text
