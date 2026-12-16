#include "ui/components/toggle_group.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex flex-wrap items-center gap-4",
                ToggleGroup({.multiple = true,
                                      .default_value = "bold italic",
                                      .variant = ToggleVariant::Outline,
                                      .label = "Text style"},
                     ToggleGroupItem({.value = "bold", .label = "Bold"},
                          icon("", icons::Bold)),
                     ToggleGroupItem({.value = "italic", .label = "Italic"},
                          icon("", icons::Italic)),
                     ToggleGroupItem({.value = "underline", .label = "Underline"},
                          icon("", icons::Underline))),
                ToggleGroup({.default_value = "star",
                                      .variant = ToggleVariant::Outline,
                                      .size = ToggleSize::Sm,
                                      .spacing = 2,
                                      .label = "Reaction"},
                     ToggleGroupItem({.value = "star", .label = "Star"},
                          icon("", icons::Star), "Star"),
                     ToggleGroupItem({.value = "heart", .label = "Heart"},
                          icon("", icons::Heart), "Heart"),
                     ToggleGroupItem({.value = "save", .disabled = true, .label = "Save"},
                          icon("", icons::Bookmark), "Save")));
}
