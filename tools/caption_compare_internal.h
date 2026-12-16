#pragma once
// Internal pure helpers for tools/caption_compare.cpp (pixel comparison and button-rect validation).
#include "base/base.h"

#include <stdlib.h>

namespace cc {

using namespace iw;

struct Image {
  i32 w = 0, h = 0;
  Array<u8> rgba;
  u8* at(i32 x, i32 y) { return rgba.data + ((usize)y * (usize)w + (usize)x) * 4; }
  const u8* at(i32 x, i32 y) const { return rgba.data + ((usize)y * (usize)w + (usize)x) * 4; }
};

// What the system drew (captured by native_capture in tools/caption_compare.cpp).
struct Native {
  Image window;   // the whole window
  RectI buttons;  // DWMWA_CAPTION_BUTTON_BOUNDS, window px
  u32 dpi = 96;
  Color caption, glyph;  // sampled: the caption's background, the minimize glyph's farthest pixel
};

struct Diff {
  i32 max = 0;
  f64 mean = 0, ink_mean = 0;
  u32 ink = 0;
};

inline i32 channel_diff(const u8* a, const u8* b) {
  return max(abs((i32)a[0] - b[0]), max(abs((i32)a[1] - b[1]), abs((i32)a[2] - b[2])));
}

// The system's button pixels (native, its caption's rows) against ours over r (ours' px), ours
// shifted by (dx, dy).
inline Diff compare(const Native& n, const Image& ours, RectI r, i32 dx = 0, i32 dy = 0) {
  Diff d;
  u64 sum = 0, ink_sum = 0, count = 0;
  const u8 bg[3] = {n.caption.r, n.caption.g, n.caption.b};
  for (i32 y = r.y0; y < r.y1; y++) {
    i32 ny = n.buttons.y0 + y;
    if (ny < 0 || ny >= n.window.h) continue;
    for (i32 x = r.x0; x < r.x1; x++) {
      i32 ox = x - dx, oy = y - dy;
      if (x < 0 || x >= n.window.w || ox < 0 || oy < 0 || ox >= ours.w || oy >= ours.h) continue;
      const u8* a = n.window.at(x, ny);
      const u8* b = ours.at(ox, oy);
      i32 c = channel_diff(a, b);
      d.max = max(d.max, c);
      sum += (u64)c;
      count++;
      if (channel_diff(a, bg) > 8 || channel_diff(b, bg) > 8) {
        ink_sum += (u64)c;
        d.ink++;
      }
    }
  }
  d.mean = count ? (f64)sum / (f64)count : 0;
  d.ink_mean = d.ink ? (f64)ink_sum / (f64)d.ink : 0;
  return d;
}

inline bool sample_caption_colors(Native* out) {
  if (out->buttons.w() < 3 || out->buttons.h() <= 0 || out->buttons.x0 < 40 || out->buttons.y0 < 0 ||
      out->buttons.x1 > out->window.w || out->buttons.y1 > out->window.h)
    return false;
  const u8* c = out->window.at(out->buttons.x0 - 40, out->buttons.y0 + out->buttons.h() / 2);
  out->caption = Color{c[0], c[1], c[2], 255};
  // The glyph: the pixel farthest from the caption color inside the minimize button.
  i32 best = -1;
  for (i32 y = out->buttons.y0; y < out->buttons.y1; y++)
    for (i32 x = out->buttons.x0; x < out->buttons.x0 + out->buttons.w() / 3; x++) {
      const u8* p = out->window.at(x, y);
      i32 dd = abs((i32)p[0] - c[0]) + abs((i32)p[1] - c[1]) + abs((i32)p[2] - c[2]);
      if (dd > best) {
        best = dd;
        out->glyph = Color{p[0], p[1], p[2], 255};
      }
    }
  return true;
}

}  // namespace cc
