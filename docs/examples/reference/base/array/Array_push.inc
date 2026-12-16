#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self, int v) {
  return self.push(v);
}
