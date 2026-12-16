#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self, const int* src) {
  return self.append(src, 1);
}
