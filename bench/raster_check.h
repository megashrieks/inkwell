#pragma once
#include "base/math.h"

namespace iw::bench {
// A visible text label has both background and ink inside its own box.
// Ignore all other pixels: header or sibling damage is not a rendered row.
inline bool raster_label_has_ink(const u32* pixels, V2i size, Rect label) {
  i32 x0 = (i32)ceilf(label.x0), y0 = (i32)ceilf(label.y0);
  i32 x1 = (i32)floorf(label.x1), y1 = (i32)floorf(label.y1);
  if (x0 < 0 || y0 < 0 || x1 > size.x || y1 > size.y || x0 >= x1 || y0 >= y1) return false;
  u32 bg = pixels[y0 * size.x + x0];
  for (i32 y = y0; y < y1; y++)
    for (i32 x = x0; x < x1; x++)
      if (pixels[y * size.x + x] != bg) return true;
  return false;
}
}  // namespace iw::bench
