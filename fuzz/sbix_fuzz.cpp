#include "text/internal/sbix.h"

// Six selector bytes followed by a raw sbix table. No font discovery or image decoding.
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  using namespace iw::text::sbix;
  if (size < 6 || size - 6 > UINT32_MAX) return 0;
  auto view = lookup(data + 6, (uint32_t)(size - 6), read16(data), read16(data + 2), read16(data + 4));
  if (view.data && (!view.size || view.data < data + 6 || view.data > data + size ||
                    view.size > (size_t)(data + size - view.data))) IW_TRAP();
  return 0;
}
