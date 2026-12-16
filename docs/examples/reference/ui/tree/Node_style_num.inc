#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Node& self) {
  return self.style_num("--panel-a", 37.5f, Unit::Percent);
}
