#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

CalendarListener<Date> example() { return [](Date day) { log_info("Day %u", day.day); }; }
