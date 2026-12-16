#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Navigator& self, const Route& r) {
  return self.operator()(r);
}
