#include "ui/components/theme_picker.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

struct Settings {
  const char* theme_id = "inkwell";
  ThemeMode mode = ThemeMode::System;
};

ThemePickerProps example(Settings* s) {
  // Save the id ("graphite-lime") and the mode; load them with theme_find and theme_mode_parse.
  return {.on_value_change = [s](const ThemeRow& r) { s->theme_id = r.id; },
          .on_mode_change = [s](ThemeMode mode) { s->mode = mode; }};
}
