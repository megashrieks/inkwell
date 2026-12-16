#include "ui/components/components.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// One include, five headers: card.h, badge.h, label.h, input.h and button.h.
Node* example() {
  return Card({.classes = "w-80"},
              CardHeader({}, CardTitle({}, "New note"),
                         CardAction({}, Badge({.variant = BadgeVariant::Secondary}, "Draft"))),
              CardContent({.classes = "grid gap-2"},
                          Label({.for_id = "note-title"}, "Title"),
                          Input({.placeholder = "Shopping list", .id = "note-title"})),
              CardFooter({.classes = "justify-end"}, Button({}, "Save")));
}