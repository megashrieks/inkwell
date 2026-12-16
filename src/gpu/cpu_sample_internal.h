#pragma once
#include "base/core.h"

namespace iw::gpu::cpu_detail {

// A channel byte v as v / 255, without dividing: the f64 product rounds to the same f32 as
// (f32)v / 255.0f for all 256 values (gpu_cpu_unorm8_matches_division). The compiler computes
// 2 such quotients in a 4-lane divide whose 2 spare lanes are 0 / 0, which raises FE_INVALID.
IW_INLINE f32 unorm8(u32 v) { return (f32)((f64)v * (1.0 / 255.0)); }

struct BilinearTaps {
  usize i00, i10, i01, i11;
  f32 w00, w10, w01, w11;
};

// Bilinear tap indices (64-bit, so textures with w * h >= 2^31 do not overflow i32) and weights
// at texel coordinates (u, v) with centers at +0.5, clamped to edge before float-to-int.
IW_INLINE BilinearTaps bilinear_taps(i32 w, i32 h, f32 u, f32 v) {
  f32 fx = clamp(u, -1.0f, (f32)w + 1.0f) - 0.5f, fy = clamp(v, -1.0f, (f32)h + 1.0f) - 0.5f;
  f32 x0f = floorf(fx), y0f = floorf(fy);
  f32 ax = fx - x0f, ay = fy - y0f;
  i32 x0 = x0f < 0.0f ? -1 : (x0f < (f32)(w - 1) ? (i32)x0f : w - 1);
  i32 y0 = y0f < 0.0f ? -1 : (y0f < (f32)(h - 1) ? (i32)y0f : h - 1);
  i32 xa = x0 > 0 ? x0 : 0, xb = x0 < w - 1 ? x0 + 1 : w - 1;
  i32 ya = y0 > 0 ? y0 : 0, yb = y0 < h - 1 ? y0 + 1 : h - 1;
  usize ra = (usize)ya * (usize)w, rb = (usize)yb * (usize)w;
  return {ra + (usize)xa,   ra + (usize)xb,   rb + (usize)xa, rb + (usize)xb, (1.0f - ax) * (1.0f - ay),
          ax * (1.0f - ay), (1.0f - ax) * ay, ax * ay};
}

}  // namespace iw::gpu::cpu_detail
