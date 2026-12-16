#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Ui& self) {
  return self.needs_render();
}
