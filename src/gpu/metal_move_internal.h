#pragma once
#include "gpu/gpu.h"

namespace iw::gpu::metal_detail {

// kNoLayer denotes the canvas on either side of a blit. Return the acquired layer for release
// after encoding, or kNoLayer if no scratch was used.
template<typename Acquire, typename Blit>
u32 encode_move(const PixelMove& m, V2i size, Acquire acquire, Blit blit) {
  RectI r = intersect(m.rect, {0, 0, size.x, size.y});
  i32 dx = m.delta.x, dy = m.delta.y;
  if (r.empty() || (!dx && !dy) || dx <= -r.w() || dx >= r.w() || dy <= -r.h() || dy >= r.h()) return kNoLayer;
  RectI src = {r.x0 - min(dx, 0), r.y0 - min(dy, 0), r.x1 - max(dx, 0), r.y1 - max(dy, 0)};
  u32 scratch = acquire(src.w(), src.h());
  if (scratch != kNoLayer) {
    blit(kNoLayer, src, scratch, {0, 0});
    blit(scratch, {0, 0, src.w(), src.h()}, kNoLayer, {src.x0 + dx, src.y0 + dy});
    return scratch;
  }

  // The draw list may contain only the exposed strip. Copy in place like memmove: take the
  // leading edge first, in strips no wider (or taller) than the shift so no blit overlaps itself.
  i32 shift = dy ? dy : dx, length = dy ? src.h() : src.w();
  for (i32 left = length; left > 0;) {
    i32 n = min(left, shift > 0 ? shift : -shift);
    i32 offset = shift > 0 ? left - n : length - left;
    RectI strip = src;
    if (dy) {
      strip.y0 += offset;
      strip.y1 = strip.y0 + n;
    } else {
      strip.x0 += offset;
      strip.x1 = strip.x0 + n;
    }
    blit(kNoLayer, strip, kNoLayer, {strip.x0 + dx, strip.y0 + dy});
    left -= n;
  }
  return kNoLayer;
}

}  // namespace iw::gpu::metal_detail
