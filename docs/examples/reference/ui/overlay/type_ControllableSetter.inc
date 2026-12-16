#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

void example(ControllableSetter<bool> set_open, ControllableSetter<Str> set_value) {
  set_open(true);
  set_value("b");
}
