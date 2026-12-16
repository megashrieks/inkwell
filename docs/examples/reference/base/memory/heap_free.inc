#include "base/memory.h"

using namespace iw;

auto example(void* p) {
  return heap_free(p);
}
