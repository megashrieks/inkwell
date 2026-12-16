#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

bool example(const Style& style) {
  return style.touch_action != TouchAction::None && overflow_scrolls(style.layout.overflow_y);
}
bool centered_cell(const LayoutStyle& layout) { return layout.vertical_align == VerticalAlign::Middle; }
