#pragma once
#include "example.h"

namespace gallery {

inline Node* CalendarPresets(const Date& today) {
  auto date = use_state(today);
  auto month = use_state(today);
  auto preset = [&](Str label, i32 offset) {
    return Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm,
                       .on_click = [=] { Date d = add_days(today, offset); date.set(d); month.set(d); }}, label);
  };
  return div("flex flex-col items-start gap-3",
                Calendar({.mode = CalendarMode::Single,
                              .single = {.value = date.get(), .on_value_change = [date](Date d) { date.set(d); }},
                              .month = month.get(),
                              .on_month_change = [month](Date d) { month.set(d); }, .today = today}),
                div("flex flex-wrap gap-2", preset("Today", 0), preset("Tomorrow", 1), preset("In a week", 7)));
}

inline Node* calendar_examples(Date today) {
  auto sample = [&](Str title, CalendarProps props) {
    props.today = today;
    return example(title, Calendar(props));
  };
  return div(kExampleList,
      sample("Basic", {.mode = CalendarMode::Single, .single = {.default_value = today}}),
      sample("Range", {.mode = CalendarMode::Range, .range = {.default_value = {today, add_days(today, 5)}}, .number_of_months = 2}),
      sample("Month and year selector", {.mode = CalendarMode::Single, .caption_layout = CaptionLayout::Dropdown}),
      example("Presets", component(CalendarPresets, today)),
      example("Date and time", div("flex flex-col items-start gap-2",
          Calendar({.mode = CalendarMode::Single, .single = {.default_value = today}, .today = today}),
          Label({.for_id = "calendar-time"}, "Time (24 hour)"),
          Input({.classes = "w-24", .placeholder = "HH:MM", .id = "calendar-time", .default_value = "09:30", .max_length = 5}))),
      sample("Booked dates", {.mode = CalendarMode::Multiple, .disabled = {.range = {add_days(today, 1), add_days(today, 4)}}}),
      sample("Custom cell size", {.mode = CalendarMode::Single, .classes = "[--cell-size:2.75rem]"}),
      sample("Week numbers", {.mode = CalendarMode::Single, .show_week_number = true, .iso_week = true}),
      sample("Right to left", {.mode = CalendarMode::Single, .dir = "rtl"}));
}
inline Node* CalendarExamples() { return calendar_examples(date_today()); }

}  // namespace gallery
