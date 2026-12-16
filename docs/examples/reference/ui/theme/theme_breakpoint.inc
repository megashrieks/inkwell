#include "ui/theme.h"

using namespace iw;
using namespace iw::ui;

auto example(f32* px) {
  return theme_breakpoint("md", px);
}
