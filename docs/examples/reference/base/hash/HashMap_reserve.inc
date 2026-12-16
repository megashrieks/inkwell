#include "base/hash.h"

using namespace iw;

decltype(auto) example(HashMap<u32, Str>& self) {
  return self.reserve(64);
}
