#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static Node* line(Str item, Str price) {
  return div("flex justify-between", txt("", item), txt("", price));
}

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Cart (2)")),
              SheetContent({},
                   SheetHeader({}, SheetTitle({}, "Cart"),
                               SheetDescription({}, "2 items, ready to order.")),
                   div("grid gap-2 px-4 text-sm", line("Notebook", "$12"), line("Pen, blue", "$3")),
                   SheetFooter({}, Button({}, "Check out, $15"),
                               SheetClose({},
                                    Button({.variant = ButtonVariant::Outline}, "Keep shopping")))));
}
