#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  constexpr Str kLook = "rounded-lg border";
  const CalendarProps a{.mode = CalendarMode::Single, .classes = kLook};
  const CalendarProps b{.mode = CalendarMode::Single, .classes = kLook};
  return a == b;
}
