#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self, int v) {
  return self.insert(1, v);
}
