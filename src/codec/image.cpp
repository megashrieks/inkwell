// Image decoding front end (codec/image.h).
#include "codec/image.h"
#include "codec/jpeg.h"

namespace iw::codec {

Str image_format_name(ImageFormat f) {
  switch (f) {
    case ImageFormat::Png: return "PNG";
    case ImageFormat::Jpeg: return "JPEG";
    default: return "unknown";
  }
}

Str image_error_name(ImageError e) {
  switch (e) {
    case ImageError::None: return "none";
    case ImageError::Unknown: return "unknown format";
    case ImageError::Unsupported: return "unsupported";
    case ImageError::Malformed: return "malformed";
    case ImageError::TooLarge: return "too large";
  }
  return "?";
}

ImageFormat image_detect(Slice<const u8> data) {
  static const u8 kPng[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  if (data.len >= 8 && memcmp(data.data, kPng, 8) == 0) return ImageFormat::Png;
  if (data.len >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) return ImageFormat::Jpeg;
  return ImageFormat::Unknown;
}

namespace image_detail {

ImageError from_jpeg(JpegError e) {
  switch (e) {
    case JpegError::None: return ImageError::None;
    case JpegError::NotJpeg: return ImageError::Unknown;
    case JpegError::Unsupported: return ImageError::Unsupported;
    case JpegError::TooLarge: return ImageError::TooLarge;
    default: return ImageError::Malformed;
  }
}

ImageError from_png(PngError e) {
  switch (e) {
    case PngError::None: return ImageError::None;
    case PngError::NotPng: return ImageError::Unknown;
    case PngError::TooLarge: return ImageError::TooLarge;
    default: return ImageError::Malformed;
  }
}

IW_INLINE u32 be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

// IHDR is the first chunk: signature, length 13, "IHDR", width, height, depth, color type,
// compression, filter, interlace, CRC.
ImageError png_probe(Slice<const u8> data, ImageInfo* out) {
  if (data.len < 33) return ImageError::Malformed;
  const u8* p = data.data + 8;
  if (be32(p) != 13 || memcmp(p + 4, "IHDR", 4) != 0) return ImageError::Malformed;
  if (crc32(0, p + 4, 17) != be32(p + 21)) return ImageError::Malformed;
  u32 w = be32(p + 8), h = be32(p + 12);
  if (w == 0 || h == 0 || w > 0x7FFFFFFFu || h > 0x7FFFFFFFu) return ImageError::Malformed;
  u8 depth = p[16], color = p[17], comp = p[18], filter = p[19], interlace = p[20];
  if (comp != 0 || filter != 0 || interlace > 1) return ImageError::Malformed;
  bool ok = false;
  switch (color) {
    case 0: ok = depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16; break;
    case 2:
    case 4:
    case 6: ok = depth == 8 || depth == 16; break;
    case 3: ok = depth == 1 || depth == 2 || depth == 4 || depth == 8; break;
    default: break;
  }
  if (!ok) return ImageError::Malformed;
  out->format = ImageFormat::Png;
  out->w = (i32)w;
  out->h = (i32)h;
  out->orientation = 1;
  out->opaque = false;  // tRNS can come later: alpha is not known from the header
  out->progressive = interlace == 1;  // Adam7
  return ImageError::None;
}

IW_INLINE i32 shrink(i32 v, u32 level) { return (i32)(((i64)v + ((i64)1 << level) - 1) >> level); }

}  // namespace image_detail

using namespace image_detail;

ImageError image_probe(Slice<const u8> data, ImageInfo* out) {
  *out = {};
  switch (image_detect(data)) {
    case ImageFormat::Png: return png_probe(data, out);
    case ImageFormat::Jpeg: {
      JpegInfo ji;
      JpegError e = jpeg_info(data, &ji);
      if (e != JpegError::None) return from_jpeg(e);
      out->format = ImageFormat::Jpeg;
      bool turned = ji.orientation >= 5;
      out->w = turned ? ji.h : ji.w;
      out->h = turned ? ji.w : ji.h;
      out->orientation = ji.orientation;
      out->opaque = true;
      out->progressive = ji.progressive;
      return ImageError::None;
    }
    default: return ImageError::Unknown;
  }
}

ImageError image_decode(Slice<const u8> data, u32 level, Image* out, const DecodeLimits& limits, ImageInfo* info) {
  out->w = out->h = 0;
  out->rgba.clear();
  ImageInfo hdr;
  ImageError e = image_probe(data, &hdr);
  if (e != ImageError::None) return e;
  if (info) *info = hdr;
  level = min<u32>(level, 30);
  if ((i64)hdr.w * hdr.h > limits.max_source_pixels) return ImageError::TooLarge;
  if ((i64)shrink(hdr.w, level) * shrink(hdr.h, level) > limits.max_pixels) return ImageError::TooLarge;
  u32 rest = level;  // levels left for the box filter
  if (hdr.format == ImageFormat::Jpeg) {
    u32 dct = min<u32>(level, 3);
    rest = level - dct;
    JpegLimits jl;
    jl.max_pixels = limits.max_source_pixels;
    jl.max_out_pixels = rest ? limits.max_source_pixels : limits.max_pixels;
    e = from_jpeg(jpeg_decode(data, out, 1u << dct, jl));
  } else {
    // PNG decodes the full raster before downscaling, so the source cannot exceed max_pixels.
    if ((i64)hdr.w * hdr.h > limits.max_pixels) return ImageError::TooLarge;
    PngLimits pl;
    pl.max_pixels = min(limits.max_pixels, limits.max_source_pixels);
    e = from_png(png_decode(data, out, pl));
    if (e == ImageError::None) premultiply(out);
  }
  if (e != ImageError::None) {
    out->w = out->h = 0;
    out->rgba.clear();
    return e;
  }
  if (rest) image_downscale(out, 1u << rest);
  image_orient(out, hdr.orientation);
  return ImageError::None;
}

void image_downscale(Image* img, u32 f) {
  if (f <= 1 || img->w <= 0 || img->h <= 0) return;
  i32 w = img->w, h = img->h;
  f = min(f, (u32)max(w, h));
  i32 nw = (i32)(((i64)w + f - 1) / f), nh = (i32)(((i64)h + f - 1) / f);
  Array<u64> sum;
  sum.resize((u32)nw * 4);
  u8* px = img->rgba.data;
  // In place: output row oy is written after its input rows were read, and lies before the next
  // input row (row oy * f + f starts past (oy + 1) * nw pixels).
  for (i32 oy = 0; oy < nh; oy++) {
    memset(sum.data, 0, (usize)nw * 4 * sizeof(u64));
    i32 y0 = oy * (i32)f, y1 = y0 + min(h - y0, (i32)f);
    for (i32 y = y0; y < y1; y++) {
      const u8* row = px + (usize)y * w * 4;
      for (i32 ox = 0, x = 0; ox < nw; ox++) {
        u64* s = sum.data + (usize)ox * 4;
        for (i32 xe = x + min(w - x, (i32)f); x < xe; x++, row += 4)
          s[0] += row[0], s[1] += row[1], s[2] += row[2], s[3] += row[3];
      }
    }
    u8* out = px + (usize)oy * nw * 4;
    u32 rows = (u32)(y1 - y0);
    for (i32 ox = 0; ox < nw; ox++) {
      u32 cols = min(f, (u32)(w - ox * (i32)f));
      u32 n = rows * cols;
      const u64* s = sum.data + (usize)ox * 4;
      for (u32 c = 0; c < 4; c++) out[ox * 4 + c] = (u8)((s[c] + n / 2) / n);
    }
  }
  img->w = nw;
  img->h = nh;
  img->rgba.resize((u32)((u64)nw * nh * 4));
  if (img->rgba.cap != img->rgba.len) img->rgba.set_capacity(img->rgba.len);
}

void image_orient(Image* img, u8 o) {
  if (o < 2 || o > 8 || img->w <= 0 || img->h <= 0) return;
  i32 w = img->w, h = img->h;
  bool turned = o >= 5;
  i32 dw = turned ? h : w, dh = turned ? w : h;
  Array<u8> dst;
  dst.resize((u32)((u64)dw * dh * 4));
  const u8* s = img->rgba.data;
  u8* d = dst.data;
  for (i32 y = 0; y < dh; y++)
    for (i32 x = 0; x < dw; x++) {
      i32 sx, sy;
      switch (o) {
        case 2: sx = w - 1 - x, sy = y; break;
        case 3: sx = w - 1 - x, sy = h - 1 - y; break;
        case 4: sx = x, sy = h - 1 - y; break;
        case 5: sx = y, sy = x; break;
        case 6: sx = y, sy = h - 1 - x; break;
        case 7: sx = w - 1 - y, sy = h - 1 - x; break;
        default: sx = w - 1 - y, sy = x; break;  // 8
      }
      memcpy(d + ((usize)y * dw + x) * 4, s + ((usize)sy * w + sx) * 4, 4);
    }
  img->rgba = move(dst);
  img->w = dw;
  img->h = dh;
}

}  // namespace iw::codec
