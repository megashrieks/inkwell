#include "ui/components/badge.h"
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Item({.variant = ItemVariant::Outline},
      ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::Settings)),
      ItemContent({},
                  ItemTitle({}, "Workspace sync",
                            Badge({.variant = BadgeVariant::Secondary}, "Beta")),
                  ItemDescription({}, "Mirrors local folders across devices.")));
}

