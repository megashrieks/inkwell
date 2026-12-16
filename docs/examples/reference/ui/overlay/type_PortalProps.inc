#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Node* example() {
  return fragment(
      div("p-4",
             div("rounded-md border border-border bg-card p-3 text-sm text-card-foreground",
                    div("font-medium", "Underlying page"),
                    div("mt-1 text-muted-foreground", "Portal renders in a top-layer stacking context above this card."))),
      Portal(PortalProps{.open = true, .tier = 0, .slot = "banner-portal"},
             div("fixed right-4 bottom-4 rounded-md border border-border bg-popover px-3 py-2 text-sm "
                    "text-popover-foreground shadow-md",
                    "Portalled top-layer card")));
}
