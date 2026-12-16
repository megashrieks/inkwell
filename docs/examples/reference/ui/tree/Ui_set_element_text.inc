#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Ui& self, Element* el) {
  return self.set_element_text(el, "Notes");
}
