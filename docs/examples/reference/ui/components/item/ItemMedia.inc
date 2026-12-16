#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "gap-2"},
      Item({.variant = ItemVariant::Outline},
           ItemMedia({}, icon("size-5 text-primary", icons::Bell)),
           ItemContent({}, ItemTitle({}, "Default media"),
                       ItemDescription({}, "Unboxed leading slot that inherits text color."))),
      Item({.variant = ItemVariant::Outline},
           ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::Folder)),
           ItemContent({}, ItemTitle({}, "Icon media"),
                       ItemDescription({}, "36 px circular secondary badge around a 16 px icon."))),
      Item({.variant = ItemVariant::Outline},
           ItemMedia({.variant = ItemMediaVariant::Image},
                     div("flex size-full items-center justify-center bg-secondary text-secondary-foreground",
                            icon("size-5", icons::FileText))),
           ItemContent({}, ItemTitle({}, "Image media"),
                       ItemDescription({}, "44 px rounded thumbnail container with overflow clipping."))));
}

