#include "ui/theme.h"

using namespace iw;
using namespace iw::ui;

auto example(f32* size_px, f32* line_height) {
  return theme_text_size("sm", size_px, line_height);
}
