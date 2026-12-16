#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  StateHandle<int> unread = use_state(3);
  return Sheet({},
              SheetTrigger({},
                   Button({.variant = ButtonVariant::Outline}, "Notifications")),
              SheetContent({},
                   div("flex items-center justify-between ps-4 pe-12 pt-4",
                          SheetTitle({.classes = "text-lg"}, "Notifications"),
                          Button({.variant = ButtonVariant::Link,
                                  .size = ButtonSize::Sm,
                                  .disabled = unread.get() == 0,
                                  .on_click = [unread] { unread.set(0); }},
                                 "Mark all read")),
                   txt("px-4 text-sm text-muted-foreground", fmt("Unread: %d", unread.get()))));
}
