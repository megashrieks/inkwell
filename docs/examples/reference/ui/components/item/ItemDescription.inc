#include "ui/components/item.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "gap-2"},
      Item({.variant = ItemVariant::Outline},
           ItemContent({}, ItemTitle({}, "Clamped summary"),
               ItemDescription({},
                   txt("line-clamp-2",
                           "Descriptions clamp cleanly at two lines when line-clamp-2 sits on the "
                           "text leaf, keeping dense index rows aligned across long summaries.")))),
      Item({.variant = ItemVariant::Outline},
           ItemContent({}, ItemTitle({}, "Inline link"),
                       ItemDescription({},
                                       el(Tag::A, "", "Retention policy")->attr("href", "#policy"),
                                       ", updated monthly."))));
}

