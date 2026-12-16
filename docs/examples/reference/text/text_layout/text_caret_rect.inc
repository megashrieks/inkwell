#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t, Caret c) {
  return text_caret_rect(t, c);
}
