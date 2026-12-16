#include "base/memory.h"

using namespace iw;

int* example(Arena& region) { return arena_array<int>(region, 8); }
