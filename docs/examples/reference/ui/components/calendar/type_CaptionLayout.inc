#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Calendar({.mode = CalendarMode::Single,
                                      .start_month = Date{2020, 1, 1},
                                      .end_month = Date{2030, 12, 1},
                                      .caption_layout = CaptionLayout::Dropdown,
                                      .today = Date{2026, 6, 8}});
}
