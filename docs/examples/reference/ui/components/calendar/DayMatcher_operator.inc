#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr Date kHolidays[] = {{2026, 12, 25}, {2026, 12, 26}};

auto example() {
  const DayMatcher a{.dates = {kHolidays, 2}};
  const DayMatcher b{.dates = {kHolidays, 2}};
  return a == b;
}
