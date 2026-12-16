#include "ui/components/bubble.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div("flex w-80 flex-col",
                Bubble({.variant = BubbleVariant::Secondary},
                       BubbleContent({.classes = "whitespace-pre-line"},
                                     "The list for Saturday:\nbread\nmilk\ntwo lemons")));
}
