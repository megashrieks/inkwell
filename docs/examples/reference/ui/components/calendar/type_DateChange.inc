#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  StateHandle<Array<Date>> days = use_state_with([] {
    Array<Date> start;
    start.push(Date{2026, 6, 9});
    start.push(Date{2026, 6, 17});
    return start;
  });
  return Calendar({
      .mode = CalendarMode::Multiple,
      .multiple = {.value = days.get().slice(),
                   .on_value_change = [days](DateChange change) {
                     days.update([&](Array<Date>& list) { change.apply(list); });
                   }},
      .today = Date{2026, 6, 8}});
}
