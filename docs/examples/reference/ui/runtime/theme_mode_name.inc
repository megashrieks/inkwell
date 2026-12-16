#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

auto example(const Theme& theme) {
  return theme_mode_name(theme.mode());  // "system", "light" or "dark"
}
