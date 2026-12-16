#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, V2 from, V2 by) {
  return self.drag_at(from, by);
}
