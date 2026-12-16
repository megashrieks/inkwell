#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Secondary}, "Check for updates")),
              SheetContent({.side = SideTop, .show_close_button = false},
                   SheetHeader({.classes = "items-center text-center"},
                               SheetTitle({}, "Version 2.4 is ready"),
                               SheetDescription({},
                                    "Restart the app to use it. Your notes stay as they are.")),
                   div("flex justify-center gap-2 pb-4",
                          SheetClose({},
                               Button({.variant = ButtonVariant::Outline}, "Later")),
                          SheetClose({}, Button({}, "Restart now")))));
}
