#pragma once
// JPEG decoding (ITU-T T.81 with JFIF, EXIF and Adobe markers) to RGBA8: baseline and extended
// sequential Huffman coding, progressive (spectral selection and successive approximation), any
// sampling factors from 1 to 4 whose ratios are whole (4:4:4, 4:2:2, 4:2:0, 4:4:0, 4:1:1...),
// restart intervals, gray, YCbCr, RGB, and CMYK or YCCK (Adobe, inverted as Photoshop writes them).
// Chroma is upsampled with a triangle filter where the ratio is 2 (libjpeg's fancy upsampling),
// replicated otherwise. The EXIF orientation is reported (JpegInfo), not applied.
//
// Scaled decoding: scale 2, 4 or 8 decodes to ceil(w / scale) x ceil(h / scale) through reduced
// inverse DCTs whose output pixels are the averages of the full-size pixels they cover (a box
// filter, as libjpeg's reduced IDCTs), computed from the coefficients at a fraction of the cost of a
// full decode; the full-size image never exists. Subsampled chroma decodes at a larger reduced size
// where that replaces upsampling (4:2:0 at half size: chroma 8 x 8, no upsampling).
//
// Not supported (JpegError::Unsupported): arithmetic coding, 12-bit samples, lossless and
// hierarchical modes, a height given by a DNL marker, fractional sampling ratios.
//
// Untrusted input: every read is bounds-checked, sizes are limited (a file cannot claim far more
// blocks than its data can hold), the work is bounded, and arithmetic cannot overflow; corrupt
// entropy-coded data decodes to some image (like libjpeg, which warns) rather than failing, a
// truncated file shows what it has.
//
//   codec::Image img;
//   codec::JpegInfo info;
//   if (codec::jpeg_decode(bytes, &img, 4, {}, &info) == codec::JpegError::None) ...  // a quarter size
#include "codec/png.h"

namespace iw::codec {

enum class JpegError : u8 {
  None,
  NotJpeg,      // no SOI marker
  Truncated,    // the file ends before the image data
  BadMarker,    // a segment out of order or with a bad length
  BadHeader,    // SOF, SOS or DRI values out of range, a missing table
  BadTable,     // a DQT or DHT segment is invalid
  Unsupported,  // see above
  TooLarge,     // larger than the limits
};
const char* jpeg_error_name(JpegError e);

struct JpegInfo {
  i32 w = 0, h = 0;          // stored size (orientation not applied)
  u8 components = 0;         // 1 gray, 3 color, 4 CMYK or YCCK
  u8 orientation = 1;        // EXIF orientation 1 to 8
  bool progressive = false;
};

struct JpegLimits {
  i64 max_pixels = (i64)1 << 30;      // stored image
  i64 max_out_pixels = (i64)1 << 26;  // decoded (scaled) image
  u64 max_working_bytes = (u64)256 << 20;  // component planes, coefficients, conversion rows and RGBA
};

// Reads the markers up to the frame header.
JpegError jpeg_info(Slice<const u8> data, JpegInfo* out);
// Decodes to straight RGBA8 (alpha 255), rows top-down. scale: 1, 2, 4 or 8.
JpegError jpeg_decode(Slice<const u8> data, Image* out, u32 scale = 1, const JpegLimits& limits = {},
                      JpegInfo* info = nullptr);

}  // namespace iw::codec
