#include "ui/components/button.h"
#include "ui/components/menu.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-6",
      DropdownMenu({.default_open = true},
          DropdownMenuTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Tools")),
          DropdownMenuContent({.classes = "w-44", .align = overlay::AnchoredAlign::Start},
              DropdownMenuSub({},
                  DropdownMenuSubTrigger({}, icon("", icons::Share), "Send to"),
                  DropdownMenuSubContent({.classes = "w-40"},
                      DropdownMenuItem({}, icon("", icons::Mail), "Email"),
                      DropdownMenuItem({}, icon("", icons::Link), "Copy link"))),
              DropdownMenuItem({}, icon("", icons::Download), "Download"))));
}
