#include "codec/png.h"
#include "codec/inflate.h"

namespace iw::codec {

const char* png_error_name(PngError e) {
  switch (e) {
    case PngError::None: return "none";
    case PngError::NotPng: return "not a PNG";
    case PngError::Truncated: return "truncated";
    case PngError::BadCrc: return "bad chunk CRC";
    case PngError::BadHeader: return "bad IHDR";
    case PngError::BadChunk: return "bad chunk";
    case PngError::BadData: return "bad image data";
    case PngError::TooLarge: return "image too large";
  }
  return "?";
}

namespace {

struct CrcTable {
  u32 t[256];
  constexpr CrcTable() : t() {
    for (u32 n = 0; n < 256; n++) {
      u32 c = n;
      for (u32 k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[n] = c;
    }
  }
};
constexpr CrcTable kCrc;

}  // namespace

u32 crc32(u32 crc, const u8* p, usize n) {
  crc = ~crc;
  for (usize i = 0; i < n; i++) crc = kCrc.t[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

namespace {

IW_INLINE u32 be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
IW_INLINE u32 be16(const u8* p) { return (u32)p[0] << 8 | p[1]; }
IW_INLINE bool is(const u8* type, const char* name) { return memcmp(type, name, 4) == 0; }

const u8 kSignature[8] = {137, 80, 78, 71, 13, 10, 26, 10};

// Adam7 passes: first column, first row, column step, row step.
const u8 kAdam7[7][4] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};

IW_INLINE u8 paeth(u8 a, u8 b, u8 c) {
  i32 p = (i32)a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
  return pa <= pb && pa <= pc ? a : (pb <= pc ? b : c);
}

// Reverses the row filters in place. Each of the rows is a filter type byte and row_bytes bytes;
// bpp: bytes per complete pixel, at least 1.
bool unfilter(u8* data, u32 rows, usize row_bytes, usize bpp) {
  const u8* prev = nullptr;  // the row above, none for the first (all zero)
  for (u32 y = 0; y < rows; y++) {
    u8* r = data + (usize)y * (row_bytes + 1);
    u8 type = *r++;
    switch (type) {
      case 0: break;
      case 1:
        for (usize i = bpp; i < row_bytes; i++) r[i] = (u8)(r[i] + r[i - bpp]);
        break;
      case 2:
        if (prev)
          for (usize i = 0; i < row_bytes; i++) r[i] = (u8)(r[i] + prev[i]);
        break;
      case 3:
        for (usize i = 0; i < row_bytes; i++) {
          u32 left = i >= bpp ? r[i - bpp] : 0, up = prev ? prev[i] : 0;
          r[i] = (u8)(r[i] + ((left + up) >> 1));
        }
        break;
      case 4:
        for (usize i = 0; i < row_bytes; i++) {
          u8 a = i >= bpp ? r[i - bpp] : 0, b = prev ? prev[i] : 0, c = prev && i >= bpp ? prev[i - bpp] : 0;
          r[i] = (u8)(r[i] + paeth(a, b, c));
        }
        break;
      default: return false;
    }
    prev = r;
  }
  return true;
}

struct Png {
  u32 w = 0, h = 0;
  u8 depth = 0, color = 0, interlace = 0;
  u32 channels = 0;          // samples per pixel
  u8 palette[256 * 4] = {};  // RGBA; entries past the PLTE stay opaque black (libpng's behavior)
  u32 palette_len = 0;
  bool has_trns = false;
  u32 trns[3] = {};  // gray, or red, green, blue, at the image's bit depth

  usize row_bytes(u32 width) const { return (usize)(((u64)width * channels * depth + 7) / 8); }

  // Sample i of a row at the image's depth (16-bit samples whole).
  u32 sample(const u8* row, u32 i) const {
    switch (depth) {
      case 8: return row[i];
      case 16: return be16(row + (usize)i * 2);
      default: {
        u32 bit = i * depth;
        return (u32)(row[bit >> 3] >> (8 - depth - (bit & 7))) & ((1u << depth) - 1);
      }
    }
  }
  // A gray, color or alpha sample scaled to 8 bits (16-bit: the high byte).
  u8 to8(u32 v) const {
    switch (depth) {
      case 1: return v ? 255 : 0;
      case 2: return (u8)(v * 85);
      case 4: return (u8)(v * 17);
      case 16: return (u8)(v >> 8);
      default: return (u8)v;
    }
  }

  // count pixels of one row to RGBA, step bytes apart in dst.
  void convert(const u8* row, u32 count, u8* dst, usize step) const {
    for (u32 x = 0; x < count; x++, dst += step) {
      switch (color) {
        case 0: {  // gray
          u32 v = sample(row, x);
          u8 g = to8(v);
          dst[0] = dst[1] = dst[2] = g;
          dst[3] = has_trns && v == trns[0] ? 0 : 255;
          break;
        }
        case 2: {  // RGB
          u32 r = sample(row, x * 3), g = sample(row, x * 3 + 1), b = sample(row, x * 3 + 2);
          dst[0] = to8(r);
          dst[1] = to8(g);
          dst[2] = to8(b);
          dst[3] = has_trns && r == trns[0] && g == trns[1] && b == trns[2] ? 0 : 255;
          break;
        }
        case 3:  // palette (indices past the palette come out opaque black)
          memcpy(dst, palette + (usize)sample(row, x) * 4, 4);
          break;
        case 4:  // gray, alpha
          dst[0] = dst[1] = dst[2] = to8(sample(row, x * 2));
          dst[3] = to8(sample(row, x * 2 + 1));
          break;
        default:  // RGBA
          for (u32 c = 0; c < 4; c++) dst[c] = to8(sample(row, x * 4 + c));
          break;
      }
    }
  }

  PngError header(const u8* p) {
    w = be32(p);
    h = be32(p + 4);
    depth = p[8];
    color = p[9];
    interlace = p[12];
    if (w == 0 || h == 0 || w > 0x7FFFFFFFu || h > 0x7FFFFFFFu) return PngError::BadHeader;
    if (p[10] != 0 || p[11] != 0 || interlace > 1) return PngError::BadHeader;  // deflate, filter method 0
    bool ok = false;
    switch (color) {
      case 0:
        ok = depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
        channels = 1;
        break;
      case 2:
        ok = depth == 8 || depth == 16;
        channels = 3;
        break;
      case 3:
        ok = depth == 1 || depth == 2 || depth == 4 || depth == 8;
        channels = 1;
        break;
      case 4:
        ok = depth == 8 || depth == 16;
        channels = 2;
        break;
      case 6:
        ok = depth == 8 || depth == 16;
        channels = 4;
        break;
      default: break;
    }
    if (!ok) return PngError::BadHeader;
    for (u32 i = 0; i < 256; i++) palette[i * 4 + 3] = 255;
    return PngError::None;
  }
};

}  // namespace

PngError png_decode(Slice<const u8> data, Image* out, const PngLimits& limits) {
  out->w = out->h = 0;
  out->rgba.clear();
  if (data.len < 8 || memcmp(data.data, kSignature, 8) != 0) return PngError::NotPng;
  Png png;
  bool have_ihdr = false, have_plte = false, have_idat = false, idat_done = false;
  Array<u8> idat;  // the IDAT chunks, concatenated
  for (usize pos = 8;;) {
    if (data.len - pos < 12) return PngError::Truncated;
    u32 len = be32(data.data + pos);
    const u8* type = data.data + pos + 4;
    if (len > 0x7FFFFFFFu) return PngError::BadChunk;
    if (data.len - pos - 12 < len) return PngError::Truncated;
    const u8* body = type + 4;
    if (crc32(0, type, (usize)len + 4) != be32(body + len)) return PngError::BadCrc;
    pos += 12 + (usize)len;
    bool critical = !(type[0] & 0x20);
    if (have_idat && !is(type, "IDAT")) idat_done = true;
    if (is(type, "IHDR")) {
      if (have_ihdr || len != 13) return PngError::BadHeader;
      PngError e = png.header(body);
      if (e != PngError::None) return e;
      have_ihdr = true;
      continue;
    }
    if (!have_ihdr) return PngError::BadHeader;  // IHDR comes first
    if (is(type, "PLTE")) {
      if (have_plte || have_idat || len == 0 || len % 3 || len / 3 > 256) return PngError::BadChunk;
      if (png.color == 0 || png.color == 4) return PngError::BadChunk;
      png.palette_len = len / 3;
      for (u32 i = 0; i < png.palette_len; i++) memcpy(png.palette + i * 4, body + i * 3, 3);
      have_plte = true;
    } else if (is(type, "tRNS")) {
      if (have_idat || png.has_trns) return PngError::BadChunk;
      if (png.color == 3) {
        if (!have_plte || len > png.palette_len) return PngError::BadChunk;
        for (u32 i = 0; i < len; i++) png.palette[i * 4 + 3] = body[i];
      } else if (png.color == 0 && len == 2) {
        png.trns[0] = be16(body);
      } else if (png.color == 2 && len == 6) {
        for (u32 c = 0; c < 3; c++) png.trns[c] = be16(body + c * 2);
      } else {
        return PngError::BadChunk;  // gray + alpha and RGBA have no tRNS
      }
      png.has_trns = png.color != 3;
    } else if (is(type, "IDAT")) {
      if (idat_done || (png.color == 3 && !have_plte)) return PngError::BadChunk;
      if ((u64)idat.len + len > 0xFFFFFFFFu) return PngError::TooLarge;
      idat.append(body, len);
      have_idat = true;
    } else if (is(type, "IEND")) {
      break;
    } else if (critical) {
      return PngError::BadChunk;  // a critical chunk this decoder does not know
    }
  }
  if (!have_idat) return PngError::BadData;
  if ((i64)png.w * (i64)png.h > limits.max_pixels || (u64)png.w * png.h * 4 > 0xFFFFFFFFu) return PngError::TooLarge;

  // The filtered rows of each pass (one pass without interlacing).
  u32 passes = png.interlace ? 7 : 1;
  u32 pw[7], ph[7];
  u64 raw_size = 0;
  for (u32 p = 0; p < passes; p++) {
    const u8* a = kAdam7[p];
    pw[p] = png.interlace ? (png.w > a[0] ? (png.w - a[0] + a[2] - 1) / a[2] : 0) : png.w;
    ph[p] = png.interlace ? (png.h > a[1] ? (png.h - a[1] + a[3] - 1) / a[3] : 0) : png.h;
    if (pw[p] && ph[p]) raw_size += (u64)ph[p] * (png.row_bytes(pw[p]) + 1);
  }
  if (raw_size > 0xFFFFFFFFu) return PngError::TooLarge;
  Array<u8> raw;
  // Room for typical compression ratios up front; a tiny file claiming a huge image cannot make us
  // allocate more than its data really decompresses to.
  raw.reserve((u32)min<u64>(raw_size, (u64)idat.len * 64 + 4096));
  InflateError ie = zlib_inflate(idat.slice(), &raw, (usize)raw_size);
  if (ie != InflateError::None || raw.len != raw_size) return PngError::BadData;

  usize bpp = max<usize>(1, (usize)png.channels * png.depth / 8);
  out->rgba.resize((u32)((u64)png.w * png.h * 4));
  u8* raw_pass = raw.data;
  for (u32 p = 0; p < passes; p++) {
    if (!pw[p] || !ph[p]) continue;
    usize rb = png.row_bytes(pw[p]);
    if (!unfilter(raw_pass, ph[p], rb, bpp)) {
      out->rgba.clear();
      return PngError::BadData;
    }
    const u8* a = kAdam7[p];
    u32 x0 = png.interlace ? a[0] : 0, y0 = png.interlace ? a[1] : 0;
    u32 dx = png.interlace ? a[2] : 1, dy = png.interlace ? a[3] : 1;
    for (u32 j = 0; j < ph[p]; j++) {
      u8* dst = out->rgba.data + (((usize)(y0 + j * dy) * png.w) + x0) * 4;
      png.convert(raw_pass + (usize)j * (rb + 1) + 1, pw[p], dst, (usize)dx * 4);
    }
    raw_pass += (usize)ph[p] * (rb + 1);
  }
  out->w = (i32)png.w;
  out->h = (i32)png.h;
  return PngError::None;
}

void premultiply(Image* img) {
  u8* p = img->rgba.data;
  for (u32 i = 0; i < img->rgba.len; i += 4) {
    u32 a = p[i + 3];
    if (a == 255) continue;
    for (u32 c = 0; c < 3; c++) {
      u32 t = p[i + c] * a + 128;
      p[i + c] = (u8)((t + (t >> 8)) >> 8);  // round(v * a / 255)
    }
  }
}

}  // namespace iw::codec
