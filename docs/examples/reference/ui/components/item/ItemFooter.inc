#include "ui/components/button.h"
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Item({.variant = ItemVariant::Outline},
      ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::Clock)),
      ItemContent({}, ItemTitle({}, "Nightly backup"),
                  ItemDescription({}, "Encrypted snapshot stored locally.")),
      ItemFooter({.classes = "border-t pt-2.5 text-xs text-muted-foreground"},
                 el(Tag::Span, "", "Last run 02:00 UTC"),
                 Button({.variant = ButtonVariant::Link, .size = ButtonSize::Sm, .classes = "h-auto p-0"},
                        "Run now")));
}

