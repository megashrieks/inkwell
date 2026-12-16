#pragma once
#include "base/core.h"

namespace iw::text::cbdt {

// Private view into the caller's CBDT bytes. Only horizontal, 32-bit strikes
// with CBLC index format 1 and CBDT image format 17 are supported.
struct Glyph {
  const u8* png = nullptr;
  u32 length = 0;
  u8 ppem_x = 0, ppem_y = 0, width = 0, height = 0;
  i8 bearing_x = 0, bearing_y = 0;
  u8 advance = 0;
};

inline u16 read16(const u8* p) {
#ifdef IW_TEST_CBDT_READ
  IW_TEST_CBDT_READ();
#endif
  return u16(p[0] << 8 | p[1]);
}
inline u32 read32(const u8* p) { return u32(read16(p)) << 16 | read16(p + 2); }

// Validate the range directory and prove that every supported offset array,
// including its sentinel, fits before the next physically distinct subtable.
inline bool valid_block(const u8* block, u32 size, u32 count) {
  if (!count || count > size / 8 || count > 4096) return false;
  u16 order[4096];
  bool ordered = true;
  u32 previous = 0;
  for (u32 i = 0; i < count; ++i) {
    const u8* entry = block + 8 * i;
    u16 first = read16(entry);
    if (first > read16(entry + 2) || (i && first <= read16(entry - 6))) return false;
    u32 start = read32(entry + 4);
    if (start < count * 8 || start > size || size - start < 8) return false;
    if (start < previous) ordered = false;
    previous = start;
    order[i] = u16(i);
  }
  if (!ordered) {
    // Four stable byte passes on the big-endian physical starts. Keep glyph order in the font.
    u16 scratch[4096];
    u16* src = order;
    u16* dst = scratch;
    for (int byte = 7; byte >= 4; --byte) {
      u16 next[256] = {};
      for (u32 i = 0; i < count; ++i) ++next[block[8 * i + byte]];
      u16 pos = 0;
      for (auto& n : next) {
        u16 freq = n;
        n = pos;
        pos += freq;
      }
      for (u32 i = 0; i < count; ++i) dst[next[block[8 * src[i] + byte]]++] = src[i];
      auto* tmp = src;
      src = dst;
      dst = tmp;
    }
  }
  u32 end = size, next_start = size;
  for (u32 i = count; i; --i) {
    const u8* entry = block + 8 * order[i - 1];
    u32 start = read32(entry + 4);
    if (start != next_start) {
      end = next_start;
      next_start = start;
    }
    if (end - start < 8) return false;
    const u8* sub = block + start;
    if (read16(sub) == 1 && read16(sub + 2) == 17 && end - start < 8 + (u32(read16(entry + 2) - read16(entry)) + 2) * 4)
      return false;
  }
  return true;
}

inline IW_NOINLINE void sort_strikes(const u8* loc, u16* order, u32 count) {
  // Four stable byte passes on big-endian indexSubTableArrayOffset (first 4 bytes of each strike).
  u16 scratch[1024];
  u16* src = order;
  u16* dst = scratch;
  for (int byte = 3; byte >= 0; --byte) {
    u16 next[256] = {};
    for (u32 i = 0; i < count; ++i) ++next[loc[8 + 48 * src[i] + byte]];
    u16 pos = 0;
    for (auto& n : next) {
      u16 freq = n;
      n = pos;
      pos += freq;
    }
    for (u32 i = 0; i < count; ++i) dst[next[loc[8 + 48 * src[i] + byte]]++] = src[i];
    auto* tmp = src;
    src = dst;
    dst = tmp;
  }
}

class Lookup {
  const u8* loc;
  const u8* data;
  u32 data_size;
  u16 num_glyphs;
  u32 strikes = 0;
  u64 valid[16] = {};

  static Glyph find_record(const u8* block, u32 count, const u8* data, u32 data_size, u16 glyph, u8 x, u8 y) {
    u32 lo = 0, hi = count;
    while (lo < hi) {
      u32 mid = lo + (hi - lo) / 2;
      const u8* entry = block + 8 * mid;
      u16 first = read16(entry), last = read16(entry + 2);
      if (glyph < first) {
        hi = mid;
        continue;
      }
      if (glyph > last) {
        lo = mid + 1;
        continue;
      }

      const u8* sub = block + read32(entry + 4);
      if (read16(sub) != 1 || read16(sub + 2) != 17) return {};
      const u8* offsets = sub + 8 + (glyph - first) * 4;
      u32 base = read32(sub + 4), a = read32(offsets), b = read32(offsets + 4);
      if (base > data_size || b > data_size - base || a > b || b - a < 9 || base + a < 4) return {};
      const u8* rec = data + (base + a);
      u32 length = read32(rec + 5);
      constexpr u8 signature[] = {137, 80, 78, 71, 13, 10, 26, 10};
      if (length < sizeof signature || length > b - a - 9 || memcmp(rec + 9, signature, sizeof signature)) return {};
      return {rec + 9, length, x, y, rec[1], rec[0], i8(rec[2]), i8(rec[3]), rec[4]};
    }
    return {};
  }

public:
  // Prepare once per immutable table pair. Both mappings must stay unchanged
  // and alive for the lifetime of this index and any returned glyph view.
  Lookup(const u8* loc_, u32 loc_size, const u8* data_, u32 data_size_, u16 num_glyphs_)
      : loc(loc_), data(data_), data_size(data_size_), num_glyphs(num_glyphs_) {
    if (!loc || !data || loc_size < 8 || data_size < 4 || read32(loc) != 0x30000 || read32(data) != 0x30000) return;
    u32 n = read32(loc + 4);
    if (n > (loc_size - 8) / 48 || n > 1024) return;
    u32 dir_end = 8 + n * 48;
    u16 cand[1024];
    u32 ncand = 0, prev_end = 0;
    bool disjoint_ordered = true;
    for (u32 i = 0; i < n; ++i) {
      const u8* s = loc + 8 + i * 48;
      if (!s[44] || !s[45] || s[46] != 32 || s[47] != 1) continue;
      u32 off = read32(s), size = read32(s + 4), count = read32(s + 8);
      if (off < dir_end || off > loc_size || size > loc_size - off || !count || count > size / 8 || count > 4096) continue;
      if (off < prev_end) disjoint_ordered = false;
      prev_end = off + size;
      cand[ncand++] = u16(i);
    }
    if (!disjoint_ordered && ncand > 1) sort_strikes(loc, cand, ncand);
    // Reject every strike whose CBLC subtable block overlaps another candidate strike so a corrupt
    // font cannot alias many strikes onto one expensive block.
    u32 max_end = 0, last_valid = 0;
    for (u32 k = 0; k < ncand; ++k) {
      u32 i = cand[k];
      const u8* s = loc + 8 + i * 48;
      u32 off = read32(s), size = read32(s + 4), end = off + size;
      bool overlap = off < max_end;
      if (end > max_end) max_end = end;
      if (k + 1 < ncand && read32(loc + 8 + cand[k + 1] * 48) < end) overlap = true;
      if (overlap) continue;
      if (valid_block(loc + off, size, read32(s + 8))) {
        valid[i / 64] |= u64(1) << (i % 64);
        if (i + 1 > last_valid) last_valid = i + 1;
      }
    }
    strikes = last_valid;
  }

  // Reconstruct from a cached validation bitmap produced for the same immutable table pair.
  Lookup(const u8* loc_, const u8* data_, u32 data_size_, u16 num_glyphs_, u32 strikes_, const u64* valid_words, u32 valid_count)
      : loc(loc_), data(data_), data_size(data_size_), num_glyphs(num_glyphs_), strikes(strikes_) {
    u32 n = valid_count < 16 ? valid_count : 16;
    if (n && valid_words) memcpy(valid, valid_words, n * sizeof(u64));
  }

  u32 strike_count() const { return strikes; }
  const u64* valid_bits() const { return valid; }

  // Prefer nearest vertical PPEM containing the glyph, larger on a tie.
  Glyph lookup(u16 glyph, u16 ppem) const {
    if (glyph >= num_glyphs) return {};
    Glyph best;
    int distance = 65536;
    for (u32 i = 0; i < strikes; ++i) {
      if (!(valid[i / 64] & (u64(1) << (i % 64)))) continue;
      const u8* s = loc + 8 + i * 48;
      u8 x = s[44], y = s[45];
      if (glyph < read16(s + 40) || glyph > read16(s + 42)) continue;
      int d = abs(int(ppem) - y);
      if (d > distance || (d == distance && y <= best.ppem_y)) continue;
      Glyph candidate = find_record(loc + read32(s), read32(s + 8), data, data_size, glyph, x, y);
      if (!candidate.png) continue;
      best = candidate;
      distance = d;
      if (!d) break;
    }
    return best;
  }
};

}  // namespace iw::text::cbdt
