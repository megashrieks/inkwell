#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

void example(Theme& self, Str saved_id) {
  // An id saved by another version may be gone (theme_find returns null): keep the current theme.
  if (const ThemeRow* row = theme_find(saved_id)) self.set_row(*row);
}
