#pragma once
// Shimmer (inkwell ui): text with a light band sweeping across it, for "thinking" and loading
// labels. The glyphs are filled with their background (background-clip: text over transparent
// text): the muted foreground color under a gradient 250% as wide as the text whose middle is a
// band of the background color. The shimmer keyframes move its background-position from 100% to
// 0% (linear, infinite), so the band crosses the text from left to right; --spread (half the band)
// is the text's length times spread px.
//
//   Shimmer({.text = "Thinking..."});
//   Shimmer({.text = "Generating a response", .duration_s = 1, .spread = 3, .classes = "text-lg"});
//
// An infinite animation runs no frames off screen or in an occluded window (ui/anim.h), and a frame
// of it repaints the text only: no restyle, no layout, no heap allocation.
#include "ui/components/common.h"

namespace iw::ui::components {

struct ShimmerProps {
  Str text;
  f32 duration_s = 2;  // one sweep
  f32 spread = 2;      // px of band per character
  Str classes;
};

constexpr Str kShimmer =
    "relative inline-block bg-[length:250%_100%] bg-no-repeat bg-clip-text text-transparent bg-muted-foreground "
    "bg-[linear-gradient(90deg,transparent_calc(50%_-_var(--spread)),var(--color-background),transparent_calc(50%_+_var(--spread)))] "
    "animate-shimmer";
// A duration other than the default 2 s: read from --shimmer-duration.
constexpr Str kShimmerTimed =
    "relative inline-block bg-[length:250%_100%] bg-no-repeat bg-clip-text text-transparent bg-muted-foreground "
    "bg-[linear-gradient(90deg,transparent_calc(50%_-_var(--spread)),var(--color-background),transparent_calc(50%_+_var(--spread)))] "
    "animate-shimmer animation-duration-(--shimmer-duration)";

inline Node* Shimmer(const ShimmerProps& p) {
  u32 chars = 0;
  for (usize i = 0; i < p.text.len(); i++) chars += ((u8)p.text[i] & 0xC0) != 0x80;
  f32 duration_s = __builtin_isfinite(p.duration_s * 1000.f) && p.duration_s > 0.f ? p.duration_s : 2.f;
  f32 spread = __builtin_isfinite(p.spread) && p.spread >= 0.f ? p.spread : 2.f;
  f32 spread_px = (f32)chars * spread;
  if (!__builtin_isfinite(spread_px)) spread_px = (f32)chars * 2.f;
  if (spread_px == 0.f) spread_px = 0.f;  // normalize -0.0f
  bool timed = duration_s != 2.f;
  Node* n = txt(detail::merge(timed ? kShimmerTimed : kShimmer, p.classes), p.text)
                ->data("slot", "shimmer")
                ->var("--spread", fmt("%gpx", (f64)spread_px));
  if (timed) n->var("--shimmer-duration", fmt("%gs", (f64)duration_s));
  return n;
}

}  // namespace iw::ui::components
