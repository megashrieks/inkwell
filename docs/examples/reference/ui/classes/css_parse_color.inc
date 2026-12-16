#include "ui/classes.h"

using namespace iw;
using namespace iw::ui;

auto example(ColorVal* out) {
  return css_parse_color("oklch(0.62 0.21 255)", out);
}
