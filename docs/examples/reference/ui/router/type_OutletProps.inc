#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const OutletProps& self, const OutletProps& arg0) {
  return self.operator==(arg0);
}
