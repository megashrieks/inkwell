#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

// "track_id" in the theme's code font and "before" one weight step bolder. The runs are copied.
auto example() {
  const text::ColorRun runs[] = {{.from = 7, .to = 15, .family = text::RunFamily::Mono},
                                 {.from = 16, .to = 22, .weight = text::kRunBolder}};
  return txt("text-sm text-foreground", "Rename track_id before saving", {runs, IW_COUNT(runs)});
}
