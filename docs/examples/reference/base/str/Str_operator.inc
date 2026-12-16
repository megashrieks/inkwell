#include "base/str.h"

using namespace iw;

decltype(auto) example(const Str& self) {
  return self.operator[](1);
}
