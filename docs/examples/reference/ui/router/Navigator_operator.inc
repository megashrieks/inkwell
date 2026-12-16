#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Navigator& self) {
  return self.operator()("Notes");
}
