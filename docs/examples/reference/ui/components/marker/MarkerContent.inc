#include "ui/components/marker.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex w-80 flex-col gap-3",
      Marker({.variant = MarkerVariant::Border},
             MarkerIcon({}, icon("", icons::Info)),
             MarkerContent({},
                           el(Tag::A, "", "Release notes")->attr("href", "#notes"),
                           ", published for v2.4.")),
      Marker({},
             MarkerIcon({}, icon("", icons::Info)),
             MarkerContent({}, "Syncing workspace-archive-2026-04-snapshot across three mirrors.")));
}
