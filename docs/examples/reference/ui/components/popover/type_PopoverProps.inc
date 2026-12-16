#include "ui/components/popover.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex w-80 justify-center pt-2",
      Popover({.default_open = true},
          PopoverTrigger({},
              Button({.variant = ButtonVariant::Outline}, "Dimensions")),
          PopoverContent({.classes = "w-72 flex flex-col gap-3"},
              PopoverHeader({},
                  PopoverTitle({}, "Dimensions"),
                  PopoverDescription({}, "Set the canvas size for this layer.")),
              div("grid grid-cols-2 gap-2 text-sm",
                  txt("text-muted-foreground", "Width"), txt("text-end font-medium", "960 px"),
                  txt("text-muted-foreground", "Height"), txt("text-end font-medium", "540 px")),
              div("flex justify-end",
                  PopoverClose({},
                      Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Done"))))));
}
