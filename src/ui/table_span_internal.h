#pragma once
#include "ui/dom.h"

namespace iw::ui::detail {

// Grid construction and reconciliation must agree on defaults, clamping and rowspan=0.
inline u32 table_attr_span(Slice<const Attr> attrs, Str name) {
  Str v;
  for (const Attr& a : attrs)
    if (a.name == name) {
      v = a.value;
      break;
    }
  usize i = 0;
  while (i < v.len() && (v[i] == ' ' || v[i] == '\t' || v[i] == '\n')) i++;
  bool neg = false;
  if (i < v.len() && (v[i] == '-' || v[i] == '+')) neg = v[i++] == '-';
  usize d = i;
  u32 n = 0;
  bool row = name == "rowspan";
  u32 limit = row ? 65534u : 1000u;
  for (; i < v.len() && v[i] >= '0' && v[i] <= '9'; i++) n = min(n * 10 + (v[i] - '0'), limit);
  if (i == d || (neg && n)) return 1;
  return row ? n : max(1u, n);
}

}  // namespace iw::ui::detail
