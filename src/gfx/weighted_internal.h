#pragma once
#include "gfx/stroke.h"

namespace iw::gfx::weighted {

// Verbs ending edges on the inward side of the first silhouette. Open silhouettes
// return to their starting point along a straight seam, so this side is a loop too.
struct Interior {
  u32 begin = 0, end = 0;
  bool only = false;
};
void stroke(const Path& path, const StrokeStyle& style, f32 tolerance, Path* out, Interior* inner);
void fill(Slice<const FillLayer> layers, Interior inner, u8* out, i32 w, i32 h, i32 stride, f32 tolerance);

}  // namespace iw::gfx::weighted
