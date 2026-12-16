#include "ui/theme.h"

using namespace iw;
using namespace iw::ui;

auto example(f32 out[3]) {
  return parse_color_oklab("oklch(0.75 0.32 145)", out);
}
