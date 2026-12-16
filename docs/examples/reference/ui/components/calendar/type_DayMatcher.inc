#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const DayMatcher weekends{.days_of_week = (1 << 0) | (1 << 6)};
  return day_matches(weekends, Date{2026, 6, 13});
}
