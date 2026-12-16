#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Node& self, platform::HitArea a) {
  return self.window_area(a);
}
