#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return div("inline-flex items-center gap-2", repeat(3, [](u32 i) {
    return div("rounded-md border border-border bg-card px-2.5 py-1 text-xs font-medium text-foreground",
               fmt("Page %u", i + 1))
        ->key(i + 1);
  }));
}
