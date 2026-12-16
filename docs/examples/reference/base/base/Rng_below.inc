#include "base/base.h"

using namespace iw;

decltype(auto) example(Rng& self) {
  return self.below(1);
}
