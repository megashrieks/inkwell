#include "ui/components/avatar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return AvatarGroup({}, Avatar({.fallback = AvatarFallback({}, "SK")}),
                     Avatar({.fallback = AvatarFallback({}, "AL")}),
                     Avatar({.fallback = AvatarFallback({}, "JM")}));
}
