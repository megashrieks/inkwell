#include "ui/events.h"
#include "ui/icons.h"
#include "ui/components/carousel.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

struct Trip {
  u32 id;
  Str place, dates;
};

auto example() {
  static constexpr Trip kTrips[] = {
      {7, "Lisbon", "3 to 9 May"},
      {12, "Kyoto", "14 to 21 June"},
      {31, "Oslo", "2 to 6 August"},
  };
  return Carousel({.count = 3, .label = "Trips", .classes = "w-96"}, [&](u32 i) {
    const Trip& trip = kTrips[i];
    return div("flex h-40 flex-col items-center justify-center gap-1 rounded-lg bg-muted",
                  txt("text-2xl font-semibold", trip.place),
                  txt("text-sm text-muted-foreground", trip.dates))
        ->key(trip.id);
  });
}