#include "ui/components/bubble.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div("flex w-80 flex-col pb-6",
                Bubble({.align = BubbleAlign::End},
                       BubbleContent({}, "The new cover is ready."),
                       BubbleReactions({.align = BubbleAlign::Start},
                                       icon("size-3.5", icons::Heart), "2")));
}
