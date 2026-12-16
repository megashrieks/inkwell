#include "ui/components/button.h"
#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Format")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              DropdownMenuSub({},
                  DropdownMenuSubTrigger({}, "Turn into"),
                  DropdownMenuSubContent({.classes = "w-44", .side_offset = 2},
                      DropdownMenuItem({}, "Heading"),
                      DropdownMenuItem({}, "Bullet list"),
                      DropdownMenuItem({}, "Quote"))))));
}
