#include "text/text_block.h"

using namespace iw;
using namespace iw::text;

auto example(TextBlock* b, Caret c) {
  return text_block_rtl(b, c.index);
}
