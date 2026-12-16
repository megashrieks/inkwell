#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

ScrollbarStyle example() {
  ScrollbarStyle style;
  style.gutter = ScrollbarGutter::Stable;
  style.show = ScrollbarShow::Always;
  style.size[ScrollbarNormal][1] = 8;
  return style;
}
