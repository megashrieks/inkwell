#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr int ids[] = {101, 102, 103};
  Slice<const int> items(ids, IW_COUNT(ids));
  return div("inline-flex items-center gap-2", map(items, [](int id) {
    return div("rounded-md border border-border bg-card px-2.5 py-1 text-xs font-medium text-foreground",
               fmt("#%d", id))
        ->key(id);
  }));
}
