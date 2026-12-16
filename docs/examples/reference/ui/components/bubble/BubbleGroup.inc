#include "ui/components/bubble.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div("flex w-80 flex-col gap-6",
                Bubble({.variant = BubbleVariant::Muted},
                       BubbleContent({}, "When does the meeting start?")),
                BubbleGroup({},
                            Bubble({.align = BubbleAlign::End},
                                   BubbleContent({}, "I moved it to the afternoon.")),
                            Bubble({.align = BubbleAlign::End},
                                   BubbleContent({}, "It starts at 3 now."))));
}
