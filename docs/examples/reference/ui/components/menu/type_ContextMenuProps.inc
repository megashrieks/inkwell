#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({.modal = true},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click canvas")->attr("id", "canvas")),
          ContextMenuContent({.classes = "w-44"},
              ContextMenuItem({}, "Inspect"),
              ContextMenuItem({}, "Copy path"),
              ContextMenuSeparator({}),
              ContextMenuItem({.destructive = true}, "Clear"))));
}
