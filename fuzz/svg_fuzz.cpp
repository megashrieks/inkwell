// libFuzzer target: SVG geometry is untrusted input (pasted or loaded SVGs, icon sets). Parses path
// data or a point list, strokes the result like an icon and fills the union with both fillers.
// The last byte selects the parser and the stroke style, so plain text seeds ("M4 12h16\n") work.
#include "base/base.h"
#include "gfx/path.h"
#include "gfx/stroke.h"
#include "gfx/svg.h"

using namespace iw;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  u8 sel = data[size - 1];
  Str text((const char*)data, size - 1);
  gfx::Path path;
  if (sel & 0x80) (void)gfx::svg_polyline(text, (sel & 0x40) != 0, &path);
  else (void)gfx::svg_path(text, &path);

  constexpr f32 s = 32.0f / 24.0f;  // a 24 unit viewBox drawn at 32 px
  gfx::StrokeStyle style = {.width = (f32)(1 + (sel & 3)),
                            .cap = (gfx::LineCap)((sel >> 2) % 3),
                            .join = (gfx::LineJoin)((sel >> 4) % 3)};
  gfx::Path stroked;
  gfx::stroke_path(path, style, gfx::kFillTolerance / s, &stroked);

  static u8 mask[32 * 32];
  gfx::Xform m = {.a = s, .d = s};
  gfx::FillLayer layers[2] = {
      {.path = &stroked, .m = m},
      {.path = &path, .m = m, .rule = (sel & 0x20) ? gfx::FillRule::EvenOdd : gfx::FillRule::NonZero},
  };
  gfx::fill_layers(Slice<const gfx::FillLayer>(layers, 2), mask, 32, 32, 32);
  gfx::fill_path(path, m, mask, 32, 32, 32);
  return 0;
}

#include "gfx/raster.cpp"
#include "gfx/stroke.cpp"
#include "gfx/svg.cpp"
#include "base/base.cpp"
