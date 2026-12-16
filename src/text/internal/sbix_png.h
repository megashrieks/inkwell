#pragma once
#include "codec/image.h"
#include "text/internal/sbix.h"

namespace iw::text::sbix {

// Explicit level-zero decode. The returned top-down premultiplied RGBA8 pixels own
// their storage independently of the strike; an empty image means no usable bitmap.
inline codec::Image decode_png(BitmapView view) {
  constexpr u32 max_bytes = 4 * 1024 * 1024;
  constexpr i64 max_pixels = 1024 * 1024;
  if (view.tag != 0x706e6720 || !view.data || view.size > max_bytes) return {};
  Slice<const u8> bytes(view.data, view.size);
  if (codec::image_detect(bytes) != codec::ImageFormat::Png) return {};
  codec::Image pixels;
  if (codec::image_decode(bytes, 0, &pixels, {.max_pixels = max_pixels, .max_source_pixels = max_pixels})
      != codec::ImageError::None) return {};
  return pixels;
}

}  // namespace iw::text::sbix
