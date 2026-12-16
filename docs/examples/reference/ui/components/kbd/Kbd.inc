#include "ui/components/button.h"
#include "ui/components/kbd.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col items-start gap-3",
      div("flex flex-wrap items-center gap-2",
             Kbd({}, "J"),
             Kbd({}, "Home"),
             Kbd({}, icon("", icons::Search)),
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm},
                    "Search", Kbd({}, "/"))),
      div("inline-flex items-center gap-2 rounded-md bg-foreground px-3 py-1.5 text-xs text-background",
             txt("", "Inside tooltip-content"),
             Kbd({}, "F1"))
          ->data("slot", "tooltip-content"));
}

