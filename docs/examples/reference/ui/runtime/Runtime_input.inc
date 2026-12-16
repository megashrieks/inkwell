#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Runtime& self, const platform::Event& e) {
  return self.input(e);
}
