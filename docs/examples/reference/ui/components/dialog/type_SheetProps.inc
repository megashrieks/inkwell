#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static Node* fact(Str name, Str value) {
  return div("flex justify-between", txt("text-muted-foreground", name), txt("", value));
}

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Details")),
              SheetContent({},
                   SheetHeader({}, SheetTitle({}, "Groceries"),
                               SheetDescription({}, "A list in Home.")),
                   div("grid gap-3 px-4 text-sm",
                          fact("Created", "June 2, 2026"),
                          fact("Changed", "June 8, 2026"),
                          fact("Items", "12")),
                   SheetFooter({}, SheetClose({}, Button({}, "Done")))));
}
