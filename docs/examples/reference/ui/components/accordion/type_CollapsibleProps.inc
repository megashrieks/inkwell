#include "ui/components/accordion.h"
#include "ui/components/button.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Collapsible({.default_open = true},
      CollapsibleTrigger({},
          Button({.variant = ButtonVariant::Outline}, "Details")),
      CollapsibleContent({.classes = "pt-2 text-sm"}, "Three drafts, saved today."));
}
