#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Theme& self) {
  return self.dark();
}
