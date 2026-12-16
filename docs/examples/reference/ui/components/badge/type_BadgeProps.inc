#include "ui/components/badge.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div("flex items-center gap-2",
                Badge(BadgeProps{}, "Default"),
                Badge(BadgeProps{.variant = BadgeVariant::Secondary}, "Secondary"),
                Badge(BadgeProps{.variant = BadgeVariant::Destructive}, "Destructive"),
                Badge(BadgeProps{.variant = BadgeVariant::Outline}, "Outline"),
                Badge(BadgeProps{.variant = BadgeVariant::Ghost}, "Ghost"),
                Badge(BadgeProps{.variant = BadgeVariant::Link}, "Link"));
}
