#include "ui/components/direction.h"
#include "ui/components/popover.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* HelpButton() {
  Side side = use_direction() == Direction::Rtl ? SideLeft : SideRight;
  return Popover({},
              PopoverTrigger({}, Button({.variant = ButtonVariant::Outline}, "Help")),
              PopoverContent({.classes = "w-56 text-sm", .side = side},
                   "A copy of every note is saved each night at 2:00"));
}

Node* example() {
  return DirectionProvider({.direction = Direction::Rtl},
                           div("flex items-center gap-2 py-10", txt("font-medium", "Backups"), component(HelpButton))
                               ->attr("dir", "rtl"));
}
