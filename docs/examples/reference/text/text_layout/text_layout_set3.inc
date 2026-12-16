#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t, const TextParams& p) {
  const ColorRun bold[] = {{.from = 4, .to = 8, .weight = 700}};
  return text_layout_set(t, "Old deadline", p, {bold, 1});
}
