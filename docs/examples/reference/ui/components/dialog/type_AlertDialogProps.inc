#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Destructive}, "Delete list")),
              AlertDialogContent({},
                   AlertDialogHeader({}, AlertDialogTitle({}, "Delete this list?"),
                                     AlertDialogDescription({},
                                          "Its 12 items go with it. You cannot undo this.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                     AlertDialogAction({}, "Delete"))));
}
