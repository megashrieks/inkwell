#include "ui/classes.h"

using namespace iw;
using namespace iw::ui;

auto example(Easing* out) {
  return css_parse_easing("cubic-bezier(0.2, 0, 0, 1)", out);
}
