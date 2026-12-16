#include "ui/components/avatar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div("flex items-center gap-2",
                Avatar({.size = AvatarSize::Sm, .fallback = AvatarFallback({}, "SK")}),
                Avatar({.fallback = AvatarFallback({}, "SK")}),
                Avatar({.size = AvatarSize::Lg, .fallback = AvatarFallback({}, "SK")}));
}
