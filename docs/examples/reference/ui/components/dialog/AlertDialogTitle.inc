#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Destructive}, "Delete account")),
              AlertDialogContent({},
                   AlertDialogHeader({},
                                     AlertDialogTitle({.classes = "text-destructive"},
                                          "Delete your account?"),
                                     AlertDialogDescription({},
                                          "Your 14 lists and every note in them are deleted for good.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                     AlertDialogAction({.variant = ButtonVariant::Destructive},
                                          "Delete account"))));
}
