#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Theme& self) {
  return self.set_mode(ThemeMode::System);
}
