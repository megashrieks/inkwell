#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Ui& self, Fn<void()> fn) {
  return self.set_interval(fn, 1.0);
}
