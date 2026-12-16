#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

decltype(auto) example(const Controlled<bool>& self, const Controlled<bool>& o) {
  return self.operator==(o);
}
