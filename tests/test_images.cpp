// codec: JPEG decoding against libjpeg-turbo's output (Pillow, tools/image_testdata.py: baseline,
// progressive, every common subsampling, restart intervals, gray, Adobe CMYK, EXIF orientation;
// full size and DCT-scaled), the image front end (levels, box filter, orientation), and malformed
// input: truncation and corruption at every position must neither crash nor hang (debug builds run
// under ASan and UBSan).
#include "test.h"
#include "codec/image.h"
#include "codec/jpeg.h"
#include "ui/images.h"
#include "ui/testing.h"
#if !IW_OS_WINDOWS
#include <sys/stat.h>
#endif

namespace iw::codec::jpeg_detail {
void idct8(const i32* in, u8* out, i32 stride);
void idct4(const i32* in, u8* out, i32 stride);
}  // namespace iw::codec::jpeg_detail

namespace iw::test_images {

using namespace codec;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"  // Apple clang 17 embeds bytes past 127 as negative values
#include "images_embed.inc"
// Other test units read this one through a function: the embedded arrays have internal linkage.
Slice<const u8> base420_jpg() { return {kImg_base420_jpg, sizeof kImg_base420_jpg}; }
#pragma clang diagnostic pop

#define IMG(a) Slice<const u8>(a, sizeof a)

struct Diff {
  u32 max = 0;
  f64 mean = 0;
};

// RGB difference of two RGBA images of the same size.
Diff diff_rgb(const Image& a, const Image& b) {
  Diff d;
  u64 sum = 0;
  for (u32 i = 0; i < a.rgba.len; i += 4)
    for (u32 c = 0; c < 3; c++) {
      u32 v = (u32)abs((i32)a.rgba[i + c] - (i32)b.rgba[i + c]);
      d.max = max(d.max, v);
      sum += v;
    }
  d.mean = a.rgba.len ? (f64)sum / (a.rgba.len / 4 * 3) : 0;
  return d;
}

struct RefCase {
  const char* name;
  Slice<const u8> jpg;
  u32 scale;
  Slice<const u8> ref;  // libjpeg-turbo's RGB, as PNG
};

TEST(jpeg_matches_libjpeg_turbo) {
  const RefCase cases[] = {
      {"base420", IMG(kImg_base420_jpg), 1, IMG(kImg_base420_1_png)},
      {"base422", IMG(kImg_base422_jpg), 1, IMG(kImg_base422_1_png)},
      {"base444", IMG(kImg_base444_jpg), 1, IMG(kImg_base444_1_png)},
      {"prog420", IMG(kImg_prog420_jpg), 1, IMG(kImg_prog420_1_png)},
      {"prog444", IMG(kImg_prog444_jpg), 1, IMG(kImg_prog444_1_png)},
      {"rst420", IMG(kImg_rst420_jpg), 1, IMG(kImg_rst420_1_png)},
      {"progrst", IMG(kImg_progrst_jpg), 1, IMG(kImg_progrst_1_png)},
      {"gray", IMG(kImg_gray_jpg), 1, IMG(kImg_gray_1_png)},
      {"cmyk", IMG(kImg_cmyk_jpg), 1, IMG(kImg_cmyk_1_png)},
      {"ycck", IMG(kImg_ycck_jpg), 1, IMG(kImg_ycck_1_png)},
      {"opt420", IMG(kImg_opt420_jpg), 1, IMG(kImg_opt420_1_png)},
      {"prog_big", IMG(kImg_prog_big_jpg), 1, IMG(kImg_prog_big_1_png)},
      {"base_big444", IMG(kImg_base_big444_jpg), 1, IMG(kImg_base_big444_1_png)},
  };
  for (const RefCase& c : cases) {
    Image got, want;
    JpegError e = jpeg_decode(c.jpg, &got, c.scale);
    REQUIRE(png_decode(c.ref, &want) == PngError::None);
    EXPECTF(e == JpegError::None, "%s: %s", c.name, jpeg_error_name(e));
    if (e != JpegError::None) continue;
    EXPECTF(got.w == want.w && got.h == want.h, "%s: %dx%d, want %dx%d", c.name, got.w, got.h, want.w, want.h);
    if (got.w != want.w || got.h != want.h) continue;
    Diff d = diff_rgb(got, want);
    // Same integer IDCT, upsampling and color conversion as libjpeg's defaults: exact, but for
    // Adobe CMYK, whose ink products round differently.
    u32 tolerance = strcmp(c.name, "cmyk") == 0 || strcmp(c.name, "ycck") == 0 ? 1 : 0;
    EXPECTF(d.max <= tolerance, "%s: max difference %u (mean %.3f)", c.name, d.max, d.mean);
    if (test::verbose()) log_info("%s: max %u mean %.4f", c.name, d.max, d.mean);
  }
}

TEST(jpeg_scaled_decoding) {
  const RefCase cases[] = {
      {"base420", IMG(kImg_base420_jpg), 2, IMG(kImg_base420_2_png)},
      {"base420", IMG(kImg_base420_jpg), 4, IMG(kImg_base420_4_png)},
      {"base420", IMG(kImg_base420_jpg), 8, IMG(kImg_base420_8_png)},
      {"prog420", IMG(kImg_prog420_jpg), 2, IMG(kImg_prog420_2_png)},
      {"prog420", IMG(kImg_prog420_jpg), 4, IMG(kImg_prog420_4_png)},
      {"prog420", IMG(kImg_prog420_jpg), 8, IMG(kImg_prog420_8_png)},
      {"opt420", IMG(kImg_opt420_jpg), 2, IMG(kImg_opt420_2_png)},
      {"opt420", IMG(kImg_opt420_jpg), 4, IMG(kImg_opt420_4_png)},
      {"opt420", IMG(kImg_opt420_jpg), 8, IMG(kImg_opt420_8_png)},
      {"prog_big", IMG(kImg_prog_big_jpg), 2, IMG(kImg_prog_big_2_png)},
      {"prog_big", IMG(kImg_prog_big_jpg), 4, IMG(kImg_prog_big_4_png)},
      {"prog_big", IMG(kImg_prog_big_jpg), 8, IMG(kImg_prog_big_8_png)},
      {"base_big444", IMG(kImg_base_big444_jpg), 2, IMG(kImg_base_big444_2_png)},
      {"base_big444", IMG(kImg_base_big444_jpg), 4, IMG(kImg_base_big444_4_png)},
      {"base_big444", IMG(kImg_base_big444_jpg), 8, IMG(kImg_base_big444_8_png)},
  };
  for (const RefCase& c : cases) {
    Image got, want;
    JpegError e = jpeg_decode(c.jpg, &got, c.scale);
    REQUIRE(png_decode(c.ref, &want) == PngError::None);
    EXPECTF(e == JpegError::None, "%s / %u: %s", c.name, c.scale, jpeg_error_name(e));
    if (e != JpegError::None) continue;
    EXPECTF(got.w == want.w && got.h == want.h, "%s / %u: %dx%d, want %dx%d", c.name, c.scale, got.w, got.h, want.w,
            want.h);
    if (got.w != want.w || got.h != want.h) continue;
    // The same box-averaging reduced IDCTs as libjpeg's, which round differently in places.
    Diff d = diff_rgb(got, want);
    f64 mean_tol = 0.15;
    u32 max_tol = 3;
    EXPECTF(d.mean <= mean_tol && d.max <= max_tol, "%s / %u: max difference %u, mean %.3f", c.name, c.scale, d.max,
            d.mean);
    if (test::verbose()) log_info("%s / %u: max %u mean %.4f", c.name, c.scale, d.max, d.mean);
  }
}

TEST(jpeg_info_and_orientation) {
  JpegInfo info;
  REQUIRE(jpeg_info(IMG(kImg_prog_big_jpg), &info) == JpegError::None);
  EXPECT(info.w == 160 && info.h == 120 && info.components == 3 && info.progressive && info.orientation == 1);
  REQUIRE(jpeg_info(IMG(kImg_gray_jpg), &info) == JpegError::None);
  EXPECT(info.w == 61 && info.h == 47 && info.components == 1 && !info.progressive);
  REQUIRE(jpeg_info(IMG(kImg_cmyk_jpg), &info) == JpegError::None);
  EXPECT_EQ(info.components, 4);
  REQUIRE(jpeg_info(IMG(kImg_orient6_jpg), &info) == JpegError::None);
  EXPECT(info.w == 61 && info.h == 47 && info.orientation == 6);

  // The front end turns it upright, and reports the turned size.
  ImageInfo ii;
  REQUIRE(image_probe(IMG(kImg_orient6_jpg), &ii) == ImageError::None);
  EXPECT(ii.format == ImageFormat::Jpeg && ii.w == 47 && ii.h == 61 && ii.orientation == 6 && ii.opaque);
  Image got, want;
  REQUIRE(image_decode(IMG(kImg_orient6_jpg), 0, &got) == ImageError::None);
  REQUIRE(png_decode(IMG(kImg_orient6_1_png), &want) == PngError::None);
  REQUIRE(got.w == want.w && got.h == want.h);
  EXPECT_EQ(diff_rgb(got, want).max, 0u);
}

TEST(image_orient_all) {
  // 3 x 2 pixels, each its own value: where does each go?
  Image img;
  auto make = [&] {
    img.w = 3, img.h = 2;
    img.rgba.resize(24);
    for (u32 i = 0; i < 6; i++) img.rgba[i * 4] = (u8)i, img.rgba[i * 4 + 1] = img.rgba[i * 4 + 2] = 0, img.rgba[i * 4 + 3] = 255;
  };
  // Stored:  0 1 2   The upright images, row by row (EXIF orientations 1 to 8).
  //          3 4 5
  const char* want[9] = {"", "012345", "210543", "543210", "345012", "031425", "304152", "524130", "251403"};
  for (u8 o = 1; o <= 8; o++) {
    make();
    image_orient(&img, o);
    char got[7] = {};
    for (u32 i = 0; i < 6; i++) got[i] = (char)('0' + img.rgba[i * 4]);
    bool turned = o >= 5;
    EXPECTF(img.w == (turned ? 2 : 3) && img.h == (turned ? 3 : 2), "orientation %u: %dx%d", o, img.w, img.h);
    EXPECTF(strcmp(got, want[o]) == 0, "orientation %u: %s, want %s", o, got, want[o]);
  }
}

TEST(image_levels_and_box_filter) {
  // PNG: premultiplied, then each output pixel the rounded mean of its box.
  Image full, want, got;
  REQUIRE(png_decode(IMG(kImg_rgba_png), &full) == PngError::None);
  premultiply(&full);
  for (u32 level = 0; level <= 6; level++) {
    ImageError e = image_decode(IMG(kImg_rgba_png), level, &got);
    REQUIRE(e == ImageError::None);
    i32 f = 1 << level, nw = (37 + f - 1) / f, nh = (23 + f - 1) / f;
    if (level) EXPECT_EQ(got.rgba.cap, (u32)(nw * nh * 4));
    EXPECTF(got.w == nw && got.h == nh, "level %u: %dx%d", level, got.w, got.h);
    if (got.w != nw || got.h != nh) continue;
    u32 wrong = 0;
    for (i32 y = 0; y < nh; y++)
      for (i32 x = 0; x < nw; x++)
        for (u32 c = 0; c < 4; c++) {
          u32 sum = 0, n = 0;
          for (i32 sy = y * f; sy < min(23, y * f + f); sy++)
            for (i32 sx = x * f; sx < min(37, x * f + f); sx++, n++) sum += full.rgba[(sy * 37 + sx) * 4 + c];
          wrong += got.rgba[(y * nw + x) * 4 + c] != (sum + n / 2) / n;
        }
    EXPECTF(wrong == 0, "level %u: %u wrong samples", level, wrong);
  }
  // JPEG: levels 1 to 3 in the IDCT, then the box filter (level 4 = 1/8 then 2 x 2 boxes).
  Image eighth;
  REQUIRE(jpeg_decode(IMG(kImg_opt420_jpg), &eighth, 8) == JpegError::None);
  REQUIRE(image_decode(IMG(kImg_opt420_jpg), 3, &got) == ImageError::None);
  EXPECT(got.w == 20 && got.h == 15 && memcmp(got.rgba.data, eighth.rgba.data, got.rgba.len) == 0);
  REQUIRE(image_decode(IMG(kImg_opt420_jpg), 4, &got) == ImageError::None);
  EXPECT(got.w == 10 && got.h == 8);
  image_downscale(&eighth, 2);
  EXPECT(eighth.w == 10 && eighth.h == 8 && memcmp(got.rgba.data, eighth.rgba.data, got.rgba.len) == 0);
  REQUIRE(image_decode(IMG(kImg_opt420_jpg), 9, &got) == ImageError::None);
  EXPECT(got.w == 1 && got.h == 1);

  // Limits: the decoded size counts.
  DecodeLimits small;
  small.max_pixels = 100;
  EXPECT(image_decode(IMG(kImg_opt420_jpg), 0, &got, small) == ImageError::TooLarge);
  EXPECT(image_decode(IMG(kImg_opt420_jpg), 4, &got, small) == ImageError::None);
  image_downscale(&full, UINT32_MAX);
  EXPECT(full.w == 1 && full.h == 1);
  EXPECT(image_decode(IMG(kImg_rgba_png), 30, &got) == ImageError::None);
  EXPECT(got.rgba.len == 4 && memcmp(got.rgba.data, full.rgba.data, 4) == 0);
}

void put_be32(Array<u8>* out, u32 v) {
  const u8 b[4] = {(u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v};
  out->append(b, 4);
}

void put_png_chunk(Array<u8>* png, const char* type, const u8* data, u32 len) {
  put_be32(png, len);
  png->append((const u8*)type, 4);
  if (len) png->append(data, len);
  put_be32(png, crc32(crc32(0, (const u8*)type, 4), data, len));
}

// Builds a valid 1-bit grayscale PNG of all-zero filtered rows via fixed-Huffman DEFLATE without
// allocating the uncompressed raster.
Array<u8> make_zero_gray1_png(u32 w, u32 h) {
  static const u8 kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  Array<u8> png;
  png.append(kSig, 8);
  u8 ihdr[13] = {
      (u8)(w >> 24), (u8)(w >> 16), (u8)(w >> 8), (u8)w, (u8)(h >> 24), (u8)(h >> 16), (u8)(h >> 8), (u8)h, 1, 0, 0, 0, 0};
  put_png_chunk(&png, "IHDR", ihdr, 13);

  u64 raw_size = (u64)h * (((u64)w + 7) / 8 + 1);
  Array<u8> z;
  z.push(0x78);
  z.push(0x01);
  u64 bits = 0;
  u32 nbits = 0;
  auto emit = [&](u32 v, u32 n) {
    bits |= (u64)v << nbits;
    nbits += n;
    while (nbits >= 8) {
      z.push((u8)(bits & 0xFF));
      bits >>= 8;
      nbits -= 8;
    }
  };
  emit(1, 1);  // BFINAL=1
  emit(1, 2);  // BTYPE=01 (fixed Huffman)
  // Literal 0 (8-bit 0x30 reversed = 0x0C), then length-258 distance-1 repeats (sym 285 = 0xC5
  // reversed = 0xA3, dist 0 = 5 zero bits), then trailing literal 0s, then EOB (sym 256 = 7 zero bits).
  emit(0x0C, 8);
  u64 rem = raw_size - 1;
  while (rem >= 258) {
    emit(0xA3, 8);
    emit(0, 5);
    rem -= 258;
  }
  while (rem--) emit(0x0C, 8);
  emit(0, 7);
  if (nbits) z.push((u8)(bits & 0xFF));
  u32 s2 = (u32)(raw_size % 65521u);
  put_be32(&z, (s2 << 16) | 1u);  // Adler-32 of raw_size zero bytes

  put_png_chunk(&png, "IDAT", z.data, z.len);
  put_png_chunk(&png, "IEND", nullptr, 0);
  return png;
}

TEST(image_png_scaled_decode_respects_max_pixels) {
  Image got;
  // Sanity-check that our synthetic 1-bit grayscale PNG is valid and decodable.
  Array<u8> tiny = make_zero_gray1_png(16, 16);
  REQUIRE(image_decode(tiny.slice(), 0, &got) == ImageError::None);
  EXPECT(got.w == 16 && got.h == 16);
  // A PNG within limits.max_pixels still downscales normally.
  Array<u8> fit = make_zero_gray1_png(64, 64);
  DecodeLimits exact;
  exact.max_pixels = 64 * 64;
  REQUIRE(image_decode(fit.slice(), 2, &got, exact) == ImageError::None);
  EXPECT(got.w == 16 && got.h == 16);

  // A 2048 x 2048 PNG must not bypass a tight max_pixels budget when requested at level 8.
  Array<u8> med = make_zero_gray1_png(2048, 2048);
  DecodeLimits tight;
  tight.max_pixels = 65536;
  got.rgba.release();
  u64 allocs = heap_alloc_count();
  EXPECT(image_decode(med.slice(), 0, &got, tight) == ImageError::TooLarge);
  EXPECT(image_decode(med.slice(), 8, &got, tight) == ImageError::TooLarge);
  EXPECT_EQ(heap_alloc_count(), allocs);

  // A 16384 x 16384 1-bit grayscale PNG (268M pixels) must be rejected under default limits even
  // at level 8, without allocating the 1 GiB full-resolution RGBA buffer.
  Array<u8> bomb = make_zero_gray1_png(16384, 16384);
  ImageInfo info;
  REQUIRE(image_probe(bomb.slice(), &info) == ImageError::None);
  EXPECT(info.w == 16384 && info.h == 16384);
  allocs = heap_alloc_count();
  EXPECT(image_decode(bomb.slice(), 0, &got) == ImageError::TooLarge);
  EXPECT(image_decode(bomb.slice(), 8, &got) == ImageError::TooLarge);
  EXPECT_EQ(heap_alloc_count(), allocs);
}

TEST(image_png_probe_validates_ihdr) {
  static const u8 kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  auto make_hdr = [](u32 w, u32 h, u8 depth, u8 color, u8 comp, u8 filter, u8 interlace, bool bad_crc = false) {
    Array<u8> png;
    png.append(kSig, 8);
    u8 ihdr[13] = {(u8)(w >> 24), (u8)(w >> 16), (u8)(w >> 8), (u8)w, (u8)(h >> 24), (u8)(h >> 16), (u8)(h >> 8),
                   (u8)h,         depth,         color,        comp,  filter,        interlace};
    put_png_chunk(&png, "IHDR", ihdr, 13);
    if (bad_crc) png[png.len - 1] ^= 1;
    return png;
  };
  // Bogus 33-byte header with invalid fields and invalid CRC must fail both probe and decode.
  const u8 bogus[33] = {
      0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 'I',  'H',  'D',  'R',  0x00,
      0x00, 0x00, 0x64, 0x00, 0x00, 0x00, 0x64, 0x63, 0xFF, 0x07, 0x09, 0x2A, 0xDE, 0xAD, 0xBE, 0xEF,
  };
  ImageInfo info;
  Image img;
  EXPECT(image_probe(IMG(bogus), &info) == ImageError::Malformed);
  EXPECT(info.w == 0 && info.h == 0);
  EXPECT(image_decode(IMG(bogus), 0, &img) == ImageError::Malformed);
  EXPECT(image_decode(IMG(bogus), 8, &img) == ImageError::Malformed);

  // Oversized dimensions with invalid CRC or invalid depth must report Malformed, not TooLarge.
  Array<u8> bad_large = make_hdr(16384, 16384, 8, 6, 0, 0, 0, true);
  EXPECT(image_probe(bad_large.slice(), &info) == ImageError::Malformed);
  EXPECT(image_decode(bad_large.slice(), 0, &img) == ImageError::Malformed);
  EXPECT(image_decode(bad_large.slice(), 8, &img) == ImageError::Malformed);

  // Individual IHDR field rejections (even with valid CRC).
  EXPECT(image_probe(make_hdr(4, 4, 8, 6, 0, 0, 0, true).slice(), &info) == ImageError::Malformed);
  EXPECT(image_probe(make_hdr(4, 4, 4, 6, 0, 0, 0).slice(), &info) == ImageError::Malformed);
  EXPECT(image_probe(make_hdr(4, 4, 16, 3, 0, 0, 0).slice(), &info) == ImageError::Malformed);
  EXPECT(image_probe(make_hdr(4, 4, 1, 2, 0, 0, 0).slice(), &info) == ImageError::Malformed);
  EXPECT(image_probe(make_hdr(4, 4, 8, 1, 0, 0, 0).slice(), &info) == ImageError::Malformed);
  EXPECT(image_probe(make_hdr(4, 4, 8, 5, 0, 0, 0).slice(), &info) == ImageError::Malformed);
  EXPECT(image_probe(make_hdr(4, 4, 8, 6, 1, 0, 0).slice(), &info) == ImageError::Malformed);
  EXPECT(image_probe(make_hdr(4, 4, 8, 6, 0, 1, 0).slice(), &info) == ImageError::Malformed);
  EXPECT(image_probe(make_hdr(4, 4, 8, 6, 0, 0, 2).slice(), &info) == ImageError::Malformed);

  // Valid IHDR combinations succeed and reflect interlace.
  EXPECT(image_probe(make_hdr(7, 9, 1, 0, 0, 0, 0).slice(), &info) == ImageError::None);
  EXPECT(info.w == 7 && info.h == 9 && !info.progressive);
  EXPECT(image_probe(make_hdr(7, 9, 16, 6, 0, 0, 1).slice(), &info) == ImageError::None);
  EXPECT(info.w == 7 && info.h == 9 && info.progressive);
}

TEST(jpeg_idct_matches_float_reference) {
  // Random coefficient blocks (sparse, like real ones) against the textbook formula.
  Rng rng;
  u32 worst8 = 0, worst4 = 0;
  for (u32 trial = 0; trial < 300; trial++) {
    i32 in[64] = {};
    in[0] = (i32)rng.below(2048) - 1024;
    for (u32 k = 1; k < 64; k++)
      if (rng.below(4) == 0) in[k] = (i32)rng.below(512) - 256;
    u8 out8[64], out4[16];
    codec::jpeg_detail::idct8(in, out8, 8);
    codec::jpeg_detail::idct4(in, out4, 4);
    for (u32 y = 0; y < 8; y++)
      for (u32 x = 0; x < 8; x++) {
        f64 s = 0;
        for (u32 v = 0; v < 8; v++)
          for (u32 u = 0; u < 8; u++) {
            f64 cu = u ? 1 : 0.70710678, cv = v ? 1 : 0.70710678;
            s += cu * cv * in[v * 8 + u] * cos((2 * x + 1) * u * 3.14159265358979 / 16) *
                 cos((2 * y + 1) * v * 3.14159265358979 / 16);
          }
        i32 ref = clamp((i32)lround(s / 4 + 128), 0, 255);
        worst8 = max(worst8, (u32)abs(ref - (i32)out8[y * 8 + x]));
      }
    // The reduced IDCT: the mean of each 2 x 2 box of the full IDCT (before clamping).
    for (u32 y = 0; y < 4; y++)
      for (u32 x = 0; x < 4; x++) {
        f64 s = 0;
        for (u32 j = 0; j < 4; j++)
          for (u32 v = 0; v < 8; v++)
            for (u32 u = 0; u < 8; u++) {
              f64 cu = u ? 1 : 0.70710678, cv = v ? 1 : 0.70710678;
              u32 px = 2 * x + (j & 1), py = 2 * y + (j >> 1);
              s += cu * cv * in[v * 8 + u] * cos((2 * px + 1) * u * 3.14159265358979 / 16) *
                   cos((2 * py + 1) * v * 3.14159265358979 / 16);
            }
        i32 ref = clamp((i32)lround(s / 16 + 128), 0, 255);
        worst4 = max(worst4, (u32)abs(ref - (i32)out4[y * 4 + x]));
      }
  }
  EXPECTF(worst8 <= 1, "8 x 8 IDCT off by %u", worst8);
  EXPECTF(worst4 <= 1, "4 x 4 IDCT off by %u", worst4);
}

// Every prefix, and single-byte changes at many positions, of each test file: no crash, no hang,
// and a decoded image always has the size the header says.
TEST(jpeg_malformed_input) {
  const Slice<const u8> files[] = {IMG(kImg_base420_jpg), IMG(kImg_prog420_jpg), IMG(kImg_progrst_jpg),
                                   IMG(kImg_cmyk_jpg), IMG(kImg_orient6_jpg)};
  Array<u8> buf;
  Image img;
  u32 decoded = 0, failed = 0;
  for (Slice<const u8> f : files) {
    JpegInfo info;
    REQUIRE(jpeg_info(f, &info) == JpegError::None);
    for (usize n = 0; n < f.len; n += n < 400 ? 3 : 17) {
      JpegError e = jpeg_decode(Slice<const u8>(f.data, n), &img, n % 3 ? 1 : 8);
      if (e == JpegError::None) {
        decoded++;
        i32 s = n % 3 ? 1 : 8;
        EXPECTF(img.w == (info.w + s - 1) / s && img.h == (info.h + s - 1) / s, "prefix %zu: %dx%d", n, img.w, img.h);
      } else {
        failed++;
      }
    }
    Rng rng;
    for (u32 trial = 0; trial < 250; trial++) {
      buf.clear();
      buf.append(f.data, (u32)f.len);
      u32 changes = 1 + rng.below(3);
      for (u32 i = 0; i < changes; i++) {
        u32 pos = rng.below((u32)buf.len);
        u32 kind = rng.below(3);
        buf[pos] = kind == 0 ? (u8)rng.next() : kind == 1 ? (u8)(buf[pos] ^ (1u << rng.below(8))) : (u8)0xFF;
      }
      jpeg_decode(buf.slice(), &img, 1u << rng.below(4));
      JpegInfo ji;
      jpeg_info(buf.slice(), &ji);
    }
  }
  EXPECT(decoded > 0 && failed > 0);
  // Not JPEG at all, and an empty input.
  const u8 junk[] = {0x89, 'P', 'N', 'G', 0, 0, 0, 0};
  EXPECT(jpeg_decode(Slice<const u8>(junk, sizeof junk), &img) == JpegError::NotJpeg);
  EXPECT(jpeg_decode(Slice<const u8>(), &img) == JpegError::NotJpeg);
  EXPECT(img.w == 0 && img.h == 0 && img.rgba.len == 0);
}

// Headers claiming far more pixels than the data can hold are refused before allocating.
TEST(jpeg_rejects_huge_claims) {
  Array<u8> buf;
  buf.append(kImg_base420_jpg, sizeof kImg_base420_jpg);
  // Find the SOF0 and make the image 65535 x 65535.
  u32 sof = 0;
  for (u32 i = 0; i + 1 < buf.len; i++)
    if (buf[i] == 0xFF && buf[i + 1] == 0xC0) {
      sof = i;
      break;
    }
  REQUIRE(sof);
  buf[sof + 5] = buf[sof + 6] = buf[sof + 7] = buf[sof + 8] = 0xFF;
  Image img;
  JpegError e = jpeg_decode(buf.slice(), &img);
  EXPECTF(e == JpegError::Truncated || e == JpegError::TooLarge, "%s", jpeg_error_name(e));
  JpegLimits lim;
  lim.max_pixels = 1000;
  EXPECT(jpeg_decode(IMG(kImg_base420_jpg), &img, 1, lim) == JpegError::TooLarge);
  JpegInfo info;
  EXPECT(jpeg_info(buf.slice(), &info) == JpegError::None && info.w == 65535);
}

TEST(jpeg_progressive_scan_partitions_and_tables) {
  Image im;
  REQUIRE(jpeg_decode(IMG(kImg_scan_quant_jpg), &im) == JpegError::None);
  EXPECT(im.rgba[0] == 136 && im.rgba[1] == 144 && im.rgba[2] == 160);
  Array<u8> missing;
  missing.append(kImg_scan_quant_jpg, sizeof kImg_scan_quant_jpg);
  u32 first_dqt = 0;
  for (u32 i = 0; i + 4 < missing.len; i++)
    if (missing[i] == 255 && missing[i + 1] == 0xdb) { first_dqt = i; break; }
  REQUIRE(first_dqt);
  missing[first_dqt + 4] = 1;  // defines slot 1 instead of the first component's slot 0
  EXPECT(jpeg_decode(missing.slice(), &im) == JpegError::BadHeader);
  REQUIRE(jpeg_decode(IMG(kImg_scan_spectral_jpg), &im) == JpegError::None);
  EXPECT_EQ(im.w, 512);
  EXPECT_EQ(im.rgba[(3 * im.w + 3) * 4], 143);  // libjpeg; only scan 64 supplies the detail

  // A small preview still needs full coefficient planes. Exercise the limit on a normal JPEG.
  JpegLimits budget;
  budget.max_working_bytes = 256 << 10;
  EXPECT(jpeg_decode(IMG(kImg_scan_spectral_jpg), &im, 8, budget) == JpegError::TooLarge);
  EXPECT(im.w == 0 && im.h == 0 && im.rgba.len == 0);
  budget.max_working_bytes = 2 << 20;
  EXPECT(jpeg_decode(IMG(kImg_scan_spectral_jpg), &im, 8, budget) == JpegError::None);
}

}  // namespace iw::test_images

// ---------------------------------------------------------------------------------------------
// Img elements on the frame pipeline

namespace iw::ui::test_images_ui {

using namespace codec;
using testing::Role;
using testing::Screen;
using testing::ScreenOptions;

#define IMG(a) Slice<const u8>(a, sizeof a)
using test_images::kImg_base420_jpg;
using test_images::kImg_base444_jpg;
using test_images::kImg_prog420_jpg;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

// Pixels of a decoded image against the canvas at offset (ox, oy), 1:1; samples every step px.
static u32 wrong_pixels(Screen& s, const Image& want, i32 ox, i32 oy, i32 step = 3) {
  Array<u8> pixels;
  pixels.resize(want.rgba.len);
  if (!s.canvas->read_pixels({ox, oy, ox + want.w, oy + want.h}, pixels.data)) return UINT32_MAX;
  u32 wrong = 0;
  for (i32 y = 0; y < want.h; y += step)
    for (i32 x = 0; x < want.w; x += step) {
      const u8* c = &pixels[(usize)(y * want.w + x) * 4];
      const u8* p = &want.rgba[(usize)(y * want.w + x) * 4];
      if (abs((i32)c[0] - p[0]) > 1 || abs((i32)c[1] - p[1]) > 1 || abs((i32)c[2] - p[2]) > 1) wrong++;
    }
  return wrong;
}

struct ImgProps {
  Str classes;
  Str src;
  Str alt;
};

static Node* OneImg(const ImgProps& p) { return div("", img(p.classes, p.src, p.alt)); }

TEST(ui_img_unused_document_stays_idle) {
  Screen s;
  s.mount([]() { return txt("", "No pictures here"); });
  u64 frame = s.doc.frame;
  s.advance(1000);
  EXPECT(!s.doc.image_state);
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.doc.frame, frame);
}

TEST(ui_img_natural_size_pixels_and_steady_state) {
  image_register("test/base444.jpg", IMG(kImg_base444_jpg));
  Image want;
  REQUIRE(jpeg_decode(IMG(kImg_base444_jpg), &want) == JpegError::None);
  {
    Screen s(ScreenOptions{.viewport = {200, 100}, .pixels = true});
    route(s);
    s.mount(OneImg, ImgProps{"block", "test/base444.jpg", "photo"});
    Element* el = s.get_by_role(Role::Img, "photo");
    REQUIRE(el);
    EXPECT(el->rect.w() == 61 && el->rect.h() == 47);  // its natural size
    EXPECT_EQ(wrong_pixels(s, want, 0, 0), 0u);
    ImageStats st = image_stats(&s.doc);
    EXPECT(st.decodes == 1 && st.uploads == 1 && st.resident == 1 && st.errors == 0);
    EXPECT_EQ(image_bytes(&s.doc, "test/base444.jpg"), (u64)61 * 47 * 4);
    // Painting it again allocates nothing and decodes nothing.
    s.rt.repaint();
    s.act();
    u64 a0 = heap_alloc_count();
    s.rt.repaint();
    s.act();
    EXPECT_EQ(heap_alloc_count() - a0, 0u);
    EXPECT_EQ(image_stats(&s.doc).decodes, 1u);
    EXPECT(image_stats(&s.doc).hits >= 2);
  }
  image_unregister("test/base444.jpg");
}

// A round picture over a round background of the same box (an avatar's initials under its photo)
// at a fractional y: the background snaps to whole pixels, so the picture's clip must snap the same
// way, or a sliver of the background shows along one edge. Painted over two backgrounds, the
// pixels differ only by the antialiased edges both circles share (at most a quarter of the way).
static Node* RimApp(const ImgProps& p) {
  return div("pt-[10.4px] pl-[10.4px]",
                div(fmt("relative size-8 rounded-full %.*s", (int)p.classes.len(), p.classes.ptr),
                       img("absolute inset-0 size-full rounded-full object-cover", p.src, "face")));
}

TEST(ui_img_round_clip_snaps_with_the_background) {
  image_register("test/rim.jpg", IMG(kImg_base444_jpg));
  static constexpr i32 kN = 48;
  static Color under[kN * kN];
  u32 shows = 0;
  for (u32 pass = 0; pass < 2; pass++) {
    Screen s(ScreenOptions{.viewport = {60, 60}, .pixels = true});
    route(s);
    s.mount(RimApp, ImgProps{pass ? Str("bg-[#ff00ff]") : Str("bg-[#00ff00]"), "test/rim.jpg", ""});
    s.load_images();
    REQUIRE(s.get_by_role(Role::Img, "face"));
    for (i32 y = 0; y < kN; y++)
      for (i32 x = 0; x < kN; x++) {
        Color c = s.pixel(x, y);
        if (!pass) {
          under[y * kN + x] = c;
          continue;
        }
        Color o = under[y * kN + x];
        i32 d = max(max(abs((i32)c.r - (i32)o.r), abs((i32)c.g - (i32)o.g)), abs((i32)c.b - (i32)o.b));
        if (d > 80) shows++;
      }
  }
  EXPECT_EQ(shows, 0u);
  image_unregister("test/rim.jpg");
}
static Node* StatusApp(const ImgProps& p) {
  ImageStatus st = use_image_status(p.src);
  return div("flex gap-2", txt("", image_status_name(st)),
                st == ImageStatus::Loaded ? img("size-8 rounded-full", p.src, "avatar") : nullptr);
}

TEST(ui_img_status_hook) {
  image_register("test/avatar.jpg", IMG(kImg_base420_jpg));
  {
    // Loading until the preview decode is in, then the image renders and paints at once.
    Screen s(ScreenOptions{.pixels = true});
    route(s);
    s.hold_images = true;
    s.mount(StatusApp, ImgProps{"", "test/avatar.jpg", ""});
    EXPECT(s.query_by_text("loading"));
    EXPECT(!s.query_by_role(Role::Img));
    s.load_images();
    EXPECT(s.query_by_text("loaded"));
    Element* av = s.get_by_role(Role::Img, "avatar");
    REQUIRE(av);
    ImageStats st = image_stats(&s.doc);
    EXPECT(st.hits >= 1 && st.misses == 0 && st.decodes == 1);  // no frame without its pixels
    Rect b = s.box(av);
    Color c = s.pixel((i32)(b.x0 + b.w() / 2), (i32)(b.y0 + b.h() / 2));
    EXPECT(!(c.r == 255 && c.g == 255 && c.b == 255));
  }
  {
    Screen s;
    route(s);
    s.hold_images = true;
    s.mount(StatusApp, ImgProps{"", "no-such-dir/missing.jpg", ""});
    EXPECT(s.query_by_text("loading"));
    s.load_images();
    EXPECT(s.query_by_text("error"));
    EXPECT_EQ(image_stats(&s.doc).errors, 1u);
  }
  {
    Screen s;
    route(s);
    s.mount(StatusApp, ImgProps{"", "", ""});
    EXPECT(s.query_by_text("idle"));
    EXPECT_EQ(image_stats(&s.doc).sources, 0u);
  }
  {
    // Bytes that are not an image.
    static const u8 junk[] = {0xFF, 0xD8, 0xFF, 0xDB, 0, 3, 0};
    image_register("test/junk.jpg", Slice<const u8>(junk, sizeof junk));
    Screen s;
    route(s);
    s.mount(StatusApp, ImgProps{"", "test/junk.jpg", ""});
    EXPECT(s.query_by_text("error"));
    image_unregister("test/junk.jpg");
  }
  image_unregister("test/avatar.jpg");
}

TEST(ui_img_unregister_defers_file_probe_until_demand_returns) {
  String path;
  {
    ArenaScope scope(scratch());
    Str tmp = platform::known_folder(scratch(), platform::Folder::Temp);
    REQUIRE(tmp.len());
    path.append(tmp);
    path.appendf("/inkwell-unregister-\u753b-%llu.jpg", (unsigned long long)time_ns());
  }
  REQUIRE(file_write(path.str(), kImg_prog420_jpg, sizeof kImg_prog420_jpg));
  static const u8 invalid[] = {'n', 'o', 't', ' ', 'a', ' ', 'j', 'p', 'g'};
  image_register(path.str(), IMG(invalid));
  {
    Screen s;
    route(s);
    s.hold_images = true;
    s.mount(StatusApp, ImgProps{"", path.str(), ""});
    const u32 before = image_stats(&s.doc).probes;
    s.ui.unmount();  // the registered probe has not been applied yet
    image_unregister(path.str());
    EXPECT_EQ(image_stats(&s.doc).probes, before);
    s.mount(StatusApp, ImgProps{"", path.str(), ""});
    s.load_images();
    EXPECT(s.query_by_text("loaded"));
    EXPECT_EQ(image_stats(&s.doc).probes, before + 1);
    EXPECT_EQ(image_stats(&s.doc).errors, 0u);

    image_register(path.str(), IMG(kImg_base420_jpg));
    s.load_images();
    const u32 active = image_stats(&s.doc).probes;
    image_unregister(path.str());  // the mounted consumer still needs the file
    s.load_images();
    EXPECT(s.query_by_text("loaded"));
    EXPECT_EQ(image_stats(&s.doc).probes, active + 1);
    EXPECT_EQ(image_stats(&s.doc).errors, 0u);
  }
  image_register(path.str(), IMG(invalid));
  {
    Screen s;
    route(s);
    s.mount(+[](const ImgProps& p) -> Node* {
      ImageStatus status = use_image_status(p.src);
      // Between the first lookup and its passive subscription, with no Img view to request a probe.
      use_layout_effect([src = p.src] { image_unregister(src); });
      return txt("", image_status_name(status));
    }, ImgProps{"", path.str(), ""});
    s.load_images();
    EXPECT(s.query_by_text("loaded"));
    EXPECT_EQ(image_stats(&s.doc).probes, 2u);
    EXPECT_EQ(image_stats(&s.doc).errors, 0u);
  }
#if IW_OS_WINDOWS
  ArenaScope scope(scratch());
  EXPECT_EQ(_wremove(utf8_to_wide(scratch(), path.str())), 0);
#else
  EXPECT_EQ(remove(path.c_str()), 0);
#endif
}

TEST(ui_img_object_fit_geometry) {
  Rect box = {10, 20, 110, 70};  // 100 x 50
  V2 big = {200, 200}, small = {20, 10};
  Length c = len_pct(50);
  auto eq = [](Rect a, Rect b) { return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1; };
  EXPECT(eq(object_fit_rect(box, big, ObjectFit::Fill, c, c), box));
  EXPECT(eq(object_fit_rect(box, big, ObjectFit::Contain, c, c), Rect{35, 20, 85, 70}));
  EXPECT(eq(object_fit_rect(box, big, ObjectFit::Cover, c, c), Rect{10, -5, 110, 95}));
  EXPECT(eq(object_fit_rect(box, big, ObjectFit::None, c, c), Rect{-40, -55, 160, 145}));
  EXPECT(eq(object_fit_rect(box, big, ObjectFit::ScaleDown, c, c), Rect{35, 20, 85, 70}));
  EXPECT(eq(object_fit_rect(box, small, ObjectFit::ScaleDown, c, c), Rect{50, 40, 70, 50}));
  EXPECT(eq(object_fit_rect(box, big, ObjectFit::Cover, len_pct(0), len_pct(0)), Rect{10, 20, 110, 120}));
  EXPECT(eq(object_fit_rect(box, big, ObjectFit::Contain, len_pct(100), len_pct(100)), Rect{60, 20, 110, 70}));
  EXPECT(eq(object_fit_rect(box, small, ObjectFit::None, len_px(10), len_px(5)), Rect{20, 25, 40, 35}));
  // Levels: the smallest decode at least as large as what is shown.
  EXPECT_EQ(image_level_for(4000, 3000, {500, 375}), 3u);
  EXPECT_EQ(image_level_for(4000, 3000, {501, 375}), 2u);
  EXPECT_EQ(image_level_for(61, 47, {31, 24}), 1u);
  EXPECT_EQ(image_level_for(100, 100, {200, 200}), 0u);
  EXPECT_EQ(image_level_for(100, 100, {1, 1}), 7u);
  EXPECT_EQ(image_level_for(100, 100, {100.3f, 100.3f}), 0u);
}

static Node* Fits() {
  return div("flex gap-2 p-2", img("size-20 rounded-full object-cover", "test/fit.jpg", "round"),
                img("h-20 w-40 object-contain bg-black", "test/fit.jpg", "contain"),
                img("size-4", "test/fit.jpg", "small"));
}

TEST(ui_img_fit_clip_and_levels) {
  image_register("test/fit.jpg", IMG(kImg_base444_jpg));
  {
    Screen s(ScreenOptions{.viewport = {400, 200}, .pixels = true});
    route(s);
    s.mount(Fits);
    // A circle: its corners show the page, its center the image.
    Rect r = s.box(s.get_by_role(Role::Img, "round"));
    Color corner = s.pixel((i32)r.x0 + 2, (i32)r.y0 + 2), center = s.pixel((i32)(r.x0 + 40), (i32)(r.y0 + 40));
    Color page = s.doc.root->style->background;
    EXPECT_EQ(corner, page);
    EXPECT(!(center == page));
    // Contain: the image is letterboxed left and right (its background shows), not stretched.
    Rect k = s.box(s.get_by_role(Role::Img, "contain"));
    Color side = s.pixel((i32)k.x0 + 3, (i32)(k.y0 + 40)), mid = s.pixel((i32)(k.x0 + 80), (i32)(k.y0 + 40));
    EXPECT(side.r == 0 && side.g == 0 && side.b == 0);
    EXPECT(!(mid.r == 0 && mid.g == 0 && mid.b == 0));
    // Levels: 61 x 47 shown 104 x 80 (cover and contain) and 16 x 16: two decodes, the full size shared
    // by the first two, a half size (31 x 24: a quarter would be 12 tall) for the small one.
    ImageStats st = image_stats(&s.doc);
    EXPECT_EQ(st.decodes, 2u);
    EXPECT_EQ(st.resident, 2u);
    EXPECT_EQ(image_bytes(&s.doc, "test/fit.jpg"), (u64)61 * 47 * 4 + 31 * 24 * 4);
  }
  image_unregister("test/fit.jpg");
}

static Node* Switcher() {
  StateHandle<u32> which = use_state<u32>(0);
  const Str srcs[3] = {"test/a.jpg", "test/b.jpg", "test/c.jpg"};
  return div("", el(Tag::Button, "", "next")->on_click([which] { which.set(which.get() + 1); }),
                img("block", srcs[which.get() % 3], "pic"));
}

TEST(ui_img_cache_budget_evicts_least_recent) {
  image_register("test/a.jpg", IMG(kImg_base444_jpg));
  image_register("test/b.jpg", IMG(kImg_base420_jpg));
  image_register("test/c.jpg", IMG(kImg_prog420_jpg));
  {
    Screen s(ScreenOptions{.pixels = true});
    route(s);
    ImageOptions o;
    o.manual = true;
    o.budget = 61 * 47 * 4 + 100;  // one image
    images_configure(&s.doc, o);
    s.mount(Switcher);
    EXPECT_EQ(image_stats(&s.doc).resident, 1u);
    s.click(s.get_by_role(Role::Button, "next"));  // b replaces a: a goes over budget
    ImageStats st = image_stats(&s.doc);
    EXPECT_EQ(st.evictions, 1u);
    EXPECT_EQ(st.resident, 1u);
    EXPECT_EQ(image_bytes(&s.doc, "test/a.jpg"), 0u);
    EXPECT_EQ(image_bytes(&s.doc, "test/b.jpg"), (u64)61 * 47 * 4);
    s.click(s.get_by_role(Role::Button, "next"));
    s.click(s.get_by_role(Role::Button, "next"));  // back to a: decoded again
    st = image_stats(&s.doc);
    EXPECT_EQ(st.decodes, 4u);
    EXPECT_EQ(st.evictions, 3u);
    EXPECT(st.bytes <= o.budget);
    Image want;
    REQUIRE(jpeg_decode(IMG(kImg_base444_jpg), &want) == JpegError::None);
    Rect r = s.box(s.get_by_role(Role::Img, "pic"));
    EXPECT_EQ(wrong_pixels(s, want, (i32)roundf(r.x0), (i32)roundf(r.y0)), 0u);
  }
  image_unregister("test/a.jpg");
  image_unregister("test/b.jpg");
  image_unregister("test/c.jpg");
}

static Node* AttrImg(const ImgProps& p) {
  return div("", el(Tag::Img, "block")->attr("src", p.src)->attr("alt", "file")->attr("width", "40")->attr("height", "30"));
}

TEST(ui_img_reselects_level_when_file_changes) {
  String path;
  {
    ArenaScope scope(scratch());
    path.append(platform::known_folder(scratch(), platform::Folder::Temp));
    path.appendf("/inkwell-reread-%llu.jpg", (unsigned long long)time_ns());
  }
  REQUIRE(file_write(path.str(), test_images::kImg_scan_spectral_jpg, sizeof test_images::kImg_scan_spectral_jpg));
  {
    Screen s(ScreenOptions{.viewport = {600, 600}, .pixels = true});
    route(s);
    s.mount(+[](const ImgProps& p) {
      auto large = use_state(false);
      return div("", el(Tag::Button, "", "zoom")->on_click([large] { large.set(true); }),
                    img(large.get() ? Str("block size-[512px]") : Str("block size-16"), p.src, "photo"));
    }, ImgProps{"", path.str(), ""});
    EXPECT_EQ(image_stats(&s.doc).uploads, 1u);
    REQUIRE(file_write(path.str(), test_images::kImg_panorama_jpg, sizeof test_images::kImg_panorama_jpg));
    s.click(s.get_by_role(Role::Button, "zoom"));
    Element* el = s.get_by_role(Role::Img, "photo");
    REQUIRE(el);
    V2 natural = images_natural_size(&s.doc, el);
    EXPECT(natural.x == 32768 && natural.y == 256);
    EXPECT_EQ(image_stats(&s.doc).errors, 0u);
    EXPECT_EQ(image_stats(&s.doc).resident, 1u);
    EXPECT_EQ(image_bytes(&s.doc, path.str()), (u64)8192 * 64 * 4);
    EXPECT_EQ(s.pixel(120, 120).r, 85);
  }
  remove(path.c_str());
}

TEST(ui_img_budget_includes_worker_results_and_preserves_visible_textures) {
  image_register("test/left", IMG(kImg_base444_jpg));
  image_register("test/right", IMG(kImg_base420_jpg));
  {
    Screen s(ScreenOptions{.viewport = {200, 100}, .pixels = true});
    route(s);
    constexpr u64 budget = 61 * 47 * 4;  // two full images cannot fit, two half images can
    images_configure(&s.doc, {.budget = budget, .manual = true});
    s.hold_images = true;
    s.mount([]() {
      return div("flex", img("block", "test/left", "left"), img("block", "test/right", "right"));
    });
    images_wait(&s.doc);  // both headers
    s.act();              // paints placeholders and dispatches both decodes
    constexpr u64 pair = 2 * 31 * 24 * 4;
    EXPECT_EQ(image_stats(&s.doc).bytes, pair);
    images_wait(&s.doc);
    EXPECT_EQ(image_stats(&s.doc).bytes, pair);
    s.act();
    auto warm = image_stats(&s.doc);
    EXPECT(warm.uploads == 2 && warm.resident == 2 && warm.peak_bytes <= budget);
    for (u32 i = 0; i < 3; i++) {
      s.rt.repaint();
      s.act();
      EXPECT(s.pixel(20, 20).r != 255 && s.pixel(81, 20).r != 255);
    }
    EXPECT_EQ(image_stats(&s.doc).decodes, warm.decodes);
    EXPECT_EQ(image_stats(&s.doc).evictions, 0u);
  }
  image_unregister("test/left");
  image_unregister("test/right");
}

TEST(ui_img_replacing_registered_source_leaves_other_results_unapplied) {
  image_register("test/first", IMG(kImg_base420_jpg));
  image_register("test/other", IMG(kImg_base420_jpg));
  {
    Screen s;
    s.hold_images = true;
    s.mount([]() {
      return div("", img("", "test/first", "first"), img("", "test/other", "other"));
    });
    Element* other = s.get_by_role(Role::Img, "other");
    REQUIRE(other);
    EXPECT_EQ(images_natural_size(&s.doc, other).x, 0.0f);
    image_register("test/first", IMG(test_images::kImg_scan_quant_jpg));
    EXPECT_EQ(images_natural_size(&s.doc, other).x, 0.0f);  // no document-wide wait/apply
    s.load_images();
    EXPECT_EQ(images_natural_size(&s.doc, other).x, 61.0f);
    EXPECT_EQ(images_natural_size(&s.doc, s.get_by_role(Role::Img, "first")).x, 8.0f);
  }
  image_unregister("test/first");
  image_unregister("test/other");
}

TEST(ui_img_transformed_rounded_content_clip) {
  image_register("test/circle", IMG(test_images::kImg_scan_quant_jpg));
  const Str styles[] = {"block size-[100px] rounded-full scale-200 origin-top-left",
                        "block size-[100px] rounded-full scale-x-200 origin-top-left"};
  for (u32 i = 0; i < 2; i++) {
    Screen s(ScreenOptions{.viewport = {240, 240}, .pixels = true});
    s.mount(OneImg, ImgProps{styles[i], "test/circle", "circle"});
    i32 y = i ? 10 : 20;
    EXPECT_EQ(s.pixel(20, y), s.doc.root->style->background);  // outside the circle, inside its bounds
    EXPECT_EQ(s.pixel(100, 2 * y).r, 136);  // inside
  }
  image_unregister("test/circle");
}

TEST(ui_img_rejects_special_files) {
  String path;
#if IW_OS_WINDOWS
  path.append("NUL");  // FILE_TYPE_CHAR, not a disk file
#else
  ArenaScope scope(scratch());
  path.append(platform::known_folder(scratch(), platform::Folder::Temp));
  path.appendf("/inkwell-fifo-%llu", (unsigned long long)time_ns());
  REQUIRE(mkfifo(path.c_str(), 0600) == 0);
#endif
  Array<u8> bytes;
  EXPECT(!file_read(path.str(), &bytes));
  {
    Screen s;
    s.mount(StatusApp, ImgProps{"", path.str(), ""});
    EXPECT(s.query_by_text("error"));
  }

#if !IW_OS_WINDOWS
  remove(path.c_str());
#endif
}

// Headless host with a reusable backend. It can refuse an image texture without losing the
// device. Track image handles independently of the glyph atlas's R8 texture.
struct ImageTestBackend : gpu::Backend {
  bool refuse = false;
  u32 live = 0, uploads = 0;
  gpu::Stats counters;
  Str name() override { return "image test"; }
  Str device() override { return "headless"; }
  Slice<const gpu::Timing> init_timings() override { return {}; }
  gpu::Texture texture_create(i32, i32, gpu::TexFormat f) override {
    if (f == gpu::TexFormat::R8) return 1;
    if (refuse) return 0;
    live++;
    return 2;
  }
  void texture_update(gpu::Texture t, RectI, const void*, i32) override {
    EXPECT(t != 0);
    if (t == 2) uploads++;
  }
  void texture_destroy(gpu::Texture t) override {
    if (t == 2) live--;
  }
  void resize(V2i) override {}
  void render(const gpu::DrawList&) override {}
  bool read_pixels(RectI, u8*) override { return false; }
  const gpu::Stats& stats() override { return counters; }
  void set_vsync(bool) override {}
  void finish() override {}
};

TEST(ui_img_runtime_releases_reused_backend_and_handles_creation_failure) {
  ImageTestBackend backend;
  image_register("test/texture", IMG(kImg_base420_jpg));
  for (u32 i = 0; i < 3; i++) {
    backend.refuse = i == 2;
    Runtime rt;
    rt.doc.manual_images = true;
    rt.resize({240, 120}, 1);
    rt.mount(OneImg, ImgProps{"block", "test/texture", "texture"});
    for (u32 f = 0; f < 10 && (rt.pending() || images_busy(&rt.doc)); f++) {
      images_wait(&rt.doc);
      rt.frame(&backend);
    }
    if (backend.refuse) {
      EXPECT_EQ(image_stats(&rt.doc).errors, 1u);
      EXPECT_EQ(image_stats(&rt.doc).resident, 0u);
    } else {
      EXPECT_EQ(backend.live, 1u);  // the previous runtime destroyed its image texture
      EXPECT_EQ(image_stats(&rt.doc).uploads, 1u);
    }
    if (i == 1) rt.detach_backend(&backend);
  }
  EXPECT_EQ(backend.live, 0u);
  EXPECT_EQ(backend.uploads, 2u);
  image_unregister("test/texture");
}

// Behind a render thread a create fails after its handle was handed out (the image counted as
// resident): the frame that hears of it (Backend::texture_failed) fails the level as a refused
// create does (its bytes no longer count, the source reports an error).
TEST(ui_img_render_thread_failed_create_fails_the_level) {
  image_register("test/texture", IMG(kImg_base420_jpg));
  ImageTestBackend* inner = heap_new<ImageTestBackend>();
  inner->refuse = true;
  gpu::Backend* b = gpu::create_render_thread(inner);
  {
    Runtime rt;
    rt.doc.manual_images = true;
    rt.resize({240, 120}, 1);
    rt.mount(OneImg, ImgProps{"block", "test/texture", "texture"});
    for (u32 f = 0; f < 12; f++) {
      images_wait(&rt.doc);
      rt.frame(b);
      b->finish();
    }
    ImageStats st = image_stats(&rt.doc);
    EXPECT_EQ(st.errors, 1u);
    EXPECT_EQ(st.resident, 0u);
    EXPECT_EQ(image_bytes(&rt.doc, "test/texture"), 0u);
    EXPECT_EQ(b->texture_failed(), 0u);  // reported once
    rt.ui.unmount();
    rt.detach_backend(b);
  }
  heap_delete(b);
  image_unregister("test/texture");
}

TEST(ui_img_files_load_on_workers) {
  // A JPEG in a temporary file (never the user's files).
  String path;
  {
    ArenaScope scope(scratch());
    Str tmp = platform::known_folder(scratch(), platform::Folder::Temp);
    REQUIRE(tmp.len());
    path.append(tmp);
    path.appendf("/inkwell-img-test-%llu.jpg", (unsigned long long)time_ns());
  }
  REQUIRE(file_write(path.str(), kImg_prog420_jpg, sizeof kImg_prog420_jpg));
  Image want;
  REQUIRE(jpeg_decode(IMG(kImg_prog420_jpg), &want) == JpegError::None);
  {
    Screen s(ScreenOptions{.viewport = {300, 200}, .scale = 2, .pixels = true});
    route(s);
    s.hold_images = true;
    s.mount(AttrImg, ImgProps{"", path.str(), ""});
    Element* el = s.get_by_role(Role::Img, "file");
    REQUIRE(el);
    EXPECT(el->rect.w() == 40 && el->rect.h() == 30);  // width and height until the header is read
    s.load_images();
    EXPECT(el->rect.w() == 61 && el->rect.h() == 47);  // its natural size (CSS px)
    // At 2x the 61 x 47 image covers 122 x 94 device px: decoded at full size, scaled up.
    ImageStats st = image_stats(&s.doc);
    EXPECT(st.probes == 1 && st.decodes == 1 && st.uploads == 1 && st.errors == 0);
    Color c = s.pixel(61, 47);
    const u8* p = &want.rgba[(23 * 61 + 30) * 4];
    EXPECT(abs((i32)c.r - p[0]) < 24 && abs((i32)c.g - p[1]) < 24 && abs((i32)c.b - p[2]) < 24);
    // Resize keeps textures. Replacing the backend, not just its canvas, loses them.
    s.resize({300, 200}, 2);
    EXPECT_EQ(image_stats(&s.doc).decodes, 1u);
    heap_delete(s.canvas);
    s.canvas = gpu::create_cpu_backend(nullptr);
    s.canvas->resize({600, 400});
    s.rt.backend_changed();
    s.load_images();
    EXPECT_EQ(image_stats(&s.doc).decodes, 2u);
    Color again = s.pixel(61, 47);
    EXPECT(again.r == c.r && again.g == c.g && again.b == c.b);
  }
  remove(path.c_str());
}

TEST(ui_img_end_frame_null_backend_preserves_dead_textures) {
  ImageTestBackend backend;
  image_register("test/dead-leak", IMG(kImg_base420_jpg));
  {
    Runtime rt;
    ImageOptions o;
    o.manual = true;
    o.budget = 61 * 47 * 4 + 100;
    images_configure(&rt.doc, o);
    rt.resize({240, 120}, 1);
    rt.mount(OneImg, ImgProps{"block", "test/dead-leak", "texture"});
    for (u32 f = 0; f < 10 && (rt.pending() || images_busy(&rt.doc)); f++) {
      images_wait(&rt.doc);
      rt.frame(&backend);
    }
    EXPECT_EQ(backend.live, 1u);
    rt.ui.unmount();
    o.budget = 0;
    images_configure(&rt.doc, o);
    images_end_frame(&rt.doc, nullptr);
    EXPECT_EQ(backend.live, 1u);
    images_end_frame(&rt.doc, &backend);
    EXPECT_EQ(backend.live, 0u);
    rt.detach_backend(&backend);
  }
  EXPECT_EQ(backend.live, 0u);
  image_unregister("test/dead-leak");
}

}  // namespace iw::ui::test_images_ui
