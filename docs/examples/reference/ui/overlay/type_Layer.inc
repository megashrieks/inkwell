#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Node* example() {
  Ref<Element*> panel = use_ref<Element*>(nullptr);
  Layer* layer = use_dismissable_layer(panel, LayerOptions{.open = true});
  return layer_scope(layer,
      div("rounded-md border border-border bg-popover p-3 text-sm text-popover-foreground shadow-sm",
             div("font-medium", "Parent dismissable layer"),
             div("mt-1 text-muted-foreground",
                    "Nested overlays rendered inside layer_scope count as inside this layer."))
          ->ref(panel));
}
