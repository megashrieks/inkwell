#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static Node* place(IconId id, Str label) {
  return SheetClose({},
              Button({.variant = ButtonVariant::Ghost, .classes = "justify-start"},
                     icon("", id), label));
}

Node* example() {
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Icon},
                          icon("", icons::Menu), el(Tag::Span, "sr-only", "Menu"))),
              SheetContent({.side = SideLeft},
                   SheetHeader({}, SheetTitle({}, "Notes"),
                               SheetDescription({}, "Go to a part of the app.")),
                   div("grid gap-1 px-2",
                          place(icons::Inbox, "All notes"),
                          place(icons::Star, "Starred"),
                          place(icons::Trash2, "Trash"))));
}
