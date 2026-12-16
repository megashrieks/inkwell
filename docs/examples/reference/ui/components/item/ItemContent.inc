#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Item({.variant = ItemVariant::Outline},
      ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::Archive)),
      ItemContent({}, ItemTitle({}, "Release 2.4 archive"),
                  ItemDescription({}, "Build artifacts and checksums.")),
      ItemContent({.classes = "items-end"}, ItemTitle({}, "48.2 MB"),
                  ItemDescription({}, "Jun 8")));
}

