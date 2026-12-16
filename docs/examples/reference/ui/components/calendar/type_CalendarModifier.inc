#include "ui/components/calendar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static constexpr Date kBooked[] = {{2026, 6, 16}, {2026, 6, 17}, {2026, 6, 18}};
static const CalendarModifier kBookedLook[] = {
    {.name = "booked", .match = {.dates = {kBooked, 3}}, .classes = "[&>button]:line-through opacity-100"}};

auto example() {
  return Calendar({.mode = CalendarMode::Single,
                                      .today = Date{2026, 6, 8},
                                      .disabled = {.dates = {kBooked, 3}},
                                      .modifiers = {kBookedLook, 1}});
}
