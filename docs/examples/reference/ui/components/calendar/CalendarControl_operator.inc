#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const CalendarControl<Date> a{.default_value = Date{2026, 6, 12}};
  const CalendarControl<Date> b{.default_value = Date{2026, 6, 12}};
  return a == b;
}
