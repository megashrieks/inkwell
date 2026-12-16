#pragma once
#include "ui/tree.h"

namespace iw::ui::components::detail {

// A byte's decimal representation has at most three digits. Keep all 256 spellings
// in one pointer-free table (including the full range of ToggleGroupProps::spacing).
struct DecimalBytes {
  char digits[256][3]{};
  constexpr DecimalBytes() {
    for (u32 i = 0; i < 256; ++i) {
      u32 n = i, at = 3;
      do { digits[i][--at] = (char)('0' + n % 10); } while ((n /= 10) != 0);
    }
  }
};
inline constexpr DecimalBytes kDecimalBytes;
inline Str byte_decimal(u8 n) {
  usize len = 1 + (n >= 10) + (n >= 100);
  return {kDecimalBytes.digits[n] + 3 - len, len};
}

// Write backwards into the caller's buffer. u32 needs at most ten digits.
inline Str decimal_ending_at(char* end, u32 n) {
  char* p = end;
  do { *--p = (char)('0' + n % 10); } while ((n /= 10) != 0);
  return {p, (usize)(end - p)};
}

// Dynamic values outlive this call in the render region; small numbers need no storage.
inline Str decimal_attr_value(u32 n, Str prefix = {}, Str infix = {}) {
  if (!prefix.len() && !infix.len() && n < 256) return byte_decimal((u8)n);
  char digits[10];
  Str number = decimal_ending_at(digits + sizeof digits, n);
  usize len = prefix.len() + infix.len() + number.len();
  char* out = alloc<char>(len);
  if (prefix.len()) memcpy(out, prefix.ptr, prefix.len());
  if (infix.len()) memcpy(out + prefix.len(), infix.ptr, infix.len());
  memcpy(out + prefix.len() + infix.len(), number.ptr, number.len());
  return {out, len};
}

}  // namespace iw::ui::components::detail
