#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Close draft")),
              AlertDialogContent({},
                   AlertDialogHeader({}, AlertDialogTitle({}, "Discard this draft?"),
                                     AlertDialogDescription({},
                                          "The words you wrote since 9:41 are lost.")),
                   AlertDialogFooter({},
                                     AlertDialogCancel({.variant = ButtonVariant::Default},
                                          "Keep editing"),
                                     AlertDialogAction({.variant = ButtonVariant::Destructive},
                                          "Discard"))));
}
