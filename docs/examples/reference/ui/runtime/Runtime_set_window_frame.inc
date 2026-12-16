#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Runtime& self, const platform::WindowFrame& f) {
  return self.set_window_frame(f);
}
