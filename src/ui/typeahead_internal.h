#pragma once
#include "base/str.h"

namespace iw::ui::typeahead_detail {
// A single scalar (possibly repeated) cycles matches. A longer prefix narrows the search.
inline Str cycling_prefix(Str text) {
  if (!text.len()) return {};
  u32 scalar;
  usize width = utf8_decode(text.ptr, text.len(), &scalar);
  if (text.len() % width) return {};
  for (usize i = width; i < text.len(); i += width)
    if (memcmp(text.ptr, text.ptr + i, width)) return {};
  return {text.ptr, width};
}
}  // namespace iw::ui::typeahead_detail
