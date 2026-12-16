#pragma once
#include "base/core.h"

namespace iw {

struct V2 {
  f32 x = 0, y = 0;
};
IW_INLINE V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
IW_INLINE V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
IW_INLINE V2 operator*(V2 a, f32 s) { return {a.x * s, a.y * s}; }
IW_INLINE V2 operator*(f32 s, V2 a) { return {a.x * s, a.y * s}; }
IW_INLINE V2 operator/(V2 a, f32 s) { return {a.x / s, a.y / s}; }
IW_INLINE V2& operator+=(V2& a, V2 b) { return a = a + b; }
IW_INLINE V2& operator-=(V2& a, V2 b) { return a = a - b; }
IW_INLINE bool operator==(V2 a, V2 b) { return a.x == b.x && a.y == b.y; }
IW_INLINE f32 dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
IW_INLINE f32 length(V2 a) { return sqrtf(a.x * a.x + a.y * a.y); }
IW_INLINE V2 lerp(V2 a, V2 b, f32 t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

struct V2i {
  i32 x = 0, y = 0;
};
IW_INLINE bool operator==(V2i a, V2i b) { return a.x == b.x && a.y == b.y; }

// Axis-aligned rectangle as min/max corners (x1, y1 exclusive): Rect{x0, y0, x1, y1}. From a corner
// and a size: rect_xywh(x, y, w, h).
struct Rect {
  f32 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  f32 w() const { return x1 - x0; }
  f32 h() const { return y1 - y0; }
  bool empty() const { return !(x0 < x1 && y0 < y1); }
  bool contains(V2 p) const { return p.x >= x0 && p.x < x1 && p.y >= y0 && p.y < y1; }
};
IW_INLINE Rect rect_xywh(f32 x, f32 y, f32 w, f32 h) { return {x, y, x + w, y + h}; }
IW_INLINE bool operator==(Rect a, Rect b) { return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1; }
IW_INLINE Rect intersect(Rect a, Rect b) { return {max(a.x0, b.x0), max(a.y0, b.y0), min(a.x1, b.x1), min(a.y1, b.y1)}; }
IW_INLINE bool overlaps(Rect a, Rect b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
IW_INLINE Rect unite(Rect a, Rect b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  return {min(a.x0, b.x0), min(a.y0, b.y0), max(a.x1, b.x1), max(a.y1, b.y1)};
}
IW_INLINE Rect inset(Rect r, f32 d) { return {r.x0 + d, r.y0 + d, r.x1 - d, r.y1 - d}; }
IW_INLINE Rect translate(Rect r, V2 d) { return {r.x0 + d.x, r.y0 + d.y, r.x1 + d.x, r.y1 + d.y}; }

struct RectI {
  i32 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  i32 w() const { return x1 - x0; }
  i32 h() const { return y1 - y0; }
  bool empty() const { return !(x0 < x1 && y0 < y1); }
  i64 area() const { return empty() ? 0 : (i64)w() * h(); }
};
IW_INLINE bool operator==(RectI a, RectI b) { return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1; }
IW_INLINE RectI intersect(RectI a, RectI b) { return {max(a.x0, b.x0), max(a.y0, b.y0), min(a.x1, b.x1), min(a.y1, b.y1)}; }
IW_INLINE bool overlaps(RectI a, RectI b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
IW_INLINE RectI unite(RectI a, RectI b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  return {min(a.x0, b.x0), min(a.y0, b.y0), max(a.x1, b.x1), max(a.y1, b.y1)};
}
// Smallest integer rectangle covering r. Edges beyond i32 saturate; any NaN edge gives {}. Every edge takes
// the same min/max and selects, without a branch, so the four edges convert together in vector lanes.
IW_INLINE RectI rect_cover(Rect r) {
  constexpr f32 kLo = -2147483648.0f;  // (f32)INT32_MIN, exact
  constexpr f32 kTop = 2147483520.0f;  // largest f32 below 2^31
  const f32 e[4] = {floorf(r.x0), floorf(r.y0), ceilf(r.x1), ceilf(r.y1)};
  i32 v[4], keep = -1;
  for (u32 i = 0; i < 4; i++) {
    v[i] = e[i] > kTop ? INT32_MAX : (i32)min(max(kLo, e[i]), kTop);  // max(kLo, NaN) is kLo: no NaN cast
    keep &= e[i] == e[i] ? -1 : 0;
  }
  return {v[0] & keep, v[1] & keep, v[2] & keep, v[3] & keep};
}

// 8-bit RGBA, straight (not premultiplied) alpha.
struct Color {
  u8 r = 0, g = 0, b = 0, a = 0;
};
IW_INLINE constexpr Color rgb(u32 hex) { return {u8(hex >> 16), u8(hex >> 8), u8(hex), 255}; }
IW_INLINE constexpr Color rgba(u32 hex) { return {u8(hex >> 24), u8(hex >> 16), u8(hex >> 8), u8(hex)}; }
IW_INLINE bool operator==(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }
IW_INLINE bool operator!=(Color a, Color b) { return !(a == b); }
IW_INLINE Color with_alpha(Color c, f32 a) {
  // NaN fails (a > 0.0f) and maps to 0.
  f32 t = a > 0.0f ? (a < 1.0f ? a : 1.0f) : 0.0f;
  c.a = (u8)(t * 255.0f + 0.5f);
  return c;
}

}  // namespace iw
