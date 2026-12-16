#include "ui/components/alert.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Alert(AlertProps{.variant = AlertVariant::Destructive}, icon("", icons::CircleAlert),
               AlertTitle({}, "The file could not be saved"));
}
