#include "ui/dom.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Event& self) {
  return self.prevent_default();
}
