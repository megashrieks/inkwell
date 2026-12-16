#include "ui/components/button.h"
#include "ui/components/tooltip.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return TooltipProvider({.delay_duration = 150},
              div("flex justify-center pt-12",
                     Tooltip({},
                          TooltipTrigger({},
                               Button({.variant = ButtonVariant::Outline}, icon("", icons::Save), "Save")),
                          TooltipContent({},
                               el(Tag::P, "", "Save draft (Ctrl+S)")))));
}
