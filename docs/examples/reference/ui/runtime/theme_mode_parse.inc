#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

void example(Theme& theme, Str saved) {
  ThemeMode mode = ThemeMode::System;
  if (theme_mode_parse(saved, &mode)) theme.set_mode(mode);  // "Dark" or "blue" keep the current mode
}
