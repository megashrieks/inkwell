#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self) {
  return self.load_images();
}
