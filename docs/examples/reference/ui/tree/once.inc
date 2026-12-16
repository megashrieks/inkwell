#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  return once([]() {
    return div("inline-flex items-center rounded-md border border-border bg-muted px-3 py-2 text-sm text-foreground",
               "Static banner");
  });
}
