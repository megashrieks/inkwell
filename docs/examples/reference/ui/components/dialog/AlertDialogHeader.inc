#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return AlertDialog({},
              AlertDialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Turn off backups")),
              AlertDialogContent({},
                   AlertDialogHeader({},
                                     AlertDialogMedia({}, icon("", icons::TriangleAlert)),
                                     AlertDialogTitle({}, "Turn off backups?"),
                                     AlertDialogDescription({},
                                          "Changes you make from now on are kept only on this device.")),
                   AlertDialogFooter({}, AlertDialogCancel({}, "Keep them on"),
                                     AlertDialogAction({}, "Turn off"))));
}
