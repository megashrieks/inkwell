#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  return Presence(PresenceProps{.present = true},
      div("rounded-md border border-border bg-card px-4 py-3 text-sm text-card-foreground shadow-xs "
             "transition-opacity duration-150 data-[state=closed]:opacity-0",
             div("font-medium", "Presence panel"),
             div("mt-1 text-muted-foreground",
                    "Stays mounted while data-state=\"closed\" finishes its exit transition.")));
}
