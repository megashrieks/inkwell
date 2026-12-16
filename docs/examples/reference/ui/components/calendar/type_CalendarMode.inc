#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  StateHandle<Date> day = use_state(Date{2026, 6, 12});
  return Calendar({.mode = CalendarMode::Single,
                                      .single = {.value = day.get(),
                                                 .on_value_change = [day](Date d) { day.set(d); }},
                                      .today = Date{2026, 6, 8},
                                      .classes = "rounded-lg border"});
}
