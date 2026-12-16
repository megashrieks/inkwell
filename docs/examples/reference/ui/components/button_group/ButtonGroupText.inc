#include "ui/components/button_group.h"
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return ButtonGroup({.classes = "w-72"},
                     ButtonGroupText({}, "https://"),
                     Input({.placeholder = "example.com"})->aria("label", "Website"));
}
