#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Calendar({.mode = CalendarMode::Range,
                                      .range = {.default_value = {{2026, 6, 26}, {2026, 7, 3}}},
                                      .number_of_months = 2,
                                      .today = Date{2026, 6, 8}});
}
