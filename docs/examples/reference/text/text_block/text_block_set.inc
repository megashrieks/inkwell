#include "text/text_block.h"

using namespace iw;
using namespace iw::text;

auto example(TextBlock* b, const TextParams& p) {
  const ColorRun code[] = {{.from = 5, .to = 11, .family = RunFamily::Mono}};
  return text_block_set(b, "Call\nprintf twice", p, {code, 1});  // "printf" in the code font
}
