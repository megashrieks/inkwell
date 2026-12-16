#include "base/hash.h"

using namespace iw;

decltype(auto) example(HashMap<u32, Str>& self, const u32& k) {
  return self.get_or_add(k);
}
