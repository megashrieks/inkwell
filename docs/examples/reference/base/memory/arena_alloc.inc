#include "base/memory.h"

using namespace iw;

auto example(Arena& a) {
  return arena_alloc(a, 1);
}
