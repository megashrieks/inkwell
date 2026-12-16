#include "ui/components/empty.h"
#include "ui/components/button.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Empty({.classes = "border"},
      EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::Cloud)),
                  EmptyTitle({}, "Backups are off"),
                  EmptyDescription({}, "Turn on backups to keep a copy of every note off this computer.")),
      EmptyContent({}, Button({.size = ButtonSize::Sm}, "Turn on backups"),
          Button({.variant = ButtonVariant::Link, .size = ButtonSize::Sm, .classes = "text-muted-foreground"},
                 "How backups work")));
}
