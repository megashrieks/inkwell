#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Sign out")),
              AlertDialogContent({.size = AlertDialogSize::Sm},
                   AlertDialogHeader({}, AlertDialogTitle({}, "Sign out?"),
                                     AlertDialogDescription({},
                                          "Notes not yet synced stay on this device.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Stay"),
                                     AlertDialogAction({}, "Sign out"))));
}
