#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({},
      Item({.size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-muted-foreground", icons::FileText)),
             ItemContent({}, ItemTitle({}, "All notes")),
             ItemActions({.classes = "text-xs text-muted-foreground"}, "128")),
      ItemSeparator(),
      Item({.size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-muted-foreground", icons::Star)),
             ItemContent({}, ItemTitle({}, "Starred")),
             ItemActions({.classes = "text-xs text-muted-foreground"}, "14")),
      ItemSeparator(),
      Item({.size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-muted-foreground", icons::Archive)),
             ItemContent({}, ItemTitle({}, "Archive")),
             ItemActions({.classes = "text-xs text-muted-foreground"}, "42")));
}

