#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Node* example() {
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  return fragment(
      div("flex w-full justify-center pt-4",
             el(Tag::Button,
                   "rounded-md border border-border bg-background px-3 py-1.5 text-sm font-medium text-foreground",
                   "Display options")
                 ->ref(trigger)),
      Portal({},
             AnchoredContent(AnchoredProps{.anchor = trigger,
                                           .side = SideBottom,
                                           .align = AnchoredAlign::Center,
                                           .side_offset = 6,
                                           .name = "popover"},
                             div("w-60 rounded-md border border-border bg-popover p-3 text-sm "
                                    "text-popover-foreground shadow-md",
                                    div("font-medium", "Anchored panel"),
                                    div("mt-1 text-muted-foreground", "Positioned 6 px below the trigger.")))));
}
