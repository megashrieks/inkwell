#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  Array<int> ids;
  ids.push(1);
  ids.push(2);
  ids.push(3);
  return div("inline-flex items-center gap-2", map(ids, [](int id) {
    return div("rounded-md border border-border bg-card px-2.5 py-1 text-xs font-medium text-foreground",
               fmt("Row %d", id))
        ->key(id);
  }));
}
