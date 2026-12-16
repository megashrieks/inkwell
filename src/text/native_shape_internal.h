#pragma once
#include "text/shape.h"

namespace iw::text::native_shape {
// A native cluster can have several glyphs with the same logical character index.
constexpr u8 kNative = 32;
// Used by bounded splice scans when the preceding script is not yet known.
constexpr u32 kUnknownScript = ~0u;
u32 item_script(u32 cp, u32 previous);
struct FaceHandle {
  const Font* font = nullptr;
  u32 index = 0;
  void* object = nullptr;
  void (*release)(void*) = nullptr;
  explicit FaceHandle(const Font* f = nullptr) : font(f), index(f ? f->collection_index : 0) {}
};
template<class Unit> struct Utf16Run {
  Unit* units;
  u32* scalar = nullptr;
  u32 len;
  u32 scalar_index(u32 unit) const { return scalar ? scalar[unit] : unit; }
  Utf16Run(Arena& a, const ShapeChar* chars, u32 count) : len(count) {
    for (u32 j = 0; j < count; j++) len += chars[j].cp > 0xffff;
    units = arena_array<Unit>(a, len);
    if (len == count) {
      for (u32 j = 0; j < count; j++) units[j] = (Unit)chars[j].cp;
      return;
    }
    scalar = arena_array<u32>(a, len);
    for (u32 j = 0, at = 0; j < count; j++) {
      u32 cp = chars[j].cp;
      if (cp > 0xffff) {
        cp -= 0x10000;
        scalar[at] = j; units[at++] = (Unit)(0xd800 + (cp >> 10));
        cp = 0xdc00 + (cp & 1023);
      }
      scalar[at] = j; units[at++] = (Unit)cp;
    }
  }
};
FaceHandle* lookup(FontCollection*, const Font&, FaceHandle* temporary);
#if IW_OS_WINDOWS
u16 probe_letter(u32 script);
#endif
// Shapes chars (one script, one bidi direction) with the OS shaper. rtl: a right to left run, the
// OS mirroring its brackets; the glyphs are appended in logical order either way, offsets physical.
bool run(FaceHandle&, const ShapeChar*, u32 count, u32 script, bool rtl, const ShapeParams&, Arena&, Array<Glyph>*);
}
