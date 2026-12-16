#include "ui/components/marker.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex w-80 flex-col gap-2.5",
      Marker({}, MarkerIcon({}, icon("", icons::Lock)),
             MarkerContent({}, "End-to-end encryption turned on")),
      Marker({}, MarkerIcon({.classes = "text-primary-text"}, icon("", icons::ShieldCheck)),
             MarkerContent({}, "All status checks passed")));
}
