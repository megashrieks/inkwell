#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

u32 example(const Theme& self, const ThemeRow& row) {
  // A theme list's swatch shows the row's mode as the window would: under Graphite Lime (dark only)
  // in Light mode, Blue's background is its light row's, 0xFAFAFA.
  return theme_palette(self.dark(row) ? row.dark : row.light)[0];
}