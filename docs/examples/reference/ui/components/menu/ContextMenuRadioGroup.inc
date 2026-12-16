#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto order = use_state(String("date"));
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click list")->attr("id", "list")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuRadioGroup({
                      .value = order.get().str(),
                      .on_value_change = [order](Str v) { order.set(String(v)); }},
                  ContextMenuRadioItem({.value = "date"}, "Date"),
                  ContextMenuRadioItem({.value = "title"}, "Title"),
                  ContextMenuRadioItem({.value = "priority"}, "Priority")))));
}
