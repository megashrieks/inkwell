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
                   "Export")
                 ->ref(trigger)),
      Portal({},
             AnchoredContent(AnchoredProps{.anchor = trigger, .side = SideBottom, .side_offset = 0},
                 div("relative rounded-md bg-foreground px-3 py-1.5 text-xs text-background shadow-sm",
                        txt("", "Export document (Ctrl+E)"),
                        AnchoredArrow(AnchoredArrowProps{.classes = "size-2.5 translate-y-[calc(-50%_-_2px)] rotate-45 "
                                                              "rounded-[2px] bg-foreground"})))));
}
