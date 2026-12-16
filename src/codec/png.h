#pragma once
// PNG decoding (ISO/IEC 15948) to 8-bit RGBA: every color type (gray, RGB, palette, gray + alpha,
// RGBA), bit depths 1 to 16 (16-bit samples keep their high byte), tRNS transparency, all five row
// filters and Adam7 interlacing. Built for untrusted input: chunk CRCs are checked, every length
// and index is validated, image size is bounded by limits, and malformed files fail with an error.
//
//   codec::Image img;
//   codec::PngError e = codec::png_decode(Slice<const u8>(data, size), &img);
//   if (e == codec::PngError::None) premultiply(img), upload img.rgba as a w x h RGBA8 texture.
#include "base/base.h"

namespace iw::codec {

// Straight (not premultiplied) RGBA8, rows top-down, w * 4 bytes per row.
struct Image {
  i32 w = 0, h = 0;
  Array<u8> rgba;
};

enum class PngError : u8 {
  None,
  NotPng,       // no PNG signature
  Truncated,    // the file ends inside a chunk, or before IEND
  BadCrc,       // a chunk's CRC does not match
  BadHeader,    // IHDR missing, misplaced or invalid (size, depth and color type combination)
  BadChunk,     // a chunk out of order, a bad PLTE or tRNS, an unknown critical chunk
  BadData,      // image data: corrupt zlib stream, wrong size, unknown filter, palette index out of range
  TooLarge,     // larger than the limits
};
const char* png_error_name(PngError e);

struct PngLimits {
  i64 max_pixels = (i64)1 << 26;  // 64 megapixels (256 MB of RGBA)
};

PngError png_decode(Slice<const u8> data, Image* out, const PngLimits& limits = {});

// Premultiplies alpha in place (what DrawList::image expects).
void premultiply(Image* img);

u32 crc32(u32 crc, const u8* p, usize n);  // start with 0

}  // namespace iw::codec
