#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, icon("", icons::RefreshCw), "Sync")),
              SheetContent({.side = SideBottom},
                   SheetHeader({}, SheetTitle({}, "Sync"),
                               SheetDescription({},
                                    "Last synced on June 8, 2026 at 9:41. A note you change here reaches "
                                    "your other devices the next time both are online, so nothing is lost "
                                    "while one of them is off.")),
                   SheetFooter({.classes = "items-start"},
                               SheetClose({}, Button({}, "Sync now")))));
}
