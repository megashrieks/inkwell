#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "gap-2"},
      ItemAs(Tag::A, {.variant = ItemVariant::Outline, .size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-primary", icons::BadgeCheck)),
             ItemContent({}, ItemTitle({}, "Release notes v2.4")),
             ItemActions({}, icon("size-4 text-muted-foreground", icons::ChevronRight)))
          ->attr("id", "item-link")
          ->attr("href", "#release-notes"),
      ItemAs(Tag::A, {.variant = ItemVariant::Outline, .size = ItemSize::Sm},
             ItemMedia({}, icon("size-4 text-muted-foreground", icons::ExternalLink)),
             ItemContent({}, ItemTitle({}, "Keyboard shortcuts")),
             ItemActions({}, icon("size-4 text-muted-foreground", icons::ChevronRight)))
          ->attr("href", "#shortcuts"));
}

