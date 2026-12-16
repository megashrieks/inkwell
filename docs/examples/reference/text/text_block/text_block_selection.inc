#include "text/text_block.h"

using namespace iw;
using namespace iw::text;

auto example(TextBlock* b, Array<Rect>* out) {
  return text_block_selection(b, 1, 1, 1.f, 1.f, out);
}
