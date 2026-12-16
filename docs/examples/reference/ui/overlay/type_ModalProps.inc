#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Node* example() {
  return fragment(
      div("p-4",
             div("rounded-md border border-border bg-card p-3 text-sm text-muted-foreground",
                    "Background content becomes inert while the modal layer is open.")),
      Modal(ModalProps{.open = true, .backdrop = "fixed inset-0 bg-black/50", .backdrop_slot = "dialog-overlay"},
            div("fixed top-1/2 left-1/2 w-72 -translate-x-1/2 -translate-y-1/2 rounded-lg border border-border "
                   "bg-background p-4 text-sm text-foreground shadow-lg",
                   div("font-medium", "Confirm archive"),
                   div("mt-1 text-muted-foreground", "Shown inside a modal layer with trapped focus."))));
}
