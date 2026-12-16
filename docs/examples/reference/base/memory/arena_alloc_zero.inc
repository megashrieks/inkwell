#include "base/memory.h"

using namespace iw;

auto example(Arena& a) {
  return arena_alloc_zero(a, 1);
}
