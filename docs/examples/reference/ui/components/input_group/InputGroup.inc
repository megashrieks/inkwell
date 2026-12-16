#include "ui/components/input_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-3",
      InputGroup({},
                 InputGroupInput({.placeholder = "Search notes...", .type = "search"}),
                 InputGroupAddon({}, icon("", icons::Search)),
                 InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                                 InputGroupText({}, "12 results"))),
      InputGroup({},
                 InputGroupInput({.default_value = "99999", .invalid = true}),
                 InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                                 InputGroupText({}, "port"))),
      InputGroup({},
                 InputGroupInput({.default_value = "readonly-token", .disabled = true}),
                 InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                                 icon("", icons::Lock), InputGroupText({}, "Locked")))
          ->data("disabled", "true"));
}

