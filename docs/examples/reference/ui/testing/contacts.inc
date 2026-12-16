#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;

void example(testing::Screen& screen) {
  screen.touch_down(1, {12, 14});
  screen.touch_move(1, {12, 20});
  screen.touch_down(2, {24, 20});
  screen.touch_cancel(2, {24, 20});
  screen.touch_up(1, {12, 20});
}
