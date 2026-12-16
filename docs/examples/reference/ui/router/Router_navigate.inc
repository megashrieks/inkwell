#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Router& self) {
  return self.navigate("Notes");
}
