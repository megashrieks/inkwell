#include "ui/components/marker.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return el(
      Tag::Ul, "flex w-80 list-none flex-col gap-2.5",
      MarkerAs(Tag::Li, {}, MarkerIcon({}, icon("", icons::Pin)),
               MarkerContent({}, "Pinned by Priya at 09:15")),
      el(Tag::Li, "",
            MarkerAs(Tag::A, {.variant = MarkerVariant::Border},
                     MarkerIcon({}, icon("", icons::Link)),
                     MarkerContent({}, "Jump to the release checklist"))
                ->attr("href", "#checklist")));
}
