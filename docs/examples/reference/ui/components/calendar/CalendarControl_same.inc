#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr Date kDays[] = {{2026, 6, 9}, {2026, 6, 17}};

auto example() {
  return CalendarControl<Slice<const Date>, DateChange>::same({kDays, 2}, {});
}
