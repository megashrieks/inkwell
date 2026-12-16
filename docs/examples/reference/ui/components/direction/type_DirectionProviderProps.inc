#include "ui/components/dialog.h"
#include "ui/components/direction.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return DirectionProvider({.direction = Direction::Rtl},
      div("", Dialog({},
                      DialogTrigger({},
                           Button({.variant = ButtonVariant::Outline}, "Sync")),
                      DialogContent({.classes = "sm:max-w-sm"},
                           DialogHeader({}, DialogTitle({}, "Sync is off"),
                                        DialogDescription({}, "Last synced on June 2, 2026")),
                           DialogFooter({},
                                        DialogClose({},
                                             Button({.variant = ButtonVariant::Outline}, "Later")),
                                        Button({}, "Turn on")))))
          ->attr("dir", "rtl"));
}
