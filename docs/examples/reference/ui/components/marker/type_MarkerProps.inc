#include "ui/components/marker.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex w-80 flex-col gap-3",
      Marker({}, MarkerIcon({}, icon("", icons::CircleCheck)),
             MarkerContent({}, "Build 204 deployed to staging")),
      Marker({.variant = MarkerVariant::Separator}, MarkerContent({}, "Today")),
      Marker({.variant = MarkerVariant::Border}, MarkerIcon({}, icon("", icons::Clock)),
             MarkerContent({}, "Thread archived after 7 days of inactivity")));
}
