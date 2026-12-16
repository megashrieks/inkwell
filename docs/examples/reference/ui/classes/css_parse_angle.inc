#include "ui/classes.h"

using namespace iw;
using namespace iw::ui;

auto example(f32* deg) {
  return css_parse_angle("0.25turn", deg);
}
