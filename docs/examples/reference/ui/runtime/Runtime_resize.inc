#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Runtime& self, V2 viewport) {
  return self.resize(viewport, 1.f);
}
