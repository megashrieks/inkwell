#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Selection& self) {
  return self.contains(1);
}
