#include "base/core.h"

using namespace iw;

void require_item_count(int n) { if (n < 0) IW_PANIC("Expected a nonnegative count, got %d", n); }
