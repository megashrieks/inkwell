#include "ui/tree.h"

namespace iw::ui {
template<bool ExpectMap, typename T> Node* MapOrRepeat(const T& items) {
  auto row = [](u32) -> Node* { return nullptr; };
  constexpr bool can_map = requires { map(items, row); };
  static_assert(can_map == ExpectMap);
  if constexpr (can_map) return map(items, row);
  else return repeat(items, row);
}

void CheckMapDispatch(const Array<u32>& array, Slice<const u32> slice) {
  MapOrRepeat<false>(10);
  MapOrRepeat<false>(10u);
  MapOrRepeat<true>(array);
  MapOrRepeat<true>(slice);
}

Node* MapCountMisuse() {
  // expected-error@+1 {{map expects a collection; use repeat(n, fn) for a count}}
  return map(10, [&](u32 i) { return txt("", fmt("%u", i)); });
}

void CheckFmtFormat() {
  // expected-error@+1 {{format specifies type 'int' but the argument has type 'const char *'}}
  (void)fmt("%d", "bad");
}
}  // namespace iw::ui
