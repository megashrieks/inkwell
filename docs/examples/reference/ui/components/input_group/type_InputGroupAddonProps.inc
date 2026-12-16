#include "ui/components/input_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-3",
      InputGroup({},
                 InputGroupInput({.placeholder = "workspace"}),
                 InputGroupAddon({.align = InputGroupAlign::InlineStart},
                                 icon("", icons::Globe)),
                 InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                                 InputGroupText({}, ".example.com"))),
      InputGroup({},
                 InputGroupInput({.placeholder = "Write a quick note..."}),
                 InputGroupAddon({.align = InputGroupAlign::BlockStart, .classes = "border-b"},
                                 InputGroupText({}, "Quick reply")),
                 InputGroupAddon({.align = InputGroupAlign::BlockEnd, .classes = "border-t"},
                                 InputGroupText({}, "Press Enter to send"))));
}

