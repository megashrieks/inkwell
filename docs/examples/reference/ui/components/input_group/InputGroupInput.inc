#include "ui/components/input_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return InputGroup({},
      InputGroupInput({.placeholder = "Find in files...", .type = "search", .id = "find-in-files"}),
      InputGroupAddon({}, icon("", icons::Search)),
      InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                      InputGroupText({}, "0 / 0")));
}

