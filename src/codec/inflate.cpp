#include "codec/inflate.h"

namespace iw::codec {

const char* inflate_error_name(InflateError e) {
  switch (e) {
    case InflateError::None: return "none";
    case InflateError::Truncated: return "truncated";
    case InflateError::BadHeader: return "bad zlib header";
    case InflateError::BadBlockType: return "bad block type";
    case InflateError::BadStoredLength: return "bad stored block length";
    case InflateError::BadCodeLengths: return "bad Huffman code lengths";
    case InflateError::BadSymbol: return "bad symbol";
    case InflateError::BadDistance: return "distance too far back";
    case InflateError::TooLarge: return "output too large";
    case InflateError::BadChecksum: return "bad checksum";
  }
  return "?";
}

u32 adler32(u32 adler, const u8* p, usize n) {
  u32 a = adler & 0xFFFF, b = adler >> 16;
  while (n) {
    usize k = min<usize>(n, 5552);  // the most bytes before b can overflow 32 bits
    n -= k;
    for (; k; k--) {
      a += *p++;
      b += a;
    }
    a %= 65521;
    b %= 65521;
  }
  return (b << 16) | a;
}

namespace {

// LSB-first bit reader. Past the end of the input it reads zero bytes and counts them, so decoding
// never touches memory outside the input; consuming any of those bits is detected (overrun).
struct Bits {
  const u8* p;
  const u8* end;
  u64 buf = 0;
  u32 count = 0;   // bits in buf
  u32 padded = 0;  // zero bytes appended past the end of the input

  void refill() {
    while (count <= 56) {
      u64 byte = 0;
      if (p < end) byte = *p++;
      else padded++;
      buf |= byte << count;
      count += 8;
    }
  }
  void drop(u32 n) {
    buf >>= n;
    count -= n;
  }
  u32 take(u32 n) {  // n <= 32
    refill();
    u32 v = (u32)(buf & ((1ull << n) - 1));
    drop(n);
    return v;
  }
  bool overrun() const { return padded * 8 > count; }
  // Whole input bytes not consumed yet (none of them padding).
  usize unread_bytes() const { return count / 8 > padded ? count / 8 - padded : 0; }
};

constexpr u32 kFastBits = 9;
constexpr u32 kMaxBits = 15;

// A canonical Huffman code (RFC 1951, 3.2.2): its symbols ordered by code, and a table that decodes
// codes of up to kFastBits bits with one lookup of the next input bits.
struct Huffman {
  u16 fast[1 << kFastBits];  // (code length << 12) | symbol; 0: a longer code, or none
  u16 count[kMaxBits + 1];   // codes of each length
  u16 symbol[288];           // by code (canonical order)
};

// Builds h from n code lengths (0: unused symbol). Over-subscribed codes fail; incomplete ones only
// when single_ok and the code has no symbol or one 1-bit code, as zlib allows for literal and
// distance codes.
bool build(Huffman& h, const u8* lengths, u32 n, bool single_ok) {
  memset(h.count, 0, sizeof h.count);
  for (u32 i = 0; i < n; i++) h.count[lengths[i]]++;
  h.count[0] = 0;
  i32 left = 1;
  u32 codes = 0;
  for (u32 len = 1; len <= kMaxBits; len++) {
    left = (left << 1) - h.count[len];
    if (left < 0) return false;  // over-subscribed
    codes += h.count[len];
  }
  if (left > 0 && !(single_ok && (codes == 0 || (codes == 1 && h.count[1] == 1)))) return false;  // incomplete
  u16 offset[kMaxBits + 2];
  offset[1] = 0;
  for (u32 len = 1; len <= kMaxBits; len++) offset[len + 1] = (u16)(offset[len] + h.count[len]);
  for (u32 i = 0; i < n; i++)
    if (lengths[i]) h.symbol[offset[lengths[i]]++] = (u16)i;
  memset(h.fast, 0, sizeof h.fast);
  u32 code = 0, k = 0;
  for (u32 len = 1; len <= kMaxBits; len++) {
    for (u32 j = 0; j < h.count[len]; j++, k++, code++) {
      if (len > kFastBits) continue;
      u32 rev = 0;  // codes arrive most significant bit first
      for (u32 bit = 0; bit < len; bit++) rev |= ((code >> bit) & 1) << (len - 1 - bit);
      for (u32 f = rev; f < (1u << kFastBits); f += 1u << len) h.fast[f] = (u16)((len << 12) | h.symbol[k]);
    }
    code <<= 1;
  }
  return true;
}

// The next symbol, or -1 for a bit pattern with no code.
i32 decode(Bits& b, const Huffman& h) {
  b.refill();
  u32 e = h.fast[b.buf & ((1u << kFastBits) - 1)];
  if (e) {
    b.drop(e >> 12);
    return (i32)(e & 0xFFF);
  }
  // A longer code (or none): canonical decoding one bit at a time.
  i32 code = 0, first = 0, index = 0;
  for (u32 len = 1; len <= kMaxBits; len++) {
    code |= (i32)((b.buf >> (len - 1)) & 1);
    i32 n = h.count[len];
    if (code - n < first) {
      b.drop(len);
      return h.symbol[index + (code - first)];
    }
    index += n;
    first = (first + n) << 1;
    code <<= 1;
  }
  return -1;
}

const u16 kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                          31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const u8 kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const u16 kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                           193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const u8 kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
// Order of the code length code lengths (RFC 1951, 3.2.7).
const u8 kClOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

struct Inflater {
  Bits b;
  Array<u8>* out;
  usize start;  // the stream's first output byte: matches never reach before it
  usize max_out;
  Huffman lit, dist;

  InflateError stored() {
    b.drop(b.count & 7);  // to a byte boundary
    u32 len = b.take(16), nlen = b.take(16);
    if (b.overrun()) return InflateError::Truncated;
    if ((len ^ 0xFFFF) != nlen) return InflateError::BadStoredLength;
    // Hand the buffered whole bytes back to the input, then copy.
    b.p -= b.unread_bytes();
    b.buf = 0;
    b.count = b.padded = 0;
    if ((usize)(b.end - b.p) < len) return InflateError::Truncated;
    if (len > max_out - out->len) return InflateError::TooLarge;
    out->append(b.p, len);
    b.p += len;
    return InflateError::None;
  }

  InflateError dynamic_tables() {
    u32 nlit = b.take(5) + 257, ndist = b.take(5) + 1, ncl = b.take(4) + 4;
    if (nlit > 286 || ndist > 30) return InflateError::BadCodeLengths;
    u8 lengths[286 + 30] = {};
    u8 cl[19] = {};
    for (u32 i = 0; i < ncl; i++) cl[kClOrder[i]] = (u8)b.take(3);
    if (b.overrun()) return InflateError::Truncated;
    Huffman codes;
    if (!build(codes, cl, 19, false)) return InflateError::BadCodeLengths;
    for (u32 i = 0; i < nlit + ndist;) {
      i32 sym = decode(b, codes);
      if (sym < 0) return InflateError::BadCodeLengths;
      if (b.overrun()) return InflateError::Truncated;
      if (sym < 16) {
        lengths[i++] = (u8)sym;
        continue;
      }
      u8 value = 0;
      u32 repeat;
      if (sym == 16) {
        if (i == 0) return InflateError::BadCodeLengths;  // nothing to repeat
        value = lengths[i - 1];
        repeat = 3 + b.take(2);
      } else if (sym == 17) {
        repeat = 3 + b.take(3);
      } else {
        repeat = 11 + b.take(7);
      }
      if (i + repeat > nlit + ndist) return InflateError::BadCodeLengths;
      for (; repeat; repeat--) lengths[i++] = value;
    }
    if (b.overrun()) return InflateError::Truncated;
    if (lengths[256] == 0) return InflateError::BadCodeLengths;  // no end of block
    if (!build(lit, lengths, nlit, true) || !build(dist, lengths + nlit, ndist, true))
      return InflateError::BadCodeLengths;
    return InflateError::None;
  }

  void fixed_tables() {
    u8 lengths[288];
    for (u32 i = 0; i < 288; i++) lengths[i] = i < 144 ? 8 : (i < 256 ? 9 : (i < 280 ? 7 : 8));
    build(lit, lengths, 288, false);
    for (u32 i = 0; i < 32; i++) lengths[i] = 5;  // 30 and 31 complete the code but never occur
    build(dist, lengths, 32, false);
  }

  InflateError codes() {
    for (;;) {
      i32 sym = decode(b, lit);
      if (b.overrun()) return InflateError::Truncated;
      if (sym < 0) return InflateError::BadSymbol;
      if (sym < 256) {
        if (out->len >= max_out) return InflateError::TooLarge;
        if (out->len == out->cap) out->grow_for(out->len + 1);
        out->data[out->len++] = (u8)sym;
        continue;
      }
      if (sym == 256) return InflateError::None;
      sym -= 257;
      if (sym >= 29) return InflateError::BadSymbol;
      u32 len = kLenBase[sym] + b.take(kLenExtra[sym]);
      i32 ds = decode(b, dist);
      if (ds < 0 || ds >= 30) return b.overrun() ? InflateError::Truncated : InflateError::BadSymbol;
      u32 d = kDistBase[ds] + b.take(kDistExtra[ds]);
      if (b.overrun()) return InflateError::Truncated;
      if (d > out->len - start) return InflateError::BadDistance;
      if (len > max_out - out->len) return InflateError::TooLarge;
      out->grow_for(out->len + len);
      u8* dst = out->data + out->len;
      const u8* src = dst - d;
      for (u32 i = 0; i < len; i++) dst[i] = src[i];  // byte by byte: a match may overlap itself
      out->len += len;
    }
  }
};

}  // namespace

InflateError inflate(Slice<const u8> in, Array<u8>* out, usize max_out, usize* used) {
  max_out = min<usize>(max_out, 0xFFFFFFFFu);  // an Array's length is 32 bits
  Inflater f{{in.data, in.data + in.len}, out, out->len, max_out, {}, {}};
  if (out->len > max_out) return InflateError::TooLarge;
  for (;;) {
    u32 last = f.b.take(1), type = f.b.take(2);
    if (f.b.overrun()) return InflateError::Truncated;
    InflateError e = InflateError::None;
    if (type == 0) {
      e = f.stored();
    } else if (type == 1) {
      f.fixed_tables();
      e = f.codes();
    } else if (type == 2) {
      e = f.dynamic_tables();
      if (e == InflateError::None) e = f.codes();
    } else {
      e = InflateError::BadBlockType;
    }
    if (e != InflateError::None) return e;
    if (last) break;
  }
  if (used) *used = (usize)(f.b.p - in.data) - f.b.unread_bytes();
  return InflateError::None;
}

InflateError zlib_inflate(Slice<const u8> in, Array<u8>* out, usize max_out) {
  if (in.len < 2) return InflateError::Truncated;
  u32 cmf = in.data[0], flg = in.data[1];
  // Deflate with a window of at most 32 KiB, check bits, no preset dictionary.
  if ((cmf & 15) != 8 || (cmf >> 4) > 7 || (cmf * 256 + flg) % 31 != 0 || (flg & 0x20))
    return InflateError::BadHeader;
  usize start = out->len, used = 0;
  InflateError e = inflate(Slice<const u8>(in.data + 2, in.len - 2), out, max_out, &used);
  if (e != InflateError::None) return e;
  usize pos = 2 + used;
  if (in.len - pos < 4) return InflateError::Truncated;
  const u8* a = in.data + pos;
  u32 want = (u32)a[0] << 24 | (u32)a[1] << 16 | (u32)a[2] << 8 | a[3];
  if (adler32(1, out->data + start, out->len - start) != want) return InflateError::BadChecksum;
  return InflateError::None;
}

}  // namespace iw::codec
