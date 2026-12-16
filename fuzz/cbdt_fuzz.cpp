#include "text/internal/cbdt.h"

// Prefix: big-endian location table size, glyph ID and PPEM (two bytes each).
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size) {
  using namespace iw::text::cbdt;
  if (size < 6 || size > UINT32_MAX) return 0;
  unsigned n = read16(bytes);
  if (n > size - 6) return 0;
  const auto* data = bytes + 6 + n;
  const Lookup prepared(bytes + 6, n, data, unsigned(size - 6 - n), 65535);
  Glyph g = prepared.lookup(read16(bytes + 2), read16(bytes + 4));
  if (g.png && (g.png < data || g.png > bytes + size || g.length > size_t(bytes + size - g.png))) __builtin_trap();
  return 0;
}
