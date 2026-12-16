#pragma once
#include "base/array.h"
#include "base/math.h"

namespace iw::text::detail {

struct ColrLayer {
  u16 glyph;
  Color ink;
};

// Borrows immutable table bytes. A successful lookup yields the entire paint stack
// in bottom-to-top order; no prefix is exposed if a later layer is malformed.
class ColrLayers {
  const u8* layers = nullptr;
  const u8* colors = nullptr;
  u16 remaining = 0;

  static u16 word(const u8* p) { return (u16)(p[0] << 8 | p[1]); }
  static u32 offset(const u8* p) { return (u32)word(p) << 16 | word(p + 2); }
  static bool fits(usize size, usize at, usize bytes) { return at <= size && bytes <= size - at; }

public:
  // The v0 layer records of COLR (version 0, or version 1, whose header starts with them; its
  // paint graphs are not read) and the v0 fields of CPAL (later versions only append to the
  // header). Count comes from the face's maxp table.
  static ColrLayers find(Slice<const u8> colr, Slice<const u8> cpal, u16 glyph_count,
                         u16 glyph, u16 palette, u16 max_layers = 0xffff) {
    if (glyph >= glyph_count || colr.len < 14 || cpal.len < 12 ||
        word(colr.data) > 1 || word(cpal.data) > 1) return {};
    const u32 header = word(colr.data) ? 34 : 14;
    const u32 bases = word(colr.data + 2), layer_count = word(colr.data + 12);
    const u32 base_at = offset(colr.data + 4), layer_at = offset(colr.data + 8);
    if (colr.len < header || base_at < header || layer_at < header || !fits(colr.len, base_at, 6 * bases) ||
        !fits(colr.len, layer_at, 4 * layer_count)) return {};

    // Base records are sorted by glyph ID.
    u32 lo = 0, hi = bases;
    const u8* records = colr.data + base_at;
    while (lo < hi) {
      u32 mid = (lo + hi) / 2;
      if (word(records + 6 * mid) < glyph) lo = mid + 1;
      else hi = mid;
    }
    if (lo == bases || word(records + 6 * lo) != glyph) return {};
    const u32 first = word(records + 6 * lo + 2), n = word(records + 6 * lo + 4);
    if (!n || n > max_layers || !fits(layer_count, first, n)) return {};

    const u32 entries = word(cpal.data + 2), palettes = word(cpal.data + 4);
    const u32 color_count = word(cpal.data + 6), color_at = offset(cpal.data + 8);
    if (palette >= palettes || !fits(cpal.len, 12, 2 * palettes) ||
        color_at < 12 + 2 * palettes || !fits(cpal.len, color_at, 4 * color_count)) return {};
    const u32 start = word(cpal.data + 12 + 2 * palette);
    if (!fits(color_count, start, entries)) return {};

    const u8* stack = colr.data + layer_at + 4 * first;
    for (u32 i = 0; i < n; ++i) {
      const u16 entry = word(stack + 4 * i + 2);
      if (word(stack + 4 * i) >= glyph_count || (entry != 0xffff && entry >= entries)) return {};
    }
    ColrLayers result;
    result.layers = stack;
    result.colors = cpal.data + color_at + 4 * start;
    result.remaining = (u16)n;
    return result;
  }

  bool next(Color foreground, ColrLayer* out) {
    if (!remaining) return false;
    const u16 entry = word(layers + 2);
    Color ink = foreground;
    if (entry != 0xffff) {
      const u8* bgra = colors + 4 * entry;
      ink = {bgra[2], bgra[1], bgra[0], bgra[3]};
    }
    *out = {word(layers), ink};
    layers += 4;
    --remaining;
    return true;
  }
};

}  // namespace iw::text::detail
