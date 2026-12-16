#include "ui/components/button_group.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const ButtonProps outline{.variant = ButtonVariant::Outline};
  const ButtonProps square{.variant = ButtonVariant::Outline, .size = ButtonSize::Icon};
  return div("flex items-start gap-6",
                ButtonGroup({},
                            Button(outline, "Archive"),
                            Button(outline, "Report"),
                            Button(outline, "Snooze")),
                ButtonGroup({.orientation = Orientation::Vertical},
                            Button(square, icon("", icons::Plus))->aria("label", "Zoom in"),
                            Button(square, icon("", icons::Minus))->aria("label", "Zoom out")));
}
