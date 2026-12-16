#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Close Groceries")),
              AlertDialogContent({},
                   AlertDialogHeader({}, AlertDialogTitle({}, "Save your changes?"),
                                     AlertDialogDescription({},
                                          "You changed 3 items of Groceries since you last saved.")),
                   AlertDialogFooter({},
                                     AlertDialogAction({.variant = ButtonVariant::Ghost,
                                                                 .classes = "sm:me-auto"},
                                          "Don't save"),
                                     AlertDialogCancel({}, "Cancel"),
                                     AlertDialogAction({}, "Save"))));
}
