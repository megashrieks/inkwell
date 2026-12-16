#include "base/memory.h"

using namespace iw;

void example(Arena& region) { ArenaScope scope(region); int* count = arena_new<int>(region, 3); log_info("%d", *count); }
