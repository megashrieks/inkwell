#include "ui/components/empty.h"
#include "ui/components/avatar.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "grid grid-cols-2 gap-4",
      Empty({.classes = "border"},
            EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::Bell)),
                        EmptyTitle({}, "No alerts"), EmptyDescription({}, "Mentions show up here."))),
      Empty({.classes = "border"},
            EmptyHeader({},
                        EmptyMedia({}, Avatar({}, AvatarFallback({}, "AL"))),
                        EmptyTitle({}, "No replies from Ana"),
                        EmptyDescription({}, "Replies from her show up here."))));
}
