#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Calendar({.mode = CalendarMode::Single,
                                      .show_week_number = true,
                                      .iso_week = true,
                                      .today = Date{2026, 6, 8},
                                      .disabled = {.days_of_week = (1 << 0) | (1 << 6)}});
}
