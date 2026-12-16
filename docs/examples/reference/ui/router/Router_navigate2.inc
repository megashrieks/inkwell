#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Router& self, const Route& r) {
  return self.navigate(r);
}
