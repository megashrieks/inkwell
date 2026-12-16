#include "ui/components/form.h"
#include "ui/components/label.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-3",
      div("flex items-center gap-2",
             Switch({.default_checked = true, .size = SwitchSize::Default, .id = "sw-default"}),
             Label({.for_id = "sw-default"}, "Default (32 x 18 px)")),
      div("flex items-center gap-2",
             Switch({.default_checked = true, .size = SwitchSize::Sm, .id = "sw-sm"}),
             Label({.for_id = "sw-sm"}, "Small (24 x 14 px)")));
}
