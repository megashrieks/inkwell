#pragma once
// Image decoding front end for the formats in this folder (PNG, JPEG): detects the format, reads
// a header (size, EXIF orientation) without decoding the pixels, and decodes at a level of the
// natural size (level k: ceil(w / 2^k) x ceil(h / 2^k)) to premultiplied RGBA8, upright (EXIF
// orientation applied). JPEG reaches levels 1 to 3 in the IDCT (DCT scaling: 1/2, 1/4 and 1/8 of
// the work), further levels and other formats by box-filtering (each output pixel the average of
// the 2^k x 2^k pixels it covers, premultiplied, in sRGB values like browsers' scaled decoding).
//
//   codec::ImageInfo info;
//   if (codec::image_probe(bytes, &info) == codec::ImageError::None) {
//     u32 level = ...;  // the smallest level at least as large as the displayed size
//     codec::Image img;
//     codec::image_decode(bytes, level, &img);  // premultiplied RGBA8, ceil(info.w / 2^level) wide
//   }
//
// Untrusted input: every decoder bounds-checks, limits the sizes it allocates for, and fails with
// an error instead of crashing or hanging.
#include "codec/png.h"

namespace iw::codec {

enum class ImageFormat : u8 { Unknown, Png, Jpeg };
Str image_format_name(ImageFormat f);

enum class ImageError : u8 {
  None,
  Unknown,      // not a format this module decodes
  Unsupported,  // a valid file using a feature the decoder lacks (arithmetic coding, 12-bit JPEG)
  Malformed,    // corrupt or truncated data
  TooLarge,     // past the limits
};
Str image_error_name(ImageError e);

struct ImageInfo {
  ImageFormat format = ImageFormat::Unknown;
  i32 w = 0, h = 0;      // as displayed: EXIF orientations 5 to 8 (90 degree turns) swap the stored sizes
  u8 orientation = 1;    // EXIF orientation 1 to 8 (1: as stored)
  bool opaque = false;   // no alpha (JPEG, PNG without alpha or tRNS)
  bool progressive = false;  // JPEG: progressive scans
};

struct DecodeLimits {
  i64 max_pixels = (i64)1 << 26;         // decoded pixels (after scaling): 256 MB of RGBA
  i64 max_source_pixels = (i64)1 << 30;  // the stored image (a JPEG scaled down can be larger)
};

ImageFormat image_detect(Slice<const u8> data);
// Reads the header: format, size, orientation. Fails like image_decode for a bad header (the pixel
// data is not checked).
ImageError image_probe(Slice<const u8> data, ImageInfo* out);
// Decodes at level (0: natural size), upright, premultiplied RGBA8. info (optional): the header.
ImageError image_decode(Slice<const u8> data, u32 level, Image* out, const DecodeLimits& limits = {},
                        ImageInfo* info = nullptr);

// Shrinks premultiplied RGBA8 to ceil(w / f) x ceil(h / f), each pixel the average of the f x f
// box it covers (boxes at the right and bottom edges average the pixels they have). f >= 1.
void image_downscale(Image* img, u32 f);
// Turns and flips the stored image so it appears upright (EXIF orientation 1 to 8).
void image_orient(Image* img, u8 orientation);

}  // namespace iw::codec
