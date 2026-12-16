// JPEG decoder (codec/jpeg.h).
//
// Structure: a marker parser fills the tables and the frame header, each scan's entropy-coded data
// is decoded MCU by MCU. Sequential scans dequantize and inverse-transform each block straight
// into its component's sample plane; progressive scans accumulate coefficients, transformed once
// all scans are in. Then the planes are upsampled and color-converted row by row into RGBA.
//
// Overflow: corrupt data can make coefficients and DC predictions arbitrary. Predictions wrap at
// 16 bits like libjpeg's JCOEF, dequantized values fit in 32 bits (16-bit coefficient times 16-bit
// quantizer), and the inverse DCTs compute in unsigned (wrapping) arithmetic, so garbage in gives
// garbage pixels, never undefined behavior.
#include "codec/jpeg.h"

namespace iw::codec {

const char* jpeg_error_name(JpegError e) {
  switch (e) {
    case JpegError::None: return "none";
    case JpegError::NotJpeg: return "not a JPEG";
    case JpegError::Truncated: return "truncated";
    case JpegError::BadMarker: return "bad marker";
    case JpegError::BadHeader: return "bad header";
    case JpegError::BadTable: return "bad table";
    case JpegError::Unsupported: return "unsupported JPEG";
    case JpegError::TooLarge: return "image too large";
  }
  return "?";
}

namespace jpeg_detail {

// Natural (row-major) index of each zigzag position.
constexpr u8 kZigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
                            12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                            35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
                            58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

constexpr u32 kFastBits = 9;
constexpr u32 kMaxScans = 128;

struct Huff {
  u16 fast[1 << kFastBits];  // codes up to kFastBits long: length << 8 | symbol (0: longer or none)
  i32 maxcode[18];           // the largest code of each length, -1 when there is none
  i32 valoff[18];            // symbol index = code + valoff[length]
  u8 vals[256];
  bool defined;
};

// Canonical Huffman codes (T.81 Annex C) from the count of codes of each length.
bool huff_build(Huff* h, const u8* counts, const u8* vals, u32 nvals) {
  memset(h->fast, 0, sizeof h->fast);
  memcpy(h->vals, vals, nvals);
  u32 code = 0, k = 0;
  for (u32 len = 1; len <= 16; len++) {
    u32 n = counts[len - 1];
    h->valoff[len] = (i32)k - (i32)code;
    if (code + n > (1u << len)) return false;  // more codes than the length has
    for (u32 i = 0; i < n; i++, k++, code++) {
      if (len <= kFastBits) {
        u32 shift = kFastBits - len;
        for (u32 j = 0; j < (1u << shift); j++) h->fast[(code << shift) | j] = (u16)(len << 8 | vals[k]);
      }
    }
    h->maxcode[len] = n ? (i32)code - 1 : -1;
    code <<= 1;
  }
  h->maxcode[17] = 0x7FFFFFFF;
  h->defined = true;
  return true;
}

// Entropy-coded data, MSB first, with 0xFF00 stuffing removed. At a marker (or the end of the
// data) it stops and feeds zero bits.
struct BitReader {
  const u8* p;
  const u8* end;
  u64 buf = 0;
  i32 n = 0;            // valid bits at the top of buf
  bool marker = false;  // p is at a marker (or the end)
  bool bad = false;     // an invalid Huffman code was read

  IW_INLINE void fill() {
    while (n <= 56) {
      u32 b = 0;
      if (!marker) {
        if (p < end) {
          b = *p;
          if (b == 0xFF) {
            if (p + 1 < end && p[1] == 0) {
              p += 2;
            } else {
              marker = true;
              b = 0;
            }
          } else {
            p++;
          }
        } else {
          marker = true;
        }
      }
      buf |= (u64)b << (56 - n);
      n += 8;
    }
  }
  // k bits (1 to 16).
  IW_INLINE u32 bits(u32 k) {
    if (n < (i32)k) fill();
    u32 v = (u32)(buf >> (64 - k));
    buf <<= k;
    n -= (i32)k;
    return v;
  }
  IW_INLINE u32 bit() {
    if (n < 1) fill();
    u32 v = (u32)(buf >> 63);
    buf <<= 1;
    n--;
    return v;
  }
  // The next symbol of table h, -1 for an invalid code.
  IW_INLINE i32 decode(const Huff& h) {
    if (n < 16) fill();
    u16 f = h.fast[buf >> (64 - kFastBits)];
    if (f) {
      u32 len = f >> 8;
      buf <<= len;
      n -= (i32)len;
      return f & 0xFF;
    }
    for (u32 len = kFastBits + 1; len <= 16; len++) {
      i32 code = (i32)(buf >> (64 - len));
      if (code <= h.maxcode[len]) {
        buf <<= len;
        n -= (i32)len;
        return h.vals[(u8)(code + h.valoff[len])];
      }
    }
    bad = true;
    return -1;
  }
};

// A value of category s from its s bits (T.81 F.2.2.1).
IW_INLINE i32 extend(u32 v, u32 s) { return v < (1u << (s - 1)) ? (i32)v - (1 << s) + 1 : (i32)v; }

// ---------------------------------------------------------------------------------------------
// Inverse DCTs. Input: dequantized coefficients in natural order; output: samples with the level
// shift, clamped.

IW_INLINE u8 clamp8(i32 v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }

// The Loeffler-Ligtenberg-Moschytz factorization (11 multiplies per 8 points), constants scaled by
// sqrt(2) with 13 fractional bits. Wrapping arithmetic (see the top).
constexpr u32 kC0298 = 2446, kC0390 = 3196, kC0541 = 4433, kC0765 = 6270, kC0899 = 7373, kC1175 = 9633,
              kC1501 = 12299, kC1847 = 15137, kC1961 = 16069, kC2053 = 16819, kC2562 = 20995, kC3072 = 25172;

IW_INLINE void idct_1d(u32 s0, u32 s1, u32 s2, u32 s3, u32 s4, u32 s5, u32 s6, u32 s7, u32* o) {
  u32 z1 = (s2 + s6) * kC0541;
  u32 t2 = z1 - s6 * kC1847;
  u32 t3 = z1 + s2 * kC0765;
  u32 t0 = (s0 + s4) << 13;
  u32 t1 = (s0 - s4) << 13;
  u32 e0 = t0 + t3, e3 = t0 - t3, e1 = t1 + t2, e2 = t1 - t2;
  u32 y1 = s7 + s1, y2 = s5 + s3, y3 = s7 + s3, y4 = s5 + s1;
  u32 y5 = (y3 + y4) * kC1175;
  u32 a0 = s7 * kC0298, a1 = s5 * kC2053, a2 = s3 * kC3072, a3 = s1 * kC1501;
  y1 = 0u - y1 * kC0899;
  y2 = 0u - y2 * kC2562;
  y3 = y5 - y3 * kC1961;
  y4 = y5 - y4 * kC0390;
  a0 += y1 + y3;
  a1 += y2 + y4;
  a2 += y2 + y3;
  a3 += y1 + y4;
  o[0] = e0 + a3, o[7] = e0 - a3, o[1] = e1 + a2, o[6] = e1 - a2;
  o[2] = e2 + a1, o[5] = e2 - a1, o[3] = e3 + a0, o[4] = e3 - a0;
}

IW_INLINE i32 descale(u32 v, u32 bits) { return (i32)(v + (1u << (bits - 1))) >> bits; }

void idct8(const i32* in, u8* out, i32 stride) {
  u32 ws[64];
  for (u32 x = 0; x < 8; x++) {
    const i32* c = in + x;
    if ((c[8] | c[16] | c[24] | c[32] | c[40] | c[48] | c[56]) == 0) {
      u32 dc = (u32)c[0] << 2;
      for (u32 k = 0; k < 8; k++) ws[k * 8 + x] = dc;
      continue;
    }
    u32 o[8];
    idct_1d((u32)c[0], (u32)c[8], (u32)c[16], (u32)c[24], (u32)c[32], (u32)c[40], (u32)c[48], (u32)c[56], o);
    for (u32 k = 0; k < 8; k++) ws[k * 8 + x] = (u32)descale(o[k], 11);
  }
  for (u32 y = 0; y < 8; y++, out += stride) {
    const u32* r = ws + y * 8;
    if ((r[1] | r[2] | r[3] | r[4] | r[5] | r[6] | r[7]) == 0) {
      u8 v = clamp8(descale(r[0], 5) + 128);
      memset(out, v, 8);
      continue;
    }
    u32 o[8];
    idct_1d(r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], o);
    for (u32 x = 0; x < 8; x++) out[x] = clamp8(descale(o[x], 18) + 128);
  }
}

// Reduced IDCTs: each output sample is the average of the 2 x 2 (4 x 4) samples the full 8 x 8
// IDCT gives there, computed from the coefficients directly (libjpeg's reduced IDCTs, so scaled
// decoding matches its output and a box filter of the full image: no ringing at sharp edges). The
// weights: alpha(u) cos(p u pi / 16) times the box's response (cos(u pi / 16) for pairs), with
// p the position of the box's center in 16ths of the block; coefficient 4 averages to nothing
// (and 2 and 6 too for 4 x 4 boxes). 13 fractional bits.
IW_INLINE void idct4_1d(const u32* s, u32 step, u32* o) {
  u32 x0 = s[0], x1 = s[step], x2 = s[2 * step], x3 = s[3 * step], x5 = s[5 * step], x6 = s[6 * step], x7 = s[7 * step];
  u32 e0 = x0 * 2896 + x2 * 2676 - x6 * 1108;
  u32 e1 = x0 * 2896 - x2 * 2676 + x6 * 1108;
  u32 o0 = x1 * 3711 + x3 * 1303 - x5 * 871 - x7 * 738;
  u32 o1 = x1 * 1537 - x3 * 3146 + x5 * 2102 - x7 * 306;
  o[0] = e0 + o0, o[3] = e0 - o0, o[1] = e1 + o1, o[2] = e1 - o1;
}

void idct4(const i32* in, u8* out, i32 stride) {
  u32 ws[32];  // 4 rows of 8
  for (u32 x = 0; x < 8; x++) {
    u32 o[4];
    idct4_1d((const u32*)in + x, 8, o);
    for (u32 k = 0; k < 4; k++) ws[k * 8 + x] = (u32)descale(o[k], 11);
  }
  for (u32 y = 0; y < 4; y++, out += stride) {
    u32 o[4];
    idct4_1d(ws + y * 8, 1, o);
    for (u32 x = 0; x < 4; x++) out[x] = clamp8(descale(o[x], 15) + 128);
  }
}

IW_INLINE void idct2_1d(const u32* s, u32 step, u32* o) {
  u32 a = s[0] * 2896, b = s[step] * 2624 - s[3 * step] * 922 + s[5 * step] * 616 - s[7 * step] * 522;
  o[0] = a + b, o[1] = a - b;
}

void idct2(const i32* in, u8* out, i32 stride) {
  u32 ws[16];  // 2 rows of 8
  for (u32 x = 0; x < 8; x++) {
    u32 o[2];
    idct2_1d((const u32*)in + x, 8, o);
    ws[x] = (u32)descale(o[0], 11);
    ws[8 + x] = (u32)descale(o[1], 11);
  }
  for (u32 y = 0; y < 2; y++, out += stride) {
    u32 o[2];
    idct2_1d(ws + y * 8, 1, o);
    out[0] = clamp8(descale(o[0], 15) + 128);
    out[1] = clamp8(descale(o[1], 15) + 128);
  }
}

void idct1(const i32* in, u8* out, i32) { *out = clamp8((i32)(((i64)in[0] + 4) >> 3) + 128); }

using IdctFn = void (*)(const i32*, u8*, i32);
IdctFn idct_for(u32 n) { return n == 8 ? idct8 : n == 4 ? idct4 : n == 2 ? idct2 : idct1; }

// ---------------------------------------------------------------------------------------------
// Color conversion (JFIF YCbCr to RGB, 16 fractional bits, libjpeg's rounding).

struct YccTables {
  i32 cr_r[256], cb_b[256], cr_g[256], cb_g[256];
  constexpr YccTables() : cr_r(), cb_b(), cr_g(), cb_g() {
    for (i32 i = 0; i < 256; i++) {
      i32 x = i - 128;
      cr_r[i] = (91881 * x + 32768) >> 16;   // 1.40200
      cb_b[i] = (116130 * x + 32768) >> 16;  // 1.77200
      cr_g[i] = -46802 * x;                  // 0.71414
      cb_g[i] = -22554 * x + 32768;          // 0.34414
    }
  }
};
constexpr YccTables kYcc;

IW_INLINE void ycc_to_rgb(u32 y, u32 cb, u32 cr, u8* out) {
  out[0] = clamp8((i32)y + kYcc.cr_r[cr]);
  out[1] = clamp8((i32)y + ((kYcc.cb_g[cb] + kYcc.cr_g[cr]) >> 16));
  out[2] = clamp8((i32)y + kYcc.cb_b[cb]);
}

// round(a * b / 255)
IW_INLINE u8 mul255(u32 a, u32 b) {
  u32 t = a * b + 128;
  return (u8)((t + (t >> 8)) >> 8);
}

// ---------------------------------------------------------------------------------------------
// Decoder state

struct Comp {
  bool has_quant = false;
  u16 first_quant[64] = {};
  u8 id = 0, h = 1, v = 1, tq = 0;
  u8 td = 0, ta = 0;  // Huffman tables of the current scan
  i32 dc = 0;         // DC predictor
  i32 sw = 0, sh = 0;  // samples at full scale
  i32 bw = 0, bh = 0;  // blocks, padded to whole MCUs
  u32 n = 8;           // samples per block side at the decode scale (1, 2, 4 or 8)
  u32 fh = 1, fv = 1;  // upsampling factors to the output
  Array<i16> coefs;    // progressive: bw * bh blocks of 64
  Array<u8> plane;     // samples: bw * n wide, bh * n tall
  i32 stride = 0;
  i32 vw = 0, vh = 0;  // valid samples in the plane
};

struct Decoder {
  const u8* data = nullptr;
  usize len = 0;
  JpegLimits limits;
  u32 scale = 1;
  u32 n = 8;  // luma block side at the decode scale
  u16 quant[4][64] = {};
  bool quant_defined[4] = {};
  Huff dc[4], ac[4];
  Comp comps[4];
  u32 ncomp = 0;
  i32 w = 0, h = 0;
  u32 hmax = 1, vmax = 1;
  i32 mcux = 0, mcuy = 0;
  bool frame = false, progressive = false, planes_ready = false;
  u32 restart = 0;
  bool jfif = false, adobe = false;
  u8 adobe_transform = 0;
  u8 orientation = 1;
  u32 scans = 0;
  u64 work = 0, work_max = 0;  // blocks visited by scans, and the bound
  i32 eobrun = 0;
  // The current scan.
  u32 scan_comp[4] = {};
  u32 scan_n = 0, ss = 0, se = 63, ah = 0, al = 0;
};

IW_INLINE u32 be16(const u8* p) { return (u32)p[0] << 8 | p[1]; }

u8 exif_orientation(const u8* p, u32 len) {
  if (len < 14 || memcmp(p, "Exif\0\0", 6) != 0) return 0;
  const u8* t = p + 6;
  u32 tl = len - 6;
  bool le;
  if (t[0] == 'I' && t[1] == 'I') le = true;
  else if (t[0] == 'M' && t[1] == 'M') le = false;
  else return 0;
  auto r16 = [&](u32 o) -> u32 { return le ? (u32)t[o] | (u32)t[o + 1] << 8 : (u32)t[o] << 8 | t[o + 1]; };
  auto r32 = [&](u32 o) -> u32 { return le ? r16(o) | r16(o + 2) << 16 : r16(o) << 16 | r16(o + 2); };
  if (r16(2) != 42) return 0;
  u32 ifd = r32(4);
  if (ifd > tl - 2) return 0;
  u32 count = r16(ifd);
  for (u32 i = 0; i < count; i++) {
    u32 e = ifd + 2 + i * 12;
    if (tl < 12 || e > tl - 12) break;
    if (r16(e) != 0x0112) continue;
    u32 type = r16(e + 2);
    u32 v = type == 3 ? r16(e + 8) : type == 4 ? r32(e + 8) : 0;
    return v >= 1 && v <= 8 ? (u8)v : 0;
  }
  return 0;
}

JpegError parse_dqt(Decoder& d, const u8* p, u32 len) {
  while (len > 0) {
    u32 pq = p[0] >> 4, tq = p[0] & 15;
    if (tq > 3 || pq > 1) return JpegError::BadTable;
    u32 need = 1 + 64 * (pq + 1);
    if (len < need) return JpegError::BadTable;
    for (u32 k = 0; k < 64; k++) d.quant[tq][kZigzag[k]] = (u16)(pq ? be16(p + 1 + 2 * k) : p[1 + k]);
    d.quant_defined[tq] = true;
    p += need;
    len -= need;
  }
  return JpegError::None;
}

JpegError parse_dht(Decoder& d, const u8* p, u32 len) {
  while (len > 0) {
    if (len < 17) return JpegError::BadTable;
    u32 tc = p[0] >> 4, th = p[0] & 15;
    if (tc > 1 || th > 3) return JpegError::BadTable;
    u32 total = 0;
    for (u32 i = 0; i < 16; i++) total += p[1 + i];
    if (total > 256 || len < 17 + total) return JpegError::BadTable;
    if (tc == 0)
      for (u32 i = 0; i < total; i++)
        if (p[17 + i] > 15) return JpegError::BadTable;  // DC categories
    if (!huff_build(tc ? &d.ac[th] : &d.dc[th], p + 1, p + 17, total)) return JpegError::BadTable;
    p += 17 + total;
    len -= 17 + total;
  }
  return JpegError::None;
}

JpegError parse_sof(Decoder& d, const u8* p, u32 len, u8 marker) {
  if (d.frame) return JpegError::BadMarker;
  if (len < 6) return JpegError::BadMarker;
  if (p[0] != 8) return JpegError::Unsupported;  // 12-bit samples
  d.h = (i32)be16(p + 1);
  d.w = (i32)be16(p + 3);
  u32 nc = p[5];
  if (d.h == 0) return JpegError::Unsupported;  // the height comes in a DNL marker
  if (d.w == 0) return JpegError::BadHeader;
  if (nc == 2) return JpegError::Unsupported;
  if (nc != 1 && nc != 3 && nc != 4) return JpegError::BadHeader;
  if (len < 6 + 3 * nc) return JpegError::BadMarker;
  d.ncomp = nc;
  for (u32 i = 0; i < nc; i++) {
    Comp& c = d.comps[i];
    c.id = p[6 + 3 * i];
    c.h = p[7 + 3 * i] >> 4;
    c.v = p[7 + 3 * i] & 15;
    c.tq = p[8 + 3 * i];
    if (c.h < 1 || c.h > 4 || c.v < 1 || c.v > 4 || c.tq > 3) return JpegError::BadHeader;
    for (u32 j = 0; j < i; j++)
      if (d.comps[j].id == c.id) return JpegError::BadHeader;
    d.hmax = max<u32>(d.hmax, c.h);
    d.vmax = max<u32>(d.vmax, c.v);
  }
  for (u32 i = 0; i < nc; i++)
    if (d.hmax % d.comps[i].h || d.vmax % d.comps[i].v) return JpegError::Unsupported;
  d.progressive = marker == 0xC2;
  d.frame = true;
  return JpegError::None;
}

// Sizes the components and allocates their planes (and coefficients), once the frame is known and
// before the first scan.
JpegError setup(Decoder& d) {
  if ((i64)d.w * d.h > d.limits.max_pixels) return JpegError::TooLarge;
  i32 ow = (d.w + (i32)d.scale - 1) / (i32)d.scale, oh = (d.h + (i32)d.scale - 1) / (i32)d.scale;
  if ((i64)ow * oh > min<i64>(d.limits.max_out_pixels, UINT32_MAX / 4)) return JpegError::TooLarge;
  d.mcux = (d.w + 8 * (i32)d.hmax - 1) / (8 * (i32)d.hmax);
  d.mcuy = (d.h + 8 * (i32)d.vmax - 1) / (8 * (i32)d.vmax);
  // Each block takes at least one bit of entropy-coded data (a progressive DC scan with a one-bit
  // code), so a file cannot hold more than 8 blocks per byte: a short file claiming a huge image is
  // refused before anything is allocated for it.
  u64 blocks = 0;
  for (u32 i = 0; i < d.ncomp; i++) blocks += (u64)d.mcux * d.comps[i].h * d.mcuy * d.comps[i].v;
  if (blocks > 8 * (u64)d.len + 4096) return JpegError::Truncated;
  d.work_max = 64 * blocks + 4096;  // allows an initial scan for each spectral coefficient
  d.n = 8 / d.scale;
  u64 working = (u64)ow * oh * 4 + (u64)(ow + 16) * 6;
  for (u32 i = 0; i < d.ncomp; i++) {
    Comp& c = d.comps[i];
    c.sw = (i32)(((i64)d.w * c.h + d.hmax - 1) / d.hmax);
    c.sh = (i32)(((i64)d.h * c.v + d.vmax - 1) / d.vmax);
    c.bw = d.mcux * c.h;
    c.bh = d.mcuy * c.v;
    // Subsampled components decode at a larger scale instead of being upsampled where that comes
    // out whole (4:2:0 at half size decodes chroma 8 x 8: no upsampling at all), like libjpeg.
    u32 n = d.n;
    while (n < 8 && (d.hmax * d.n) % (c.h * n * 2) == 0 && (d.vmax * d.n) % (c.v * n * 2) == 0) n *= 2;
    c.n = n;
    c.fh = d.hmax * d.n / (c.h * n);
    c.fv = d.vmax * d.n / (c.v * n);
    c.stride = c.bw * (i32)n;
    c.vw = (i32)(((i64)c.sw * n + 7) / 8);
    c.vh = (i32)(((i64)c.sh * n + 7) / 8);
    u64 plane = (u64)c.stride * c.bh * n;
    if (plane > 0xFFFFFFFFu) return JpegError::TooLarge;
    working += plane;
    if (d.progressive) {
      u64 nc = (u64)c.bw * c.bh * 64;
      if (nc > 0x7FFFFFFFu) return JpegError::TooLarge;
      working += nc * sizeof(i16);
    }
  }
  if (working > d.limits.max_working_bytes) return JpegError::TooLarge;
  for (u32 i = 0; i < d.ncomp; i++) {
    Comp& c = d.comps[i];
    u32 plane = (u32)((u64)c.stride * c.bh * c.n);
    c.plane.resize(plane);
    memset(c.plane.data, 0x80, plane);
    if (d.progressive) c.coefs.resize((u32)((u64)c.bw * c.bh * 64));
  }
  d.planes_ready = true;
  return JpegError::None;
}

JpegError parse_sos(Decoder& d, const u8* p, u32 len) {
  if (!d.frame) return JpegError::BadMarker;
  if (len < 1) return JpegError::BadMarker;
  u32 ns = p[0];
  if (ns < 1 || ns > 4 || len < 4 + 2 * ns) return JpegError::BadMarker;
  u32 blocks = 0;
  for (u32 i = 0; i < ns; i++) {
    u32 id = p[1 + 2 * i], t = p[2 + 2 * i];
    u32 ci = 0;
    while (ci < d.ncomp && d.comps[ci].id != id) ci++;
    if (ci == d.ncomp) return JpegError::BadHeader;
    for (u32 j = 0; j < i; j++)
      if (d.scan_comp[j] == ci) return JpegError::BadHeader;
    Comp& c = d.comps[ci];
    c.td = (u8)(t >> 4);
    c.ta = (u8)(t & 15);
    if (c.td > 3 || c.ta > 3) return JpegError::BadHeader;
    d.scan_comp[i] = ci;
    blocks += c.h * c.v;
  }
  d.scan_n = ns;
  const u8* q = p + 1 + 2 * ns;
  if (d.progressive) {
    d.ss = q[0], d.se = q[1], d.ah = q[2] >> 4, d.al = q[2] & 15;
    if (d.ss > d.se || d.se > 63 || (d.ss == 0 && d.se != 0) || (d.ss > 0 && ns != 1) || d.ah > 13 || d.al > 13)
      return JpegError::BadHeader;
  } else {
    d.ss = 0, d.se = 63, d.ah = 0, d.al = 0;
  }
  if (ns > 1 && blocks > 10) return JpegError::BadHeader;
  for (u32 i = 0; i < ns; i++) {
    Comp& c = d.comps[d.scan_comp[i]];
    if (d.ss == 0 && d.ah == 0 && !d.dc[c.td].defined) return JpegError::BadHeader;
    if (d.se > 0 && !d.ac[c.ta].defined) return JpegError::BadHeader;
    if (!d.quant_defined[c.tq]) return JpegError::BadHeader;
    if (d.progressive && !c.has_quant) {
      memcpy(c.first_quant, d.quant[c.tq], sizeof c.first_quant);
      c.has_quant = true;
    }
  }
  if (++d.scans > kMaxScans) return JpegError::BadHeader;
  return JpegError::None;
}

// ---------------------------------------------------------------------------------------------
// Scans

// A sequential block: decoded, dequantized and transformed into the plane at block (bx, by).
IW_INLINE void block_sequential(Decoder& d, Comp& c, BitReader& br, i32 bx, i32 by, i32* blk, IdctFn idct) {
  const u16* q = d.quant[c.tq];
  i32 t = br.decode(d.dc[c.td]);
  i32 diff = t > 0 ? extend(br.bits((u32)t), (u32)t) : 0;
  c.dc = (i16)(c.dc + diff);
  blk[0] = c.dc * (i32)q[0];
  bool ac = false;
  const Huff& h = d.ac[c.ta];
  for (u32 k = 1; k < 64;) {
    i32 rs = br.decode(h);
    if (rs < 0) break;
    u32 r = (u32)rs >> 4, s = (u32)rs & 15;
    if (s == 0) {
      if (r != 15) break;
      k += 16;
      continue;
    }
    k += r;
    if (k > 63) break;
    u32 z = kZigzag[k++];
    blk[z] = extend(br.bits(s), s) * (i32)q[z];
    ac = true;
  }
  idct(blk, c.plane.data + (isize)by * (isize)c.n * c.stride + (isize)bx * (isize)c.n, c.stride);
  if (ac) memset(blk, 0, 64 * sizeof(i32));
  else blk[0] = 0;
}

IW_INLINE void block_dc_first(Decoder& d, Comp& c, BitReader& br, i16* coef) {
  i32 t = br.decode(d.dc[c.td]);
  i32 diff = t > 0 ? extend(br.bits((u32)t), (u32)t) : 0;
  c.dc = (i16)(c.dc + diff);
  coef[0] = (i16)(c.dc * (1 << d.al));
}

IW_INLINE void block_dc_refine(Decoder& d, BitReader& br, i16* coef) {
  if (br.bit()) coef[0] = (i16)(coef[0] | (1 << d.al));
}

void block_ac_first(Decoder& d, Comp& c, BitReader& br, i16* coef) {
  if (d.eobrun > 0) {
    d.eobrun--;
    return;
  }
  const Huff& h = d.ac[c.ta];
  for (u32 k = d.ss; k <= d.se;) {
    i32 rs = br.decode(h);
    if (rs < 0) return;
    u32 r = (u32)rs >> 4, s = (u32)rs & 15;
    if (s == 0) {
      if (r < 15) {
        d.eobrun = (1 << r) - 1;
        if (r) d.eobrun += (i32)br.bits(r);
        return;
      }
      k += 16;
      continue;
    }
    k += r;
    if (k > 63) return;
    coef[kZigzag[k++]] = (i16)(extend(br.bits(s), s) * (1 << d.al));
  }
}

void block_ac_refine(Decoder& d, Comp& c, BitReader& br, i16* coef) {
  i32 p1 = 1 << d.al, m1 = -p1;
  u32 k = d.ss;
  if (d.eobrun == 0) {
    const Huff& h = d.ac[c.ta];
    for (; k <= d.se; k++) {
      i32 rs = br.decode(h);
      if (rs < 0) return;
      i32 r = rs >> 4, s = rs & 15;
      i32 v = 0;
      if (s) {
        v = br.bit() ? p1 : m1;
      } else if (r != 15) {
        d.eobrun = 1 << r;
        if (r) d.eobrun += (i32)br.bits((u32)r);
        break;
      }
      // Past the coefficients that already have a value (refining each) and r zero ones, to the
      // one that gets v.
      while (k <= d.se) {
        i16* cp = coef + kZigzag[k];
        if (*cp != 0) {
          if (br.bit() && (*cp & p1) == 0) *cp = (i16)(*cp + (*cp >= 0 ? p1 : m1));
        } else if (--r < 0) {
          break;
        }
        k++;
      }
      if (v && k <= d.se) coef[kZigzag[k]] = (i16)v;
    }
  }
  if (d.eobrun > 0) {
    for (; k <= d.se; k++) {
      i16* cp = coef + kZigzag[k];
      if (*cp != 0 && br.bit() && (*cp & p1) == 0) *cp = (i16)(*cp + (*cp >= 0 ? p1 : m1));
    }
    d.eobrun--;
  }
}

IW_INLINE void block(Decoder& d, Comp& c, BitReader& br, i32 bx, i32 by, i32* blk, IdctFn* idcts) {
  if (!d.progressive) {
    block_sequential(d, c, br, bx, by, blk, idcts[&c - d.comps]);
    return;
  }
  i16* coef = c.coefs.data + ((usize)by * (usize)c.bw + (usize)bx) * 64;
  if (d.ss == 0) {
    if (d.ah == 0) block_dc_first(d, c, br, coef);
    else block_dc_refine(d, br, coef);
  } else if (d.ah == 0) {
    block_ac_first(d, c, br, coef);
  } else {
    block_ac_refine(d, c, br, coef);
  }
}

// Skips the bits left in the byte and finds the restart marker; false when the scan's data ended
// before it (the rest of the scan then decodes from zero bits).
bool restart_marker(BitReader& br) {
  br.buf = 0;
  br.n = 0;
  const u8* q = br.p;
  while (q + 1 < br.end) {
    if (q[0] != 0xFF) {
      q++;
      continue;
    }
    u8 m = q[1];
    if (m >= 0xD0 && m <= 0xD7) {
      br.p = q + 2;
      br.marker = false;
      return true;
    }
    if (m == 0xFF || m == 0x00) {
      q++;
      continue;
    }
    break;  // another marker: the scan is over
  }
  br.p = q;
  br.marker = true;
  return false;
}

// Decodes the scan whose data starts at pos. Returns where its data ends (the next marker).
usize decode_scan(Decoder& d, usize pos) {
  BitReader br{d.data + pos, d.data + d.len};
  for (u32 i = 0; i < d.ncomp; i++) d.comps[i].dc = 0;
  d.eobrun = 0;
  IdctFn idcts[4];
  for (u32 i = 0; i < d.ncomp; i++) idcts[i] = idct_for(d.comps[i].n);
  alignas(16) i32 blk[64] = {};
  u32 left = d.restart;
  auto next_mcu = [&](bool first) {
    if (!d.restart) return;
    if (!first && left == 0) {
      restart_marker(br);
      for (u32 i = 0; i < d.ncomp; i++) d.comps[i].dc = 0;
      d.eobrun = 0;
      left = d.restart;
    }
    left--;
  };
  if (d.scan_n == 1) {
    // Non-interleaved: the component's blocks in raster order, as many as cover its samples.
    Comp& c = d.comps[d.scan_comp[0]];
    i32 bw = (c.sw + 7) / 8, bh = (c.sh + 7) / 8;
    d.work += (u64)bw * bh;
    if (d.work <= d.work_max)
      for (i32 by = 0; by < bh; by++)
        for (i32 bx = 0; bx < bw; bx++) {
          next_mcu(by == 0 && bx == 0);
          block(d, c, br, bx, by, blk, idcts);
        }
  } else {
    u64 per = 0;
    for (u32 i = 0; i < d.scan_n; i++) per += d.comps[d.scan_comp[i]].h * d.comps[d.scan_comp[i]].v;
    d.work += per * (u64)d.mcux * d.mcuy;
    if (d.work <= d.work_max)
      for (i32 my = 0; my < d.mcuy; my++)
        for (i32 mx = 0; mx < d.mcux; mx++) {
          next_mcu(my == 0 && mx == 0);
          for (u32 i = 0; i < d.scan_n; i++) {
            Comp& c = d.comps[d.scan_comp[i]];
            for (i32 v = 0; v < c.v; v++)
              for (i32 h = 0; h < c.h; h++) block(d, c, br, mx * c.h + h, my * c.v + v, blk, idcts);
          }
        }
  }
  // The next marker: where the bit reader stopped, or past data it did not need.
  const u8* q = br.p;
  while (q + 1 < br.end && !(q[0] == 0xFF && q[1] != 0 && !(q[1] >= 0xD0 && q[1] <= 0xD7))) q++;
  return (usize)(q - d.data);
}

// Progressive: dequantizes and transforms every block once the scans are in.
void finish_progressive(Decoder& d) {
  alignas(16) i32 blk[64];
  for (u32 i = 0; i < d.ncomp; i++) {
    Comp& c = d.comps[i];
    IdctFn idct = idct_for(c.n);
    const u16* q = c.first_quant;
    for (i32 by = 0; by < c.bh; by++)
      for (i32 bx = 0; bx < c.bw; bx++) {
        const i16* cf = c.coefs.data + ((usize)by * (usize)c.bw + (usize)bx) * 64;
        for (u32 k = 0; k < 64; k++) blk[k] = (i32)cf[k] * (i32)q[k];
        idct(blk, c.plane.data + (isize)by * (isize)c.n * c.stride + (isize)bx * (isize)c.n, c.stride);
      }
  }
}

// ---------------------------------------------------------------------------------------------
// Upsampling and color conversion

// Row y of component c upsampled to the output width (at least w samples in out, or a pointer
// into the plane when no upsampling is needed). tmp: scratch of 2 * w + 16 u16.
const u8* upsample_row(const Comp& c, i32 y, i32 w, u8* out, u16* tmp) {
  if (c.fh == 1 && c.fv == 1) return c.plane.data + (isize)min(y, c.vh - 1) * c.stride;
  i32 cw = c.vw;
  if (c.fv == 2) {
    // Vertical triangle filter: 3/4 of the nearer row, 1/4 of the farther one (clamped at the edges).
    i32 cy = min(y >> 1, c.vh - 1);
    i32 fy = clamp(y & 1 ? cy + 1 : cy - 1, 0, c.vh - 1);
    const u8* near = c.plane.data + (isize)cy * c.stride;
    const u8* far = c.plane.data + (isize)fy * c.stride;
    if (c.fh == 1) {
      u32 bias = y & 1 ? 2 : 1;
      for (i32 x = 0; x < w; x++) {
        i32 sx = min(x, cw - 1);
        out[x] = (u8)((3u * near[sx] + far[sx] + bias) >> 2);
      }
      return out;
    }
    if (c.fh == 2) {
      for (i32 x = 0; x < cw; x++) tmp[x] = (u16)(3u * near[x] + far[x]);
      // Horizontal triangle on the column sums (libjpeg's h2v2 rounding).
      if (cw == 1) {
        out[0] = out[1] = (u8)((tmp[0] * 4u + 8) >> 4);
        return out;
      }
      out[0] = (u8)((tmp[0] * 4u + 8) >> 4);
      out[1] = (u8)((tmp[0] * 3u + tmp[1] + 7) >> 4);
      for (i32 x = 1; x < cw - 1; x++) {
        out[2 * x] = (u8)((tmp[x] * 3u + tmp[x - 1] + 8) >> 4);
        out[2 * x + 1] = (u8)((tmp[x] * 3u + tmp[x + 1] + 7) >> 4);
      }
      i32 l = cw - 1;
      out[2 * l] = (u8)((tmp[l] * 3u + tmp[l - 1] + 8) >> 4);
      out[2 * l + 1] = (u8)((tmp[l] * 4u + 7) >> 4);
      return out;
    }
  }
  const u8* row = c.plane.data + (isize)min(y / (i32)c.fv, c.vh - 1) * c.stride;
  if (c.fh == 2 && c.fv == 1) {
    if (cw == 1) {
      out[0] = out[1] = row[0];
      return out;
    }
    out[0] = row[0];
    out[1] = (u8)((row[0] * 3u + row[1] + 2) >> 2);
    for (i32 x = 1; x < cw - 1; x++) {
      out[2 * x] = (u8)((row[x] * 3u + row[x - 1] + 1) >> 2);
      out[2 * x + 1] = (u8)((row[x] * 3u + row[x + 1] + 2) >> 2);
    }
    i32 l = cw - 1;
    out[2 * l] = (u8)((row[l] * 3u + row[l - 1] + 1) >> 2);
    out[2 * l + 1] = row[l];
    return out;
  }
  for (i32 x = 0; x < w; x++) out[x] = row[min(x / (i32)c.fh, cw - 1)];  // replicate
  return out;
}

void convert(Decoder& d, Image* out) {
  i32 w = (d.w + (i32)d.scale - 1) / (i32)d.scale, h = (d.h + (i32)d.scale - 1) / (i32)d.scale;
  out->w = w;
  out->h = h;
  out->rgba.resize((u32)((u64)w * h * 4));
  // Upsampled rows can run past w (a whole last chroma sample): room for 4 * (w + 8).
  Array<u8> rows;
  rows.resize((u32)(4 * (w + 16)));
  Array<u16> tmp;
  tmp.resize((u32)(w + 16));
  bool rgb = d.ncomp == 3 && ((d.adobe && d.adobe_transform == 0) ||
                              (!d.jfif && !d.adobe && d.comps[0].id == 'R' && d.comps[1].id == 'G' && d.comps[2].id == 'B'));
  for (i32 y = 0; y < h; y++) {
    const u8* r[4];
    for (u32 i = 0; i < d.ncomp; i++) r[i] = upsample_row(d.comps[i], y, w, rows.data + i * (w + 16), tmp.data);
    u8* o = out->rgba.data + (usize)y * w * 4;
    if (d.ncomp == 1) {
      for (i32 x = 0; x < w; x++, o += 4) o[0] = o[1] = o[2] = r[0][x], o[3] = 255;
    } else if (d.ncomp == 3) {
      if (rgb) {
        for (i32 x = 0; x < w; x++, o += 4) o[0] = r[0][x], o[1] = r[1][x], o[2] = r[2][x], o[3] = 255;
      } else {
        for (i32 x = 0; x < w; x++, o += 4) {
          ycc_to_rgb(r[0][x], r[1][x], r[2][x], o);
          o[3] = 255;
        }
      }
    } else {
      // Adobe CMYK and YCCK store inverted inks (Photoshop): red = (255 - cyan) * (255 - black) / 255
      // is then cyan * black / 255. YCCK converts its first three to inverted CMY first.
      bool inverted = d.adobe;
      for (i32 x = 0; x < w; x++, o += 4) {
        u8 cmy[3];
        if (d.adobe && d.adobe_transform == 2) {
          ycc_to_rgb(r[0][x], r[1][x], r[2][x], cmy);
          for (u32 i = 0; i < 3; i++) cmy[i] = (u8)(255 - cmy[i]);
        } else cmy[0] = r[0][x], cmy[1] = r[1][x], cmy[2] = r[2][x];
        u32 k = r[3][x];
        if (!inverted) {
          k = 255 - k;
          for (u32 i = 0; i < 3; i++) cmy[i] = (u8)(255 - cmy[i]);
        }
        o[0] = mul255(cmy[0], k);
        o[1] = mul255(cmy[1], k);
        o[2] = mul255(cmy[2], k);
        o[3] = 255;
      }
    }
  }
}

// Parses the file; with info_only, stops at the frame header.
JpegError run(Decoder& d, bool info_only) {
  const u8* data = d.data;
  usize len = d.len;
  if (len < 4 || data[0] != 0xFF || data[1] != 0xD8) return JpegError::NotJpeg;
  usize pos = 2;
  for (;;) {
    while (pos < len && data[pos] != 0xFF) pos++;  // garbage between segments
    while (pos < len && data[pos] == 0xFF) pos++;  // fill bytes
    if (pos >= len) break;
    u8 m = data[pos++];
    if (m == 0x00 || m == 0x01 || m == 0xD8 || (m >= 0xD0 && m <= 0xD7)) continue;  // no length
    if (m == 0xD9) break;  // EOI
    if (len - pos < 2) return d.scans ? JpegError::None : JpegError::Truncated;
    u32 seg = be16(data + pos);
    if (seg < 2) return JpegError::BadMarker;
    if (len - pos < seg) {
      if (d.scans) break;  // a truncated segment after image data: show what is there
      return JpegError::Truncated;
    }
    const u8* p = data + pos + 2;
    u32 plen = seg - 2;
    pos += seg;
    JpegError e = JpegError::None;
    switch (m) {
      case 0xC0:
      case 0xC1:
      case 0xC2:
        e = parse_sof(d, p, plen, m);
        if (e == JpegError::None && info_only) return e;
        break;
      case 0xC3: case 0xC5: case 0xC6: case 0xC7: case 0xC9: case 0xCA: case 0xCB: case 0xCD: case 0xCE: case 0xCF:
        return JpegError::Unsupported;  // lossless, hierarchical, arithmetic coding
      case 0xC4: e = parse_dht(d, p, plen); break;
      case 0xDB: e = parse_dqt(d, p, plen); break;
      case 0xDD:
        if (plen < 2) return JpegError::BadMarker;
        d.restart = be16(p);
        break;
      case 0xDA:
        if (info_only) return JpegError::BadMarker;  // a scan before the frame header
        e = parse_sos(d, p, plen);
        if (e == JpegError::None && !d.planes_ready) e = setup(d);
        if (e != JpegError::None) return e;
        pos = decode_scan(d, pos);
        if (d.work > d.work_max) return JpegError::TooLarge;
        break;
      case 0xE0:
        if (plen >= 5 && memcmp(p, "JFIF\0", 5) == 0) d.jfif = true;
        break;
      case 0xE1:
        if (u8 o = exif_orientation(p, plen)) d.orientation = o;
        break;
      case 0xEE:
        if (plen >= 12 && memcmp(p, "Adobe", 5) == 0) {
          d.adobe = true;
          d.adobe_transform = p[11];
        }
        break;
      default: break;  // other APPn, COM, DNL, DAC (arithmetic coding fails at its SOF)
    }
    if (e != JpegError::None) return e;
  }
  if (!d.frame || !d.scans) return JpegError::Truncated;
  return JpegError::None;
}

void fill_info(const Decoder& d, JpegInfo* info) {
  if (!info) return;
  info->w = d.w;
  info->h = d.h;
  info->components = (u8)d.ncomp;
  info->orientation = d.orientation;
  info->progressive = d.progressive;
}

}  // namespace jpeg_detail

using namespace jpeg_detail;

JpegError jpeg_info(Slice<const u8> data, JpegInfo* out) {
  Decoder* d = heap_new<Decoder>();
  d->data = data.data;
  d->len = data.len;
  JpegError e = run(*d, true);
  if (e == JpegError::None && !d->frame) e = JpegError::Truncated;
  if (e == JpegError::None) fill_info(*d, out);
  heap_delete(d);
  return e;
}

JpegError jpeg_decode(Slice<const u8> data, Image* out, u32 scale, const JpegLimits& limits, JpegInfo* info) {
  out->w = out->h = 0;
  out->rgba.clear();
  Decoder* d = heap_new<Decoder>();
  d->data = data.data;
  d->len = data.len;
  d->limits = limits;
  d->scale = scale == 2 || scale == 4 || scale == 8 ? scale : 1;
  JpegError e = run(*d, false);
  if (e == JpegError::None) {
    if (d->progressive) finish_progressive(*d);
    convert(*d, out);
    fill_info(*d, info);
  }
  heap_delete(d);
  return e;
}

}  // namespace iw::codec
