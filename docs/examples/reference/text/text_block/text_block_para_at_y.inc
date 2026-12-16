#include "text/text_block.h"

using namespace iw;
using namespace iw::text;

auto example(const TextBlock* b) {
  return text_block_para_at_y(b, 1.f);
}
