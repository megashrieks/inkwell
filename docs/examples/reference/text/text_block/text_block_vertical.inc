#include "text/text_block.h"

using namespace iw;
using namespace iw::text;

auto example(TextBlock* b, Caret c) {
  return text_block_vertical(b, c, 1.f, 1.f);
}
