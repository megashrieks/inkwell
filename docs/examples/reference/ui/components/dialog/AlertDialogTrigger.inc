#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex items-center gap-2 text-sm",
                txt("text-muted-foreground", "Lost your changes?"),
                AlertDialog({},
                     AlertDialogTrigger({.classes = "rounded-xs font-medium underline underline-offset-4 "
                                                        "focus-visible:ring-2 focus-visible:ring-ring"},
                          "Restore yesterday's copy"),
                     AlertDialogContent({},
                          AlertDialogHeader({},
                                            AlertDialogTitle({},
                                                 "Restore yesterday's copy?"),
                                            AlertDialogDescription({},
                                                 "The list goes back to how it was on June 7, 2026 at 18:00.")),
                          AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                            AlertDialogAction({}, "Restore")))));
}
