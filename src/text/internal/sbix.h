#pragma once
#include "base/core.h"

namespace iw::text::sbix {

struct BitmapView {
  const u8* data = nullptr;  // Encoded bytes borrowed from the caller's table.
  u32 size = 0, tag = 0;
  i16 x = 0, y = 0;
  u16 ppem = 0, ppi = 0;
  bool draw_outlines = false;
};

inline u16 read16(const u8* p) { return (u16)((p[0] << 8) | p[1]); }
inline u32 read32(const u8* p) { return ((u32)read16(p) << 16) | read16(p + 2); }

inline BitmapView strike_glyph(const u8* strike, u32 length, u16 glyph_count, u16 glyph) {
  const u32 header = 4 + 4 * ((u32)glyph_count + 1);
  if (length < header || glyph >= glyph_count) return {};
  BitmapView result;
  // Bound work on chains and cycles without recursion or a visited set.
  for (unsigned hop = 0; hop <= 16; ++hop) {
    const u8* offsets = strike + 4 + 4 * glyph;
    u32 start = read32(offsets), end = read32(offsets + 4);
    if (start < header || end > length || end <= start || end - start <= 8) return {};
    const u8* record = strike + start;
    if (hop == 0) {
      result.x = (i16)read16(record);
      result.y = (i16)read16(record + 2);
    }
    u32 tag = read32(record + 4);
    if (tag == 0x64757065) {  // dupe: replace the graphic, not this glyph's origin.
      if (end - start != 10) return {};
      glyph = read16(record + 8);
      if (glyph >= glyph_count) return {};
      continue;
    }
    if (tag != 0x706e6720 && tag != 0x6a706720 && tag != 0x74696666) return {};  // png , jpg , tiff
    result.data = record + 8;
    result.size = end - start - 8;
    result.tag = tag;
    return result;
  }
  return {};
}

inline constexpr u32 kMaxStrikes = 1024;

inline BitmapView scan_strikes(const u8* table, u32 size, u16 glyph_count, u16 glyph, u16 ppem,
                               u32 count, const u16* physical_order) {
  auto offset = [&](u32 i) { return read32(table + 8 + 4 * (physical_order ? physical_order[i] : i)); };
  u32 start = offset(0);
  BitmapView best;
  u32 best_index = count;
  int distance = 65536;
  for (u32 i = 0; i < count; ++i) {
    u32 end = i + 1 == count ? size : offset(i + 1);
    if (end <= start) return {};  // Duplicate offsets have no distinct strike extent.
    if (end - start >= 4) {
      const u8* strike = table + start;
      u16 pixels = read16(strike);
      int delta = pixels > ppem ? pixels - ppem : ppem - pixels;
      u32 index = physical_order ? physical_order[i] : i;
      bool wins_tie = pixels > best.ppem || (pixels == best.ppem && index < best_index);
      if (pixels && (delta < distance || (delta == distance && wins_tie))) {
        BitmapView view = strike_glyph(strike, end - start, glyph_count, glyph);
        if (view.data) {
          best = view;
          best.ppem = pixels;
          best.ppi = read16(strike + 2);
          best.draw_outlines = (read16(table + 2) & 2) != 0;
          best_index = index;
          distance = delta;
        }
      }
    }
    start = end;
  }
  return best;
}

// Merge directory indices by physical offset. Keep this scratch off the ordered fast path.
IW_NOINLINE inline BitmapView lookup_reordered(const u8* table, u32 size, u16 glyph_count,
                                               u16 glyph, u16 ppem, u32 count) {
  u16 buffers[2][kMaxStrikes];
  u16 *from = buffers[0], *to = buffers[1];
  for (u32 i = 0; i < count; ++i) from[i] = (u16)i;
  for (u32 width = 1; width < count; width *= 2) {
    for (u32 first = 0; first < count; first += 2 * width) {
      u32 mid = min(first + width, count), end = min(first + 2 * width, count);
      u32 left = first, right = mid;
      for (u32 i = first; i < end; ++i) {
        bool take_left = right == end || (left < mid &&
            read32(table + 8 + 4 * from[left]) < read32(table + 8 + 4 * from[right]));
        to[i] = take_left ? from[left++] : from[right++];
      }
    }
    swap(from, to);
  }
  return scan_strikes(table, size, glyph_count, glyph, ppem, count, from);
}

// Pass only the directory-bounded sbix bytes and maxp glyph count. Prefer nearest available
// PPEM, then larger PPEM on ties, then directory order. PPI is reported, not used to rank.
// An invalid directory rejects the table; missing/unsupported records do not hide other sizes.
inline BitmapView lookup(const u8* table, u32 size, u16 glyph_count, u16 glyph, u16 ppem) {
  if (!table || size < 8 || glyph >= glyph_count || !ppem || read16(table) != 1) return {};
  u16 flags = read16(table + 2);
  u32 count = read32(table + 4);
  if ((flags != 1 && flags != 3) || !count || count > kMaxStrikes || count > (size - 8) / 4) return {};
  u32 previous = 0;
  bool ordered = true;
  for (u32 i = 0; i < count; ++i) {
    u32 start = read32(table + 8 + 4 * i);
    if (start < 8 + 4 * count || start >= size) return {};
    if (start < previous) ordered = false;
    previous = start;
  }
  if (!ordered) return lookup_reordered(table, size, glyph_count, glyph, ppem, count);
  return scan_strikes(table, size, glyph_count, glyph, ppem, count, nullptr);
}

}  // namespace iw::text::sbix
