#pragma once
// Toggle Group page: the component guide's toggle-group-demo, -outline, -single, -sm, -lg, -disabled and
// -spacing, and a vertical group (the reference docs' toggle-group-vertical: up and down move).
#include "example.h"

namespace gallery {

// The bold, italic and underline (strikethrough in the component's examples) items.
inline Node* format_items() {
  return fragment(
      ToggleGroupItem({.value = "bold", .label = "Toggle bold"}, icon("h-4 w-4", icons::Bold)),
      ToggleGroupItem({.value = "italic", .label = "Toggle italic"}, icon("h-4 w-4", icons::Italic)),
      ToggleGroupItem({.value = "strikethrough", .label = "Toggle strikethrough"},
                      icon("h-4 w-4", icons::Underline)));
}

// toggle-group-demo
inline Node* ToggleGroupDemo() {
  return ToggleGroup({.multiple = true, .label = "Text formatting"}, format_items());
}

inline Node* ToggleGroupOutline() {
  return ToggleGroup({.multiple = true, .variant = ToggleVariant::Outline}, format_items());
}

inline Node* ToggleGroupSingle() { return ToggleGroup({}, format_items()); }

inline Node* ToggleGroupSm() { return ToggleGroup({.size = ToggleSize::Sm}, format_items()); }

inline Node* ToggleGroupLg() {
  return ToggleGroup({.multiple = true, .size = ToggleSize::Lg}, format_items());
}

inline Node* ToggleGroupDisabled() {
  return ToggleGroup({.multiple = true, .disabled = true}, format_items());
}

// toggle-group-spacing: separate outlined items whose icons fill while on.
inline Node* ToggleGroupSpacing() {
  return ToggleGroup({.multiple = true, .variant = ToggleVariant::Outline, .size = ToggleSize::Sm, .spacing = 2},
                     ToggleGroupItem({.value = "star",
                                      .label = "Toggle star",
                                      .classes = "data-[state=on]:bg-transparent data-[state=on]:text-foreground "
                                                 "data-[state=on]:border-input data-[state=on]:hover:bg-accent "
                                                 "data-[state=on]:hover:text-foreground "
                                                 "data-[state=on]:*:[svg]:fill-yellow-500 "
                                                 "data-[state=on]:*:[svg]:stroke-yellow-500"},
                                     icon("", icons::Star), "Star"),
                     ToggleGroupItem({.value = "heart",
                                      .label = "Toggle heart",
                                      .classes = "data-[state=on]:bg-transparent data-[state=on]:text-foreground "
                                                 "data-[state=on]:border-input data-[state=on]:hover:bg-accent "
                                                 "data-[state=on]:hover:text-foreground "
                                                 "data-[state=on]:*:[svg]:fill-red-500 "
                                                 "data-[state=on]:*:[svg]:stroke-red-500"},
                                     icon("", icons::Heart), "Heart"),
                     ToggleGroupItem({.value = "bookmark",
                                      .label = "Toggle bookmark",
                                      .classes = "data-[state=on]:bg-transparent data-[state=on]:text-foreground "
                                                 "data-[state=on]:border-input data-[state=on]:hover:bg-accent "
                                                 "data-[state=on]:hover:text-foreground "
                                                 "data-[state=on]:*:[svg]:fill-blue-500 "
                                                 "data-[state=on]:*:[svg]:stroke-blue-500"},
                                     icon("", icons::Bookmark), "Bookmark"));
}

// A vertical group (flex-col: reference's classes lay the items in a row), bold and italic on.
inline Node* ToggleGroupVertical() {
  return ToggleGroup({.multiple = true,
                      .default_value = "bold italic",
                      .orientation = Orientation::Vertical,
                      .spacing = 1,
                      .classes = "flex-col"},
                     ToggleGroupItem({.value = "bold", .label = "Toggle bold"}, icon("", icons::Bold)),
                     ToggleGroupItem({.value = "italic", .label = "Toggle italic"}, icon("", icons::Italic)),
                     ToggleGroupItem({.value = "underline", .label = "Toggle underline"},
                                     icon("", icons::Underline)));
}

inline Node* ToggleGroupExamples() {
  return div(kExampleList, example("Demo", component(ToggleGroupDemo)), example("Outline", component(ToggleGroupOutline)),
                example("Single", component(ToggleGroupSingle)), example("Small", component(ToggleGroupSm)),
                example("Large", component(ToggleGroupLg)), example("Disabled", component(ToggleGroupDisabled)),
                example("Spacing", component(ToggleGroupSpacing)),
                example("Vertical", component(ToggleGroupVertical)));
}

}  // namespace gallery
