#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

decltype(auto) example(const ControllableSetter<bool>& self, bool v) {
  return self.operator()(v);
}
