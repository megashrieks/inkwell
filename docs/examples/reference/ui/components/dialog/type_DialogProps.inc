#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

static Node* shortcut(Str action, Str keys) {
  return div("flex justify-between", txt("", action), txt("text-muted-foreground", keys));
}

Node* example() {
  return Dialog({},
              DialogTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Shortcuts")),
              DialogContent({.classes = "sm:max-w-sm"},
                   DialogHeader({}, DialogTitle({}, "Keyboard shortcuts"),
                                DialogDescription({}, "These keys work on every page.")),
                   div("grid gap-2 text-sm",
                          shortcut("New note", "Ctrl+N"),
                          shortcut("Search notes", "Ctrl+K"),
                          shortcut("Close the note", "Ctrl+W")),
                   DialogFooter({}, DialogClose({}, Button({}, "Got it")))));
}
