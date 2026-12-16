#include "base/hash.h"

using namespace iw;

auto example() {
  Str key = "session:42";
  return hash_bytes(key.ptr, key.len());
}
