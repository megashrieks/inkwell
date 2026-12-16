#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto level = use_state(String("medium"));
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click card")->attr("id", "card")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuRadioGroup({
                      .value = level.get().str(),
                      .on_value_change = [level](Str v) { level.set(String(v)); }},
                  ContextMenuRadioItem({.value = "low"}, "Low"),
                  ContextMenuRadioItem({.value = "medium"}, "Medium"),
                  ContextMenuRadioItem({.value = "high"}, "High"),
                  ContextMenuRadioItem({.value = "urgent", .disabled = true}, "Urgent")))));
}
