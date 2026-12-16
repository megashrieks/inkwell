#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Ghost}, icon("", icons::LogOut), "Leave list")),
              AlertDialogContent({.size = AlertDialogSize::Sm},
                   AlertDialogHeader({},
                                     AlertDialogMedia({.classes = "bg-destructive/10 text-destructive"},
                                                      icon("", icons::LogOut)),
                                     AlertDialogTitle({}, "Leave Groceries?"),
                                     AlertDialogDescription({},
                                          "You can come back only if someone invites you again.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Stay"),
                                     AlertDialogAction({.variant = ButtonVariant::Destructive},
                                          "Leave"))));
}
