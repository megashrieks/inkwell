#pragma once
#include "base/array.h"
#include "base/math.h"

namespace iw::ui::scroll_detail {

// Offsets are finite logical pixels; limit is the nonnegative scroll_max for this axis.
// Compare reachable positions, not raw stops. Stops need not be sorted or unique.
inline f32 snap_axis(f32 proposed, f32 limit, Slice<const f32> stops) {
  f32 pos = clamp(proposed, 0.0f, limit);
  if (stops.empty() || limit == 0) return pos;
  f32 below = -1, above = -1;
  for (f32 stop : stops) {
    f32 target = clamp(stop, 0.0f, limit);
    if (target == pos) return pos;
    if (target < pos) below = max(below, target);
    else if (above < 0 || target < above) above = target;
  }
  if (below < 0) return above;
  if (above < 0) return below;
  return (f64)pos - below <= (f64)above - pos ? below : above;
}

// A move from `from` toward proposed (a wheel notch, a key, a fling's natural end): of the
// reachable stops past from in the move's direction (by more than half a px), the one nearest
// proposed, so a move always gets to the next stop and a long one may skip some. None that way, or
// no move: the nearest stop.
inline f32 snap_toward(f32 from, f32 proposed, f32 limit, Slice<const f32> stops) {
  f32 pos = clamp(proposed, 0.0f, limit);
  if (stops.empty() || limit == 0 || proposed == from) return snap_axis(proposed, limit, stops);
  const f32 dir = proposed > from ? 1.0f : -1.0f;
  f32 best = 0, gap = -1;
  for (f32 stop : stops) {
    f32 target = clamp(stop, 0.0f, limit);
    if ((target - from) * dir <= 0.5f) continue;
    f32 d = fabsf(target - pos);
    if (gap < 0 || d < gap || (d == gap && target < best)) {
      best = target;
      gap = d;
    }
  }
  return gap < 0 ? snap_axis(proposed, limit, stops) : best;
}

// Resolve once when choosing a destination. No retained stops, timer, or frame callback.
inline V2 snap_target(V2 proposed, V2 limit, Slice<const f32> x, Slice<const f32> y) {
  return {snap_axis(proposed.x, limit.x, x), snap_axis(proposed.y, limit.y, y)};
}

}  // namespace iw::ui::scroll_detail
