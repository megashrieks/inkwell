#include "text/boundaries.h"

using namespace iw;
using namespace iw::text;

auto example(u32* from, u32* to) {
  return word_range("Notes", 1, from, to);
}
