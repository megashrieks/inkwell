#include "ui/classes.h"

using namespace iw;
using namespace iw::ui;

auto example(f32* ms) {
  return css_parse_time("150ms", ms);
}
