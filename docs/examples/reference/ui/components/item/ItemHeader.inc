#include "ui/components/badge.h"
#include "ui/components/item.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return ItemGroup({.classes = "grid grid-cols-2 gap-3"},
      Item({.variant = ItemVariant::Outline},
           ItemHeader({},
                      el(Tag::Span, "text-xs font-medium text-muted-foreground", "Template"),
                      Badge({.variant = BadgeVariant::Secondary}, "Draft")),
           ItemContent({}, ItemTitle({}, "Release checklist"),
                       ItemDescription({}, "Pre-flight tasks for each cut."))),
      Item({.variant = ItemVariant::Outline},
           ItemHeader({},
                      el(Tag::Span, "text-xs font-medium text-muted-foreground", "Guide"),
                      Badge({.variant = BadgeVariant::Outline}, "Ready")),
           ItemContent({}, ItemTitle({}, "Keyboard map"),
                       ItemDescription({}, "Default bindings and chords."))));
}

