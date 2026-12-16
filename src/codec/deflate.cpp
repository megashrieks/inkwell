#include "codec/deflate.h"

namespace iw::codec {

namespace {

constexpr u32 kDeflateWindow = 32768;
constexpr u32 kDeflateWindowMask = kDeflateWindow - 1;
constexpr u32 kDeflateHashBits = 15;
constexpr u32 kDeflateMaxMatch = 258;
constexpr u32 kDeflateBlockSymbols = 16384;
constexpr u32 kDeflateStoredMax = 65535;
constexpr u32 kDeflateMatchFlag = 0x80000000u;

constexpr u16 kDeflateLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                     31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr u8 kDeflateLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr u16 kDeflateDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                      193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr u8 kDeflateDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr u8 kDeflateClOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

// Symbol lookups: match length -> length code - 257, distance - 1 -> distance code.
struct DeflateCodeTables {
  u8 len_code[kDeflateMaxMatch + 1];
  u8 dist_lo[256];  // distance - 1 below 256
  u8 dist_hi[256];  // (distance - 1) >> 7 from 256 on
  constexpr DeflateCodeTables() : len_code(), dist_lo(), dist_hi() {
    for (u32 c = 0; c < 28; c++) {
      u32 hi = kDeflateLenBase[c] + (1u << kDeflateLenExtra[c]) - 1;
      for (u32 l = kDeflateLenBase[c]; l <= hi && l < kDeflateMaxMatch; l++) len_code[l] = (u8)c;
    }
    len_code[kDeflateMaxMatch] = 28;
    for (u32 c = 0; c < 30; c++) {
      u32 lo = kDeflateDistBase[c] - 1;
      u32 hi = lo + (1u << kDeflateDistExtra[c]) - 1;
      if (lo < 256) {
        for (u32 d = lo; d <= hi; d++) dist_lo[d] = (u8)c;
      } else {
        for (u32 g = lo >> 7; g <= hi >> 7; g++) dist_hi[g] = (u8)c;
      }
    }
  }
};
constexpr DeflateCodeTables kDeflateCodes{};

IW_INLINE u32 deflate_dist_code(u32 dist) {
  u32 d = dist - 1;
  return d < 256 ? kDeflateCodes.dist_lo[d] : kDeflateCodes.dist_hi[d >> 7];
}

// LSB-first bit writer appending to out.
struct DeflateBitWriter {
  Array<u8>* out;
  u64 buf = 0;
  u32 count = 0;

  IW_INLINE void put(u32 bits, u32 n) {  // n <= 32
    buf |= (u64)bits << count;
    count += n;
    if (count >= 32) {
      u8* w = out->push_uninit(4);
      w[0] = (u8)buf;
      w[1] = (u8)(buf >> 8);
      w[2] = (u8)(buf >> 16);
      w[3] = (u8)(buf >> 24);
      buf >>= 32;
      count -= 32;
    }
  }
  // Pads to a byte boundary and writes out everything buffered.
  void align() {
    while (count > 0) {
      out->push((u8)buf);
      buf >>= 8;
      count = count > 8 ? count - 8 : 0;
    }
    buf = 0;
  }
};

IW_INLINE u32 deflate_reverse(u32 code, u32 n) {
  u32 r = 0;
  for (u32 i = 0; i < n; i++) {
    r = (r << 1) | (code & 1);
    code >>= 1;
  }
  return r;
}

// Huffman code lengths for freq[0..n) (n <= 288); unused symbols get 0. Returns the longest.
u32 deflate_huffman(const u32* freq, u32 n, u8* lens) {
  u32 weight[2 * 288];
  u32 parent[2 * 288];
  u32 heap[288];
  u32 hn = 0;
  auto less = [&](u32 a, u32 b) { return weight[a] < weight[b] || (weight[a] == weight[b] && a < b); };
  auto push = [&](u32 v) {
    u32 i = hn++;
    while (i > 0) {
      u32 up = (i - 1) / 2;
      if (!less(v, heap[up])) break;
      heap[i] = heap[up];
      i = up;
    }
    heap[i] = v;
  };
  auto pop = [&]() {
    u32 top = heap[0];
    u32 v = heap[--hn];
    u32 i = 0;
    for (;;) {
      u32 c = 2 * i + 1;
      if (c >= hn) break;
      if (c + 1 < hn && less(heap[c + 1], heap[c])) c++;
      if (!less(heap[c], v)) break;
      heap[i] = heap[c];
      i = c;
    }
    if (hn) heap[i] = v;
    return top;
  };
  for (u32 i = 0; i < n; i++) {
    lens[i] = 0;
    if (freq[i]) {
      weight[i] = freq[i];
      push(i);
    }
  }
  if (hn == 0) return 0;
  if (hn == 1) {
    lens[heap[0]] = 1;
    return 1;
  }
  u32 next = n;
  while (hn > 1) {
    u32 a = pop();
    u32 b = pop();
    weight[next] = weight[a] + weight[b];
    parent[a] = parent[b] = next;
    push(next++);
  }
  // Parents come after their children, so depths fill in from the root down.
  u8 depth[2 * 288];
  depth[next - 1] = 0;
  u32 longest = 0;
  for (u32 i = next - 1; i-- > 0;) {
    if (i < n && !freq[i]) continue;
    depth[i] = (u8)(depth[parent[i]] + 1);
    if (i < n) {
      lens[i] = depth[i];
      if (depth[i] > longest) longest = depth[i];
    }
  }
  return longest;
}

// Length-limited code lengths: flattens the frequencies until the tree fits max_bits.
void deflate_lengths(const u32* freq, u32 n, u32 max_bits, u8* lens) {
  u32 f[288];
  for (u32 i = 0; i < n; i++) f[i] = freq[i];
  while (deflate_huffman(f, n, lens) > max_bits)
    for (u32 i = 0; i < n; i++)
      if (f[i]) f[i] = (f[i] >> 1) | 1;
}

// Canonical codes (bit-reversed for the LSB-first stream) from lengths.
void deflate_codes(const u8* lens, u32 n, u16* codes) {
  u32 counts[16] = {};
  for (u32 i = 0; i < n; i++) counts[lens[i]]++;
  counts[0] = 0;
  u32 next[16] = {};
  u32 code = 0;
  for (u32 bits = 1; bits < 16; bits++) {
    code = (code + counts[bits - 1]) << 1;
    next[bits] = code;
  }
  for (u32 i = 0; i < n; i++) codes[i] = lens[i] ? (u16)deflate_reverse(next[lens[i]]++, lens[i]) : 0;
}

// At least two used symbols, so every code is complete (a lone symbol still gets a partner).
void deflate_two_used(u32* freq, u32 n) {
  u32 used = 0;
  for (u32 i = 0; i < n; i++) used += freq[i] != 0;
  for (u32 i = 0; used < 2 && i < n; i++) {
    if (!freq[i]) {
      freq[i] = 1;
      used++;
    }
  }
}

struct DeflateEncoder {
  DeflateBitWriter bits;
  const u8* src = nullptr;
  u32 size = 0;
  Array<u32> syms;  // literal byte, or kDeflateMatchFlag | len << 16 | (dist - 1)

  void write_symbols(const u16* ll_codes, const u8* ll_lens, const u16* d_codes, const u8* d_lens) {
    for (u32 s : syms) {
      if (!(s & kDeflateMatchFlag)) {
        bits.put(ll_codes[s], ll_lens[s]);
        continue;
      }
      u32 len = (s >> 16) & 0x1FF;
      u32 dist = (s & 0xFFFF) + 1;
      u32 lc = kDeflateCodes.len_code[len];
      bits.put(ll_codes[257 + lc], ll_lens[257 + lc]);
      if (kDeflateLenExtra[lc]) bits.put(len - kDeflateLenBase[lc], kDeflateLenExtra[lc]);
      u32 dc = deflate_dist_code(dist);
      bits.put(d_codes[dc], d_lens[dc]);
      if (kDeflateDistExtra[dc]) bits.put(dist - kDeflateDistBase[dc], kDeflateDistExtra[dc]);
    }
    bits.put(ll_codes[256], ll_lens[256]);
  }

  void stored(u32 from, u32 to, bool last) {
    do {
      u32 n = min(to - from, kDeflateStoredMax);
      bool final = last && from + n == to;
      bits.put(final ? 1 : 0, 3);
      bits.align();
      u8* w = bits.out->push_uninit(4);
      w[0] = (u8)n;
      w[1] = (u8)(n >> 8);
      w[2] = (u8)~n;
      w[3] = (u8)(~n >> 8);
      bits.out->append(src + from, n);
      from += n;
    } while (from < to);
  }

  // Writes syms (the input from..to) as one block of the cheapest kind.
  void block(u32 from, u32 to, bool last) {
    u32 ll_freq[286] = {};
    u32 d_freq[30] = {};
    for (u32 s : syms) {
      if (!(s & kDeflateMatchFlag)) {
        ll_freq[s]++;
        continue;
      }
      ll_freq[257 + kDeflateCodes.len_code[(s >> 16) & 0x1FF]]++;
      d_freq[deflate_dist_code((s & 0xFFFF) + 1)]++;
    }
    ll_freq[256] = 1;
    u64 extra = 0;
    for (u32 c = 0; c < 29; c++) extra += (u64)ll_freq[257 + c] * kDeflateLenExtra[c];
    for (u32 c = 0; c < 30; c++) extra += (u64)d_freq[c] * kDeflateDistExtra[c];

    // Dynamic code.
    u32 ll_build[286];
    u32 d_build[30];
    for (u32 i = 0; i < 286; i++) ll_build[i] = ll_freq[i];
    for (u32 i = 0; i < 30; i++) d_build[i] = d_freq[i];
    deflate_two_used(ll_build, 286);
    deflate_two_used(d_build, 30);
    u8 ll_lens[286];
    u8 d_lens[30];
    deflate_lengths(ll_build, 286, 15, ll_lens);
    deflate_lengths(d_build, 30, 15, d_lens);
    u32 hlit = 286;
    while (hlit > 257 && !ll_lens[hlit - 1]) hlit--;
    u32 hdist = 30;
    while (hdist > 1 && !d_lens[hdist - 1]) hdist--;
    u8 all[286 + 30];
    for (u32 i = 0; i < hlit; i++) all[i] = ll_lens[i];
    for (u32 i = 0; i < hdist; i++) all[hlit + i] = d_lens[i];
    u32 total = hlit + hdist;
    u8 cl_sym[286 + 30];
    u8 cl_extra[286 + 30];
    u32 cl_n = 0;
    for (u32 i = 0; i < total;) {
      u8 cur = all[i];
      u32 run = 1;
      while (i + run < total && all[i + run] == cur) run++;
      i += run;
      if (cur == 0) {
        while (run >= 11) {
          u32 r = min<u32>(run, 138);
          cl_sym[cl_n] = 18;
          cl_extra[cl_n++] = (u8)(r - 11);
          run -= r;
        }
        if (run >= 3) {
          cl_sym[cl_n] = 17;
          cl_extra[cl_n++] = (u8)(run - 3);
          run = 0;
        }
      } else {
        cl_sym[cl_n] = cur;
        cl_extra[cl_n++] = 0;
        run--;
        while (run >= 3) {
          u32 r = min<u32>(run, 6);
          cl_sym[cl_n] = 16;
          cl_extra[cl_n++] = (u8)(r - 3);
          run -= r;
        }
      }
      for (; run; run--) {
        cl_sym[cl_n] = cur;
        cl_extra[cl_n++] = 0;
      }
    }
    u32 cl_freq[19] = {};
    for (u32 i = 0; i < cl_n; i++) cl_freq[cl_sym[i]]++;
    u32 cl_build[19];
    for (u32 i = 0; i < 19; i++) cl_build[i] = cl_freq[i];
    deflate_two_used(cl_build, 19);
    u8 cl_lens[19];
    deflate_lengths(cl_build, 19, 7, cl_lens);
    u32 hclen = 19;
    while (hclen > 4 && !cl_lens[kDeflateClOrder[hclen - 1]]) hclen--;

    u64 dyn = 3 + 14 + 3 * (u64)hclen + extra;
    for (u32 i = 0; i < 19; i++) dyn += (u64)cl_freq[i] * cl_lens[i];
    dyn += (u64)cl_freq[16] * 2 + (u64)cl_freq[17] * 3 + (u64)cl_freq[18] * 7;
    for (u32 i = 0; i < 286; i++) dyn += (u64)ll_freq[i] * ll_lens[i];
    for (u32 i = 0; i < 30; i++) dyn += (u64)d_freq[i] * d_lens[i];

    // Fixed code: literals 0-143 take 8 bits, 144-255 9, 256-279 7, 280-287 8; distances 5.
    u64 fixed = 3 + extra;
    for (u32 i = 0; i < 286; i++) fixed += (u64)ll_freq[i] * (i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
    for (u32 i = 0; i < 30; i++) fixed += (u64)d_freq[i] * 5;

    u64 n = to - from;
    u64 stored_bits = (n * 8) + ((n + kDeflateStoredMax - 1) / kDeflateStoredMax + (n == 0)) * 40 + 7;
    if (stored_bits <= dyn && stored_bits <= fixed) {
      stored(from, to, last);
      return;
    }
    if (fixed <= dyn) {
      u8 fl[288];
      for (u32 i = 0; i < 288; i++) fl[i] = (u8)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
      u8 fd[30];
      for (u32 i = 0; i < 30; i++) fd[i] = 5;
      u16 fl_codes[288];
      u16 fd_codes[30];
      deflate_codes(fl, 288, fl_codes);
      deflate_codes(fd, 30, fd_codes);
      bits.put(last ? 1 : 0, 1);
      bits.put(1, 2);
      write_symbols(fl_codes, fl, fd_codes, fd);
      return;
    }
    u16 ll_codes[286];
    u16 d_codes[30];
    u16 cl_codes[19];
    deflate_codes(ll_lens, 286, ll_codes);
    deflate_codes(d_lens, 30, d_codes);
    deflate_codes(cl_lens, 19, cl_codes);
    bits.put(last ? 1 : 0, 1);
    bits.put(2, 2);
    bits.put(hlit - 257, 5);
    bits.put(hdist - 1, 5);
    bits.put(hclen - 4, 4);
    for (u32 i = 0; i < hclen; i++) bits.put(cl_lens[kDeflateClOrder[i]], 3);
    for (u32 i = 0; i < cl_n; i++) {
      u32 s = cl_sym[i];
      bits.put(cl_codes[s], cl_lens[s]);
      if (s == 16) bits.put(cl_extra[i], 2);
      else if (s == 17) bits.put(cl_extra[i], 3);
      else if (s == 18) bits.put(cl_extra[i], 7);
    }
    write_symbols(ll_codes, ll_lens, d_codes, d_lens);
  }
};

IW_INLINE u32 deflate_hash(const u8* p, u32 shift) {
  u32 v = (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16);
  return (v * 0x9E3779B1u) >> shift;
}

IW_INLINE u32 deflate_match_len(const u8* a, const u8* b, u32 limit) {
  u32 l = 0;
  while (l + 8 <= limit) {
    u64 x, y;
    memcpy(&x, a + l, 8);
    memcpy(&y, b + l, 8);
    if (x != y) return l + ((u32)__builtin_ctzll(x ^ y) >> 3);
    l += 8;
  }
  while (l < limit && a[l] == b[l]) l++;
  return l;
}

constexpr u32 kDeflateNone = 0xFFFFFFFFu;

struct DeflateMatcher {
  const u8* src;
  u32 size;
  u32 chain;
  u32 nice;
  u32 shift;  // 32 - hash bits
  Array<u32> head;
  Array<u32> prev;

  IW_INLINE void insert(u32 pos) {
    if (size - pos < 3) return;
    u32 h = deflate_hash(src + pos, shift);
    prev[pos & kDeflateWindowMask] = head[h];
    head[h] = pos;
  }

  // Inserts pos and returns the longest earlier match (length 0 when shorter than 3).
  u32 find(u32 pos, u32* dist, u32 budget) {
    if (size - pos < 3) return 0;
    u32 h = deflate_hash(src + pos, shift);
    u32 cand = head[h];
    prev[pos & kDeflateWindowMask] = cand;
    head[h] = pos;
    u32 limit = min(kDeflateMaxMatch, size - pos);
    u32 best = 2;
    for (u32 left = budget; cand != kDeflateNone && pos - cand <= kDeflateWindow && left; left--) {
      const u8* c = src + cand;
      if (c[best] == src[pos + best]) {  // best < limit: both in bounds
        u32 l = deflate_match_len(c, src + pos, limit);
        if (l > best) {
          best = l;
          *dist = pos - cand;
          if (l >= nice || l == limit) break;
        }
      }
      u32 next = prev[cand & kDeflateWindowMask];
      if (next >= cand) break;
      cand = next;
    }
    return best >= 3 ? best : 0;
  }
};

}  // namespace

void deflate(Slice<const u8> in, Array<u8>* out, u32 level) {
  IW_ASSERT(in.len < 0xFFFFFFFFu);
  DeflateEncoder e{DeflateBitWriter{out}};
  e.src = in.data;
  e.size = (u32)in.len;
  if (level == 0 || e.size == 0) {
    e.stored(0, e.size, true);
    e.bits.align();
    return;
  }
  static constexpr u16 kChain[10] = {0, 4, 8, 16, 16, 32, 64, 128, 256, 1024};
  static constexpr u16 kNice[10] = {0, 16, 32, 64, 32, 64, 128, 258, 258, 258};
  // Lazy matching: a match this long is taken without looking one byte further, and the search for
  // a longer one after a match this long walks a quarter of the chain.
  static constexpr u16 kLazy[10] = {0, 0, 0, 0, 4, 16, 16, 32, 128, 258};
  static constexpr u16 kGood[10] = {0, 0, 0, 0, 4, 8, 8, 8, 32, 32};
  level = min<u32>(level, 9);
  bool lazy = level >= 4;
  // Small inputs get a smaller hash table: its setup would cost more than the matching.
  u32 bits = 8;
  while (bits < kDeflateHashBits && (1u << bits) < e.size) bits++;
  DeflateMatcher m{in.data, e.size, kChain[level], kNice[level], 32 - bits};
  m.head.resize(1u << bits);
  memset(m.head.data, 0xFF, (usize)m.head.len * sizeof(u32));
  // Positions index prev modulo the window: small inputs need only their own size.
  m.prev.resize(min<u32>(kDeflateWindow, e.size));
  e.syms.reserve(min<u32>(kDeflateBlockSymbols, e.size) + 2);

  const u8* src = in.data;
  u32 n = e.size;
  u32 block_start = 0;
  u32 pos = 0;
  bool pending = false;  // a match found at pos - 1, waiting to see whether pos has a longer one
  u32 pending_len = 0, pending_dist = 0;
  auto emit_match = [&](u32 at, u32 len, u32 dist) {
    e.syms.push(kDeflateMatchFlag | (len << 16) | (dist - 1));
    for (u32 q = at + 1; q < at + len; q++) m.insert(q);
  };
  while (pos < n) {
    u32 dist = 0;
    u32 len = m.find(pos, &dist, pending && pending_len >= kGood[level] ? m.chain >> 2 : m.chain);
    if (pending) {
      if (len > pending_len) {
        e.syms.push(src[pos - 1]);
        if (len >= m.nice || pos + 1 >= n) {
          pending = false;
          emit_match(pos, len, dist);
          pos += len;
        } else {
          pending_len = len;
          pending_dist = dist;
          pos++;
        }
      } else {
        pending = false;
        // pos is in the hash already; emit_match inserts from the match start + 1 = pos on.
        e.syms.push(kDeflateMatchFlag | (pending_len << 16) | (pending_dist - 1));
        for (u32 q = pos + 1; q < pos - 1 + pending_len; q++) m.insert(q);
        pos = pos - 1 + pending_len;
      }
    } else if (len) {
      if (lazy && len < kLazy[level] && pos + 1 < n) {
        pending = true;
        pending_len = len;
        pending_dist = dist;
        pos++;
      } else {
        emit_match(pos, len, dist);
        pos += len;
      }
    } else {
      e.syms.push(src[pos]);
      pos++;
    }
    if (!pending && e.syms.len >= kDeflateBlockSymbols) {
      e.block(block_start, pos, false);
      e.syms.clear();
      block_start = pos;
    }
  }
  if (pending) e.syms.push(kDeflateMatchFlag | (pending_len << 16) | (pending_dist - 1));
  e.block(block_start, n, true);
  e.bits.align();
}

}  // namespace iw::codec
