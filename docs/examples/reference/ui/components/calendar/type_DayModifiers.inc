#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Calendar({
      .mode = CalendarMode::Single,
      .today = Date{2026, 6, 8},
      .day_content = [](Date d, const DayModifiers& m) -> Node* {
        if (m.outside) return nullptr;
        if (weekday(d) == 0 || weekday(d) == 6) return el(Tag::Span, "", "$120");
        return el(Tag::Span, "", "$100");
      },
      .classes = "[--cell-size:2.75rem]"});
}
