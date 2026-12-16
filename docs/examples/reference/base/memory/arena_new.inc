#include "base/memory.h"

using namespace iw;

int* example(Arena& region) { return arena_new<int>(region, 42); }
