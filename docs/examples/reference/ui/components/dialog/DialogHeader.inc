#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Dialog({},
              DialogTrigger({}, Button({}, icon("", icons::Bell), "Reminders")),
              DialogContent({},
                   DialogHeader({}, DialogTitle({}, "Turn on reminders?"),
                                DialogDescription({},
                                     "You get a note on the morning an item is due.")),
                   DialogFooter({},
                                DialogClose({},
                                     Button({.variant = ButtonVariant::Outline}, "Not now")),
                                DialogClose({}, Button({}, "Turn on")))));
}
