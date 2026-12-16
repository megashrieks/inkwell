#include "ui/theme.h"

using namespace iw;
using namespace iw::ui;

auto example(Color* out) {
  return theme_palette("red-500", out);
}
