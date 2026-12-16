// The final byte selects a DCT scale; the input itself is a JPEG, so a seed can be any JPEG file.
#include "codec/jpeg.h"

using namespace iw;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (!size) return 0;
  Slice<const u8> bytes(data, size);
  codec::JpegInfo header;
  if (codec::jpeg_info(bytes, &header) != codec::JpegError::None) return 0;
  u32 scale = 1u << (data[size - 1] & 3);
  codec::Image image;
  if (codec::jpeg_decode(bytes, &image, scale, {.max_pixels = 4 << 20, .max_out_pixels = 1 << 20}) ==
      codec::JpegError::None) {
    IW_CHECK(image.w == (header.w + (i32)scale - 1) / (i32)scale);
    IW_CHECK(image.h == (header.h + (i32)scale - 1) / (i32)scale);
    IW_CHECK(image.rgba.len == (u32)image.w * image.h * 4);
  }
  return 0;
}

#include "codec/jpeg.cpp"
#include "base/base.cpp"
