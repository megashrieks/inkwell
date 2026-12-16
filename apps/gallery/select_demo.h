#pragma once
#include "example.h"
#include "ui/components/select.h"

namespace gallery {
inline Node* SelectExamples() {
  using namespace iw::ui::components;
  static constexpr NativeSelectOption fruits[] = {
      {"apple", "Apple", "Orchard"}, {"pear", "Pear", "Orchard"}, {"plum", "Plum", "Orchard", true},
      {"banana", "Banana", "Tropical"}, {"mango", "Mango", "Tropical"}, {"papaya", "Papaya", "Tropical"}};
  static constexpr NativeSelectOption sort_options[] = {
      {"recent", "Recently updated"}, {"name", "Name (A-Z)"}, {"size", "Largest first"}};
  static constexpr NativeSelectOption status_options[] = {
      {.value = "todo", .label = "To Do", .icon = icons::Circle},
      {.value = "progress", .label = "In Progress", .icon = icons::Clock},
      {.value = "done", .label = "Done", .icon = icons::CircleCheck},
      {.value = "blocked", .label = "Blocked", .icon = icons::CircleAlert}};
  static constexpr NativeSelectOption align_options[] = {
      {.value = "left", .label = "Align Left", .icon = icons::AlignLeft},
      {.value = "center", .label = "Align Center", .icon = icons::AlignCenter},
      {.value = "right", .label = "Align Right", .icon = icons::AlignRight}};
  auto picked = use_state_with([] { return String("mango"); });
  auto missing = use_state(true);
  auto sort_by = use_state_with([] { return String("recent"); });
  auto status = use_state_with([] { return String("progress"); });
  auto align = use_state_with([] { return String("left"); });
  return div(
      kExampleList,
      example("Default",
          div("flex flex-wrap items-center gap-4",
                 Select({.options = {fruits, IW_COUNT(fruits)}, .name = "fruit", .label = "Fruit",
                             .placeholder = "Select a fruit"}),
                 Select({.options = {fruits, IW_COUNT(fruits)}, .value = picked.get().str(),
                             .label = "Anchored fruit", .on_value_change = [picked](Str v) { picked.set(String(v)); },
                             .content = {.position = SelectPosition::Anchored}}),
                 Select({.options = {fruits, IW_COUNT(fruits)}, .default_value = "apple", .disabled = true,
                             .label = "Unavailable fruit"}),
                 Select({.options = {fruits, IW_COUNT(fruits)}, .required = true, .invalid = missing.get(),
                             .label = "Required fruit", .placeholder = "Choose a required fruit",
                             .on_value_change = [missing](Str v) { missing.set(v.empty()); }}))),
      example("Inline",
          div("flex flex-wrap items-center gap-1.5 text-sm text-muted-foreground", "Sort by",
                 Select({.options = {sort_options, IW_COUNT(sort_options)},
                             .value = sort_by.get().str(),
                             .label = "Sort order",
                             .on_value_change = [sort_by](Str v) { sort_by.set(String(v)); },
                             .content = {.position = SelectPosition::Anchored},
                             .variant = SelectVariant::Inline}))),
      example("With icons",
          Select({.options = {status_options, IW_COUNT(status_options)},
                      .value = status.get().str(),
                      .label = "Task status",
                      .on_value_change = [status](Str v) { status.set(String(v)); },
                      .content = {.position = SelectPosition::Anchored}})),
      example("Icon-only trigger",
          div("flex items-center gap-3",
                 Select({.options = {align_options, IW_COUNT(align_options)},
                             .value = align.get().str(),
                             .label = "Text alignment",
                             .on_value_change = [align](Str v) { align.set(String(v)); },
                             .content = {.position = SelectPosition::Anchored},
                             .variant = SelectVariant::Icon,
                             .trigger_icon = icons::AlignLeft}),
                 el(Tag::Span, "text-xs text-muted-foreground", align.get().str()))));
}
}  // namespace gallery
