// libFuzzer target: font files are untrusted input. Exercises the color glyph path of the glyph
// atlas (#275): COLR/CPAL layers composited from outlines, sbix and CBDT/CBLC strikes decoded,
// scaled and placed into the RGBA color atlas, at a size below and above the usual strikes.
//   build.bat fuzz / ./build.sh fuzz      build every fuzz/*_fuzz.cpp
//   tools\fuzz.ps1 -Target color_glyph     run it (seed it with color fonts)
#include "base/base.h"
#include "text/font.h"
#include "text/glyph_atlas.h"

using namespace iw;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  text::Font f;
  if (!text::font_init(&f, data, size, 0)) return 0;
  if (f.color) {
    text::GlyphAtlas atlas;
    text::atlas_init(&atlas, 256, 512);
    static const f32 kSizes[] = {12, 109, 300};
    u32 n = min<u32>(f.num_glyphs, 48);
    for (f32 px : kSizes) {
      for (u32 g = 0; g < n; g++) {
        text::GlyphBitmap out;
        if (text::atlas_color_glyph(&atlas, f, (u16)g, px, 0, (u8)(g & 3), rgb(0x336699), &out)) {
          IW_CHECK(atlas.color && out.x + out.w <= atlas.color->atlas.size && out.y + out.h <= atlas.color->atlas.size);
        }
      }
      text::atlas_begin_frame(&atlas);
    }
    text::atlas_destroy(&atlas);
  }
  text::font_unload(&f);
  return 0;
}

#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "gfx/raster.cpp"
#include "text/font.cpp"
#include "text/glyph_atlas.cpp"
#include "base/base.cpp"
