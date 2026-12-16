#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const DateRange started{{2026, 6, 12}, {}};
  return calendar_add_to_range(Date{2026, 6, 15}, started, 1, 7, true);
}
