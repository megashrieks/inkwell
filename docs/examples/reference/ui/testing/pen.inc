#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;

void example(testing::Screen& screen) {
  const platform::PointerInfo pen{.id = 4, .type = platform::PointerType::Pen, .pressure = 0.6f};
  screen.pointer_input(platform::EventKind::MouseDown, {30, 20}, pen);
  screen.pointer_input(platform::EventKind::MouseUp, {30, 20}, pen);
}
