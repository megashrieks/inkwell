#include "ui/components/toggle.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div("flex flex-wrap items-center gap-2",
                Toggle({.default_pressed = true}, icon("", icons::Bold), "Bold"),
                Toggle({.variant = ToggleVariant::Outline}, icon("", icons::Italic), "Italic"),
                Toggle({.default_pressed = true, .variant = ToggleVariant::Outline, .size = ToggleSize::Sm, .label = "Bookmark"},
                       icon("", icons::Bookmark)),
                Toggle({.disabled = true, .variant = ToggleVariant::Outline, .label = "Underline"},
                       icon("", icons::Underline)));
}
