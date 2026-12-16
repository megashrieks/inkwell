#include "base/array.h"

using namespace iw;

decltype(auto) example(const Slice<const int>& self) {
  return self.operator[](1);
}
