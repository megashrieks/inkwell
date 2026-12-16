#include "ui/components/input_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-3",
      InputGroup({},
                 InputGroupInput({.placeholder = "0.00", .type = "number"}),
                 InputGroupAddon({.align = InputGroupAlign::InlineStart},
                                 InputGroupText({}, "$")),
                 InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                                 InputGroupText({}, "USD"))),
      InputGroup({},
                 InputGroupInput({.placeholder = "team-notes"}),
                 InputGroupAddon({.align = InputGroupAlign::InlineStart},
                                 InputGroupText({}, icon("", icons::Link), "https://"))));
}

