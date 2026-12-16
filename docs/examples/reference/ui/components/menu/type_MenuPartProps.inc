#include "ui/components/menu.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("pt-4 pl-4",
      ContextMenu({},
          ContextMenuTrigger({},
              div("w-52 h-28 flex items-center justify-center rounded-md border border-dashed text-sm text-muted-foreground",
                  "Right-click here")->attr("id", "group-area")),
          ContextMenuContent({.classes = "w-48"},
              ContextMenuGroup({},
                  ContextMenuItem({}, "Cut", ContextMenuShortcut({}, "Ctrl+X")),
                  ContextMenuItem({}, "Copy", ContextMenuShortcut({}, "Ctrl+C"))),
              ContextMenuSeparator({}),
              ContextMenuItem({}, "Paste", ContextMenuShortcut({}, "Ctrl+V")))));
}
