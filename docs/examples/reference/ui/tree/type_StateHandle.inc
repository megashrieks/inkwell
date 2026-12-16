#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  StateHandle<int> count = use_state(0);
  return el(Tag::Button,
               "inline-flex items-center rounded-md border border-border bg-card px-3 py-1.5 text-sm font-medium "
               "text-foreground",
               fmt("Count: %d", count.get()))
      ->on_click([count] { count.set(count.get() + 1); });
}
