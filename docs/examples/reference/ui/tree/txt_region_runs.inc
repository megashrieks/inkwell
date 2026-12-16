#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

// "Go" in green in both modes, one weight step bolder than the text.
auto example() {
  return txt_region_runs("text-sm text-foreground", "Go", 1, [](Slice<text::ColorRun> runs) {
    runs[0] = {.from = 0, .to = 2, .light = rgb(0x288040), .weight = text::kRunBolder};
  });
}
