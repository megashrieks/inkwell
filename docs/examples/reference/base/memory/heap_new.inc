#include "base/memory.h"

using namespace iw;

void example() {
  int* count = heap_new<int>(3);
  heap_delete(count);
}
