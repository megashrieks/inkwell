#pragma once
#include "base/math.h"

namespace iw::ui::paint_detail {

constexpr i32 kMaxPaintCoord = 1 << 29;
// v truncated to device px within +-kMaxPaintCoord, NaN as 0. Selects and min/max, no branch: the edges of
// a rect clamp together in vector lanes.
IW_INLINE i32 clamp_px(f32 v) {
  constexpr f32 kMax = (f32)kMaxPaintCoord;
  return (i32)min(max(v == v ? v : 0.0f, -kMax), kMax);
}
IW_INLINE RectI clamp_rect_i(Rect r) { return {clamp_px(r.x0), clamp_px(r.y0), clamp_px(r.x1), clamp_px(r.y1)}; }

}  // namespace iw::ui::paint_detail
