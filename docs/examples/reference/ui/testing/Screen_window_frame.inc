#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(Screen& self, const platform::WindowFrame& f) {
  return self.window_frame(f);
}
