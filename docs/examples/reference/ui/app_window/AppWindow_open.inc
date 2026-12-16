#include "ui/app_window.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(AppWindow& self, const platform::WindowDesc& desc) {
  return self.open(desc);
}
