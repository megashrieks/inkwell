#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  return div("inline-flex items-center gap-2 rounded-md border border-border bg-card px-3 py-2 text-sm "
                "text-foreground",
                txt("font-medium", "Notes"), txt("text-muted-foreground", "3 items"));
}
