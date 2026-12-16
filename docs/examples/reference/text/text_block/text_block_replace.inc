#include "text/text_block.h"

using namespace iw;
using namespace iw::text;

auto example(TextBlock* b) {
  const ColorRun bold[] = {{.from = 0, .to = 5, .weight = 700}};  // offsets in the new text
  return text_block_replace(b, 1, 1, "Notes", 1, {bold, 1});
}
