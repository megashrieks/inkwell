#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t, const ui::Style& s) {
  return text_layout_set(t, "Notes", s);
}
