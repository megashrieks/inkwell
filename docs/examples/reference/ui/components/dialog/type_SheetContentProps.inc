#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, icon("", icons::Share2), "Share")),
              SheetContent({.side = SideBottom, .show_close_button = false},
                   SheetHeader({}, SheetTitle({}, "Share Groceries"),
                               SheetDescription({},
                                    "Anyone with the link can read the list.")),
                   div("flex gap-2 px-4 pb-4",
                          SheetClose({},
                               Button({}, icon("", icons::Link), "Copy link")),
                          SheetClose({},
                               Button({.variant = ButtonVariant::Outline}, icon("", icons::Mail),
                                      "Email")),
                          SheetClose({},
                               Button({.variant = ButtonVariant::Ghost}, "Cancel")))));
}
