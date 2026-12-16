#include "base/hash.h"

using namespace iw;

auto example(u32 row, u32 col) {
  return hash_combine(hash_of(row), hash_of(col));
}
