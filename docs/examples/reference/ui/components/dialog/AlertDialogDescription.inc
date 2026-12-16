#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, icon("", icons::Trash2), "Move to trash")),
              AlertDialogContent({},
                   AlertDialogHeader({},
                                     AlertDialogTitle({}, "Move this list to the trash?"),
                                     AlertDialogDescription({},
                                          txt("font-medium text-foreground", "Groceries"),
                                          ", with its 12 items, stays there for 30 days.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                     AlertDialogAction({}, "Move"))));
}
