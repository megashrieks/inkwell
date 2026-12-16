#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Sheet({.modal = false},
              div("flex items-center gap-3",
                     SheetTrigger({},
                          Button({.variant = ButtonVariant::Outline}, icon("", icons::CircleHelp),
                                 "Help")),
                     txt("text-sm text-muted-foreground", "The page stays usable.")),
              SheetContent({.show_close_button = false},
                   SheetHeader({}, SheetTitle({}, "Help"),
                               SheetDescription({}, "Short answers about lists.")),
                   div("grid gap-3 px-4 text-sm",
                          txt("", "Press Ctrl+N for a new note."),
                          txt("", "Drag a note to change its place in the list.")),
                   SheetClose({.classes = "mx-4 self-start rounded-xs text-sm underline "
                                                    "underline-offset-4 focus-visible:ring-2 "
                                                    "focus-visible:ring-ring"},
                        "Hide help")));
}
