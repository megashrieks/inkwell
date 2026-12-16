#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Str example() {
  u8 v = use_context(kDirectionContext);
  return v ? direction_name((Direction)(v - 1)) : Str();
}
