#include "ui/components/bubble.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div("flex w-80 flex-col gap-4",
                Bubble({.variant = BubbleVariant::Muted},
                       BubbleContent({}, "Are the drafts ready?")),
                Bubble({.align = BubbleAlign::End},
                       BubbleContent({}, "Yes, all three of them.")));
}
