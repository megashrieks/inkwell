#include "base/math.h"

using namespace iw;

decltype(auto) example(const Rect& self, V2 p) {
  return self.contains(p);
}
