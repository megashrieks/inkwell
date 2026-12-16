#include "ui/components/button.h"
#include "ui/components/item.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "gap-2"},
      Item({},
           ItemContent({}, ItemTitle({}, "Default variant"),
                       ItemDescription({}, "Unbordered row with a transparent leading rule.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Open"))),
      Item({.variant = ItemVariant::Outline},
           ItemContent({}, ItemTitle({}, "Outline variant"),
                       ItemDescription({}, "Bordered row accented with a 2 px primary leading rule.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Open"))),
      Item({.variant = ItemVariant::Muted},
           ItemContent({}, ItemTitle({}, "Muted variant"),
                       ItemDescription({}, "Subdued fill for secondary or archived entries.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Open"))));
}

