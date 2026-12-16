#include "ui/components/button.h"
#include "ui/components/menu.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Edit")),
          DropdownMenuContent({.classes = "w-48"},
              MenuItem({}, icon("", icons::Copy), "Copy"),
              MenuItem({.inset = true}, "Select all"),
              MenuItem({.disabled = true}, "Redo"),
              DropdownMenuSeparator({}),
              MenuItem({.destructive = true}, icon("", icons::Trash), "Delete"))));
}
