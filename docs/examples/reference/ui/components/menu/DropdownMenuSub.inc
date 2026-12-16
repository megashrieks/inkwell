#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Move")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              DropdownMenuItem({}, "Pin to top"),
              DropdownMenuSub({},
                  DropdownMenuSubTrigger({}, "Folders"),
                  DropdownMenuSubContent({.classes = "w-40"},
                      DropdownMenuItem({}, "Inbox"),
                      DropdownMenuItem({}, "Projects"),
                      DropdownMenuItem({}, "Archive"))))));
}
