#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, Element* el, platform::MouseButton button) {
  return self.press(el, button);
}
