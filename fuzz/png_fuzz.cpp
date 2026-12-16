// libFuzzer target: images and compressed streams are untrusted input (pasted images, files dropped
// on the window, documents). The first byte picks the decoder: PNG (with premultiplication of the
// result), raw DEFLATE or zlib; the rest is the data. Output is capped (PngLimits, max_out) so a
// small input cannot demand gigabytes.
#include "base/base.h"
#include "codec/inflate.h"
#include "codec/png.h"

using namespace iw;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  Slice<const u8> in(data + 1, size - 1);
  switch (data[0] % 3) {
    case 0: {
      codec::Image img;
      if (codec::png_decode(in, &img) == codec::PngError::None) codec::premultiply(&img);
      break;
    }
    case 1: {
      Array<u8> out;
      usize used = 0;
      (void)codec::inflate(in, &out, 16 << 20, &used);
      IW_CHECK(used <= in.len);
      break;
    }
    case 2: {
      Array<u8> out;
      (void)codec::zlib_inflate(in, &out, 16 << 20);
      break;
    }
  }
  return 0;
}

#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "base/base.cpp"
