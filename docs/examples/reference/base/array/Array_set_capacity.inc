#include "base/array.h"

using namespace iw;

decltype(auto) example(Array<int>& self) {
  return self.set_capacity(1);
}
