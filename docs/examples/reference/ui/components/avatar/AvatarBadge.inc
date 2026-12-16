#include "ui/components/avatar.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Avatar({.size = AvatarSize::Lg, .fallback = AvatarFallback({}, "SK")},
                AvatarBadge({}, icon("", icons::Check)));
}
