#include "ui/components/input_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return InputGroup({},
      InputGroupTextarea({.placeholder = "Write a release note..."}),
      InputGroupAddon({.align = InputGroupAlign::BlockStart, .classes = "border-b"},
                      InputGroupText({}, "Release notes")),
      InputGroupAddon({.align = InputGroupAlign::BlockEnd, .classes = "justify-between border-t"},
                      InputGroupText({}, "0 / 280"),
                      InputGroupButton({.variant = ButtonVariant::Default,
                                            .size = InputGroupButtonSize::Xs},
                                       icon("", icons::Send), "Post")));
}

