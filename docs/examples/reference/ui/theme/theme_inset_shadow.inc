#include "ui/theme.h"

using namespace iw;
using namespace iw::ui;

auto example(const ThemeShadow** layers, u32* count) {
  return theme_inset_shadow("sm", layers, count);
}
