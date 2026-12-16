#include "ui/components/button.h"
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Item({.variant = ItemVariant::Outline},
      ItemContent({}, ItemTitle({}, "Export bundle"),
                  ItemDescription({}, "JSON snapshot of 142 notes.")),
      ItemActions({},
          Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm},
                 icon("", icons::Download))
              ->aria("label", "Download"),
          Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Share")));
}

