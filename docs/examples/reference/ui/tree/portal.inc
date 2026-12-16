#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return fragment(
      div("p-4", div("rounded-md border border-border bg-card p-3 text-sm text-card-foreground", "Document body")),
      portal(div("fixed right-4 bottom-4 rounded-md border border-border bg-popover px-3 py-1.5 text-xs "
                 "font-medium text-popover-foreground shadow-md",
                 "Notice")));
}
