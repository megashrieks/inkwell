#include "ui/components/avatar.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Avatar({.fallback = AvatarFallback({}, icon("size-4", icons::User))});
}
