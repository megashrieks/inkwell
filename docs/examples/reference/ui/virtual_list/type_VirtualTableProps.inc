#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  static constexpr TableColumn kCols[] = {
      {.title = "File", .width = 160, .sortable = true, .fill = true},
      {.title = "Kind", .width = 92},
      {.title = "Size", .width = 84, .align_end = true},
  };
  static constexpr Str kKinds[] = {"Header", "Source", "Asset", "Doc"};
  return VirtualTable({.columns = Slice<const TableColumn>(kCols, 3),
           .count = 250,
           .row_height = 36,
           .cell =
               [](u32 r, u32 c) {
                 if (c == 0) return txt("font-medium text-foreground", fmt("module_%03u.h", r + 1));
                 if (c == 1) return txt("text-muted-foreground", kKinds[r % 4]);
                 return txt("text-muted-foreground tabular-nums", fmt("%u KB", 12 + (r * 7) % 84));
               },
           .sort_column = 0,
           .sort_direction = SortDirection::Ascending,
           .classes = "h-48 w-96 overflow-hidden rounded-md border border-border bg-card"});
}
