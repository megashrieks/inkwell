#include "ui/components/avatar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Avatar(AvatarProps{.image = {"sam.png", "Sam Kim"},
                                .size = AvatarSize::Lg,
                                .fallback = AvatarFallback({}, "SK")});
}
