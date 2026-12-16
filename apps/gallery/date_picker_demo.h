#pragma once
#include "example.h"
#include "ui/components/date_picker.h"
#include "ui/components/label.h"

namespace gallery {

inline Node* DatePickerExamples() {
  constexpr Date today{2025, 6, 12};
  return div(kExampleList,
                example("Single", DatePicker({.today = today})),
                example("Range", DatePicker({
                    .variant = DatePickerVariant::Range,
                    .range = {.default_value = {today, add_days(today, 5)}}, .today = today})),
                example("With presets", DatePicker({
                    .variant = DatePickerVariant::Presets, .today = today, .placeholder = "Choose a due date"})),
                example("Date of birth", DatePicker({
                    .variant = DatePickerVariant::DateOfBirth, .today = today, .placeholder = "Choose a birth date"})),
                example("With input", div("flex flex-col gap-3",
                    Label({.for_id = "gallery-due-date"}, "Due date"),
                    DatePicker({
                        .variant = DatePickerVariant::Input, .single = {.default_value = today}, .today = today,
                        .disabled = {.days_of_week = 0b1000001}, .id = "gallery-due-date"}))));
}

inline Node* DatePickerPage() {
  return page(section("Date Picker", "Choose a date or a range from a pop-up calendar.", component(DatePickerExamples)));
}

}  // namespace gallery
