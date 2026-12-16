#include "base/base.h"

using namespace iw;

decltype(auto) example(Rng& self) {
  return self.range(1.f, 1.f);
}
