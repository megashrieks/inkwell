// bench_png_decode: the PNG decoder (codec/png.h: inflate, unfiltering, RGBA output) on a 1024 x 768
// RGBA image with gradients and noise (Sub and Paeth filtered rows, deflate with fixed Huffman codes
// and run-length matches, written here: the codebase has no encoder). Reported per pixel too.
#include "harness.h"
#include "codec/png.h"

using namespace iw;
using namespace iw::bench;

namespace {

// Deflate with the fixed Huffman code: literals, and runs of one byte as matches at distance 1.
struct BenchBits {
  Array<u8>* out;
  u64 bits = 0;
  u32 n = 0;
  void put(u32 v, u32 count) {  // LSB first
    bits |= (u64)v << n;
    n += count;
    while (n >= 8) {
      out->push((u8)bits);
      bits >>= 8;
      n -= 8;
    }
  }
  void code(u32 c, u32 len) {  // Huffman codes go MSB first
    u32 r = 0;
    for (u32 i = 0; i < len; i++) r |= ((c >> i) & 1) << (len - 1 - i);
    put(r, len);
  }
  void flush() {
    if (n) out->push((u8)bits);
    bits = 0;
    n = 0;
  }
};

void bench_literal(BenchBits& w, u32 v) {
  if (v < 144) w.code(0x30 + v, 8);
  else if (v < 256) w.code(0x190 + v - 144, 9);
  else if (v < 280) w.code(v - 256, 7);
  else w.code(0xC0 + v - 280, 8);
}

void bench_length(BenchBits& w, u32 len) {  // 3..258
  static const u16 kBase[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static const u8 kExtra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  u32 i = 28;
  while (kBase[i] > len) i--;
  bench_literal(w, 257 + i);
  if (kExtra[i]) w.put(len - kBase[i], kExtra[i]);
  w.code(0, 5);  // distance code 0: distance 1
}

void bench_deflate(const u8* p, u32 n, Array<u8>* out) {
  BenchBits w{out};
  w.put(1, 1);  // final block
  w.put(1, 2);  // fixed Huffman
  for (u32 i = 0; i < n;) {
    u32 run = 0;
    if (i > 0)
      while (i + run < n && run < 258 && p[i + run] == p[i - 1]) run++;
    if (run >= 3) {
      bench_length(w, run);
      i += run;
    } else {
      bench_literal(w, p[i++]);
    }
  }
  bench_literal(w, 256);
  w.flush();
}

void bench_chunk(Array<u8>* png, const char* type, const u8* data, u32 n) {
  u8 len[4] = {(u8)(n >> 24), (u8)(n >> 16), (u8)(n >> 8), (u8)n};
  png->append(len, 4);
  u32 at = png->len;
  png->append((const u8*)type, 4);
  if (n) png->append(data, n);
  u32 crc = codec::crc32(0, png->data + at, n + 4);
  u8 c[4] = {(u8)(crc >> 24), (u8)(crc >> 16), (u8)(crc >> 8), (u8)crc};
  png->append(c, 4);
}

Array<u8> bench_png(i32 w, i32 h) {
  // Filtered scanlines: Sub on even rows, Paeth on odd ones, of a gradient with noise.
  Array<u8> raw;
  Array<u8> img;
  img.resize((u32)(w * h * 4));
  Rng rng;
  for (i32 y = 0; y < h; y++)
    for (i32 x = 0; x < w; x++) {
      u8* q = &img[(u32)((y * w + x) * 4)];
      q[0] = (u8)(x * 255 / w);
      q[1] = (u8)(y * 255 / h);
      q[2] = (u8)((x + y) / 8 + (rng.below(16) < 2 ? rng.below(8) : 0));
      q[3] = 255;
    }
  auto at = [&](i32 x, i32 y, i32 c) -> i32 { return x < 0 || y < 0 ? 0 : img[(u32)((y * w + x) * 4 + c)]; };
  for (i32 y = 0; y < h; y++) {
    bool paeth = y & 1;
    raw.push(paeth ? 4 : 1);
    for (i32 x = 0; x < w; x++)
      for (i32 c = 0; c < 4; c++) {
        i32 v = at(x, y, c), a = at(x - 1, y, c), b = at(x, y - 1, c), d = at(x - 1, y - 1, c);
        i32 pred = a;
        if (paeth) {
          i32 p = a + b - d, pa = abs(p - a), pb = abs(p - b), pc = abs(p - d);
          pred = pa <= pb && pa <= pc ? a : pb <= pc ? b : d;
        }
        raw.push((u8)(v - pred));
      }
  }
  Array<u8> z;
  z.push(0x78);
  z.push(0x01);
  bench_deflate(raw.data, raw.len, &z);
  u32 s1 = 1, s2 = 0;
  for (u8 c : raw) s1 = (s1 + c) % 65521, s2 = (s2 + s1) % 65521;
  u32 adler = s2 << 16 | s1;
  u8 ad[4] = {(u8)(adler >> 24), (u8)(adler >> 16), (u8)(adler >> 8), (u8)adler};
  z.append(ad, 4);
  Array<u8> png;
  const u8 sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  png.append(sig, 8);
  u8 ihdr[13] = {(u8)(w >> 24), (u8)(w >> 16), (u8)(w >> 8), (u8)w, (u8)(h >> 24), (u8)(h >> 16), (u8)(h >> 8), (u8)h, 8, 6, 0, 0, 0};
  bench_chunk(&png, "IHDR", ihdr, 13);
  bench_chunk(&png, "IDAT", z.data, z.len);
  bench_chunk(&png, "IEND", nullptr, 0);
  return png;
}

}  // namespace

BENCH(png_decode_1024x768_rgba) {
  Array<u8> png = bench_png(1024, 768);
  codec::Image img;
  IW_CHECK(codec::png_decode(png.slice(), &img) == codec::PngError::None);
  IW_CHECK(img.w == 1024 && img.h == 768);
  b.metric("file_bytes", png.len);
  b.run([&] { keep((u64)codec::png_decode(png.slice(), &img)); });
  b.metric("ns_per_pixel", b.stats.median / (1024.0 * 768.0), "ns");
}

// Implementation files last (unity build).
#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "unity_base.inc"
