#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Screen& self, V2 p) {
  return self.hit_area(p);
}
