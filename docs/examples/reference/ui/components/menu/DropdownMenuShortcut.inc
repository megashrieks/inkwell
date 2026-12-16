#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Commands")),
          DropdownMenuContent({.classes = "w-48"},
              DropdownMenuItem({}, "Save", DropdownMenuShortcut({}, "Ctrl+S")),
              DropdownMenuItem({}, "Find", DropdownMenuShortcut({}, "Ctrl+F")),
              DropdownMenuItem({}, "Print", DropdownMenuShortcut({}, "Ctrl+P")))));
}
