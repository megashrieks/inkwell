#include "ui/components/empty.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Empty({.classes = "border"},
               EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::Inbox)),
                           EmptyTitle({}, "Inbox is clear"),
                           EmptyDescription({}, "Messages from your team show up here as they arrive.")));
}
