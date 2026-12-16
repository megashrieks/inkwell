#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex justify-center pt-4",
      DropdownMenu({},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Actions")),
          DropdownMenuContent({},
              DropdownMenuItem({.on_select = [](Event&) { log_info("Saved"); }}, "Save"),
              DropdownMenuItem({}, "Duplicate"),
              DropdownMenuSeparator({}),
              DropdownMenuItem({.destructive = true}, "Delete"))));
}
