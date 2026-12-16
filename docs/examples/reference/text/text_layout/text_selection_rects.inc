#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t, Array<Rect>* out) {
  return text_selection_rects(t, 1, 1, out);
}
