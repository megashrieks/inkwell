#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const DateRange stay{{2026, 6, 12}, {2026, 6, 15}};
  return range_includes(stay, Date{2026, 6, 15});
}
