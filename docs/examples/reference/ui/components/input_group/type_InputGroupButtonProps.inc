#include "ui/components/input_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-3",
      InputGroup({},
                 InputGroupInput({.default_value = "https://inkwell.example/doc"}),
                 InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                                 InputGroupButton({.size = InputGroupButtonSize::Xs},
                                                  icon("", icons::Copy), "Copy"))),
      InputGroup({},
                 InputGroupInput({.placeholder = "Filter messages..."}),
                 InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                                 InputGroupButton({.size = InputGroupButtonSize::IconXs,
                                                       .label = "Clear filter"},
                                                  icon("", icons::X)),
                                 InputGroupButton({.variant = ButtonVariant::Default,
                                                       .size = InputGroupButtonSize::Sm},
                                                  "Go"))));
}

