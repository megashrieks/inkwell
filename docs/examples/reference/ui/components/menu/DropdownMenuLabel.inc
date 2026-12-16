#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto mentions = use_state(true);
  return div("flex justify-center pt-4",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Account")),
          DropdownMenuContent({.classes = "w-48"},
              DropdownMenuLabel({}, "Workspace"),
              DropdownMenuItem({}, "Settings"),
              DropdownMenuItem({}, "Members"),
              DropdownMenuSeparator({}),
              DropdownMenuLabel({.inset = true}, "Alerts"),
              DropdownMenuCheckboxItem({
                      .checked = mentions.get(),
                      .on_checked_change = [mentions](bool v) { mentions.set(v); }},
                  "Mentions"))));
}
