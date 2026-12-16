#include "ui/components/dialog.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Dialog({.default_open = true},
              DialogTrigger({},
                   Button({.variant = ButtonVariant::Ghost}, "What's new")),
              DialogContent({},
                   DialogHeader({}, DialogTitle({}, "New in version 2.4"),
                                DialogDescription({},
                                     "Lists can hold pictures now, and search finds the words in them.")),
                   DialogFooter({.show_close_button = true})));
}
