#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  StateHandle<int> notes = use_state(4);
  return div("flex items-center gap-4",
                AlertDialog({},
                     AlertDialogTrigger({},
                          Button({.variant = ButtonVariant::Outline, .disabled = notes.get() == 0},
                                 icon("", icons::Trash2), "Empty trash")),
                     AlertDialogContent({},
                          AlertDialogHeader({}, AlertDialogTitle({}, "Empty the trash?"),
                                            AlertDialogDescription({},
                                                 fmt("Its %d notes are deleted for good.", notes.get()))),
                          AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                            AlertDialogAction({
                                                     .variant = ButtonVariant::Destructive,
                                                     .on_click = [notes](Event&) { notes.set(0); }},
                                                 "Empty trash")))),
                txt("text-sm text-muted-foreground", fmt("Notes in the trash: %d", notes.get())));
}
