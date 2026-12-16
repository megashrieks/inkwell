#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const Theme& self) {
  // The id a settings file keeps: "inkwell" until set_row, "blue" after set_row(*theme_find("blue")).
  return self.row().id;
}
