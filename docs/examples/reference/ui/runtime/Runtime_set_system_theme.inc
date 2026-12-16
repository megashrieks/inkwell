#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Runtime& self, const platform::SystemTheme& theme) {
  return self.set_system_theme(theme);
}
