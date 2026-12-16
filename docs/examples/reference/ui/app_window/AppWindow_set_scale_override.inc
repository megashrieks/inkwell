#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self) {
  return self.set_scale_override(1.f);
}
