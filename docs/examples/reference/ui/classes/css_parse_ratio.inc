#include "ui/classes.h"

using namespace iw;
using namespace iw::ui;

auto example(f32* ratio) {
  return css_parse_ratio("16 / 9", ratio);
}
