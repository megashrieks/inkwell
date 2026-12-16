#include "base/hash.h"

using namespace iw;

decltype(auto) example(const HashMap<u32, Str>& self, const u32& k) {
  return self.contains(k);
}
