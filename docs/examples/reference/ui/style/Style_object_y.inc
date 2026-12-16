#include "ui/style.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Style& self) {
  return self.object_y();
}
