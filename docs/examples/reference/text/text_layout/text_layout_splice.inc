#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t, const TextParams& p) {
  return text_layout_splice(t, 1, 1, "Notes", p);
}
