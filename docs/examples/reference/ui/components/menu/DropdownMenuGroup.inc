#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "File")),
          DropdownMenuContent({.classes = "w-44"},
              DropdownMenuGroup({},
                  DropdownMenuItem({}, "New"),
                  DropdownMenuItem({}, "Open")),
              DropdownMenuSeparator({}),
              DropdownMenuGroup({},
                  DropdownMenuItem({}, "Export"),
                  DropdownMenuItem({}, "Print")))));
}
