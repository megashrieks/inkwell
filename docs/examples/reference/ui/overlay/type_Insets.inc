#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

bool example() {
  Insets uniform(8);
  Insets explicit_sides(8, 8, 8, 8);
  return uniform == explicit_sides;
}
