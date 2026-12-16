#include "ui/components/popover.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("p-6",
      Popover({.default_open = true},
          PopoverAnchor({},
              div("flex w-80 items-center justify-between rounded-md border px-3 py-2 text-sm",
                  txt("", "Sync branch: main"),
                  PopoverTrigger({},
                      Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Change")))),
          PopoverContent({.classes = "w-80", .side = SideBottom, .align = overlay::AnchoredAlign::Start},
              PopoverHeader({},
                  PopoverTitle({}, "Target branch"),
                  PopoverDescription({}, "Aligned to the full status bar via PopoverAnchor.")))));
}
