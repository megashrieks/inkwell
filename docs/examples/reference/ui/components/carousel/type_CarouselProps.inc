#include "ui/events.h"
#include "ui/icons.h"
#include "ui/components/carousel.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  static constexpr Str kTips[] = {
      "Press Ctrl+N to start a new note.",
      "Drag a note onto a folder to move it there.",
      "Pin a note to keep it at the top of the list.",
  };
  CarouselProps tips{.count = 3, .label = "Tips", .classes = "w-80"};
  return Carousel(tips, [&](u32 i) {
    return div("flex h-28 flex-col justify-center gap-1 rounded-lg border px-6",
                  txt("text-sm text-muted-foreground", fmt("Tip %u", i + 1)),
                  txt("font-medium", kTips[i]));
  });
}