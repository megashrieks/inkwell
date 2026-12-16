#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Event& self) {
  return self.stop_propagation();
}
